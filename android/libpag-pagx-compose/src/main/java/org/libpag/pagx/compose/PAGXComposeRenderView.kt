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

import android.content.Context
import android.view.View
import android.view.ViewGroup
import org.libpag.pagx.PAGXRenderView
import org.libpag.pagx.PAGXStrip
import kotlin.math.max
import kotlin.math.roundToInt

/**
 * The render component the Compose PAGXView embeds. It parents the render surfaces itself, because
 * the component is measured and scrolled by the composition instead of by a view of its own, and
 * takes the content offset, the viewport height and the visible range of a tall island from the
 * composition.
 */
internal class PAGXComposeRenderView(context: Context) : PAGXRenderView(context) {

    /**
     * The content offset and the viewport height of a scroll island, in pixels. They are the
     * coordinates the composition scrolls the island with.
     */
    var hostContentTop: Int = 0
    var hostViewportHeight: Int = 0

    private var hostTallVisibleTop = 0
    private var hostTallVisibleBottom = 0
    private var hostRootHeight = 0

    init {
        addView(textureView)
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val width = View.MeasureSpec.getSize(widthMeasureSpec)
        val height = View.MeasureSpec.getSize(heightMeasureSpec)
        setMeasuredDimension(width, height)
    }

    /**
     * Places the single render surface over the whole island and the fallback slices by their
     * design rectangles. The strips are placed by [placeStripView] when the render component
     * assigns a window to them.
     */
    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        val width = right - left
        val height = bottom - top
        textureView.measure(
            View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
        )
        textureView.layout(0, 0, width, height)
        val island = spec
        if (island != null && island.size.width > 0f && width > 0) {
            val pointScale = width / island.size.width
            for (index in island.fallback.indices) {
                val view = fallbackViews.getOrNull(index) ?: continue
                val slice = island.fallback[index]
                val sliceWidth = max(0, (slice.width * pointScale).roundToInt())
                val sliceHeight = max(0, (slice.height * pointScale).roundToInt())
                val sliceLeft = (slice.x * pointScale).roundToInt()
                val sliceTop = (slice.y * pointScale).roundToInt()
                view.measure(
                    View.MeasureSpec.makeMeasureSpec(sliceWidth, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(sliceHeight, View.MeasureSpec.EXACTLY)
                )
                view.layout(sliceLeft, sliceTop, sliceLeft + sliceWidth, sliceTop + sliceHeight)
            }
        }
        applyTallMode(width, height)
        attachTarget()
    }

    override val contentTop: Int
        get() = hostContentTop

    override val viewportHeight: Int
        get() = hostViewportHeight

    override fun refreshStrips() {
        updateStrips(hostContentTop, hostViewportHeight)
    }

    override fun onStripCreated(strip: PAGXStrip) {
        addView(strip.textureView)
        addView(strip.coverView)
    }

    override fun onStripReleased(strip: PAGXStrip) {
        (strip.textureView.parent as? ViewGroup)?.removeView(strip.textureView)
        (strip.coverView.parent as? ViewGroup)?.removeView(strip.coverView)
    }

    override fun onFallbackViewsChanged() {
        // The fallback image has to stay below every render surface.
        for (index in fallbackViews.indices) {
            addView(fallbackViews[index], index)
        }
    }

    override fun placeStripView(view: View, left: Int, top: Int, width: Int, height: Int) {
        view.measure(
            View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
        )
        view.layout(left, top, left + width, top + height)
    }

    override fun requestStripLayout() {
        requestLayout()
    }

    override fun isInsideSlot(x: Float, y: Float): Boolean {
        val island = spec ?: return false
        if (island.size.width <= 0 || width <= 0) {
            return false
        }
        val pointScale = width / island.size.width
        val contentY = y + contentTop
        for (rect in slotRects.values) {
            if (x >= rect.left * pointScale && x <= rect.right * pointScale &&
                contentY >= rect.top * pointScale && contentY <= rect.bottom * pointScale
            ) {
                return true
            }
        }
        return false
    }

    override fun updateTallVisibleRange() {
        if (!tallMode) {
            return
        }
        setTallVisibleRange(hostTallVisibleTop, hostTallVisibleBottom, hostRootHeight)
    }

    /**
     * Reports the part of a tall static island that is inside the window, in the coordinates of
     * the island, and the height of the window.
     */
    fun reportTallVisibleRange(top: Int, bottom: Int, rootHeight: Int) {
        hostTallVisibleTop = top
        hostTallVisibleBottom = bottom
        hostRootHeight = rootHeight
        if (tallMode) {
            setTallVisibleRange(top, bottom, rootHeight)
        }
    }
}
