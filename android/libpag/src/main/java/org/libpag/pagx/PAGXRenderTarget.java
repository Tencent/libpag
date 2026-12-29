package org.libpag.pagx;

import android.graphics.Bitmap;
import android.graphics.RectF;
import android.graphics.SurfaceTexture;
import android.os.Handler;
import android.os.Looper;
import android.view.Surface;

import androidx.annotation.RestrictTo;

import org.extra.tools.LibraryLoadUtils;

/**
 * Drives one scene on the render thread and draws it into a surface. A render target is owned by a
 * PAGXView (which lives in the separate UI artifact), so this class is public but restricted to the
 * library group.
 */
@RestrictTo(RestrictTo.Scope.LIBRARY_GROUP)
public final class PAGXRenderTarget {
    static {
        LibraryLoadUtils.loadLibrary("pag");
    }

    private static final long SNAPSHOT_TIMEOUT_MS = 5000;
    private static final long IDLE_DEVICE_TIMEOUT_MS = 30000;
    private static volatile long testFirstFrameDelay = 0;

    private static final Runnable RELEASE_IDLE_DEVICE = new Runnable() {
        @Override
        public void run() {
            nativeReleaseIdleDevice();
        }
    };

    /**
     * Receives the slot layers whose visibility changed, as pairs of layer id and "1" or "0".
     */
    interface SlotVisibilityListener {
        void onSlotVisibilityChanged(String[] changes);
    }

    /**
     * Receives the failure of creating the shared GPU device, the window drawable or the window
     * surface of a target. Called on the main thread.
     */
    interface GPUFailureListener {
        void onGPUUnavailable();
    }

    private final PAGXScene scene;
    private long nativeContext;
    private SurfaceTexture surfaceTexture;
    private Surface surface;
    private int surfaceWidth = 0;
    private int surfaceHeight = 0;
    // Whether the view that owns this target is visible. A target that is not visible neither
    // advances nor draws, and a memory warning releases its window surface and keeps its scene.
    private volatile boolean visible = true;
    // Set while the window surface is released by a memory warning and waits to be rebuilt.
    private volatile boolean windowReleased = false;
    private Runnable firstFrameListener;
    private Runnable drawListener;
    private Runnable playbackEndListener;
    private SlotVisibilityListener slotVisibilityListener;
    private GPUFailureListener gpuFailureListener;
    private boolean firstFrameDelivered = false;

    PAGXRenderTarget(PAGXScene scene) {
        this.scene = scene;
        long handle = scene != null ? scene.nativeHandle() : 0;
        this.nativeContext = handle == 0 ? 0 : nativeCreate(handle);
        if (nativeContext != 0) {
            PAGXRenderThread.registerTarget(this);
        }
    }

    /**
     * Returns whether the native target was created. A target that could not be created draws
     * nothing.
     */
    boolean isCreated() {
        return nativeContext != 0;
    }

    /**
     * Makes every target fail to create its shared GPU device from now on, so that a test can
     * check how a view reports a GPU that is not available. Only for verification.
     */
    static void setTestForceGPUUnavailable(boolean force) {
        nativeSetTestForceDeviceFailure(force);
    }

    /**
     * Makes every target fail to be created from now on, so that a test can check how a view
     * reports a render target that could not be created. Only for verification.
     */
    static void setTestForceTargetCreationFailure(boolean force) {
        nativeSetTestForceTargetCreationFailure(force);
    }

    /**
     * Makes the first frame of every target created from now on take the given number of
     * milliseconds to draw, so that a test can check where the clock of the default timeline
     * starts. Zero draws at the usual speed.
     */
    static void setTestFirstFrameDelay(long milliseconds) {
        testFirstFrameDelay = milliseconds > 0 ? milliseconds : 0;
        nativeSetTestFirstFrameDelay(testFirstFrameDelay);
    }

    static long testFirstFrameDelay() {
        return testFirstFrameDelay;
    }

    /**
     * Returns the progress of the default timeline right after the first advance that followed
     * the first frame, or -1 when that advance has not been made yet.
     */
    double firstAdvanceProgress() {
        final long handle = nativeContext;
        if (handle == 0) {
            return -1;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeGetFirstAdvanceProgress(handle);
            }
        });
        return result instanceof Double ? (Double) result : -1;
    }

    /**
     * Returns the progress of the default timeline of the first frame the target drew, or -1
     * when the target has not drawn a frame yet.
     */
    double firstFrameProgress() {
        final long handle = nativeContext;
        if (handle == 0) {
            return -1;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeGetFirstFrameProgress(handle);
            }
        });
        return result instanceof Double ? (Double) result : -1;
    }

    /**
     * Attaches a SurfaceTexture as the window the target draws into. The texture must already be
     * attached to a GL context. The size is applied to the texture's default buffer before the
     * first frame and cannot be changed here afterwards; call {@link #resize(int, int)} for that.
     */
    void attachSurfaceTexture(final SurfaceTexture texture, final int width, final int height) {
        final long handle = nativeContext;
        if (handle == 0 || texture == null || width <= 0 || height <= 0) {
            return;
        }
        texture.setDefaultBufferSize(width, height);
        final Surface newSurface = new Surface(texture);
        surfaceTexture = texture;
        surface = newSurface;
        surfaceWidth = width;
        surfaceHeight = height;
        windowReleased = false;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                if (!nativeAttachSurface(handle, newSurface, width, height)) {
                    notifyGPUUnavailable();
                    return;
                }
                PAGXRenderThread.requestFrame();
            }
        });
    }

    /**
     * Tells the target whether the view that owns it is visible. A target that is not visible
     * neither advances nor draws; a memory warning also releases its window surface and keeps its
     * scene. The surface is rebuilt when the target becomes visible again, without reporting a
     * second first frame.
     */
    void setVisible(final boolean visible) {
        this.visible = visible;
        final long handle = nativeContext;
        if (!visible || handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                // The surface is read here instead of when the call was made, because attaching a
                // new surface while this task waited would leave the reattached one stale.
                final Surface currentSurface = surface;
                if (currentSurface != null && windowReleased) {
                    windowReleased = false;
                    if (!nativeReattachSurface(handle, currentSurface, surfaceWidth, surfaceHeight)) {
                        notifyGPUUnavailable();
                        return;
                    }
                }
                // The target stopped asking for frames while it was hidden, so the first frame
                // after it comes back has to be requested here.
                PAGXRenderThread.requestFrame();
            }
        });
    }

    /**
     * Releases the window surface of a target that is not visible, keeping the scene. Must be
     * called on the render thread.
     */
    private void releaseWindowSurfaceIfInvisible() {
        if (visible || nativeContext == 0 || surface == null || windowReleased) {
            return;
        }
        nativeReleaseWindowSurface(nativeContext);
        windowReleased = true;
    }

    /**
     * Resizes the attached window. The next frame is drawn at the new size; content is not scaled.
     */
    void resize(final int width, final int height) {
        final long handle = nativeContext;
        if (handle == 0 || width <= 0 || height <= 0) {
            return;
        }
        surfaceWidth = width;
        surfaceHeight = height;
        final SurfaceTexture texture = surfaceTexture;
        if (texture != null) {
            texture.setDefaultBufferSize(width, height);
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeResize(handle, width, height);
                PAGXRenderThread.requestFrame();
            }
        });
    }

    /**
     * Detaches the window and blocks until the render thread has released the surface. The shared
     * GPU device is kept for a while so that reopening a page reuses its caches.
     */
    void detachSurface() {
        final long handle = nativeContext;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.postAndWait(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                nativeDetachSurface(handle);
                return null;
            }
        }, SNAPSHOT_TIMEOUT_MS);
        PAGXRenderThread.postDelayed(RELEASE_IDLE_DEVICE, IDLE_DEVICE_TIMEOUT_MS);
        windowReleased = false;
        if (surface != null) {
            surface.release();
            surface = null;
        }
        surfaceTexture = null;
    }

    /**
     * Releases the window surfaces of the targets that are not visible and drops cached GPU
     * resources. Called by PAGXView when the application is told about memory pressure.
     */
    static void trimMemory() {
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                for (PAGXRenderTarget target : PAGXRenderThread.registeredTargets()) {
                    target.releaseWindowSurfaceIfInvisible();
                }
                nativeTrimMemory();
            }
        });
    }

    /**
     * Sets the display transform and render mode. Render modes are 0 for direct, 1 for partial and
     * 2 for tiled, matching the values used by PAGXView.
     */
    void setDisplay(final float zoom, final float offsetX, final float offsetY,
                    final int renderMode) {
        final long handle = nativeContext;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetDisplay(handle, zoom, offsetX, offsetY, renderMode);
                PAGXRenderThread.requestFrame();
            }
        });
    }

    /**
     * Decides whether this target advances the scene it draws. Several targets may draw one scene
     * into different windows; only one of them may advance its timelines, the others follow the
     * frames the render thread runs for it.
     */
    void setAdvancesScene(final boolean advances) {
        final long handle = nativeContext;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetAdvancesScene(handle, advances);
            }
        });
    }

    void setPlaying(final boolean playing) {
        final long handle = nativeContext;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetPlaying(handle, playing);
                PAGXRenderThread.requestFrame();
            }
        });
    }

    /**
     * Sets how many times the default timeline plays before it stops. Zero follows the loop setting
     * of the asset. Playing a timeline that already reached its end starts it over.
     */
    void setRepeatCount(final int repeatCount) {
        final long handle = nativeContext;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetRepeatCount(handle, repeatCount);
                PAGXRenderThread.requestFrame();
            }
        });
    }

    void setProgress(final double progress) {
        final long handle = nativeContext;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetProgress(handle, progress);
                PAGXRenderThread.requestFrame();
            }
        });
    }

    /**
     * Returns the layout rectangle of the given role layer in surface coordinates, or null if the
     * query could not be completed.
     */
    RectF globalLayoutBounds(PAGXRoleLayer layer) {
        final long handle = nativeContext;
        if (handle == 0 || layer == null) {
            return null;
        }
        final long layerHandle = layer.nativeHandle();
        if (layerHandle == 0) {
            return null;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeGlobalLayoutBounds(handle, layerHandle);
            }
        });
        return result instanceof RectF ? (RectF) result : null;
    }

    /**
     * Returns the layout rectangle of the given role layer as it appears with the given display
     * transform, without changing the transform of the window this target draws into.
     */
    RectF globalLayoutBounds(PAGXRoleLayer layer, final float zoom, final float offsetX,
                             final float offsetY) {
        final long handle = nativeContext;
        if (handle == 0 || layer == null) {
            return null;
        }
        final long layerHandle = layer.nativeHandle();
        if (layerHandle == 0) {
            return null;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeGlobalLayoutBoundsWithDisplay(handle, layerHandle, zoom, offsetX,
                        offsetY);
            }
        });
        return result instanceof RectF ? (RectF) result : null;
    }

    /**
     * Returns the top-most hotspot layer under the given surface point, or null if there is none
     * or the query could not be completed.
     */
    PAGXRoleLayer hitTestHotspot(float x, float y) {
        final long handle = nativeContext;
        if (handle == 0) {
            return null;
        }
        final float surfaceX = x;
        final float surfaceY = y;
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeHitTestHotspot(handle, surfaceX, surfaceY);
            }
        });
        return result instanceof PAGXRoleLayer ? (PAGXRoleLayer) result : null;
    }

    /**
     * Returns whether the given role layer is visible: the layer and all its ancestors up to the
     * scene root are visible. Returns false if the query could not be completed.
     */
    boolean isLayerVisible(PAGXRoleLayer layer) {
        final long handle = nativeContext;
        if (handle == 0 || layer == null) {
            return false;
        }
        final long layerHandle = layer.nativeHandle();
        if (layerHandle == 0) {
            return false;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeIsLayerVisible(handle, layerHandle);
            }
        });
        return result instanceof Boolean && (Boolean) result;
    }

    /**
     * Returns the progress of the default timeline, from 0 to 1, or 0 if the document has no
     * animation as its default timeline. The value is read on the render thread.
     */
    double progress() {
        final long handle = nativeContext;
        if (handle == 0) {
            return 0;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeGetProgress(handle);
            }
        });
        return result instanceof Double ? (Double) result : 0;
    }

    /**
     * Returns whether the default timeline is playing. The value is read on the render thread.
     */
    boolean isPlaying() {
        final long handle = nativeContext;
        if (handle == 0) {
            return false;
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeIsPlaying(handle);
            }
        });
        return result instanceof Boolean && (Boolean) result;
    }

    /**
     * Returns the largest texture dimension the GPU supports, or 0 if the device cannot be
     * created. Windows taller or wider than this cannot be drawn.
     */
    static int maxTextureSize() {
        Object result = PAGXRenderThread.postAndWait(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeMaxTextureSize();
            }
        }, SNAPSHOT_TIMEOUT_MS);
        return result instanceof Integer ? (Integer) result : 0;
    }

    /**
     * Renders the scene offscreen at the given size and returns the pixels, or null if rendering
     * failed.
     */
    Bitmap snapshot(int width, int height) {
        final long handle = nativeContext;
        if (handle == 0 || width <= 0 || height <= 0) {
            return null;
        }
        final int snapshotWidth = width;
        final int snapshotHeight = height;
        Object result = PAGXRenderThread.postAndWait(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeSnapshot(handle, snapshotWidth, snapshotHeight);
            }
        }, SNAPSHOT_TIMEOUT_MS);
        return result instanceof Bitmap ? (Bitmap) result : null;
    }

    /**
     * Renders the scene offscreen at the given size with the given display transform, without
     * changing the transform of the window this target draws into.
     */
    Bitmap snapshot(int width, int height, final float zoom, final float offsetX,
                    final float offsetY) {
        final long handle = nativeContext;
        if (handle == 0 || width <= 0 || height <= 0) {
            return null;
        }
        final int snapshotWidth = width;
        final int snapshotHeight = height;
        Object result = PAGXRenderThread.postAndWait(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeSnapshotWithDisplay(handle, snapshotWidth, snapshotHeight, zoom,
                        offsetX, offsetY);
            }
        }, SNAPSHOT_TIMEOUT_MS);
        return result instanceof Bitmap ? (Bitmap) result : null;
    }

    void setFirstFrameListener(Runnable listener) {
        firstFrameListener = listener;
    }

    /**
     * Sets the listener that is called on the main thread when the shared GPU device, the window
     * drawable or the window surface of this target could not be created.
     */
    void setGPUFailureListener(GPUFailureListener listener) {
        gpuFailureListener = listener;
    }

    private void notifyGPUUnavailable() {
        final GPUFailureListener listener = gpuFailureListener;
        if (listener == null) {
            return;
        }
        new Handler(Looper.getMainLooper()).post(new Runnable() {
            @Override
            public void run() {
                listener.onGPUUnavailable();
            }
        });
    }

    /**
     * Called on the main thread after a frame changed the visibility of a slot layer. Only the
     * target that owns the clock of the scene reports changes.
     */
    void setSlotVisibilityListener(SlotVisibilityListener listener) {
        slotVisibilityListener = listener;
    }

    /**
     * Called on the main thread once when a playback that does not loop reaches its end.
     */
    void setPlaybackEndListener(Runnable listener) {
        playbackEndListener = listener;
    }

    /**
     * Called on the main thread after the target has drawn the window it was asked to redraw, for
     * example after its display transform changed.
     */
    void setDrawListener(Runnable listener) {
        drawListener = listener;
    }

    /**
     * Returns the number of shared devices created since the process started and the number of
     * windows currently attached, for diagnostics and integration tests.
     */
    static int[] deviceStats() {
        return nativeDeviceStats();
    }

    /**
     * Returns how many frames this target has drawn into its window.
     */
    int drawnFrameCount() {
        return nativeDrawCount(nativeContext);
    }

    /**
     * Simulates a lost EGL context. Every attached window rebuilds its surface and redraws.
     */
    static void simulateContextLost() {
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSimulateContextLost();
                PAGXRenderThread.requestFrame();
            }
        });
    }

    void release() {
        final long handle = nativeContext;
        nativeContext = 0;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.unregisterTarget(this);
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeRelease(handle);
            }
        });
        PAGXRenderThread.postDelayed(RELEASE_IDLE_DEVICE, IDLE_DEVICE_TIMEOUT_MS);
        windowReleased = false;
        if (surface != null) {
            surface.release();
            surface = null;
        }
        surfaceTexture = null;
    }

    /**
     * Advances the scene of this target and remembers whether its content changed. Called on the
     * render thread before any target draws, so that every window of one scene sees the same
     * content change. Returns true when the target needs more frames.
     */
    boolean beginFrame(long deltaMicroseconds) {
        final long handle = nativeContext;
        if (handle == 0 || !visible) {
            return false;
        }
        int result = nativeBeginFrame(handle, deltaMicroseconds);
        if ((result & 16) != 0) {
            notifyPlaybackEnd();
        }
        return (result & 2) != 0;
    }

    /**
     * Draws the target into its window when it has something to redraw. Called on the render thread
     * after every target has begun its frame. Returns true when the target needs more frames.
     */
    boolean drawFrame() {
        final long handle = nativeContext;
        if (handle == 0 || !visible) {
            return false;
        }
        int result = nativeDrawFrame(handle);
        if ((result & 1) != 0) {
            notifyFirstFrame();
        }
        if ((result & 8) != 0) {
            notifyDrawn();
        }
        if ((result & 32) != 0) {
            notifySlotVisibility(handle);
        }
        if ((result & 4) != 0) {
            PAGXRenderThread.requestFrame();
        }
        return (result & 4) != 0;
    }

    private void notifyFirstFrame() {
        if (firstFrameDelivered) {
            return;
        }
        firstFrameDelivered = true;
        final Runnable listener = firstFrameListener;
        if (listener != null) {
            new Handler(Looper.getMainLooper()).post(listener);
        }
    }

    private void notifyDrawn() {
        final Runnable listener = drawListener;
        if (listener != null) {
            new Handler(Looper.getMainLooper()).post(listener);
        }
    }

    private void notifyPlaybackEnd() {
        final Runnable listener = playbackEndListener;
        if (listener != null) {
            new Handler(Looper.getMainLooper()).post(listener);
        }
    }

    private void notifySlotVisibility(long handle) {
        final SlotVisibilityListener listener = slotVisibilityListener;
        if (listener == null) {
            return;
        }
        final String[] changes = nativeTakeSlotVisibility(handle);
        if (changes == null || changes.length == 0) {
            return;
        }
        new Handler(Looper.getMainLooper()).post(new Runnable() {
            @Override
            public void run() {
                listener.onSlotVisibilityChanged(changes);
            }
        });
    }

    private static native long nativeCreate(long sceneContext);

    private static native boolean nativeAttachSurface(long nativeContext, Surface surface, int width,
                                                      int height);

    private static native boolean nativeReattachSurface(long nativeContext, Surface surface,
                                                        int width, int height);

    private static native void nativeSetTestForceDeviceFailure(boolean force);

    private static native void nativeSetTestForceTargetCreationFailure(boolean force);

    private static native void nativeSetTestFirstFrameDelay(long milliseconds);

    private static native double nativeGetFirstFrameProgress(long nativeContext);

    private static native double nativeGetFirstAdvanceProgress(long nativeContext);

    private static native void nativeReleaseWindowSurface(long nativeContext);

    private static native void nativeResize(long nativeContext, int width, int height);

    private static native void nativeDetachSurface(long nativeContext);

    private static native void nativeTrimMemory();

    private static native void nativeReleaseIdleDevice();

    private static native void nativeSetDisplay(long nativeContext, float zoom, float offsetX,
                                               float offsetY, int renderMode);

    private static native void nativeSetAdvancesScene(long nativeContext, boolean advances);

    private static native void nativeSetPlaying(long nativeContext, boolean playing);

    private static native void nativeSetRepeatCount(long nativeContext, int repeatCount);

    private static native void nativeSetProgress(long nativeContext, double progress);

    private static native double nativeGetProgress(long nativeContext);

    private static native boolean nativeIsPlaying(long nativeContext);

    private static native int nativeMaxTextureSize();

    private static native RectF nativeGlobalLayoutBounds(long nativeContext, long layerContext);

    private static native RectF nativeGlobalLayoutBoundsWithDisplay(long nativeContext,
                                                                  long layerContext, float zoom,
                                                                  float offsetX, float offsetY);

    private static native PAGXRoleLayer nativeHitTestHotspot(long nativeContext, float x, float y);

    private static native boolean nativeIsLayerVisible(long nativeContext, long layerContext);

    private static native Bitmap nativeSnapshot(long nativeContext, int width, int height);

    private static native Bitmap nativeSnapshotWithDisplay(long nativeContext, int width, int height,
                                                          float zoom, float offsetX, float offsetY);

    private static native int nativeBeginFrame(long nativeContext, long deltaMicroseconds);

    private static native int nativeDrawFrame(long nativeContext);

    private static native String[] nativeTakeSlotVisibility(long nativeContext);

    private static native int[] nativeDeviceStats();

    private static native int nativeDrawCount(long nativeContext);

    private static native void nativeSimulateContextLost();

    private static native void nativeRelease(long nativeContext);
}
