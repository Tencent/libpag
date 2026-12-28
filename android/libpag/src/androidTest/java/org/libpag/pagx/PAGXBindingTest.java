/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

package org.libpag.pagx;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.RectF;
import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.os.Debug;
import android.view.TextureView;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.core.app.ActivityScenario;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.BeforeClass;
import org.junit.Test;
import org.junit.runner.RunWith;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

@RunWith(AndroidJUnit4.class)
public class PAGXBindingTest {
    private static final String SAMPLE = "binding.pagx";
    private static final String HIDDEN_FRAMES = "hidden_frames.pagx";
    private static final String FULL_SCREEN = "full_screen.pagx";
    private static final String CHANNELS = "channels.pag";
    private static final int WIDTH = 160;
    private static final int HEIGHT = 160;
    private static final int FULL_WIDTH = 375;
    private static final int FULL_HEIGHT = 667;

    @BeforeClass
    public static void registerFont() {
        assertTrue(PAGXFonts.registerSystem("Noto Sans CJK SC", "Regular"));
    }

    @Test
    public void values() throws Exception {
        PAGXScene scene = loadSample();
        PAGXRenderTarget target = new PAGXRenderTarget(scene);
        try {
            Bitmap initial = target.snapshot(WIDTH, HEIGHT);
            assertNotNull(initial);
            assertEquals(0xFFFF0000, initial.getPixel(20, 20));
            assertEquals(0xFF00FF00, initial.getPixel(60, 20));
            assertEquals(0xFF0000FF, initial.getPixel(100, 20));
            assertEquals(0, Color.alpha(initial.getPixel(140, 20)));
            assertEquals(0xFF0000FF, initial.getPixel(20, 60));

            PAGXViewModel viewModel = scene.viewModel();
            assertNotNull(viewModel);
            assertEquals(6, viewModel.propertyNames().length);
            assertEquals(PAGXViewModel.TYPE_COLOR, viewModel.propertyType("tint"));
            assertEquals(PAGXViewModel.TYPE_NUMBER, viewModel.propertyType("opacity"));
            assertEquals(PAGXViewModel.TYPE_BOOLEAN, viewModel.propertyType("visible"));
            assertEquals(PAGXViewModel.TYPE_TRIGGER, viewModel.propertyType("fired"));
            assertEquals(PAGXViewModel.TYPE_IMAGE, viewModel.propertyType("photo"));
            assertEquals(PAGXViewModel.TYPE_STRING, viewModel.propertyType("title"));
            assertEquals(0, viewModel.propertyType("missing"));

            assertFalse(viewModel.setString("tint", "nope"));
            assertFalse(viewModel.setNumber("missing", 1));

            Bitmap redPhoto = Bitmap.createBitmap(4, 4, Bitmap.Config.ARGB_8888);
            redPhoto.eraseColor(0xFFFF0000);
            assertTrue(viewModel.setColor("tint", 0xFF00FF00));
            assertTrue(viewModel.setNumber("opacity", 0));
            assertTrue(viewModel.setBoolean("visible", false));
            assertTrue(viewModel.setImage("photo", PAGXImage.fromBitmap(redPhoto)));
            assertTrue(viewModel.setString("title", "Hello PAGX"));
            assertTrue(viewModel.fireTrigger("fired"));

            Bitmap updated = target.snapshot(WIDTH, HEIGHT);
            assertNotNull(updated);
            assertEquals(0xFF00FF00, updated.getPixel(20, 20));
            assertEquals(0, Color.alpha(updated.getPixel(60, 20)));
            assertEquals(0, Color.alpha(updated.getPixel(100, 20)));
            assertEquals(0xFFFFFF00, updated.getPixel(140, 20));
            assertEquals(0xFFFF0000, updated.getPixel(20, 60));
            assertTrue(textRegionDiffers(initial, updated));

            assertTrue(viewModel.reset("tint"));
            assertTrue(viewModel.reset("opacity"));
            assertTrue(viewModel.reset("visible"));
            assertTrue(viewModel.reset("photo"));
            assertTrue(viewModel.reset("title"));
            Bitmap reset = target.snapshot(WIDTH, HEIGHT);
            assertNotNull(reset);
            assertEquals(0xFFFF0000, reset.getPixel(20, 20));
            assertEquals(0xFF00FF00, reset.getPixel(60, 20));
            assertEquals(0xFF0000FF, reset.getPixel(100, 20));
            assertEquals(0xFF0000FF, reset.getPixel(20, 60));
        } finally {
            target.release();
            scene.release();
        }
    }

    /**
     * Animated channels written into the exported PAG binary drive the default timeline on the
     * device: a layer moves, turns with rotation.z, fades, and a fill color and a rectangle width
     * change between the start, the middle and the end of the timeline.
     */
    @Test
    public void animation_channels() throws Exception {
        PAGXScene scene = loadSampleNamed(CHANNELS, WIDTH, HEIGHT);
        PAGXRenderTarget target = new PAGXRenderTarget(scene);
        try {
            target.setProgress(0);
            Bitmap start = target.snapshot(WIDTH, HEIGHT);
            target.setProgress(0.5);
            Bitmap middle = target.snapshot(WIDTH, HEIGHT);
            target.setProgress(1);
            Bitmap end = target.snapshot(WIDTH, HEIGHT);
            assertNotNull(start);
            assertNotNull(middle);
            assertNotNull(end);

            assertEquals(0xFFFF0000, start.getPixel(10, 10));
            assertEquals(0, Color.alpha(middle.getPixel(10, 10)));
            assertEquals(0xFFFF0000, middle.getPixel(60, 10));
            assertEquals(0xFFFF0000, end.getPixel(110, 10));
            assertEquals(0, Color.alpha(end.getPixel(10, 10)));

            assertEquals(0xFF00FF00, start.getPixel(15, 60));
            assertEquals(0, Color.alpha(start.getPixel(40, 35)));
            assertEquals(0, Color.alpha(middle.getPixel(15, 60)));
            assertEquals(0, Color.alpha(end.getPixel(15, 60)));
            assertEquals(0xFF00FF00, end.getPixel(40, 35));

            assertEquals(0xFF0000FF, start.getPixel(110, 50));
            int fading = Color.alpha(middle.getPixel(110, 50));
            assertTrue("alpha " + fading, fading > 100 && fading < 160);
            assertEquals(0, Color.alpha(end.getPixel(110, 50)));

            assertEquals(0xFFFF0000, start.getPixel(10, 120));
            int mixed = middle.getPixel(10, 120);
            assertTrue(Integer.toHexString(mixed), Color.red(mixed) > 60 && Color.red(mixed) < 200
                && Color.green(mixed) > 60 && Color.green(mixed) < 200);
            assertEquals(0xFF00FF00, end.getPixel(10, 120));

            assertEquals(0, Color.alpha(start.getPixel(90, 120)));
            assertEquals(0xFF000000, middle.getPixel(90, 120));
            assertEquals(0, Color.alpha(middle.getPixel(130, 120)));
            assertEquals(0xFF000000, end.getPixel(130, 120));
        } finally {
            target.release();
            scene.release();
        }
    }

    @Test
    public void hit_test() throws Exception {
        PAGXScene scene = loadSample();
        PAGXRenderTarget target = new PAGXRenderTarget(scene);
        try {
            List<PAGXRoleLayer> hotspots = scene.layersByRole(PAGXRoleLayer.HOTSPOT);
            assertEquals(1, hotspots.size());
            assertEquals("buttonHotspot", hotspots.get(0).id());
            assertEquals(PAGXRoleLayer.HOTSPOT, hotspots.get(0).role());

            List<PAGXRoleLayer> slots = scene.layersByRole(PAGXRoleLayer.SLOT);
            assertEquals(1, slots.size());
            assertEquals("slotLayer", slots.get(0).id());
            assertEquals(PAGXRoleLayer.SLOT, slots.get(0).role());

            PAGXRoleLayer hit = target.hitTestHotspot(20, 140);
            assertNotNull(hit);
            assertEquals("buttonHotspot", hit.id());
            assertEquals(PAGXRoleLayer.HOTSPOT, hit.role());
            assertNull(target.hitTestHotspot(100, 20));

            RectF bounds = target.globalLayoutBounds(hit);
            assertNotNull(bounds);
            assertEquals(0, bounds.left, 0.5f);
            assertEquals(120, bounds.top, 0.5f);
            assertEquals(40, bounds.width(), 0.5f);
            assertEquals(40, bounds.height(), 0.5f);
        } finally {
            target.release();
            scene.release();
        }
    }

    @Test
    public void snapshot() throws Exception {
        PAGXScene scene = loadSample();
        PAGXRenderTarget target = new PAGXRenderTarget(scene);
        try {
            Bitmap first = target.snapshot(WIDTH, HEIGHT);
            assertNotNull(first);
            assertEquals(WIDTH, first.getWidth());
            assertEquals(HEIGHT, first.getHeight());
            assertEquals(0xFF808080, first.getPixel(20, 140));
            assertEquals(0, Color.alpha(first.getPixel(60, 140)));

            Bitmap second = target.snapshot(WIDTH, HEIGHT);
            assertNotNull(second);
            int[] firstRow = new int[WIDTH];
            int[] secondRow = new int[WIDTH];
            for (int y = 0; y < HEIGHT; y += 8) {
                first.getPixels(firstRow, 0, WIDTH, 0, y, WIDTH, 1);
                second.getPixels(secondRow, 0, WIDTH, 0, y, WIDTH, 1);
                assertTrue(Arrays.equals(firstRow, secondRow));
            }
        } finally {
            target.release();
            scene.release();
        }
    }

    @Test
    public void window_draw() throws Exception {
        PAGXScene scene = loadSample();
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch surfaceAvailable = new CountDownLatch(1);
            final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
            TextureView textureView = addTextureView(scenario, WIDTH, HEIGHT, surfaceAvailable, textureHolder);
            assertTrue("SurfaceTexture is not available.", surfaceAvailable.await(5, TimeUnit.SECONDS));
            assertNotNull(textureHolder[0]);

            PAGXRenderTarget target = new PAGXRenderTarget(scene);
            try {
                CountDownLatch firstFrame = new CountDownLatch(1);
                target.setFirstFrameListener(new Runnable() {
                    @Override
                    public void run() {
                        firstFrame.countDown();
                    }
                });
                target.attachSurfaceTexture(textureHolder[0], WIDTH, HEIGHT);
                assertTrue("The first window frame was not drawn.",
                    firstFrame.await(5, TimeUnit.SECONDS));

                Bitmap window = awaitContent(textureView, WIDTH, HEIGHT);
                assertNotNull(window);
                assertEquals(WIDTH, window.getWidth());
                assertEquals(HEIGHT, window.getHeight());
                assertEquals(0xFFFF0000, window.getPixel(20, 20));

                Bitmap expected = target.snapshot(WIDTH, HEIGHT);
                assertNotNull(expected);
                assertBitmapsClose(expected, window);
            } finally {
                target.detachSurface();
                target.release();
            }
        } finally {
            scene.release();
        }
    }

    @Test
    public void resize() throws Exception {
        PAGXScene scene = loadSample();
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch surfaceAvailable = new CountDownLatch(1);
            final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
            TextureView textureView = addTextureView(scenario, WIDTH, HEIGHT, surfaceAvailable, textureHolder);
            assertTrue("SurfaceTexture is not available.", surfaceAvailable.await(5, TimeUnit.SECONDS));
            assertNotNull(textureHolder[0]);

            PAGXRenderTarget target = new PAGXRenderTarget(scene);
            try {
                CountDownLatch firstFrame = new CountDownLatch(1);
                target.setFirstFrameListener(new Runnable() {
                    @Override
                    public void run() {
                        firstFrame.countDown();
                    }
                });
                target.attachSurfaceTexture(textureHolder[0], WIDTH, HEIGHT);
                assertTrue("The first window frame was not drawn.",
                    firstFrame.await(5, TimeUnit.SECONDS));
                Bitmap before = awaitContent(textureView, WIDTH, HEIGHT);
                assertNotNull(before);
                assertEquals(0xFFFF0000, before.getPixel(20, 20));

                scenario.onActivity(new ActivityScenario.ActivityAction<PAGXTestActivity>() {
                    @Override
                    public void perform(PAGXTestActivity activity) {
                        FrameLayout.LayoutParams params =
                            (FrameLayout.LayoutParams) textureView.getLayoutParams();
                        params.width = 100;
                        params.height = 120;
                        textureView.setLayoutParams(params);
                    }
                });
                target.resize(100, 120);
                Bitmap expected = target.snapshot(100, 120);
                assertNotNull(expected);
                assertEquals(100, expected.getWidth());
                assertEquals(120, expected.getHeight());
                Bitmap resized = awaitMatch(textureView, expected, 5000);
                assertNotNull(resized);
                assertEquals(100, resized.getWidth());
                assertEquals(120, resized.getHeight());
                assertEquals(0xFFFF0000, resized.getPixel(20, 20));
            } finally {
                target.detachSurface();
                target.release();
            }
        } finally {
            scene.release();
        }
    }

    @Test
    public void system_font() {
        assertTrue(PAGXFonts.registerSystem("Noto Sans CJK SC", "Regular"));
        assertFalse(PAGXFonts.registerSystem("No Such PAGX Family", "Regular"));
    }

    @Test
    public void surface_destroy() throws Exception {
        PAGXScene scene = loadSample();
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            int[] before = PAGXRenderTarget.deviceStats();
            for (int i = 0; i < 100; i++) {
                final CountDownLatch surfaceAvailable = new CountDownLatch(1);
                final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
                TextureView view = addTextureView(scenario, WIDTH, HEIGHT, surfaceAvailable,
                    textureHolder);
                assertTrue("SurfaceTexture is not available.",
                    surfaceAvailable.await(5, TimeUnit.SECONDS));
                assertNotNull(textureHolder[0]);
                PAGXRenderTarget target = new PAGXRenderTarget(scene);
                try {
                    attachAndAwaitFirstFrame(target, textureHolder[0], WIDTH, HEIGHT);
                } finally {
                    target.detachSurface();
                    target.release();
                }
                removeTextureView(scenario, view);
            }
            int[] stats = PAGXRenderTarget.deviceStats();
            assertTrue("No shared device was created.", stats[0] >= before[0] + (before[0] == 0 ? 1 : 0));
            assertEquals("A window was left attached.", before[1], stats[1]);
            assertEquals("An EGL error was left on the render thread.", EGL14.EGL_SUCCESS,
                awaitEglError());
        } finally {
            scene.release();
        }
    }

    @Test
    public void context_lost() throws Exception {
        PAGXScene scene = loadSample();
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch firstAvailable = new CountDownLatch(1);
            final SurfaceTexture[] firstTexture = new SurfaceTexture[1];
            TextureView firstView = addTextureView(scenario, WIDTH, HEIGHT, firstAvailable,
                firstTexture);
            assertTrue(firstAvailable.await(5, TimeUnit.SECONDS));
            final CountDownLatch secondAvailable = new CountDownLatch(1);
            final SurfaceTexture[] secondTexture = new SurfaceTexture[1];
            TextureView secondView = addTextureView(scenario, WIDTH, HEIGHT, secondAvailable,
                secondTexture);
            assertTrue(secondAvailable.await(5, TimeUnit.SECONDS));

            PAGXRenderTarget first = new PAGXRenderTarget(scene);
            PAGXRenderTarget second = new PAGXRenderTarget(scene);
            try {
                attachAndAwaitFirstFrame(first, firstTexture[0], WIDTH, HEIGHT);
                attachAndAwaitFirstFrame(second, secondTexture[0], WIDTH, HEIGHT);
                int firstDraws = first.drawnFrameCount();
                int secondDraws = second.drawnFrameCount();
                assertTrue(firstDraws >= 1);
                assertTrue(secondDraws >= 1);
                int[] before = PAGXRenderTarget.deviceStats();

                PAGXRenderTarget.simulateContextLost();
                assertTrue("The first window did not redraw after the context loss.",
                    awaitDrawnFrameCount(first, firstDraws + 1, 10000));
                assertTrue("The second window did not redraw after the context loss.",
                    awaitDrawnFrameCount(second, secondDraws + 1, 10000));
                int[] after = PAGXRenderTarget.deviceStats();
                assertEquals("The shared device was not recreated.", before[0] + 1, after[0]);
                assertEquals(before[1], after[1]);

                Bitmap firstExpected = first.snapshot(WIDTH, HEIGHT);
                assertNotNull(firstExpected);
                Bitmap firstWindow = awaitMatch(firstView, firstExpected, 5000);
                assertNotNull(firstWindow);
                assertEquals(0xFFFF0000, firstWindow.getPixel(20, 20));
                Bitmap secondExpected = second.snapshot(WIDTH, HEIGHT);
                assertNotNull(secondExpected);
                Bitmap secondWindow = awaitMatch(secondView, secondExpected, 5000);
                assertNotNull(secondWindow);
                assertEquals(0xFFFF0000, secondWindow.getPixel(20, 20));
            } finally {
                first.detachSurface();
                first.release();
                second.detachSurface();
                second.release();
            }
        } finally {
            scene.release();
        }
    }

    @Test
    public void shared_device_many_views() throws Exception {
        final int smallCount = 50;
        final int wideCount = 5;
        final int total = smallCount + wideCount;
        byte[] smallBytes = readTestAsset("icon_island.pagx");
        byte[] wideBytes = readTestAsset("wide_island.pagx");
        PAGXScene[] scenes = new PAGXScene[total];
        PAGXRenderTarget[] targets = new PAGXRenderTarget[total];
        TextureView[] views = new TextureView[total];
        ActivityScenario<PAGXTestActivity> scenario = ActivityScenario.launch(PAGXTestActivity.class);
        try {
            final CountDownLatch firstFrames = new CountDownLatch(total);
            int[] beforeStats = PAGXRenderTarget.deviceStats();
            long pssBefore = currentPssKb();
            long startNanos = System.nanoTime();
            for (int i = 0; i < total; i++) {
                boolean small = i < smallCount;
                int width = small ? 22 : 375;
                int height = small ? 22 : 200;
                scenes[i] = PAGXScene.loadBytes(small ? smallBytes : wideBytes);
                assertNotNull(scenes[i]);
                final CountDownLatch surfaceAvailable = new CountDownLatch(1);
                final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
                views[i] = addTextureView(scenario, width, height, surfaceAvailable, textureHolder);
                assertTrue("SurfaceTexture is not available.",
                    surfaceAvailable.await(5, TimeUnit.SECONDS));
                targets[i] = new PAGXRenderTarget(scenes[i]);
                targets[i].setFirstFrameListener(new Runnable() {
                    @Override
                    public void run() {
                        firstFrames.countDown();
                    }
                });
                targets[i].attachSurfaceTexture(textureHolder[0], width, height);
            }
            assertTrue("Not every window drew a first frame.",
                firstFrames.await(30, TimeUnit.SECONDS));
            System.out.println("PAGX shared device: every window drew its first frame after " +
                ((System.nanoTime() - startNanos) / 1000000) + " ms.");

            int[] stats = PAGXRenderTarget.deviceStats();
            assertTrue("More than one shared device was created.", stats[0] - beforeStats[0] <= 1);
            assertEquals("Not every window is attached.", total, stats[1] - beforeStats[1]);
            for (int i = 0; i < total; i++) {
                assertTrue("Window " + i + " did not draw.", targets[i].drawnFrameCount() >= 1);
            }
            Bitmap icon = awaitContent(views[0], 22, 22);
            assertNotNull(icon);
            assertEquals(0xFFFF3B30, icon.getPixel(2, 2));
            Bitmap wide = awaitContent(views[smallCount], 375, 200);
            assertNotNull(wide);
            assertEquals(0xFF2D6CDF, wide.getPixel(100, 80));
            assertEquals(0xFFFFFFFF, wide.getPixel(10, 190));
            long pssAfter = currentPssKb();
            System.out.println("PAGX shared device: " + total + " windows, PSS grew by " +
                (pssAfter - pssBefore) + " kB in total, " +
                ((pssAfter - pssBefore) / total) + " kB per window.");
            assertEquals("An EGL error was left on the render thread.", EGL14.EGL_SUCCESS,
                awaitEglError());
        } finally {
            for (int i = 0; i < total; i++) {
                if (targets[i] != null) {
                    targets[i].detachSurface();
                    targets[i].release();
                }
                if (scenes[i] != null) {
                    scenes[i].release();
                }
                if (views[i] != null) {
                    removeTextureView(scenario, views[i]);
                }
            }
            scenario.close();
        }
    }

    /**
     * Records how long one full-screen scene takes from creating its render target and attaching
     * the window to the first frame. The scene is loaded before the measurement starts, and the
     * first run includes creating the shared device.
     */
    @Test
    public void perf_first_frame() throws Exception {
        PAGXScene scene = loadSampleNamed(FULL_SCREEN, FULL_WIDTH, FULL_HEIGHT);
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final int runs = 5;
            long[] durations = new long[runs];
            for (int i = 0; i < runs; i++) {
                final CountDownLatch surfaceAvailable = new CountDownLatch(1);
                final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
                TextureView textureView = addTextureView(scenario, FULL_WIDTH, FULL_HEIGHT,
                    surfaceAvailable, textureHolder);
                assertTrue("SurfaceTexture is not available.",
                    surfaceAvailable.await(5, TimeUnit.SECONDS));
                final CountDownLatch firstFrame = new CountDownLatch(1);
                long start = System.nanoTime();
                PAGXRenderTarget target = new PAGXRenderTarget(scene);
                try {
                    target.setFirstFrameListener(new Runnable() {
                        @Override
                        public void run() {
                            firstFrame.countDown();
                        }
                    });
                    target.attachSurfaceTexture(textureHolder[0], FULL_WIDTH, FULL_HEIGHT);
                    assertTrue("The first window frame was not drawn.",
                        firstFrame.await(10, TimeUnit.SECONDS));
                    durations[i] = (System.nanoTime() - start) / 1000;
                } finally {
                    target.detachSurface();
                    target.release();
                    removeTextureView(scenario, textureView);
                }
            }
            StringBuilder message = new StringBuilder("PAGX perf: first frame of a " + FULL_WIDTH +
                "x" + FULL_HEIGHT + " scene took");
            for (long duration : durations) {
                message.append(' ').append(duration / 1000.0).append(" ms");
            }
            long[] sorted = durations.clone();
            Arrays.sort(sorted);
            message.append(", median ").append(sorted[runs / 2] / 1000.0).append(" ms.");
            System.out.println(message);
        } finally {
            scene.release();
        }
    }

    /**
     * Records the frame time of one full-screen scene that keeps playing: the frames drawn into the
     * window during two seconds after a half-second warm-up.
     */
    @Test
    public void perf_steady_frame() throws Exception {
        PAGXScene scene = loadSampleNamed(FULL_SCREEN, FULL_WIDTH, FULL_HEIGHT);
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch surfaceAvailable = new CountDownLatch(1);
            final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
            TextureView textureView = addTextureView(scenario, FULL_WIDTH, FULL_HEIGHT,
                surfaceAvailable, textureHolder);
            assertTrue("SurfaceTexture is not available.",
                surfaceAvailable.await(5, TimeUnit.SECONDS));
            PAGXRenderTarget target = new PAGXRenderTarget(scene);
            try {
                final CountDownLatch firstFrame = new CountDownLatch(1);
                target.setFirstFrameListener(new Runnable() {
                    @Override
                    public void run() {
                        firstFrame.countDown();
                    }
                });
                target.attachSurfaceTexture(textureHolder[0], FULL_WIDTH, FULL_HEIGHT);
                assertTrue("The first window frame was not drawn.",
                    firstFrame.await(10, TimeUnit.SECONDS));
                Thread.sleep(500);
                int startCount = target.drawnFrameCount();
                long start = System.nanoTime();
                Thread.sleep(2000);
                double elapsedMs = (System.nanoTime() - start) / 1000000.0;
                int frames = target.drawnFrameCount() - startCount;
                assertTrue("The target stopped drawing frames.", frames > 0);
                System.out.println("PAGX perf: " + frames + " frames in " + elapsedMs +
                    " ms, " + (elapsedMs / frames) + " ms per frame.");
                Bitmap content = awaitContent(textureView, FULL_WIDTH, FULL_HEIGHT);
                assertNotNull(content);
                assertEquals(0xFF2D6CDF, content.getPixel(100, 80));
            } finally {
                target.detachSurface();
                target.release();
                removeTextureView(scenario, textureView);
            }
        } finally {
            scene.release();
        }
    }

    /**
     * Covers a memory warning on a target that is not visible: the window surface is released while
     * the scene stays loaded, and the surface is rebuilt once the target is visible again without
     * reporting a second first frame.
     */
    @Test
    public void memory_warning_invisible_target() throws Exception {
        PAGXScene scene = loadSample();
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch surfaceAvailable = new CountDownLatch(1);
            final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
            TextureView textureView =
                addTextureView(scenario, WIDTH, HEIGHT, surfaceAvailable, textureHolder);
            assertTrue("SurfaceTexture is not available.",
                surfaceAvailable.await(5, TimeUnit.SECONDS));

            PAGXRenderTarget target = new PAGXRenderTarget(scene);
            try {
                final AtomicInteger firstFrames = new AtomicInteger();
                CountDownLatch firstFrame = new CountDownLatch(1);
                target.setFirstFrameListener(new Runnable() {
                    @Override
                    public void run() {
                        firstFrames.incrementAndGet();
                        firstFrame.countDown();
                    }
                });
                target.attachSurfaceTexture(textureHolder[0], WIDTH, HEIGHT);
                assertTrue("The first window frame was not drawn.",
                    firstFrame.await(5, TimeUnit.SECONDS));

                int[] before = PAGXRenderTarget.deviceStats();
                int drawsBefore = target.drawnFrameCount();

                target.setVisible(false);
                PAGXRenderTarget.trimMemory();
                assertTrue("The window surface of the invisible target was not released.",
                    awaitAttachedWindowCount(before[1] - 1, 5000));

                // The scene stays loaded: offscreen rendering and the blocking queries still work.
                Bitmap kept = target.snapshot(WIDTH, HEIGHT);
                assertNotNull(kept);
                assertEquals(0xFFFF0000, kept.getPixel(20, 20));
                PAGXRoleLayer hit = target.hitTestHotspot(20, 140);
                assertNotNull(hit);
                assertEquals("buttonHotspot", hit.id());
                Thread.sleep(200);
                assertEquals("The released target kept drawing.", drawsBefore,
                    target.drawnFrameCount());

                target.setVisible(true);
                assertTrue("The window surface was not rebuilt.",
                    awaitAttachedWindowCount(before[1], 5000));
                assertTrue("The rebuilt window did not draw.",
                    awaitDrawnFrameCount(target, drawsBefore + 1, 5000));
                assertEquals("The first frame was reported twice.", 1, firstFrames.get());

                Bitmap expected = target.snapshot(WIDTH, HEIGHT);
                assertNotNull(expected);
                Bitmap window = awaitMatch(textureView, expected, 5000);
                assertNotNull(window);
                assertEquals(0xFFFF0000, window.getPixel(20, 20));
                assertEquals("An EGL error was left on the render thread.", EGL14.EGL_SUCCESS,
                    awaitEglError());
            } finally {
                target.detachSurface();
                target.release();
            }
        } finally {
            scene.release();
        }
    }

    /**
     * Covers a memory warning on a target that is visible: its window surface stays attached and
     * it keeps drawing.
     */
    @Test
    public void memory_warning_visible_target() throws Exception {
        PAGXScene scene = loadSample();
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch surfaceAvailable = new CountDownLatch(1);
            final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
            addTextureView(scenario, WIDTH, HEIGHT, surfaceAvailable, textureHolder);
            assertTrue("SurfaceTexture is not available.",
                surfaceAvailable.await(5, TimeUnit.SECONDS));

            PAGXRenderTarget target = new PAGXRenderTarget(scene);
            try {
                attachAndAwaitFirstFrame(target, textureHolder[0], WIDTH, HEIGHT);
                int[] before = PAGXRenderTarget.deviceStats();
                int drawsBefore = target.drawnFrameCount();

                PAGXRenderTarget.trimMemory();
                Thread.sleep(300);
                int[] after = PAGXRenderTarget.deviceStats();
                assertEquals("The window surface of a visible target was released.", before[1],
                    after[1]);

                target.resize(WIDTH, HEIGHT);
                assertTrue("The visible target stopped drawing.",
                    awaitDrawnFrameCount(target, drawsBefore + 1, 5000));
                assertEquals("An EGL error was left on the render thread.", EGL14.EGL_SUCCESS,
                    awaitEglError());
            } finally {
                target.detachSurface();
                target.release();
            }
        } finally {
            scene.release();
        }
    }

    /**
     * Covers a target whose view is not visible: it must stop asking for frames, so its timeline
     * holds the position it stopped at and it draws nothing until the view is visible again.
     */
    @Test
    public void hidden_target_stops_frames() throws Exception {
        PAGXScene scene = loadSampleNamed(HIDDEN_FRAMES, WIDTH, HEIGHT);
        try (ActivityScenario<PAGXTestActivity> scenario =
                 ActivityScenario.launch(PAGXTestActivity.class)) {
            final CountDownLatch surfaceAvailable = new CountDownLatch(1);
            final SurfaceTexture[] textureHolder = new SurfaceTexture[1];
            addTextureView(scenario, WIDTH, HEIGHT, surfaceAvailable, textureHolder);
            assertTrue("SurfaceTexture is not available.",
                surfaceAvailable.await(5, TimeUnit.SECONDS));

            PAGXRenderTarget target = new PAGXRenderTarget(scene);
            try {
                attachAndAwaitFirstFrame(target, textureHolder[0], WIDTH, HEIGHT);
                assertTrue("The timeline never advanced.",
                    awaitProgressAbove(target, 0.02, 5000));

                target.setVisible(false);
                Thread.sleep(200);
                double stopped = target.progress();
                int drawsBefore = target.drawnFrameCount();
                Thread.sleep(1000);
                assertEquals("The hidden target kept advancing its timeline.", stopped,
                    target.progress(), 0.001);
                assertEquals("The hidden target kept drawing.", drawsBefore,
                    target.drawnFrameCount());

                target.setVisible(true);
                assertTrue("The timeline did not resume once the target was visible again.",
                    awaitProgressAbove(target, stopped + 0.02, 5000));
                assertEquals("An EGL error was left on the render thread.", EGL14.EGL_SUCCESS,
                    awaitEglError());
            } finally {
                target.detachSurface();
                target.release();
            }
        } finally {
            scene.release();
        }
    }

    private static void attachAndAwaitFirstFrame(final PAGXRenderTarget target,
                                                 final SurfaceTexture texture,
                                                 final int width, final int height)
        throws Exception {
        final CountDownLatch firstFrame = new CountDownLatch(1);
        target.setFirstFrameListener(new Runnable() {
            @Override
            public void run() {
                firstFrame.countDown();
            }
        });
        target.attachSurfaceTexture(texture, width, height);
        assertTrue("The first window frame was not drawn.",
            firstFrame.await(5, TimeUnit.SECONDS));
    }

    private static boolean awaitDrawnFrameCount(PAGXRenderTarget target, int minimum,
                                                long timeoutMs) throws Exception {
        long deadline = System.currentTimeMillis() + timeoutMs;
        while (System.currentTimeMillis() < deadline) {
            if (target.drawnFrameCount() >= minimum) {
                return true;
            }
            Thread.sleep(20);
        }
        return target.drawnFrameCount() >= minimum;
    }

    private static boolean awaitAttachedWindowCount(int expected, long timeoutMs)
        throws Exception {
        long deadline = System.currentTimeMillis() + timeoutMs;
        while (System.currentTimeMillis() < deadline) {
            if (PAGXRenderTarget.deviceStats()[1] == expected) {
                return true;
            }
            Thread.sleep(20);
        }
        return PAGXRenderTarget.deviceStats()[1] == expected;
    }

    private static int awaitEglError() throws Exception {
        Object result = PAGXRenderThread.postAndWait(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                EGL14.eglGetError();
                return EGL14.eglGetError();
            }
        }, 5000);
        return result instanceof Integer ? (Integer) result : -1;
    }

    private static long currentPssKb() {
        Debug.MemoryInfo info = new Debug.MemoryInfo();
        Debug.getMemoryInfo(info);
        return info.getTotalPss();
    }

    private static void removeTextureView(final ActivityScenario<PAGXTestActivity> scenario,
                                          final TextureView view) {
        scenario.onActivity(new ActivityScenario.ActivityAction<PAGXTestActivity>() {
            @Override
            public void perform(PAGXTestActivity activity) {
                if (view.getParent() instanceof ViewGroup) {
                    ((ViewGroup) view.getParent()).removeView(view);
                }
            }
        });
    }

    private static TextureView addTextureView(ActivityScenario<PAGXTestActivity> scenario,
                                              final int width, final int height,
                                              final CountDownLatch surfaceAvailable,
                                              final SurfaceTexture[] textureHolder) {
        final TextureView[] viewHolder = new TextureView[1];
        scenario.onActivity(new ActivityScenario.ActivityAction<PAGXTestActivity>() {
            @Override
            public void perform(PAGXTestActivity activity) {
                TextureView view = new TextureView(activity);
                view.setOpaque(false);
                view.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
                    @Override
                    public void onSurfaceTextureAvailable(SurfaceTexture texture, int width,
                                                          int height) {
                        textureHolder[0] = texture;
                        surfaceAvailable.countDown();
                    }

                    @Override
                    public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width,
                                                            int height) {
                    }

                    @Override
                    public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
                        return true;
                    }

                    @Override
                    public void onSurfaceTextureUpdated(SurfaceTexture texture) {
                    }
                });
                activity.content.addView(view, new FrameLayout.LayoutParams(width, height));
                viewHolder[0] = view;
            }
        });
        return viewHolder[0];
    }

    private static Bitmap awaitMatch(final TextureView view, final Bitmap expected,
                                     final long timeoutMs) throws Exception {
        long deadline = System.currentTimeMillis() + timeoutMs;
        int total = expected.getWidth() * expected.getHeight();
        String lastMessage = "no content";
        while (System.currentTimeMillis() < deadline) {
            final Bitmap[] bitmapHolder = new Bitmap[1];
            InstrumentationRegistry.getInstrumentation().runOnMainSync(new Runnable() {
                @Override
                public void run() {
                    bitmapHolder[0] = view.getBitmap();
                }
            });
            Bitmap bitmap = bitmapHolder[0];
            if (bitmap != null && bitmap.getWidth() == expected.getWidth() &&
                bitmap.getHeight() == expected.getHeight()) {
                int differing = 0;
                for (int y = 0; y < expected.getHeight(); y++) {
                    for (int x = 0; x < expected.getWidth(); x++) {
                        if (channelDiff(expected.getPixel(x, y), bitmap.getPixel(x, y)) > 40) {
                            differing++;
                        }
                    }
                }
                if (differing <= total * 0.002) {
                    return bitmap;
                }
                lastMessage = differing + " of " + total + " pixels differ";
            }
            Thread.sleep(50);
        }
        fail("Timed out waiting for the resized window: " + lastMessage + ".");
        return null;
    }

    private static Bitmap awaitContent(final TextureView view, final int expectedWidth,
                                       final int expectedHeight) throws Exception {
        long deadline = System.currentTimeMillis() + 5000;
        int lastWidth = 0;
        int lastHeight = 0;
        int lastVisible = 0;
        int viewWidth = 0;
        int viewHeight = 0;
        while (System.currentTimeMillis() < deadline) {
            final Bitmap[] bitmapHolder = new Bitmap[1];
            final int[] sizeHolder = new int[2];
            InstrumentationRegistry.getInstrumentation().runOnMainSync(new Runnable() {
                @Override
                public void run() {
                    bitmapHolder[0] = view.getBitmap();
                    sizeHolder[0] = view.getWidth();
                    sizeHolder[1] = view.getHeight();
                }
            });
            viewWidth = sizeHolder[0];
            viewHeight = sizeHolder[1];
            Bitmap bitmap = bitmapHolder[0];
            if (bitmap != null) {
                lastWidth = bitmap.getWidth();
                lastHeight = bitmap.getHeight();
                lastVisible = countVisible(bitmap);
            }
            if (bitmap != null && bitmap.getWidth() == expectedWidth &&
                bitmap.getHeight() == expectedHeight && lastVisible > 4) {
                return bitmap;
            }
            Thread.sleep(50);
        }
        fail("Timed out waiting for the window content at " + expectedWidth + "x" +
            expectedHeight + ". Last bitmap " + lastWidth + "x" + lastHeight + " visible=" +
            lastVisible + " view=" + viewWidth + "x" + viewHeight + ".");
        return null;
    }

    private static int countVisible(Bitmap bitmap) {
        int visible = 0;
        for (int y = 0; y < bitmap.getHeight(); y += 8) {
            for (int x = 0; x < bitmap.getWidth(); x += 8) {
                if (Color.alpha(bitmap.getPixel(x, y)) != 0) {
                    visible++;
                }
            }
        }
        return visible;
    }

    private static void assertBitmapsClose(Bitmap expected, Bitmap actual) {
        assertEquals(expected.getWidth(), actual.getWidth());
        assertEquals(expected.getHeight(), actual.getHeight());
        int total = expected.getWidth() * expected.getHeight();
        int differing = 0;
        int firstX = -1;
        int firstY = -1;
        int firstExpected = 0;
        int firstActual = 0;
        for (int y = 0; y < expected.getHeight(); y++) {
            for (int x = 0; x < expected.getWidth(); x++) {
                int expectedPixel = expected.getPixel(x, y);
                int actualPixel = actual.getPixel(x, y);
                if (channelDiff(expectedPixel, actualPixel) > 40) {
                    differing++;
                    if (firstX < 0) {
                        firstX = x;
                        firstY = y;
                        firstExpected = expectedPixel;
                        firstActual = actualPixel;
                    }
                }
            }
        }
        assertTrue("The window output differs from the offscreen render in " + differing +
                " of " + total + " pixels. First at (" + firstX + ", " + firstY + "): expected " +
                Integer.toHexString(firstExpected) + " actual " + Integer.toHexString(firstActual),
            differing <= total * 0.002);
    }

    private static int channelDiff(int first, int second) {
        int alpha = Math.abs(Color.alpha(first) - Color.alpha(second));
        int red = Math.abs(Color.red(first) - Color.red(second));
        int green = Math.abs(Color.green(first) - Color.green(second));
        int blue = Math.abs(Color.blue(first) - Color.blue(second));
        return Math.max(Math.max(alpha, red), Math.max(green, blue));
    }

    private static PAGXScene loadSample() throws Exception {
        return loadSampleNamed(SAMPLE, WIDTH, HEIGHT);
    }

    private static PAGXScene loadSampleNamed(String name, int width, int height)
        throws Exception {
        byte[] bytes = readTestAsset(name);
        PAGXScene scene = PAGXScene.loadBytes(bytes);
        assertNotNull(scene);
        assertEquals(width, scene.width(), 0.5f);
        assertEquals(height, scene.height(), 0.5f);
        return scene;
    }

    private static boolean awaitProgressAbove(PAGXRenderTarget target, double minimum,
                                              long timeoutMs) throws Exception {
        long deadline = System.currentTimeMillis() + timeoutMs;
        while (System.currentTimeMillis() < deadline) {
            if (target.progress() > minimum) {
                return true;
            }
            Thread.sleep(20);
        }
        return target.progress() > minimum;
    }

    private static byte[] readTestAsset(String name) throws Exception {
        InputStream stream =
            InstrumentationRegistry.getInstrumentation().getContext().getAssets().open(name);
        ByteArrayOutputStream output = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        int length;
        while ((length = stream.read(buffer)) != -1) {
            output.write(buffer, 0, length);
        }
        stream.close();
        return output.toByteArray();
    }

    private static boolean textRegionDiffers(Bitmap first, Bitmap second) {
        int firstCount = 0;
        int secondCount = 0;
        boolean differs = false;
        for (int y = 80; y < 120; y++) {
            for (int x = 0; x < WIDTH; x++) {
                int firstPixel = first.getPixel(x, y);
                int secondPixel = second.getPixel(x, y);
                if (Color.alpha(firstPixel) != 0) {
                    firstCount++;
                }
                if (Color.alpha(secondPixel) != 0) {
                    secondCount++;
                }
                if (firstPixel != secondPixel) {
                    differs = true;
                }
            }
        }
        return firstCount > 0 && secondCount > 0 && differs;
    }
}
