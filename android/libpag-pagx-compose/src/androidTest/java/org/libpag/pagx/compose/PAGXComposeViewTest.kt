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

package org.libpag.pagx.compose

import android.graphics.Bitmap
import android.view.TextureView
import android.view.View
import android.view.ViewGroup
import androidx.activity.ComponentActivity
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.libpag.pagx.PAGXFallbackSlice
import org.libpag.pagx.PAGXKey
import org.libpag.pagx.PAGXSize
import org.libpag.pagx.PAGXSpec

@RunWith(AndroidJUnit4::class)
class PAGXComposeViewTest {

    companion object {
        private const val VALUES_SIZE = 160
        private const val TINT_PROBE = 20
        private const val GREEN = 0xFF00FF00.toInt()
        private const val RED = 0xFFFF0000.toInt()
        private const val AWAIT_TIMEOUT_MS = 10000L
    }

    @get:Rule
    val rule = createAndroidComposeRule<ComponentActivity>()

    @Test
    fun compose_recompose() {
        var firstFrames = 0
        val tint = mutableStateOf(GREEN)
        rule.setContent {
            PAGXView(
                spec = valuesSpec(),
                modifier = Modifier.size(VALUES_SIZE.dp),
                values = { set(PAGXKey.color("tint"), tint.value) },
                onFirstFrame = { firstFrames++ }
            )
        }
        awaitTint(GREEN)
        rule.runOnIdle {
            tint.value = RED
        }
        rule.waitForIdle()
        awaitTint(RED)
        assertEquals("Changing a value reloaded the asset.", 1, firstFrames)
    }

    private fun valuesSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "values.pag",
            fallback = listOf(
                PAGXFallbackSlice("values.png", 0f, 0f, VALUES_SIZE.toFloat(), VALUES_SIZE.toFloat())
            ),
            size = PAGXSize(VALUES_SIZE.toFloat(), VALUES_SIZE.toFloat())
        )
    }

    /**
     * Waits until the island shows the expected color in the area the tint field paints. Reading a
     * surface right after a draw can still return the previous frame, so the probe keeps polling
     * until the pixels match.
     */
    private fun awaitTint(expected: Int) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        var last = 0
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync {
                val texture = findTextureView(rule.activity.window.decorView) ?: return@runOnMainSync
                if (texture.isAvailable && texture.width > 0 && texture.height > 0) {
                    holder[0] = texture.getBitmap(texture.width, texture.height)
                }
            }
            val bitmap = holder[0]
            if (bitmap != null) {
                last = bitmap.getPixel(
                    TINT_PROBE * bitmap.width / VALUES_SIZE,
                    TINT_PROBE * bitmap.height / VALUES_SIZE
                )
                if (last == expected) {
                    return
                }
            }
            Thread.sleep(50)
        }
        throw AssertionError("Timed out waiting for the tint color ${Integer.toHexString(expected)}: " +
                "the last one was ${Integer.toHexString(last)}.")
    }

    private fun findTextureView(view: View): TextureView? {
        if (view is TextureView) {
            return view
        }
        if (view is ViewGroup) {
            for (index in 0 until view.childCount) {
                val found = findTextureView(view.getChildAt(index))
                if (found != null) {
                    return found
                }
            }
        }
        return null
    }
}
