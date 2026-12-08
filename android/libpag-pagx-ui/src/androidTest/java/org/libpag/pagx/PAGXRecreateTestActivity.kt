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

package org.libpag.pagx

import android.app.Activity
import android.os.Bundle
import android.widget.FrameLayout
import androidx.test.platform.app.InstrumentationRegistry
import java.util.concurrent.atomic.AtomicInteger

/**
 * Activity used by the recreation test. It builds its views in onCreate with stable ids, so the
 * views are part of the hierarchy when the activity restores its instance state, and it writes
 * the values of the animated island again the way generated code does after a rebuild.
 */
class PAGXRecreateTestActivity : Activity() {

    companion object {
        const val SCROLL_ISLAND_ID = 0x00ff0001
        const val MOTION_ISLAND_ID = 0x00ff0002
        private const val SCROLL_WIDTH = 375
        private const val SCROLL_HEIGHT = 1800
        private const val SCROLL_VIEW_HEIGHT = 600
        private const val MOTION_WIDTH = 375
        private const val MOTION_HEIGHT = 200
    }

    lateinit var content: FrameLayout
    lateinit var scrollIsland: PAGXView
    lateinit var motionIsland: PAGXView
    val firstFrameCount = AtomicInteger()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val viewContext = InstrumentationRegistry.getInstrumentation().context
        content = FrameLayout(this)
        setContentView(content)

        scrollIsland = PAGXView(viewContext)
        scrollIsland.id = SCROLL_ISLAND_ID
        scrollIsland.setSpec(
            PAGXSpec(
                asset = "scroll.pag",
                fallback = listOf(
                    PAGXFallbackSlice("scroll.png", 0f, 0f, SCROLL_WIDTH.toFloat(), SCROLL_HEIGHT.toFloat())
                ),
                size = PAGXSize(SCROLL_WIDTH.toFloat(), SCROLL_HEIGHT.toFloat()),
                scroll = PAGXScroll.VERTICAL
            )
        )
        scrollIsland.setOnFirstFrameListener { firstFrameCount.incrementAndGet() }
        content.addView(
            scrollIsland,
            FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
        )

        motionIsland = PAGXView(viewContext)
        motionIsland.id = MOTION_ISLAND_ID
        motionIsland.setSpec(
            PAGXSpec(
                asset = "motion.pag",
                fallback = listOf(
                    PAGXFallbackSlice("motion.png", 0f, 0f, MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
                ),
                size = PAGXSize(MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat()),
                hotspots = listOf(PAGXHotspotRect("hs_mover", 20f, 80f, 40f, 40f))
            )
        )
        // The values come from the state of the host, so they are written again after a rebuild.
        motionIsland.setValue(PAGXKey.boolean("showDot"), false)
        motionIsland.setOnFirstFrameListener { firstFrameCount.incrementAndGet() }
        content.addView(
            motionIsland,
            FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
        )
    }
}
