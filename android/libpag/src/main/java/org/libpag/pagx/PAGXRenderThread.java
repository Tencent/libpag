package org.libpag.pagx;

import android.os.Handler;
import android.os.HandlerThread;
import android.os.Process;
import android.util.Log;
import android.view.Choreographer;

import java.util.ArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Process-wide render thread for PAGX scenes. Every PAGScene is advanced and drawn on this single
 * thread, so scenes do not need internal synchronization and all window surfaces can share one GPU
 * device. UI code only ever posts work here and, for the synchronous queries, waits for the result.
 */
final class PAGXRenderThread {
    private static final String TAG = "PAGXRenderThread";
    private static final long QUERY_TIMEOUT_MS = 50;

    private static final Object LOCK = new Object();
    private static final ArrayList<PAGXRenderTarget> targets = new ArrayList<>();
    private static HandlerThread thread = null;
    private static Handler handler = null;
    private static Choreographer choreographer = null;
    private static boolean frameScheduled = false;
    private static long lastFrameTimeNanos = 0;

    private static final Choreographer.FrameCallback FRAME_CALLBACK = new Choreographer.FrameCallback() {
        @Override
        public void doFrame(long frameTimeNanos) {
            frameScheduled = false;
            long deltaMicroseconds =
                lastFrameTimeNanos == 0 ? 0 : (frameTimeNanos - lastFrameTimeNanos) / 1000;
            lastFrameTimeNanos = frameTimeNanos;
            boolean needsMoreFrames = false;
            PAGXRenderTarget[] snapshot = targets.toArray(new PAGXRenderTarget[0]);
            // Every target advances and samples its content change before any of them draws, so
            // several windows of one scene stay on the same frame.
            for (PAGXRenderTarget target : snapshot) {
                if (target.beginFrame(deltaMicroseconds)) {
                    needsMoreFrames = true;
                }
            }
            for (PAGXRenderTarget target : snapshot) {
                if (target.drawFrame()) {
                    needsMoreFrames = true;
                }
            }
            if (needsMoreFrames) {
                scheduleFrame();
            } else {
                lastFrameTimeNanos = 0;
            }
        }
    };

    private PAGXRenderThread() {
    }

    private static void ensureStarted() {
        synchronized (LOCK) {
            if (handler != null) {
                return;
            }
            thread = new HandlerThread("PAGX-Render", Process.THREAD_PRIORITY_DISPLAY);
            thread.start();
            handler = new Handler(thread.getLooper());
        }
    }

    static void post(Runnable runnable) {
        ensureStarted();
        handler.post(runnable);
    }

    static void postDelayed(Runnable runnable, long delayMs) {
        ensureStarted();
        handler.postDelayed(runnable, delayMs);
    }

    /**
     * Runs the given task on the render thread and waits for its result. Returns null when the
     * task does not finish within the timeout or throws.
     */
    static Object postAndWait(final Task task, long timeoutMs) {
        ensureStarted();
        final CountDownLatch latch = new CountDownLatch(1);
        final AtomicReference<Object> result = new AtomicReference<>();
        handler.post(new Runnable() {
            @Override
            public void run() {
                try {
                    result.set(task.run());
                } catch (Throwable throwable) {
                    Log.e(TAG, "Failed to run a render thread task.", throwable);
                } finally {
                    latch.countDown();
                }
            }
        });
        try {
            if (!latch.await(timeoutMs, TimeUnit.MILLISECONDS)) {
                Log.e(TAG, "A render thread task timed out after " + timeoutMs + "ms.");
                return null;
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return null;
        }
        return result.get();
    }

    static Object postAndWaitQuery(Task task) {
        return postAndWait(task, QUERY_TIMEOUT_MS);
    }

    static void registerTarget(final PAGXRenderTarget target) {
        post(new Runnable() {
            @Override
            public void run() {
                if (!targets.contains(target)) {
                    targets.add(target);
                }
                scheduleFrame();
            }
        });
    }

    /**
     * Returns the targets that are registered on the render thread. Must be called on that thread.
     */
    static PAGXRenderTarget[] registeredTargets() {
        return targets.toArray(new PAGXRenderTarget[0]);
    }

    static void unregisterTarget(final PAGXRenderTarget target) {
        post(new Runnable() {
            @Override
            public void run() {
                targets.remove(target);
                if (targets.isEmpty()) {
                    lastFrameTimeNanos = 0;
                }
            }
        });
    }

    /**
     * Requests a frame. Must be called on the render thread.
     */
    static void requestFrame() {
        if (Thread.currentThread() != thread) {
            post(new Runnable() {
                @Override
                public void run() {
                    requestFrame();
                }
            });
            return;
        }
        scheduleFrame();
    }

    private static void scheduleFrame() {
        if (frameScheduled) {
            return;
        }
        if (choreographer == null) {
            choreographer = Choreographer.getInstance();
        }
        frameScheduled = true;
        choreographer.postFrameCallback(FRAME_CALLBACK);
    }

    interface Task {
        Object run();
    }
}
