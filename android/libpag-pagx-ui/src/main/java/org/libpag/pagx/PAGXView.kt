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

import android.content.Context
import android.content.pm.ApplicationInfo
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Point
import android.graphics.Rect
import android.os.Bundle
import android.os.Parcelable
import android.util.AttributeSet
import android.util.Log
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.widget.Button
import android.widget.FrameLayout
import androidx.core.view.ViewCompat
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat
import androidx.core.widget.NestedScrollView
import androidx.customview.widget.ExploreByTouchHelper
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * The platform scroll container of a scroll island. Its content view holds the strips, the slot
 * views and the fallback image, so they all move with the same frame.
 */
private class PAGXScrollView(context: Context) : NestedScrollView(context) {

    var onScroll: ((Int, Int) -> Unit)? = null

    override fun onScrollChanged(left: Int, top: Int, oldLeft: Int, oldTop: Int) {
        super.onScrollChanged(left, top, oldLeft, oldTop)
        onScroll?.invoke(top, oldTop)
    }
}

/**
 * Displays one PAGX island: a .pag asset, its first-frame image and the native views placed in its
 * slots. The view scales the island by its width, writes ViewModel values, reports hotspot taps
 * and switches colors with the host theme.
 */
class PAGXView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : PAGXRenderView(context, attrs) {

    companion object {
        private const val TAG = "PAGXView"
        private const val KEY_SUPER_STATE = "super"
        private const val KEY_DESIGN_TOP = "designTop"
        private const val KEY_PROGRESS = "progress"
        private const val KEY_PLAYING = "playing"
        private const val APP_NAMESPACE = "http://schemas.android.com/apk/res-auto"
        // The render surfaces of views that left the window are kept so that a list can reconnect
        // them when it reuses an item view. The pool holds the most recently used ones and releases
        // the rest.
        internal const val RETAINED_SURFACE_LIMIT = 5
        private val retainedViews = ArrayList<PAGXView>()

        /**
         * Capability strings understood by this SDK.
         */
        @JvmStatic
        val supportedFeatures: Set<String>
            get() = PAGXRenderView.supportedFeatures

        /**
         * Freezes every view loaded afterwards at the given default-timeline progress. Only for
         * verification.
         */
        @JvmStatic
        var testFreezeProgress: Double?
            get() = PAGXRenderView.testFreezeProgress
            set(value) {
                PAGXRenderView.testFreezeProgress = value
            }

        /**
         * Makes the first frame of every view loaded afterwards take the given number of
         * milliseconds to draw. Zero draws at the usual speed. Only for verification.
         */
        @JvmStatic
        var testFirstFrameDelay: Long
            get() = PAGXRenderView.testFirstFrameDelay
            set(value) {
                PAGXRenderView.testFirstFrameDelay = value
            }
    }

    /**
     * The layout parameters of a child of a PAGXView. A child declared in XML names the slot it
     * belongs to with `app:pagxSlot`, and the view places it in that slot.
     */
    class LayoutParams : FrameLayout.LayoutParams {
        /**
         * The name of the slot this child is placed in, or null when the child names no slot.
         */
        val slot: String?

        /**
         * Whether the child was declared in XML. A child declared in XML has to name its slot; the
         * views the island creates for itself are added in code and never name one.
         */
        val declaredInXml: Boolean

        // The size of a slot child comes from the slot rectangle of the island, not from the layout
        // attributes, so only the slot name is read here.
        constructor(context: Context, attrs: AttributeSet) : super(
            ViewGroup.LayoutParams.WRAP_CONTENT,
            ViewGroup.LayoutParams.WRAP_CONTENT
        ) {
            slot = attrs.getAttributeValue(APP_NAMESPACE, "pagxSlot")
            declaredInXml = true
        }

        constructor(width: Int, height: Int) : super(width, height) {
            slot = null
            declaredInXml = false
        }
    }

    override fun generateLayoutParams(attrs: AttributeSet): ViewGroup.LayoutParams {
        return LayoutParams(context, attrs)
    }

    override fun generateDefaultLayoutParams(): ViewGroup.LayoutParams {
        return LayoutParams(
            ViewGroup.LayoutParams.WRAP_CONTENT,
            ViewGroup.LayoutParams.WRAP_CONTENT
        )
    }

    override fun checkLayoutParams(params: ViewGroup.LayoutParams): Boolean {
        // The views the island creates for itself are added with the layout parameters of the
        // container that holds them, so any parameters are accepted here; only a child declared in
        // XML goes through [generateLayoutParams].
        return true
    }

    override fun onViewAdded(child: View) {
        super.onViewAdded(child)
        val params = child.layoutParams
        if (params !is LayoutParams) {
            return
        }
        val name = params.slot
        if (name == null) {
            // The views the island creates for itself are added without a slot name; only a child
            // that came from XML and named no slot is a mistake, and a release build keeps such a
            // child out of the slots instead of refusing the whole layout.
            if (params.declaredInXml && isDebuggable()) {
                throw IllegalStateException(
                    "A child of a PAGXView must declare its slot with app:pagxSlot."
                )
            }
            return
        }
        registerSlotView(name, child)
    }

    /**
     * Exposes the visible hotspots as virtual accessibility nodes. The helper lives on a child view
     * of its own because a view cannot expose virtual nodes and real children at the same time, and
     * the slot views are real children of this view.
     */
    private inner class HotspotAccessibilityHelper(host: View) : ExploreByTouchHelper(host) {

        fun invalidate() {
            invalidateRoot()
        }

        override fun getVirtualViewAt(x: Float, y: Float): Int {
            refreshHotspots()
            val entries = hotspots
            for (index in entries.indices.reversed()) {
                if (entries[index].rect.contains(x.toInt(), y.toInt())) {
                    return virtualIdOf(entries[index].id)
                }
            }
            return INVALID_ID
        }

        override fun getVisibleVirtualViews(virtualViewIds: MutableList<Int>) {
            refreshHotspots()
            for (entry in hotspots) {
                virtualViewIds.add(virtualIdOf(entry.id))
            }
        }

        override fun onPopulateNodeForVirtualView(
            virtualViewId: Int,
            node: AccessibilityNodeInfoCompat
        ) {
            val entry = hotspots.firstOrNull { virtualIdOf(it.id) == virtualViewId }
            if (entry == null) {
                node.setContentDescription("")
                node.setBoundsInParent(Rect(0, 0, 1, 1))
                return
            }
            node.setContentDescription(entry.label)
            node.setClassName(Button::class.java.name)
            node.setBoundsInParent(entry.rect)
            node.setViewIdResourceName(entry.id)
            node.setClickable(true)
            node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK)
        }

        override fun onPerformActionForVirtualView(
            virtualViewId: Int,
            action: Int,
            arguments: Bundle?
        ): Boolean {
            if (action != AccessibilityNodeInfoCompat.ACTION_CLICK) {
                return false
            }
            val entry = hotspots.firstOrNull { virtualIdOf(it.id) == virtualViewId } ?: return false
            return dispatchHotspotTap(entry.id)
        }
    }

    private val accessibilityHost = View(context)
    private val accessibilityHelper = HotspotAccessibilityHelper(accessibilityHost)
    private val slotViews = HashMap<String, View>()

    private var scrollView: PAGXScrollView? = null
    private var contentView: FrameLayout? = null
    private var contentScrollListener: ((y: Int) -> Unit)? = null
    private var contentInsetTop = 0
    private var contentInsetBottom = 0
    // The design coordinate that has to sit at the top of the view after a width change. It is
    // applied once the scroll container has its new scroll range.
    private var pendingDesignTop: Float? = null

    private var downHotspot: String? = null
    private var pressedReported = false
    private var gestureCancelled = false
    private var downX = 0f
    private var downY = 0f
    private var downEventTime = 0L

    /**
     * Whether the view keeps its render surface while it is out of the window, so that a list can
     * hand it back when it reuses the item view.
     */
    internal val keepsSurface: Boolean
        get() = hasRetainedSurface

    /**
     * The scroll container of a scroll island, or null for other islands.
     */
    internal val contentScrollView: View?
        get() = scrollView

    /**
     * Vertical scroll offset of a scroll island, in pixels. Always zero for other islands.
     */
    val contentScrollY: Int
        get() = scrollView?.scrollY ?: 0

    override val contentTop: Int
        get() = contentTopPx()

    override val viewportHeight: Int
        get() = height

    init {
        addView(textureView)
        accessibilityHost.importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
        accessibilityHost.layoutParams = LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT
        )
        ViewCompat.setAccessibilityDelegate(accessibilityHost, accessibilityHelper)
        addView(accessibilityHost)
    }

    /**
     * Places a native view in the named slot. Passing null removes the view.
     */
    fun setSlotView(name: String, view: View?) {
        val parent = contentView ?: this
        val previous = slotViews.remove(name)
        if (previous != null) {
            parent.removeView(previous)
        }
        if (view != null) {
            slotViews[name] = view
            parent.addView(view)
        }
        requestLayout()
    }

    /**
     * Records a child that declared its slot in XML, so that it is placed like a view passed to
     * [setSlotView].
     */
    private fun registerSlotView(name: String, view: View) {
        slotViews[name] = view
        requestLayout()
    }

    private fun isDebuggable(): Boolean {
        return (context.applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE) != 0
    }

    /**
     * Renders the island offscreen and draws the slot views on top. Scroll islands capture the
     * visible area, or the full content when [full] is true.
     */
    fun snapshot(full: Boolean = false): Bitmap {
        val spec = this.spec
        val width = max(1, this.width)
        val height = if (full && spec != null && spec.size.width > 0) {
            max(1, (spec.size.height * width / spec.size.width).roundToInt())
        } else {
            max(1, this.height)
        }
        val contentTop = if (full) 0 else contentTopPx()
        val bitmap = snapshotTarget(width, height, contentTop)
        drawSlots(bitmap, contentTop)
        return bitmap
    }

    /**
     * Scrolls a scroll island to the given content offset, in pixels.
     */
    fun scrollContentTo(y: Int, animated: Boolean = false) {
        val scroll = scrollView ?: return
        if (animated) {
            scroll.smoothScrollTo(0, y)
        } else {
            scroll.scrollTo(0, y)
        }
    }

    /**
     * Called with the content offset of a scroll island whenever it scrolls.
     */
    fun setOnContentScrollListener(listener: ((y: Int) -> Unit)?) {
        contentScrollListener = listener
    }

    /**
     * Sets the blank space above and below the content of a scroll island, in pixels.
     */
    fun setContentInsets(top: Int, bottom: Int) {
        contentInsetTop = top
        contentInsetBottom = bottom
        val scroll = scrollView ?: return
        scroll.setPadding(0, top, 0, bottom)
        scroll.clipToPadding = false
        requestLayout()
        updateStrips(contentTopPx(), height)
    }

    override fun onStripCreated(strip: PAGXStrip) {
        val content = contentView
        if (content != null) {
            content.addView(
                strip.textureView,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
            content.addView(
                strip.coverView,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
            return
        }
        addView(strip.textureView)
        addView(strip.coverView)
    }

    override fun onStripReleased(strip: PAGXStrip) {
        (strip.textureView.parent as? ViewGroup)?.removeView(strip.textureView)
        (strip.coverView.parent as? ViewGroup)?.removeView(strip.coverView)
    }

    override fun onStructureChanging() {
        val wantsScroll = spec?.scroll == PAGXScroll.VERTICAL
        if (wantsScroll && scrollView == null) {
            val scroll = PAGXScrollView(context)
            scroll.isVerticalScrollBarEnabled = true
            scroll.clipToPadding = false
            scroll.setPadding(0, contentInsetTop, 0, contentInsetBottom)
            scroll.setOnTouchListener { _, event ->
                handleTouchEvent(event)
                false
            }
            scroll.onScroll = { y, oldY ->
                if (y != oldY) {
                    setScrollDirection(if (y > oldY) 1 else -1)
                }
                updateStrips(contentTopPx(), height)
                contentScrollListener?.invoke(y)
            }
            val content = FrameLayout(context)
            scroll.addView(
                content,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            )
            addView(
                scroll,
                ViewGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
            scrollView = scroll
            contentView = content
        } else if (!wantsScroll && scrollView != null) {
            removeView(scrollView)
            scrollView = null
            contentView = null
        }
    }

    override fun onStructureChanged() {
        // A slot view placed before the spec was set was added to the view itself, because the
        // scroll container did not exist yet. It has to follow the container the island ended up
        // with, otherwise it never scrolls with the content.
        val slotParent = contentView ?: this
        for (view in slotViews.values) {
            if (view.parent !== slotParent) {
                (view.parent as? ViewGroup)?.removeView(view)
                slotParent.addView(view)
            }
        }
        // The hotspot nodes of a scroll island are reported in content coordinates, so the host
        // that exposes them lives inside the content view.
        val hostParent = contentView ?: this
        if (accessibilityHost.parent !== hostParent) {
            (accessibilityHost.parent as? ViewGroup)?.removeView(accessibilityHost)
            hostParent.addView(
                accessibilityHost,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
        }
        accessibilityHost.visibility = VISIBLE
    }

    override fun onFallbackViewsChanged() {
        val parent = contentView ?: this
        for (index in fallbackViews.indices) {
            parent.addView(fallbackViews[index], index)
        }
    }

    override fun placeStripView(view: View, left: Int, top: Int, width: Int, height: Int) {
        if (tallMode) {
            view.measure(
                View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
            )
            view.layout(left, top, left + width, top + height)
            return
        }
        placeInContent(view, width, height, left, top)
    }

    override fun requestStripLayout() {
        contentView?.requestLayout()
    }

    override fun isInsideSlot(x: Float, y: Float): Boolean {
        val contentY = y + contentTopPx()
        for (view in slotViews.values) {
            if (view.visibility != VISIBLE || view.width <= 0 || view.height <= 0) {
                continue
            }
            if (x >= view.left && x <= view.right && contentY >= view.top && contentY <= view.bottom) {
                return true
            }
        }
        return false
    }

    override fun updateTallVisibleRange() {
        if (!tallMode) {
            return
        }
        val rect = Rect()
        val offset = Point()
        if (!getGlobalVisibleRect(rect, offset)) {
            clearTallVisibleRange()
            return
        }
        trackTallVisibleRange(max(0, rect.top - offset.y), min(height, rect.bottom - offset.y))
    }

    override fun onSurfaceRetained() {
        val evicted = ArrayList<PAGXView>()
        synchronized(retainedViews) {
            retainedViews.remove(this)
            retainedViews.add(this)
            while (retainedViews.size > RETAINED_SURFACE_LIMIT) {
                evicted.add(retainedViews.removeAt(0))
            }
        }
        for (view in evicted) {
            view.releaseRetainedSurface()
        }
    }

    override fun onSurfaceDropped() {
        synchronized(retainedViews) {
            retainedViews.remove(this)
        }
    }

    override fun restoreRetainedSurface() {
        // The surface kept while the view was out of the window goes back to the texture view,
        // which keeps showing what the render target drew into it.
        val retained = dropRetainedSurface() ?: return
        textureView.setSurfaceTexture(retained)
    }

    override fun onHotspotsChanged() {
        accessibilityHelper.invalidate()
    }

    override fun onSceneReleased() {
        pendingDesignTop = null
    }

    override fun onSlotVisibilityChanged() {
        for ((name, view) in slotViews) {
            view.visibility = if (showsSlot(name)) VISIBLE else GONE
        }
        invalidateAccessibility()
        requestLayout()
    }

    override fun onMemoryTrimmed() {
        val retained = ArrayList<PAGXView>()
        synchronized(retainedViews) {
            retained.addAll(retainedViews)
            retainedViews.clear()
        }
        for (view in retained) {
            view.releaseRetainedSurface()
        }
    }

    /**
     * Whether the named slot shows its view: the scene resolved a rectangle for it and the layer
     * behind it is visible.
     */
    private fun showsSlot(name: String): Boolean = slotRect(name) != null && isSlotVisible(name)

    override fun refreshStrips() {
        updateStrips(contentTopPx(), height)
    }

    /**
     * The content offset that sits at the top of the view, in pixels. Zero for other islands.
     */
    private fun contentTopPx(): Int {
        val scroll = scrollView ?: return 0
        return scroll.scrollY - scroll.paddingTop
    }

    private fun virtualIdOf(id: String): Int = id.hashCode()

    /**
     * Saves the reading position of a scroll island in design coordinates and the progress and the
     * playing state of the default timeline. The values come from the state of the host and are
     * written again after a rebuild, so they are not saved.
     */
    override fun onSaveInstanceState(): Parcelable {
        val state = Bundle()
        state.putParcelable(KEY_SUPER_STATE, super.onSaveInstanceState())
        val spec = this.spec
        val scroll = scrollView
        if (scroll != null && spec != null && spec.size.width > 0 && width > 0) {
            val scale = width.toFloat() / spec.size.width
            state.putFloat(KEY_DESIGN_TOP, (scroll.scrollY - scroll.paddingTop) / scale)
        }
        state.putDouble(KEY_PROGRESS, timelineProgress())
        state.putBoolean(KEY_PLAYING, timelinePlaying())
        return state
    }

    override fun onRestoreInstanceState(state: Parcelable?) {
        if (state !is Bundle) {
            super.onRestoreInstanceState(state)
            return
        }
        super.onRestoreInstanceState(state.getParcelable(KEY_SUPER_STATE))
        if (state.containsKey(KEY_DESIGN_TOP)) {
            pendingDesignTop = state.getFloat(KEY_DESIGN_TOP)
        }
        if (state.containsKey(KEY_PROGRESS)) {
            restoreTimeline(state.getDouble(KEY_PROGRESS), state.getBoolean(KEY_PLAYING))
        }
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val spec = this.spec
        val density = resources.displayMetrics.density
        val widthMode = View.MeasureSpec.getMode(widthMeasureSpec)
        val widthSize = View.MeasureSpec.getSize(widthMeasureSpec)
        val width = if (widthMode == View.MeasureSpec.UNSPECIFIED && spec != null) {
            (spec.size.width * density).roundToInt()
        } else {
            widthSize
        }
        var contentHeight = 0
        if (spec != null && spec.size.width > 0) {
            contentHeight = (spec.size.height * width / spec.size.width).roundToInt()
        }
        val heightMode = View.MeasureSpec.getMode(heightMeasureSpec)
        val heightSize = View.MeasureSpec.getSize(heightMeasureSpec)
        val isScroll = spec != null && spec.scroll == PAGXScroll.VERTICAL
        val height = when (heightMode) {
            View.MeasureSpec.EXACTLY -> {
                if (spec != null && !isScroll && contentHeight > heightSize) {
                    Log.w(TAG, "The view is shorter than the scaled island content.")
                }
                heightSize
            }
            View.MeasureSpec.AT_MOST -> {
                if (isScroll) {
                    Log.w(TAG, "A scroll island needs a definite height; it is measured like a static island.")
                }
                min(contentHeight, heightSize)
            }
            else -> {
                if (isScroll) {
                    Log.w(TAG, "A scroll island needs a definite height; it is measured like a static island.")
                }
                contentHeight
            }
        }
        setMeasuredDimension(width, height)
        applyTallMode(width, height)
        val pointScale = if (spec != null && spec.size.width > 0) width / spec.size.width else 0f
        val scroll = scrollView
        if (scroll != null) {
            applyContentLayoutParams(width, contentHeight, pointScale)
            measureChild(
                scroll,
                View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
            )
            return
        }
        measureChild(textureView, View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY))
        measureChild(accessibilityHost, View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY))
        if (spec != null && spec.size.width > 0) {
            for (index in 0 until spec.fallback.size) {
                val slice = spec.fallback[index]
                val view = fallbackViews.getOrNull(index) ?: continue
                measureChild(view,
                    View.MeasureSpec.makeMeasureSpec(max(0, (slice.width * pointScale).roundToInt()), View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(max(0, (slice.height * pointScale).roundToInt()), View.MeasureSpec.EXACTLY))
            }
            for ((name, view) in slotViews) {
                val rect = slotRect(name)
                if (rect == null || !isSlotVisible(name)) {
                    view.visibility = GONE
                    continue
                }
                view.visibility = VISIBLE
                measureChild(view,
                    View.MeasureSpec.makeMeasureSpec(max(0, (rect.width() * pointScale).roundToInt()), View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(max(0, (rect.height() * pointScale).roundToInt()), View.MeasureSpec.EXACTLY))
            }
        }
    }

    /**
     * Places the fallback slices, the slot views and the accessibility host inside the content view
     * of a scroll island. The strips are placed by the render view. Layout parameters are only
     * replaced when they change, because assigning them during a layout pass would ask for another
     * one on every frame.
     */
    private fun applyContentLayoutParams(width: Int, contentHeight: Int, pointScale: Float) {
        val content = contentView ?: return
        val spec = this.spec ?: return
        val contentParams = content.layoutParams
        if (contentParams == null || contentParams.height != max(1, contentHeight)) {
            content.layoutParams = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                max(1, contentHeight)
            )
        }
        for (index in 0 until spec.fallback.size) {
            val slice = spec.fallback[index]
            val view = fallbackViews.getOrNull(index) ?: continue
            placeInContent(
                view,
                max(0, (slice.width * pointScale).roundToInt()),
                max(0, (slice.height * pointScale).roundToInt()),
                (slice.x * pointScale).roundToInt(),
                (slice.y * pointScale).roundToInt()
            )
        }
        for ((name, view) in slotViews) {
            val rect = slotRect(name)
            if (rect == null || !isSlotVisible(name)) {
                view.visibility = GONE
                continue
            }
            view.visibility = VISIBLE
            placeInContent(
                view,
                max(0, (rect.width() * pointScale).roundToInt()),
                max(0, (rect.height() * pointScale).roundToInt()),
                (rect.left * pointScale).roundToInt(),
                (rect.top * pointScale).roundToInt()
            )
        }
        placeInContent(accessibilityHost, width, max(1, contentHeight), 0, 0)
    }

    private fun placeInContent(view: View, width: Int, height: Int, left: Int, top: Int) {
        val params = view.layoutParams
        if (params is FrameLayout.LayoutParams && params.width == width &&
            params.height == height && params.leftMargin == left && params.topMargin == top
        ) {
            return
        }
        val updated = FrameLayout.LayoutParams(width, height)
        updated.leftMargin = left
        updated.topMargin = top
        view.layoutParams = updated
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        val width = right - left
        val height = bottom - top
        val scroll = scrollView
        if (scroll != null) {
            scroll.layout(0, 0, width, height)
            applyPendingScroll(width, height)
            updateStrips(contentTopPx(), height)
            attachTarget()
            return
        }
        if (!tallMode) {
            textureView.layout(0, 0, width, height)
        }
        accessibilityHost.layout(0, 0, width, height)

        val spec = this.spec
        if (spec != null && spec.size.width > 0) {
            val pointScale = width / spec.size.width
            for (index in 0 until spec.fallback.size) {
                val slice = spec.fallback[index]
                val view = fallbackViews.getOrNull(index) ?: continue
                view.layout(
                    (slice.x * pointScale).roundToInt(),
                    (slice.y * pointScale).roundToInt(),
                    ((slice.x + slice.width) * pointScale).roundToInt(),
                    ((slice.y + slice.height) * pointScale).roundToInt()
                )
            }
            for ((name, view) in slotViews) {
                val rect = slotRect(name) ?: continue
                if (!isSlotVisible(name)) {
                    continue
                }
                view.layout(
                    (rect.left * pointScale).roundToInt(),
                    (rect.top * pointScale).roundToInt(),
                    (rect.right * pointScale).roundToInt(),
                    (rect.bottom * pointScale).roundToInt()
                )
            }
        }
        updateTallVisibleRange()
        updateTallStrips()
        attachTarget()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (scrollView != null) {
            // The reading position is kept in design coordinates, so the offset follows the new
            // scale when the width changes. The scroll container still has its old range here, so
            // the new offset is applied once it has been laid out again.
            val spec = this.spec
            if (spec != null && spec.size.width > 0 && oldw > 0 && w > 0 && oldw != w) {
                val oldScale = oldw.toFloat() / spec.size.width
                val scroll = scrollView!!
                pendingDesignTop = (scroll.scrollY - scroll.paddingTop) / oldScale
            }
            // The strips are assigned again by onLayout, which runs right after this and applies
            // the new reading position first.
            updateDisplay()
            invalidateAccessibility()
            return
        }
        val target = renderTarget
        if (target != null && textureView.isAvailable && w > 0 && h > 0) {
            target.resize(w, h)
        }
        attachTarget()
        updateDisplay()
        invalidateAccessibility()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        return handleTouchEvent(event)
    }

    /**
     * Runs the hotspot recognition on a touch. A scroll island receives the touches through the
     * scroll container, which keeps scrolling because this method never consumes them there.
     */
    private fun handleTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val hit = hitTest(event.x, event.y)
                downHotspot = hit
                pressedReported = hit != null
                gestureCancelled = false
                downX = event.x
                downY = event.y
                downEventTime = event.eventTime
                if (hit != null) {
                    dispatchHotspotPressed(hit, true)
                }
                return hit != null
            }
            MotionEvent.ACTION_MOVE -> {
                val id = downHotspot ?: return false
                cancelGestureIfNeeded(id, event.x, event.y, event.eventTime)
                return true
            }
            MotionEvent.ACTION_UP -> {
                val id = downHotspot
                downHotspot = null
                if (id == null) {
                    return false
                }
                cancelGestureIfNeeded(id, event.x, event.y, event.eventTime)
                if (pressedReported) {
                    pressedReported = false
                    dispatchHotspotPressed(id, false)
                }
                if (!gestureCancelled && hitTest(event.x, event.y) == id) {
                    dispatchHotspotTap(id)
                }
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                val id = downHotspot
                downHotspot = null
                if (id != null && pressedReported) {
                    pressedReported = false
                    dispatchHotspotPressed(id, false)
                }
                return id != null
            }
            else -> return downHotspot != null
        }
    }

    private fun cancelGestureIfNeeded(id: String, x: Float, y: Float, eventTime: Long) {
        if (gestureCancelled || !exceedsTapLimits(x, y, eventTime)) {
            return
        }
        gestureCancelled = true
        if (pressedReported) {
            pressedReported = false
            dispatchHotspotPressed(id, false)
        }
    }

    private fun exceedsTapLimits(x: Float, y: Float, eventTime: Long): Boolean {
        val slop = ViewConfiguration.get(context).scaledTouchSlop
        val dx = x - downX
        val dy = y - downY
        if (dx * dx + dy * dy > slop * slop) {
            return true
        }
        return eventTime - downEventTime > ViewConfiguration.getLongPressTimeout()
    }

    /**
     * Applies the reading position that was kept in design coordinates while the width changed. The
     * scroll container has its new range now, so the offset can be clamped to it.
     */
    private fun applyPendingScroll(width: Int, height: Int) {
        val designTop = pendingDesignTop ?: return
        pendingDesignTop = null
        val spec = this.spec ?: return
        val scroll = scrollView ?: return
        if (spec.size.width <= 0 || width <= 0 || height <= 0) {
            return
        }
        val scale = width.toFloat() / spec.size.width
        val contentHeight = max(1, (spec.size.height * scale).roundToInt())
        val maxTop = max(0, contentHeight - height)
        val contentTop = (designTop * scale).roundToInt().coerceIn(0, maxTop)
        scroll.scrollTo(0, contentTop + scroll.paddingTop)
    }

    private fun drawSlots(bitmap: Bitmap, contentTop: Int) {
        if (slotViews.isEmpty()) {
            return
        }
        val canvas = Canvas(bitmap)
        for (view in slotViews.values) {
            if (view.visibility != VISIBLE) {
                continue
            }
            val save = canvas.save()
            canvas.translate(view.left.toFloat(), (view.top - contentTop).toFloat())
            view.draw(canvas)
            canvas.restoreToCount(save)
        }
    }
}
