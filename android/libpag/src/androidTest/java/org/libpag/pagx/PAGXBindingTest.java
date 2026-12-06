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

import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.RectF;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.BeforeClass;
import org.junit.Test;
import org.junit.runner.RunWith;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.util.Arrays;
import java.util.List;

@RunWith(AndroidJUnit4.class)
public class PAGXBindingTest {
    private static final String SAMPLE = "binding.pagx";
    private static final int WIDTH = 160;
    private static final int HEIGHT = 160;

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
    public void system_font() {
        assertTrue(PAGXFonts.registerSystem("Noto Sans CJK SC", "Regular"));
        assertFalse(PAGXFonts.registerSystem("No Such PAGX Family", "Regular"));
    }

    private static PAGXScene loadSample() throws Exception {
        byte[] bytes = readTestAsset(SAMPLE);
        PAGXScene scene = PAGXScene.loadBytes(bytes);
        assertNotNull(scene);
        assertEquals(WIDTH, scene.width(), 0.5f);
        assertEquals(HEIGHT, scene.height(), 0.5f);
        return scene;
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
