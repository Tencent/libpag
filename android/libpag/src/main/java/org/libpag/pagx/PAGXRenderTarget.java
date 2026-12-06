package org.libpag.pagx;

import android.graphics.Bitmap;
import android.graphics.RectF;
import android.os.Handler;
import android.os.Looper;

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

    private final PAGXScene scene;
    private long nativeContext;
    private Runnable firstFrameListener;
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

    void setFirstFrameListener(Runnable listener) {
        firstFrameListener = listener;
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
    }

    /**
     * Advances and redraws the target. Called on the render thread. Returns true when the target
     * needs more frames (a timeline is playing).
     */
    boolean onFrame(long deltaMicroseconds) {
        final long handle = nativeContext;
        if (handle == 0) {
            return false;
        }
        int result = nativeOnFrame(handle, deltaMicroseconds);
        if ((result & 1) != 0) {
            notifyFirstFrame();
        }
        return (result & 2) != 0;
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

    private static native long nativeCreate(long sceneContext);

    private static native void nativeSetDisplay(long nativeContext, float zoom, float offsetX,
                                               float offsetY, int renderMode);

    private static native void nativeSetPlaying(long nativeContext, boolean playing);

    private static native void nativeSetProgress(long nativeContext, double progress);

    private static native RectF nativeGlobalLayoutBounds(long nativeContext, long layerContext);

    private static native PAGXRoleLayer nativeHitTestHotspot(long nativeContext, float x, float y);

    private static native Bitmap nativeSnapshot(long nativeContext, int width, int height);

    private static native int nativeOnFrame(long nativeContext, long deltaMicroseconds);

    private static native void nativeRelease(long nativeContext);
}
