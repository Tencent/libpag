import {
    VIDEO_DECODE_WAIT_FRAME,
    VIDEO_DECODE_SEEK_TIMEOUT_FRAME,
    VIDEO_PLAYBACK_RATE_MAX,
    VIDEO_PLAYBACK_RATE_MIN,
    VIDEO_PRESENT_TIMEOUT_FRAME,
} from '../constant';
import {addListener, removeListener, removeAllListeners} from '../utils/video-listener';
import {IPHONE, WECHAT, SAFARI_OR_IOS_WEBVIEW} from '../utils/ua';
import {PAGModule} from '../pag-module';

import type {TimeRange, VideoReader as VideoReaderInterfaces} from '../interfaces';
import type {PAGPlayer} from '../pag-player';
import {isInstanceOf} from '../utils/type-utils';
import {destroyVerify} from "../utils/decorators";

const UHD_RESOLUTION = 3840;
const VIDEO_WAIT_TIMEOUT = 1000;
const VIDEO_FRAME_TOLERANCE = 1e-6;

type PresentationWait = {
    targetFrame: number;
    complete: (presented: boolean) => void;
};

// Get video initiated token on Wechat browser.
const getWechatNetwork = () => {
    return new Promise<void>((resolve) => {
        window.WeixinJSBridge.invoke(
            'getNetworkType',
            {},
            () => {
                resolve();
            },
            () => {
                resolve();
            },
        );
    });
};

const waitVideoCanPlay = (videoElement: HTMLVideoElement) => {
    return new Promise((resolve) => {
        const canplayHandle = () => {
            removeListener(videoElement, 'canplay', canplayHandle);
            clearTimeout(timer);
            resolve(true);
        };
        addListener(videoElement, 'canplay', canplayHandle);
        const timer = setTimeout(() => {
            removeListener(videoElement, 'canplay', canplayHandle);
            resolve(false);
        }, 1000);
    });
};

@destroyVerify
export class VideoReader {
    public static async create(
        source: Uint8Array | HTMLVideoElement,
        width: number,
        height: number,
        frameRate: number,
        staticTimeRanges: TimeRange[],
    ): Promise<VideoReaderInterfaces> {
        return new VideoReader(source, width, height, frameRate, staticTimeRanges);
    }

    public isSought = false;
    public isPlaying = false;
    public bitmap: ImageBitmap | null = null;
    public isDestroyed = false;


    private videoEl: HTMLVideoElement | null = null;
    private frameRate = 0;
    private canplay = false;
    private staticTimeRanges: StaticTimeRanges | null = null;
    private disablePlaybackRate = false;
    private error: any = null;
    private player: PAGPlayer | null = null;
    private width = 0;
    private height = 0;
    private bitmapCanvas: OffscreenCanvas | null = null;
    private bitmapCtx: OffscreenCanvasRenderingContext2D | null = null;
    private currentFrame = -1;
    private targetFrame = -1;
    private presentedTime = -1;
    private trackingPresentation = false;
    private presentationHandle = 0;
    private readonly framePresentedCallback = this.onFramePresented.bind(this);
    private presentationWait: PresentationWait | null = null;
    private tailPaused = false;
    private alignedStart = false;
    private visibilityHandle: (() => void) | null = null;

    public constructor(
        source: Uint8Array | HTMLVideoElement,
        width: number,
        height: number,
        frameRate: number,
        staticTimeRanges: TimeRange[],
    ) {
        if (isInstanceOf(source, globalThis.HTMLVideoElement)) {
            this.videoEl = source as HTMLVideoElement;
            this.canplay = true;
        } else {
            this.videoEl = document.createElement('video');
            this.videoEl.style.display = 'none';
            this.videoEl.muted = true;
            this.videoEl.playsInline = true;
            this.videoEl.preload = 'auto'; // use load() will make a bug on Chrome.
            this.videoEl.width = width;
            this.videoEl.height = height;
            waitVideoCanPlay(this.videoEl).then(() => {
                this.canplay = true;
            });
            const buffer = (source as Uint8Array).slice();
            const blob = new Blob([buffer], {type: 'video/mp4'});
            this.videoEl.src = URL.createObjectURL(blob);
            if (IPHONE) {
                // use load() will make a bug on Chrome.
                this.videoEl.load();
            }
        }
        this.frameRate = frameRate;
        this.width = width;
        this.height = height;
        this.staticTimeRanges = new StaticTimeRanges(staticTimeRanges);
        if (UHD_RESOLUTION < width || UHD_RESOLUTION < height) {
            this.disablePlaybackRate = true;
        }
        this.linkPlayer(PAGModule.currentPlayer);
        this.trackPresentation();
    }

    public async prepare(targetFrame: number, playbackRate: number): Promise<void> {
        if (this.isDestroyed || targetFrame === this.currentFrame) {
            return;
        }
        const promise = new Promise<void>(async (resolve) => {
            this.setError(null); // reset error
            this.isSought = false; // reset seek status
            this.tailPaused = false;
            const {currentTime} = this.videoEl!;
            const targetTime = targetFrame / this.frameRate;

            if (currentTime === 0 && targetTime === 0) {
                if (!this.canplay && !SAFARI_OR_IOS_WEBVIEW) {
                    await waitVideoCanPlay(this.videoEl!);
                } else {
                    try {
                        await waitVideoCanPlay(this.videoEl!);
                        await this.play();
                    } catch (e) {
                        this.setError(e);
                        this.currentFrame = targetFrame;
                        resolve();
                        return;
                    }
                    await new Promise<void>((resolveInner) => {
                        requestAnimationFrame(() => {
                            if (!this.isDestroyed) {
                                this.pause();
                            }
                            resolveInner();
                        });
                    });
                }
            } else if (this.shouldPrepareLastFrame(targetFrame)) {
                if (!(await this.prepareLastFrame(targetFrame))) {
                    // Drop the frame id so the decoder cannot upload a stale picture for the tail.
                    this.currentFrame = -1;
                    resolve();
                    return;
                }
            } else {
                if (this.staticTimeRanges?.contains(targetFrame)) {
                    // Static frame
                    await this.seek(targetTime, false);
                    this.currentFrame = targetFrame;
                    resolve();
                    return;
                }
                // Pause the video and seek to the middle of the target frame so the uploaded
                // picture is deterministic and cannot advance between prepare and flush.
                if (!this.videoEl!.paused) {
                    this.videoEl!.pause();
                }
                if (!this.alignedStart) {
                    this.isSought = true;
                }
                const seekTime = (targetFrame + 0.5) / this.frameRate;
                await this.seek(seekTime, false);
                this.alignedStart = true;
                this.currentFrame = targetFrame;
                resolve();
                return;
            }

            if (this.isDestroyed || !this.videoEl) {
                resolve();
                return;
            }
            const targetPlaybackRate = Math.min(Math.max(playbackRate, VIDEO_PLAYBACK_RATE_MIN), VIDEO_PLAYBACK_RATE_MAX);
            if (!this.disablePlaybackRate && this.videoEl.playbackRate !== targetPlaybackRate) {
                this.videoEl.playbackRate = targetPlaybackRate;
            }

            if (this.isPlaying && this.videoEl.paused && !this.tailPaused) {
                try {
                    await this.play();
                } catch (e) {
                    this.setError(e);
                    this.currentFrame = targetFrame;
                    resolve();
                    return;
                }
            }
            this.currentFrame = targetFrame;
            resolve();
        });
        await promise;
    }

    public getCurrentFrame(): number {
        return this.currentFrame;
    }

    public getVideo() {
        return this.videoEl;
    }

    public async play() {
        if (!this.videoEl!.paused) return;
        if (WECHAT && window.WeixinJSBridge) {
            await getWechatNetwork();
        }
        if (document.visibilityState !== 'visible') {
            // Page is hidden, defer video play until visible
            this.clearVisibilityListener();
            this.visibilityHandle = () => {
                if (this.isDestroyed) {
                    this.clearVisibilityListener();
                    return;
                }
                if (document.visibilityState === 'visible') {
                    if (this.videoEl) this.videoEl.play().catch((e) => { this.setError(e); });
                    this.clearVisibilityListener();
                }
            };
            window.addEventListener('visibilitychange', this.visibilityHandle);
            throw new Error('The play() request was interrupted because the document was hidden!');
        }
        await this.videoEl?.play();
    }

    public pause() {
        this.isPlaying = false;
        if (this.videoEl!.paused) return;
        this.videoEl?.pause();
    }

    public stop() {
        this.isPlaying = false;
        if (!this.videoEl!.paused) {
            this.videoEl?.pause();
        }
    }

    public getError() {
        return this.error;
    }

    public onDestroy() {
        this.presentationWait?.complete(false);
        this.stopPresentation();
        this.isDestroyed = true;
        if (this.player) {
            this.player.unlinkVideoReader(this);
            this.player = null;
        }
        this.clearVisibilityListener();
        removeAllListeners(this.videoEl!, 'playing');
        removeAllListeners(this.videoEl!, 'timeupdate');
        removeAllListeners(this.videoEl!, 'seeked');
        removeAllListeners(this.videoEl!, 'canplay');
        this.videoEl = null;
        this.bitmapCanvas = null;
        this.bitmapCtx = null;
    }

    private shouldPrepareLastFrame(targetFrame: number): boolean {
        const video = this.videoEl;
        if (IPHONE || video === null) {
            return false;
        }
        if (!SAFARI_OR_IOS_WEBVIEW && typeof video.requestVideoFrameCallback !== 'function') {
            return false;
        }
        return targetFrame === this.lastFrame();
    }

    private lastFrame(): number {
        const video = this.videoEl;
        if (video === null || this.frameRate <= 0 || !isFinite(video.duration) || video.duration <= 0) {
            return -1;
        }
        return Math.round(video.duration * this.frameRate) - 1;
    }

    private presentedFrame(): number {
        return this.presentedTime < 0 ? -1 : Math.floor(this.presentedTime * this.frameRate + VIDEO_FRAME_TOLERANCE);
    }

    /**
     * The video element presents frames slightly behind its currentTime, and Safari presents the
     * previous frame when seeking to an exact frame boundary. Both are corrected by the frame that
     * follows, but the last frame has no next frame, so it would keep a stale picture. Waits for the
     * live presentation first, then forces the frame with a mid-frame seek when playback stops on the
     * wrong picture instead of waiting for the next frame.
     *
     * An ended video already presented the last frame, but the seek is still required: play() rewinds
     * ended media to its beginning, so the tail would be replaced by the first frame. Seeking back
     * clears the ended state first.
     */
    private async prepareLastFrame(targetFrame: number): Promise<boolean> {
        const video = this.videoEl;
        if (video === null) {
            return false;
        }
        if (!video.seeking && !video.ended && this.presentedFrame() === targetFrame) {
            return true;
        }
        if (!video.paused && !video.ended && typeof video.requestVideoFrameCallback === 'function') {
            this.isSought = true;
            const playbackRate = Math.max(Math.abs(video.playbackRate), VIDEO_PLAYBACK_RATE_MIN);
            const timeout = Math.min(
                VIDEO_WAIT_TIMEOUT,
                (1000 / this.frameRate / playbackRate) * VIDEO_PRESENT_TIMEOUT_FRAME,
            );
            if (await this.waitForPresentation(targetFrame, timeout)) {
                return true;
            }
            if (this.isDestroyed || this.videoEl === null) {
                return false;
            }
            if (this.videoEl.error !== null) {
                this.setError(this.videoEl.error);
                return false;
            }
        }
        return this.seekToLastFrame(targetFrame);
    }

    private async seekToLastFrame(targetFrame: number): Promise<boolean> {
        const video = this.videoEl;
        if (video === null) {
            return false;
        }
        // Aim at the middle of the frame: seeking to the frame start makes Safari present the
        // previous frame because of how the media timeline is rounded.
        const targetTime = (targetFrame + 0.5) / this.frameRate;
        this.isSought = true;
        // Keep the video paused after the seek: the element stays in the ended state right after
        // seeking back from the end, and play() rewinds ended media to the beginning, which would
        // replace the tail with the first frame. The next prepare() seeks away and resumes playback.
        this.tailPaused = true;
        // Pause before seeking: a playing video keeps presenting frames while the seek is in flight,
        // so the uploaded picture may still be the previous one.
        if (!video.paused) {
            video.pause();
        }
        // The seek skips the canplay wait of seek(): a video that already reached its end often
        // stays below HAVE_FUTURE_DATA afterwards, so waiting for canplay would time out before the
        // seek that brings the current frame back is issued.
        if (!(await this.seekToTime(targetTime))) {
            this.setError('Seek operation timed out.');
            return false;
        }
        if (this.isDestroyed || this.videoEl === null) {
            return false;
        }
        const landingTime = video.currentTime;
        await new Promise<void>((resolve) => {
            requestAnimationFrame(() => {
                resolve();
            });
        });
        if (this.isDestroyed || this.videoEl === null) {
            return false;
        }
        this.presentedTime = landingTime;
        return true;
    }

    private waitForPresentation(targetFrame: number, timeout: number): Promise<boolean> {
        const video = this.videoEl;
        if (video === null) {
            return Promise.resolve(false);
        }
        return new Promise<boolean>((resolve) => {
            let settled = false;
            const wait: PresentationWait = {
                targetFrame: targetFrame,
                complete: (presented: boolean) => {
                    if (settled) {
                        return;
                    }
                    settled = true;
                    clearTimeout(timer);
                    removeListener(video, 'ended', onEnded);
                    removeListener(video, 'error', onEnded);
                    if (this.presentationWait === wait) {
                        this.presentationWait = null;
                    }
                    resolve(presented);
                },
            };
            const onEnded = () => {
                wait.complete(false);
            };
            const timer = setTimeout(() => {
                wait.complete(false);
            }, timeout);
            this.presentationWait = wait;
            addListener(video, 'ended', onEnded);
            addListener(video, 'error', onEnded);
        });
    }

    private seekToTime(targetTime: number): Promise<boolean> {
        const video = this.videoEl;
        if (video === null) {
            return Promise.resolve(false);
        }
        const frameRate = this.frameRate;
        return new Promise<boolean>((resolve) => {
            let settled = false;
            const finish = (seeked: boolean) => {
                if (settled) {
                    return;
                }
                settled = true;
                clearTimeout(timer);
                removeListener(video, 'seeked', onSeeked);
                removeListener(video, 'error', onError);
                resolve(seeked);
            };
            const onSeeked = () => {
                const landedFrame = Math.floor(video.currentTime * frameRate + VIDEO_FRAME_TOLERANCE);
                const targetFrame = Math.floor(targetTime * frameRate + VIDEO_FRAME_TOLERANCE);
                if (!video.seeking && landedFrame === targetFrame) {
                    finish(true);
                }
            };
            const onError = () => {
                finish(false);
            };
            const timer = setTimeout(() => {
                finish(false);
            }, (1000 / frameRate) * VIDEO_DECODE_SEEK_TIMEOUT_FRAME);
            addListener(video, 'seeked', onSeeked);
            addListener(video, 'error', onError);
            try {
                video.currentTime = targetTime;
            } catch (e) {
                finish(false);
            }
        });
    }

    private trackPresentation() {
        if (this.trackingPresentation) {
            return;
        }
        const video = this.videoEl;
        if (IPHONE || video === null || typeof video.requestVideoFrameCallback !== 'function') {
            return;
        }
        this.trackingPresentation = true;
        this.presentationHandle = video.requestVideoFrameCallback(this.framePresentedCallback);
    }

    private onFramePresented(_now: number, metadata: VideoFrameCallbackMetadata) {
        const video = this.videoEl;
        if (!this.trackingPresentation || video === null) {
            return;
        }
        this.presentationHandle = video.requestVideoFrameCallback(this.framePresentedCallback);
        if (video.seeking) {
            return;
        }
        this.presentedTime = metadata.mediaTime;
        const wait = this.presentationWait;
        if (wait !== null && wait.targetFrame === this.presentedFrame()) {
            wait.complete(true);
        }
    }

    private stopPresentation() {
        this.trackingPresentation = false;
        if (this.videoEl !== null && this.presentationHandle !== 0) {
            this.videoEl.cancelVideoFrameCallback(this.presentationHandle);
        }
        this.presentationHandle = 0;
        this.presentedTime = -1;
    }

    private invalidatePresentation() {
        this.stopPresentation();
        this.trackPresentation();
    }

    private seek(targetTime: number, play = true) {
        return new Promise<void>((resolve, reject) => {
            if (!this.videoEl) {
                reject(new Error('Video element is not initialized.'));
                return;
            }

            const onSeeked = () => {
                if (!this.videoEl || this.isDestroyed) {
                    clearTimeout(seekTimeout);
                    resolve();
                    return;
                }
                removeListener(this.videoEl, 'seeked', onSeeked);
                clearTimeout(seekTimeout);
                if (play) {
                    // After seeking, the video might still be in 'ended' state
                    // Reset it by setting currentTime to itself to clear the ended flag
                    if (this.videoEl.ended) {
                        this.videoEl.currentTime = this.videoEl.currentTime;
                    }
                    this.videoEl.play().catch((e) => {
                        this.setError(e);
                    });
                } else if (!play && !this.videoEl.paused) {
                    this.videoEl.pause();
                }
                resolve();
            };

            const onCanPlay = () => {
                if (!this.videoEl || this.isDestroyed) {
                    clearTimeout(seekTimeout);
                    resolve();
                    return;
                }
                removeListener(this.videoEl, 'canplay', onCanPlay);
                // Now that we have enough data, perform the seek.
                this.invalidatePresentation();
                this.videoEl.currentTime = targetTime;
                addListener(this.videoEl, 'seeked', onSeeked);
            };

            const seekTimeout = setTimeout(() => {
                if (this.videoEl) {
                    removeListener(this.videoEl, 'canplay', onCanPlay);
                    removeListener(this.videoEl, 'seeked', onSeeked);
                }
                this.setError('Seek operation timed out.');
                resolve();
            }, (1000 / this.frameRate) * VIDEO_DECODE_SEEK_TIMEOUT_FRAME);

            // Check if we need to wait for 'canplay' event before seeking.
            if (this.videoEl.readyState < HTMLMediaElement.HAVE_FUTURE_DATA) {
                addListener(this.videoEl, 'canplay', onCanPlay);
            } else {
                // We already have enough data to perform the seek.
                this.invalidatePresentation();
                this.videoEl!.currentTime = targetTime;
                addListener(this.videoEl, 'seeked', onSeeked);
            }
        });
    }

    private setError(e: any) {
        this.error = e;
    }

    private clearVisibilityListener() {
        if (this.visibilityHandle) {
            window.removeEventListener('visibilitychange', this.visibilityHandle);
            this.visibilityHandle = null;
        }
    }

    private linkPlayer(player: PAGPlayer | null) {
        this.player = player;
        if (player) {
            player.linkVideoReader(this);
        }
    }
}

export class StaticTimeRanges {
    private timeRanges: TimeRange[];

    public constructor(timeRanges: TimeRange[]) {
        this.timeRanges = timeRanges;
    }

    public contains(targetFrame: number) {
        if (this.timeRanges.length === 0) return false;
        for (let timeRange of this.timeRanges) {
            if (timeRange.start <= targetFrame && targetFrame < timeRange.end) {
                return true;
            }
        }
        return false;
    }
}
