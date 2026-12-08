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
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Point
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Parcelable
import android.util.AttributeSet
import android.util.Log
import android.view.MotionEvent
import android.view.TextureView
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.view.ViewTreeObserver
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ImageView
import androidx.core.view.ViewCompat
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat
import androidx.core.widget.NestedScrollView
import androidx.customview.widget.ExploreByTouchHelper
import java.io.IOException
import java.util.concurrent.Executors
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * One strip render surface of a scroll island or of a static island that is taller than two
 * window heights. The strip draws the window of the content its index stands for and is covered by
 * the fallback image until that window has been drawn.
 */
internal class PAGXStrip(val textureView: TextureView, val coverView: View) {
    var index: Int = -1
    var column: Int = 0
    var ready: Boolean = false
    var attached: Boolean = false
    var offsetX: Float = 0f
    var offsetY: Float = 0f
    var target: PAGXRenderTarget? = null
}

/**
 * Draws the part of the fallback image that belongs to one strip while the strip waits for its
 * redraw.
 */
internal class PAGXFallbackCoverView(context: Context) : View(context) {

    var slices: List<PAGXFallbackSlice> = emptyList()
    var bitmaps: List<Bitmap?> = emptyList()
    var pointScale: Float = 1f
    var contentTop: Int = 0
    var contentLeft: Int = 0

    override fun onDraw(canvas: Canvas) {
        canvas.save()
        canvas.clipRect(0f, 0f, width.toFloat(), height.toFloat())
        for (index in slices.indices) {
            val bitmap = bitmaps.getOrNull(index) ?: continue
            val slice = slices[index]
            canvas.drawBitmap(
                bitmap,
                null,
                RectF(
                    slice.x * pointScale - contentLeft,
                    slice.y * pointScale - contentTop,
                    (slice.x + slice.width) * pointScale - contentLeft,
                    (slice.y + slice.height) * pointScale - contentTop
                ),
                null
            )
        }
        canvas.restore()
    }
}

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
) : ViewGroup(context, attrs) {

    companion object {
        private const val TAG = "PAGXView"
        private const val RENDER_MODE_PARTIAL = 1
        private const val RENDER_MODE_DIRECT = 0
        private const val HOTSPOT_ID_PREFIX = "hs_"
        private const val STRIP_COUNT = 3
        private const val KEY_SUPER_STATE = "super"
        private const val KEY_DESIGN_TOP = "designTop"
        private const val KEY_PROGRESS = "progress"
        private const val KEY_PLAYING = "playing"
        // The render surfaces of views that left the window are kept so that a list can reconnect
        // them when it reuses an item view. The pool holds the most recently used ones and releases
        // the rest.
        internal const val RETAINED_SURFACE_LIMIT = 5
        private val retainedViews = ArrayList<PAGXView>()

        /**
         * Capability strings understood by this SDK.
         */
        @JvmStatic
        val supportedFeatures: Set<String> = setOf(
            "viewModel", "animation", "stateMachine", "slot", "hotspot", "textEllipsis", "backdrop"
        )

        /**
         * Freezes every view loaded afterwards at the given default-timeline progress. Only for
         * verification.
         */
        @JvmStatic
        var testFreezeProgress: Double? = null

        private val loader = Executors.newSingleThreadExecutor()
        private val mainHandler = Handler(Looper.getMainLooper())
        private var maxTextureSize = 0

        private fun maxTextureSize(): Int {
            if (maxTextureSize == 0) {
                maxTextureSize = PAGXRenderTarget.maxTextureSize()
            }
            return maxTextureSize
        }
    }

    private class PendingValue(val type: Int, val value: Any?)

    private class HotspotEntry(val id: String, val rect: Rect, val label: String)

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
            val entries = hotspotEntries
            for (index in entries.indices.reversed()) {
                if (entries[index].rect.contains(x.toInt(), y.toInt())) {
                    return virtualIdOf(entries[index].id)
                }
            }
            return INVALID_ID
        }

        override fun getVisibleVirtualViews(virtualViewIds: MutableList<Int>) {
            refreshHotspots()
            for (entry in hotspotEntries) {
                virtualViewIds.add(virtualIdOf(entry.id))
            }
        }

        override fun onPopulateNodeForVirtualView(
            virtualViewId: Int,
            node: AccessibilityNodeInfoCompat
        ) {
            val entry = hotspotEntries.firstOrNull { virtualIdOf(it.id) == virtualViewId }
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
            val entry = hotspotEntries.firstOrNull { virtualIdOf(it.id) == virtualViewId } ?: return false
            val listener = hotspotListener ?: return false
            if (Looper.myLooper() == Looper.getMainLooper()) {
                listener.invoke(entry.id)
            } else {
                mainHandler.post { listener.invoke(entry.id) }
            }
            return true
        }
    }

    private val fallbackViews = ArrayList<ImageView>()
    private val fallbackBitmaps = ArrayList<Bitmap?>()
    internal val textureView = TextureView(context)
    private val accessibilityHost = View(context)
    private val accessibilityHelper = HotspotAccessibilityHelper(accessibilityHost)
    private val slotViews = HashMap<String, View>()
    private val resolvedSlotRects = HashMap<String, RectF>()
    private val warnedSlots = HashSet<String>()
    private val warnedThemeTokens = HashSet<String>()
    private val pendingValues = LinkedHashMap<String, PendingValue>()
    private val explicitFields = HashSet<String>()
    private val hotspotLabels = HashMap<String, String>()
    private var hotspotEntries: List<HotspotEntry> = emptyList()

    private var scrollView: PAGXScrollView? = null
    private var contentView: FrameLayout? = null
    private val stripList = ArrayList<PAGXStrip>()
    private var contentScrollListener: ((y: Int) -> Unit)? = null
    private var scrollDirection = 0
    private var contentInsetTop = 0
    private var contentInsetBottom = 0
    // A static island that is taller than two window heights is drawn with strips of the window
    // height that are children of this view, so they move with the outer native scroll container.
    private var tallMode = false
    private var tallStripHeight = 0
    private var tallColumnCount = 1
    private var tallColumnWidth = 0
    private var tallVisibleTop = 0
    private var tallVisibleBottom = 0
    private var tallScrollDirection = 0
    private var lastTallVisibleTop = 0
    // The view height the strips were assigned for. A new height moves every window, so all of
    // them are recycled and covered by the fallback image until they have been drawn again.
    private var assignedStripHeight = 0
    // The design coordinate that has to sit at the top of the view after a width change. It is
    // applied once the scroll container has its new scroll range.
    private var pendingDesignTop: Float? = null
    // The timeline state saved by onSaveInstanceState, applied once the scene has been loaded.
    private var pendingRestoreProgress: Double? = null
    private var pendingRestorePlaying: Boolean? = null

    private val preDrawListener = ViewTreeObserver.OnPreDrawListener {
        updateTallVisibleRange()
        updateTallStrips()
        true
    }

    private var spec: PAGXSpec? = null
    private var scene: PAGXScene? = null
    private var target: PAGXRenderTarget? = null
    // The surface the view keeps while it is out of the window, so that a list can hand it back
    // with setSurfaceTexture when it reuses the item view.
    private var retainedTexture: SurfaceTexture? = null
    private var loadGeneration = 0
    private var degraded = false
    private var sceneLoaded = false
    private var attached = false
    // Set while the view waits for a surface it had to rebuild, so the fallback image stays until
    // that surface has been drawn.
    private var awaitingRedraw = false
    private var firstFrameDelivered = false
    // Null until the host calls play() or pause(); the asset then decides for itself.
    private var playbackRequested: Boolean? = null
    private var playbackProgress = 0.0
    private var displayZoom = 1f
    private var displayOffsetX = 0f
    private var displayOffsetY = 0f
    private var downHotspot: String? = null
    private var pressedReported = false
    private var gestureCancelled = false
    private var downX = 0f
    private var downY = 0f
    private var downEventTime = 0L

    private var firstFrameListener: (() -> Unit)? = null
    private var errorListener: ((code: Int, message: String) -> Unit)? = null
    private var playbackEndListener: (() -> Unit)? = null
    private var hotspotListener: ((id: String) -> Unit)? = null
    private var hotspotPressedListener: ((id: String, pressed: Boolean) -> Unit)? = null
    private var windowVisible = true
    private var aggregatedVisible = true

    /**
     * The strips of a scroll island, or an empty list for other islands.
     */
    internal val strips: List<PAGXStrip>
        get() = stripList

    /**
     * Whether the view keeps its render surface while it is out of the window, so that a list can
     * hand it back when it reuses the item view.
     */
    internal val keepsSurface: Boolean
        get() = retainedTexture != null

    /**
     * The scroll container of a scroll island, or null for other islands.
     */
    internal val contentScrollView: View?
        get() = scrollView

    /**
     * Overrides the theme used for theme fields. Null falls back to [PAGXTheme.viewProvider].
     */
    var theme: PAGXTheme? = null
        set(value) {
            field = value
            applyTheme()
        }

    /**
     * Vertical scroll offset of a scroll island, in pixels. Always zero for other islands.
     */
    val contentScrollY: Int
        get() = scrollView?.scrollY ?: 0

    /**
     * Default-timeline progress, from 0 to 1. Reading it asks the render thread for the current
     * position of the timeline.
     */
    var progress: Double
        get() = driverTarget()?.progress() ?: playbackProgress
        set(value) {
            playbackProgress = value
            driverTarget()?.setProgress(value)
        }

    /**
     * Zero follows the loop setting of the asset; a positive value overrides it.
     */
    var repeatCount: Int = 0

    init {
        textureView.isOpaque = false
        textureView.layoutParams = ViewGroup.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT
        )
        textureView.surfaceTextureListener = object : TextureView.SurfaceTextureListener {
            override fun onSurfaceTextureAvailable(texture: android.graphics.SurfaceTexture, width: Int, height: Int) {
                attachTarget()
            }

            override fun onSurfaceTextureSizeChanged(texture: android.graphics.SurfaceTexture, width: Int, height: Int) {
                attachTarget()
                target?.resize(width, height)
                updateDisplay()
            }

            override fun onSurfaceTextureDestroyed(texture: android.graphics.SurfaceTexture): Boolean {
                if (retainSurface(texture)) {
                    return false
                }
                detachTarget()
                return true
            }

            override fun onSurfaceTextureUpdated(texture: android.graphics.SurfaceTexture) {
            }
        }
        addView(textureView)
        accessibilityHost.importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
        accessibilityHost.layoutParams = ViewGroup.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT
        )
        ViewCompat.setAccessibilityDelegate(accessibilityHost, accessibilityHelper)
        addView(accessibilityHost)
    }

    /**
     * Builds the view tree the island needs. A scroll island gets a platform scroll container with
     * a content view that holds the strips, the slot views and the fallback image, so all of them
     * move with the same frame; every other island keeps a single render surface on the view.
     */
    private fun setupStructure(spec: PAGXSpec) {
        val wantsScroll = spec.scroll == PAGXScroll.VERTICAL
        if (tallMode) {
            leaveTallMode()
        }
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
                scrollDirection = when {
                    y > oldY -> 1
                    y < oldY -> -1
                    else -> scrollDirection
                }
                updateStrips()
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
            for (index in 0 until STRIP_COUNT) {
                val stripTexture = TextureView(context)
                stripTexture.isOpaque = false
                val cover = PAGXFallbackCoverView(context)
                val strip = PAGXStrip(stripTexture, cover)
                stripTexture.surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                    override fun onSurfaceTextureAvailable(texture: SurfaceTexture, width: Int, height: Int) {
                        attachStrip(strip)
                    }

                    override fun onSurfaceTextureSizeChanged(texture: SurfaceTexture, width: Int, height: Int) {
                        strip.target?.resize(width, height)
                    }

                    override fun onSurfaceTextureDestroyed(texture: SurfaceTexture): Boolean {
                        detachStrip(strip)
                        return true
                    }

                    override fun onSurfaceTextureUpdated(texture: SurfaceTexture) {
                    }
                }
                content.addView(
                    stripTexture,
                    FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT
                    )
                )
                content.addView(
                    cover,
                    FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT
                    )
                )
                stripTexture.visibility = GONE
                stripList.add(strip)
            }
        } else if (!wantsScroll && scrollView != null) {
            for (strip in stripList) {
                strip.target?.release()
                strip.target = null
            }
            stripList.clear()
            removeView(scrollView)
            scrollView = null
            contentView = null
        }
        textureView.visibility = if (wantsScroll) GONE else VISIBLE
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

    /**
     * Sets the island to display. Loading happens in the background; the first-frame image stays
     * visible until the scene has been drawn.
     */
    fun setSpec(spec: PAGXSpec) {
        if (this.spec == spec) {
            return
        }
        this.spec = spec
        loadGeneration++
        releaseLoadedScene()
        firstFrameDelivered = false
        degraded = false
        setupStructure(spec)
        buildFallback(spec)

        val unsupported = spec.requires - supportedFeatures
        if (unsupported.isNotEmpty()) {
            degraded = true
            showFallback()
            notifyError(PAGXError.UNSUPPORTED_FEATURE, "Unsupported features: " + unsupported.joinToString(", "))
            invalidateAccessibility()
            requestLayout()
            return
        }
        loadScene(spec)
        invalidateAccessibility()
        requestLayout()
    }

    /**
     * Sets a typed ViewModel value. A null value restores the value declared by the asset. Values
     * set before the scene is loaded are applied once loading finishes.
     */
    fun <T : Any> setValue(key: PAGXKey<T>, value: T?) {
        val previous = pendingValues[key.name]
        if (previous != null && previous.type == key.type && previous.value == value) {
            return
        }
        pendingValues[key.name] = PendingValue(key.type, value)
        explicitFields.add(key.name)
        val viewModel = scene?.viewModel()
        if (viewModel != null) {
            applyValue(viewModel, key.name, key.type, value)
        }
        invalidateAccessibility()
    }

    /**
     * Called on the UI thread when a hotspot is clicked.
     */
    fun setOnHotspotListener(listener: ((id: String) -> Unit)?) {
        hotspotListener = listener
    }

    /**
     * Called on the UI thread when a hotspot is pressed or released.
     */
    fun setOnHotspotPressedListener(listener: ((id: String, pressed: Boolean) -> Unit)?) {
        hotspotPressedListener = listener
    }

    /**
     * Overrides the accessibility label of a hotspot.
     */
    fun setHotspotLabel(id: String, label: String) {
        hotspotLabels[id] = label
        invalidateAccessibility()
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
     * Plays the default timeline. Ignored while [testFreezeProgress] is set.
     */
    fun play() {
        if (testFreezeProgress != null) {
            return
        }
        playbackRequested = true
        driverTarget()?.setPlaying(true)
    }

    /**
     * Pauses the default timeline.
     */
    fun pause() {
        playbackRequested = false
        driverTarget()?.setPlaying(false)
    }

    /**
     * Called when the first frame has been drawn and the fallback image has been hidden.
     */
    fun setOnFirstFrameListener(listener: (() -> Unit)?) {
        firstFrameListener = listener
    }

    /**
     * Called when the island cannot be displayed or a required font is missing.
     */
    fun setOnErrorListener(listener: ((code: Int, message: String) -> Unit)?) {
        errorListener = listener
    }

    /**
     * Called when a non-looping default timeline reaches its end.
     */
    fun setOnPlaybackEndListener(listener: (() -> Unit)?) {
        playbackEndListener = listener
    }

    /**
     * Renders the island offscreen and draws the slot views on top. Scroll islands capture the
     * visible area, or the full content when [full] is true.
     */
    fun snapshot(full: Boolean = false): Bitmap {
        val spec = this.spec
        val width = max(1, this.width)
        val isScroll = scrollView != null
        val height = if (full && spec != null && spec.size.width > 0) {
            max(1, (spec.size.height * width / spec.size.width).roundToInt())
        } else {
            max(1, this.height)
        }
        val contentTop = if (full) 0 else contentTopPx()
        val bitmap = driverTarget()?.snapshot(width, height, displayZoom, 0f, -contentTop.toFloat())
            ?: Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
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
        updateStrips()
    }

    /**
     * The target that owns the clock of the scene: the single render surface of a non-scrolling
     * island, or the first strip of a scroll island.
     */
    private fun driverTarget(): PAGXRenderTarget? {
        return target ?: stripList.firstOrNull()?.target
    }

    /**
     * The content offset that sits at the top of the view, in pixels. Zero for other islands.
     */
    private fun contentTopPx(): Int {
        val scroll = scrollView ?: return 0
        return scroll.scrollY - scroll.paddingTop
    }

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
        val driver = driverTarget()
        state.putDouble(KEY_PROGRESS, driver?.progress() ?: playbackProgress)
        state.putBoolean(KEY_PLAYING, driver?.isPlaying() ?: (playbackRequested ?: false))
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
            pendingRestoreProgress = state.getDouble(KEY_PROGRESS)
            pendingRestorePlaying = state.getBoolean(KEY_PLAYING)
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
                if (rect == null) {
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
     * of a scroll island. The strips are placed by [updateStrips]. Layout parameters are only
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
            if (rect == null) {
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
            updateStrips()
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
        if (target != null && textureView.isAvailable && w > 0 && h > 0) {
            target?.resize(w, h)
        }
        attachTarget()
        updateDisplay()
        invalidateAccessibility()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        viewTreeObserver.addOnPreDrawListener(preDrawListener)
        val retained = dropRetainedSurface()
        if (retained != null) {
            // The surface kept while the view was out of the window goes back to the texture view,
            // which keeps showing what the render target drew into it.
            textureView.setSurfaceTexture(retained)
        }
        applyTheme()
        updateVisibility()
    }

    override fun onDetachedFromWindow() {
        viewTreeObserver.removeOnPreDrawListener(preDrawListener)
        if (retainedTexture == null) {
            detachTarget()
        }
        super.onDetachedFromWindow()
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        windowVisible = visibility == VISIBLE
        updateVisibility()
    }

    override fun onVisibilityAggregated(isVisible: Boolean) {
        super.onVisibilityAggregated(isVisible)
        aggregatedVisible = isVisible
        updateVisibility()
    }

    /**
     * Releases the render surface while the view is not visible and rebuilds it when it comes
     * back. The scene and its values stay loaded, and a timeline resumes where it stopped.
     */
    private fun updateVisibility() {
        val visible = windowVisible && aggregatedVisible && isAttachedToWindow
        if (visible) {
            attachTarget()
        } else if (retainedTexture == null) {
            detachTarget()
        }
    }

    /**
     * Keeps the render surface of a view that leaves the window, so that a list can hand it back
     * when it reuses the item view. The surface stays attached to the render target, which keeps
     * drawing into it, so the picture is still there when the view comes back.
     */
    private fun retainSurface(texture: SurfaceTexture): Boolean {
        if (target == null || !attached || scrollView != null || tallMode || retainedTexture != null) {
            return false
        }
        retainedTexture = texture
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
        return true
    }

    /**
     * Gives up the surface that was kept while the view was out of the window. The view rebuilds
     * its surface when it comes back and shows the fallback image until that surface has been
     * drawn.
     */
    private fun releaseRetainedSurface() {
        val texture = dropRetainedSurface() ?: return
        detachTarget()
        texture.release()
        showFallback()
        awaitingRedraw = true
    }

    private fun dropRetainedSurface(): SurfaceTexture? {
        val texture = retainedTexture ?: return null
        retainedTexture = null
        synchronized(retainedViews) {
            retainedViews.remove(this)
        }
        return texture
    }

    override fun onConfigurationChanged(newConfig: Configuration?) {
        super.onConfigurationChanged(newConfig)
        applyTheme()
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
                    hotspotPressedListener?.invoke(hit, true)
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
                    hotspotPressedListener?.invoke(id, false)
                }
                if (!gestureCancelled && hitTest(event.x, event.y) == id) {
                    hotspotListener?.invoke(id)
                }
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                val id = downHotspot
                downHotspot = null
                if (id != null && pressedReported) {
                    pressedReported = false
                    hotspotPressedListener?.invoke(id, false)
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
            hotspotPressedListener?.invoke(id, false)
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

    private fun hitTest(x: Float, y: Float): String? {
        if (isInsideSlot(x, y)) {
            return null
        }
        if (degraded) {
            return hitTestDeclared(x, y)
        }
        if (scrollView != null) {
            return hitTestStrip(x, y)
        }
        if (tallMode) {
            return hitTestTallStrip(x, y)
        }
        return target?.hitTestHotspot(x, y)?.id()
    }

    /**
     * Asks the strip that covers the touched part of a tall static island which hotspot lies under
     * the point. The point is turned into the coordinates of that strip's own window.
     */
    private fun hitTestTallStrip(x: Float, y: Float): String? {
        if (tallStripHeight <= 0 || tallColumnWidth <= 0 || y < 0 || x < 0) {
            return null
        }
        val row = floor(y / tallStripHeight).toInt()
        val column = floor(x / tallColumnWidth).toInt()
        val strip = stripList.firstOrNull { it.index == row && it.column == column } ?: return null
        val stripTarget = strip.target ?: return null
        return stripTarget.hitTestHotspot(
            x - column * tallColumnWidth,
            y - row * tallStripHeight
        )?.id()
    }

    /**
     * Asks the strip that covers the touched content which hotspot lies under the point. The point
     * is turned into the coordinates of that strip's own window.
     */
    private fun hitTestStrip(x: Float, y: Float): String? {
        val contentY = contentTopPx() + y
        val stripHeight = height
        if (stripHeight <= 0 || contentY < 0) {
            return null
        }
        val index = floor(contentY / stripHeight).toInt()
        val strip = stripList.firstOrNull { it.index == index } ?: return null
        val stripTarget = strip.target ?: return null
        return stripTarget.hitTestHotspot(x, contentY - index * stripHeight)?.id()
    }

    private fun hitTestDeclared(x: Float, y: Float): String? {
        val spec = this.spec ?: return null
        if (spec.size.width <= 0) {
            return null
        }
        val pointScale = width / spec.size.width
        val contentY = y + contentTopPx()
        for (index in spec.hotspots.indices.reversed()) {
            val declared = spec.hotspots[index]
            if (x >= declared.x * pointScale && x <= (declared.x + declared.width) * pointScale &&
                contentY >= declared.y * pointScale &&
                contentY <= (declared.y + declared.height) * pointScale
            ) {
                return declared.id
            }
        }
        return null
    }

    private fun isInsideSlot(x: Float, y: Float): Boolean {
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

    private fun slotRect(name: String): RectF? {
        val declared = spec?.slots?.firstOrNull { it.name == name } ?: return null
        if (sceneLoaded) {
            val resolved = resolvedSlotRects[name]
            if (resolved != null) {
                return resolved
            }
            if (isDebuggable() && warnedSlots.add(name)) {
                Log.w(TAG, "The scene has no slot layer named " + declared.id + ".")
            }
        }
        return RectF(
            declared.x,
            declared.y,
            declared.x + declared.width,
            declared.y + declared.height
        )
    }

    private fun resolveSlotRects() {
        resolvedSlotRects.clear()
        val spec = this.spec ?: return
        val scene = this.scene ?: return
        val target = queryTarget() ?: return
        if (spec.slots.isEmpty()) {
            return
        }
        val layers = scene.layersByRole(PAGXRoleLayer.SLOT)
        for (declared in spec.slots) {
            val layer = layers.firstOrNull { it.id() == declared.id } ?: continue
            // The slot rectangle is the layout rectangle at zoom 1 and no offset, which is the
            // island coordinate system the view scales from.
            val bounds = target.globalLayoutBounds(layer, 1f, 0f, 0f) ?: continue
            if (bounds.width() <= 0f || bounds.height() <= 0f) {
                continue
            }
            resolvedSlotRects[declared.name] = RectF(bounds)
        }
    }

    /**
     * The target used for scene queries: the single render surface of a non-scrolling island, or
     * the strip that owns the clock of a scroll island.
     */
    private fun queryTarget(): PAGXRenderTarget? {
        return target ?: stripList.firstOrNull()?.target
    }

    private fun refreshHotspots() {
        val spec = this.spec
        if (spec == null || spec.size.width <= 0 || width <= 0) {
            hotspotEntries = emptyList()
            return
        }
        val pointScale = width / spec.size.width
        val entries = ArrayList<HotspotEntry>()
        if (degraded) {
            for (declared in spec.hotspots) {
                entries.add(
                    HotspotEntry(
                        declared.id,
                        declared.toViewRect(pointScale),
                        labelFor(declared.id, declared.label)
                    )
                )
            }
        } else {
            val scene = this.scene
            val target = queryTarget()
            if (scene != null && target != null && sceneLoaded) {
                for (layer in scene.layersByRole(PAGXRoleLayer.HOTSPOT)) {
                    if (!target.isLayerVisible(layer)) {
                        continue
                    }
                    val bounds = target.globalLayoutBounds(layer, 1f, 0f, 0f) ?: continue
                    if (bounds.width() <= 0f || bounds.height() <= 0f) {
                        continue
                    }
                    val id = layer.id()
                    val declared = spec.hotspots.firstOrNull { it.id == id }
                    entries.add(
                        HotspotEntry(
                            id,
                            RectF(bounds).toViewRect(pointScale),
                            labelFor(id, declared?.label)
                        )
                    )
                }
            }
        }
        hotspotEntries = entries
    }

    private fun invalidateAccessibility() {
        refreshHotspots()
        accessibilityHelper.invalidate()
    }

    private fun virtualIdOf(id: String): Int = id.hashCode()

    private fun labelFor(id: String, declaredLabel: String?): String {
        val override = hotspotLabels[id]
        if (override != null) {
            return override
        }
        if (!declaredLabel.isNullOrEmpty()) {
            return resolvePlaceholders(declaredLabel)
        }
        return actionNameOf(id)
    }

    private fun resolvePlaceholders(text: String): String {
        val builder = StringBuilder()
        var index = 0
        while (index < text.length) {
            val character = text[index]
            if (character == '{') {
                if (index + 1 < text.length && text[index + 1] == '{') {
                    builder.append('{')
                    index += 2
                    continue
                }
                val end = text.indexOf('}', index + 1)
                if (end < 0) {
                    builder.append(text.substring(index))
                    break
                }
                builder.append(currentStringValue(text.substring(index + 1, end)))
                index = end + 1
                continue
            }
            if (character == '}' && index + 1 < text.length && text[index + 1] == '}') {
                builder.append('}')
                index += 2
                continue
            }
            builder.append(character)
            index++
        }
        return builder.toString()
    }

    private fun currentStringValue(field: String): String {
        val viewModel = scene?.viewModel() ?: return ""
        return viewModel.getString(field) ?: ""
    }

    private fun actionNameOf(id: String): String {
        val withoutPrefix = if (id.startsWith(HOTSPOT_ID_PREFIX)) {
            id.substring(HOTSPOT_ID_PREFIX.length)
        } else {
            id
        }
        val separator = withoutPrefix.indexOf('_')
        val action = if (separator >= 0) withoutPrefix.substring(0, separator) else withoutPrefix
        return if (action.isEmpty()) id else action
    }

    private fun PAGXHotspotRect.toViewRect(pointScale: Float): Rect {
        return Rect(
            (x * pointScale).roundToInt(),
            (y * pointScale).roundToInt(),
            ((x + width) * pointScale).roundToInt(),
            ((y + height) * pointScale).roundToInt()
        )
    }

    private fun RectF.toViewRect(pointScale: Float): Rect {
        return Rect(
            (left * pointScale).roundToInt(),
            (top * pointScale).roundToInt(),
            (right * pointScale).roundToInt(),
            (bottom * pointScale).roundToInt()
        )
    }

    private fun buildFallback(spec: PAGXSpec) {
        val parent = contentView ?: this
        for (view in fallbackViews) {
            parent.removeView(view)
        }
        fallbackViews.clear()
        fallbackBitmaps.clear()
        for (slice in spec.fallback) {
            val imageView = ImageView(context)
            imageView.scaleType = ImageView.ScaleType.FIT_XY
            var bitmap: Bitmap? = null
            try {
                context.assets.open(slice.path).use { stream ->
                    bitmap = BitmapFactory.decodeStream(stream)
                }
            } catch (e: IOException) {
                Log.w(TAG, "Missing fallback image: " + slice.path)
            }
            imageView.setImageBitmap(bitmap)
            fallbackBitmaps.add(bitmap)
            parent.addView(imageView, fallbackViews.size)
            fallbackViews.add(imageView)
        }
        applyFallbackToCovers()
        showFallback()
    }

    private fun showFallback() {
        for (view in fallbackViews) {
            view.visibility = VISIBLE
        }
    }

    private fun hideFallback() {
        for (view in fallbackViews) {
            view.visibility = GONE
        }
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

    /**
     * Keeps the strips that intersect the visible area alive, plus the next one in the direction of
     * the scroll, and recycles the others into the windows that are missing. A recycled strip is
     * covered by the fallback image until it has been drawn at its new window.
     */
    private fun updateStrips() {
        val spec = this.spec ?: return
        val content = contentView ?: return
        if (spec.size.width <= 0 || width <= 0 || height <= 0) {
            return
        }
        updateDisplay()
        val pointScale = width / spec.size.width
        val contentHeight = max(1, (spec.size.height * pointScale).roundToInt())
        val stripHeight = height
        val stripCount = (contentHeight + stripHeight - 1) / stripHeight
        val visibleTop = max(0, contentTopPx())
        val visibleBottom = min(contentHeight, contentTopPx() + stripHeight)
        if (visibleBottom <= visibleTop) {
            return
        }
        val first = visibleTop / stripHeight
        val last = max(first, (visibleBottom - 1) / stripHeight)
        val needed = LinkedHashSet<Int>()
        for (index in first..min(last, stripCount - 1)) {
            needed.add(index)
        }
        if (scrollDirection > 0 && last + 1 <= stripCount - 1) {
            needed.add(last + 1)
        } else if (scrollDirection < 0 && first - 1 >= 0) {
            needed.add(first - 1)
        }
        if (stripHeight != assignedStripHeight) {
            // A strip covers a window of the view height, so a new height moves every window and
            // all of them are recycled and covered by the fallback image until they are drawn.
            assignedStripHeight = stripHeight
            for (strip in stripList) {
                strip.index = -1
                strip.ready = false
                strip.coverView.visibility = INVISIBLE
            }
        }
        val assigned = HashSet<Int>()
        val free = ArrayList<PAGXStrip>()
        for (strip in stripList) {
            if (strip.index >= 0 && needed.contains(strip.index) && !assigned.contains(strip.index)) {
                assigned.add(strip.index)
            } else {
                free.add(strip)
            }
        }
        var changed = false
        for (index in needed) {
            if (assigned.contains(index)) {
                continue
            }
            val strip = free.removeFirstOrNull() ?: break
            assignStrip(strip, index, stripHeight, contentHeight)
            changed = true
        }
        // The strip that owns the clock has to stay attached, so it takes over a window when it
        // would otherwise be left without one.
        val driver = stripList.firstOrNull()
        if (driver != null && driver.index < 0 && needed.isNotEmpty()) {
            val window = needed.last()
            val holder = stripList.firstOrNull { it.index == window && it !== driver }
            if (holder != null) {
                holder.index = -1
                holder.ready = false
                holder.coverView.visibility = INVISIBLE
                detachStrip(holder)
                assignStrip(driver, window, stripHeight, contentHeight)
                changed = true
            }
        }
        // A strip that is not assigned to a window stays out of the content, so it neither covers
        // it nor keeps a render surface alive.
        for (strip in stripList) {
            val assignedToWindow = strip.index >= 0
            if (strip.textureView.visibility != if (assignedToWindow) VISIBLE else GONE) {
                strip.textureView.visibility = if (assignedToWindow) VISIBLE else GONE
                changed = true
            }
            if (!assignedToWindow && strip.attached) {
                detachStrip(strip)
            }
        }
        if (changed) {
            content.requestLayout()
        }
    }

    private fun assignStrip(strip: PAGXStrip, index: Int, stripHeight: Int, contentHeight: Int) {
        val top = index * stripHeight
        val stripSize = max(1, min(stripHeight, contentHeight - top))
        strip.index = index
        strip.column = 0
        strip.ready = false
        strip.offsetX = 0f
        strip.offsetY = -top.toFloat()
        placeInContent(strip.textureView, width, stripSize, 0, top)
        placeInContent(strip.coverView, width, stripSize, 0, top)
        val cover = strip.coverView as PAGXFallbackCoverView
        cover.contentTop = top
        cover.contentLeft = 0
        cover.pointScale = width.toFloat() / (spec?.size?.width ?: 1f)
        cover.visibility = VISIBLE
        val target = strip.target
        if (target != null) {
            target.setDrawListener(Runnable { onStripDrawn(strip, index, 0) })
            target.setDisplay(displayZoom, strip.offsetX, strip.offsetY, RENDER_MODE_DIRECT)
            attachStrip(strip)
        }
    }

    /**
     * Returns the height of the window the view is attached to, in pixels.
     */
    private fun windowHeight(): Int {
        val rootHeight = rootView?.height ?: 0
        if (rootHeight > 0) {
            return rootHeight
        }
        return resources.displayMetrics.heightPixels
    }

    /**
     * Decides whether a static island is too tall for one render surface. An island taller than
     * two window heights, or than the largest texture the GPU supports, is drawn with strips of
     * the window height instead.
     */
    private fun applyTallMode(width: Int, height: Int) {
        val spec = this.spec
        val limit = maxTextureSize()
        val windowHeight = windowHeight()
        val wantsTall = spec != null && scrollView == null && width > 0 && height > 0 &&
            limit > 0 && windowHeight > 0 && height > min(limit, 2 * windowHeight)
        if (!wantsTall) {
            if (tallMode) {
                leaveTallMode()
            }
            return
        }
        val columns = if (width > limit) (width + limit - 1) / limit else 1
        if (!tallMode || columns != tallColumnCount) {
            if (tallMode) {
                leaveTallMode()
            }
            enterTallMode(columns, width, windowHeight)
            return
        }
        if (windowHeight != tallStripHeight) {
            // A strip covers a window of the window height, so a new height moves every window.
            tallStripHeight = windowHeight
            for (strip in stripList) {
                strip.index = -1
                strip.ready = false
                strip.coverView.visibility = INVISIBLE
            }
        }
    }

    private fun enterTallMode(columns: Int, width: Int, windowHeight: Int) {
        tallMode = true
        tallColumnCount = columns
        tallColumnWidth = (width + columns - 1) / columns
        tallStripHeight = windowHeight
        attached = false
        target?.release()
        target = null
        textureView.visibility = GONE
        for (index in 0 until STRIP_COUNT * columns) {
            val stripTexture = TextureView(context)
            stripTexture.isOpaque = false
            stripTexture.visibility = GONE
            val cover = PAGXFallbackCoverView(context)
            cover.visibility = INVISIBLE
            val strip = PAGXStrip(stripTexture, cover)
            stripTexture.surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                override fun onSurfaceTextureAvailable(texture: SurfaceTexture, width: Int, height: Int) {
                    attachStrip(strip)
                }

                override fun onSurfaceTextureSizeChanged(texture: SurfaceTexture, width: Int, height: Int) {
                    strip.target?.resize(width, height)
                }

                override fun onSurfaceTextureDestroyed(texture: SurfaceTexture): Boolean {
                    detachStrip(strip)
                    return true
                }

                override fun onSurfaceTextureUpdated(texture: SurfaceTexture) {
                }
            }
            addView(stripTexture)
            addView(cover)
            stripList.add(strip)
        }
        applyFallbackToCovers()
        scene?.let { createStripTargets(it) }
    }

    private fun leaveTallMode() {
        tallMode = false
        tallStripHeight = 0
        tallColumnCount = 1
        tallColumnWidth = 0
        for (strip in stripList) {
            strip.target?.release()
            strip.target = null
            strip.attached = false
            removeView(strip.textureView)
            removeView(strip.coverView)
        }
        stripList.clear()
        textureView.visibility = VISIBLE
        scene?.let { createSingleTarget(it) }
    }

    private fun applyFallbackToCovers() {
        val spec = this.spec ?: return
        for (strip in stripList) {
            val cover = strip.coverView as PAGXFallbackCoverView
            cover.slices = spec.fallback
            cover.bitmaps = fallbackBitmaps.toList()
        }
    }

    /**
     * Reads the part of the view that is inside the window, in the coordinates of the view.
     */
    private fun updateTallVisibleRange() {
        if (!tallMode) {
            return
        }
        val rect = Rect()
        val offset = Point()
        if (!getGlobalVisibleRect(rect, offset)) {
            tallVisibleTop = 0
            tallVisibleBottom = 0
            return
        }
        val top = max(0, rect.top - offset.y)
        val bottom = min(height, rect.bottom - offset.y)
        tallScrollDirection = when {
            top > lastTallVisibleTop -> 1
            top < lastTallVisibleTop -> -1
            else -> tallScrollDirection
        }
        lastTallVisibleTop = top
        tallVisibleTop = top
        tallVisibleBottom = bottom
    }

    /**
     * Keeps the strips that intersect the visible part of a tall static island alive, plus the next
     * row in the direction of the scroll, and recycles the others into the windows that are
     * missing. A recycled strip is covered by the fallback image until it has been drawn at its
     * new window.
     */
    private fun updateTallStrips() {
        if (!tallMode) {
            return
        }
        val spec = this.spec ?: return
        if (width <= 0 || height <= 0 || tallStripHeight <= 0 || tallColumnWidth <= 0) {
            return
        }
        updateDisplay()
        val rowCount = (height + tallStripHeight - 1) / tallStripHeight
        if (tallVisibleBottom <= tallVisibleTop) {
            return
        }
        val first = tallVisibleTop / tallStripHeight
        val last = max(first, (tallVisibleBottom - 1) / tallStripHeight)
        val neededRows = LinkedHashSet<Int>()
        for (row in first..min(last, rowCount - 1)) {
            neededRows.add(row)
        }
        if (tallScrollDirection > 0 && last + 1 <= rowCount - 1) {
            neededRows.add(last + 1)
        } else if (tallScrollDirection < 0 && first - 1 >= 0) {
            neededRows.add(first - 1)
        }
        val needed = ArrayList<Pair<Int, Int>>()
        for (row in neededRows) {
            for (column in 0 until tallColumnCount) {
                needed.add(row to column)
            }
        }
        val assigned = HashSet<Pair<Int, Int>>()
        val free = ArrayList<PAGXStrip>()
        for (strip in stripList) {
            val window = strip.index to strip.column
            if (strip.index >= 0 && needed.contains(window) && !assigned.contains(window)) {
                assigned.add(window)
            } else {
                free.add(strip)
            }
        }
        for (window in needed) {
            if (assigned.contains(window)) {
                continue
            }
            val strip = free.removeFirstOrNull() ?: break
            assignTallStrip(strip, window.first, window.second, spec)
        }
        // The strip that owns the clock has to stay attached, so it takes over a window when it
        // would otherwise be left without one.
        val driver = stripList.firstOrNull()
        if (driver != null && driver.index < 0 && needed.isNotEmpty()) {
            val window = needed.last()
            val holder = stripList.firstOrNull { it.index == window.first && it.column == window.second && it !== driver }
            if (holder != null) {
                holder.index = -1
                holder.ready = false
                holder.coverView.visibility = INVISIBLE
                detachStrip(holder)
                assignTallStrip(driver, window.first, window.second, spec)
            }
        }
        for (strip in stripList) {
            val assignedToWindow = strip.index >= 0
            val visibility = if (assignedToWindow) VISIBLE else GONE
            if (strip.textureView.visibility != visibility) {
                strip.textureView.visibility = visibility
            }
            if (!assignedToWindow) {
                strip.coverView.visibility = INVISIBLE
                detachStrip(strip)
            }
        }
    }

    private fun assignTallStrip(strip: PAGXStrip, row: Int, column: Int, spec: PAGXSpec) {
        val top = row * tallStripHeight
        val left = column * tallColumnWidth
        val stripHeight = max(1, min(tallStripHeight, height - top))
        val stripWidth = max(1, min(tallColumnWidth, width - left))
        strip.index = row
        strip.column = column
        strip.ready = false
        strip.offsetX = -left.toFloat()
        strip.offsetY = -top.toFloat()
        placeTallStrip(strip.textureView, left, top, stripWidth, stripHeight)
        placeTallStrip(strip.coverView, left, top, stripWidth, stripHeight)
        val cover = strip.coverView as PAGXFallbackCoverView
        cover.contentTop = top
        cover.contentLeft = left
        cover.pointScale = if (spec.size.width > 0) width.toFloat() / spec.size.width else 1f
        cover.visibility = VISIBLE
        cover.invalidate()
        val target = strip.target
        if (target != null) {
            target.setDrawListener(Runnable { onStripDrawn(strip, row, column) })
            target.setDisplay(displayZoom, strip.offsetX, strip.offsetY, RENDER_MODE_DIRECT)
            attachStrip(strip)
        }
    }

    private fun placeTallStrip(view: View, left: Int, top: Int, width: Int, height: Int) {
        view.measure(
            View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
        )
        view.layout(left, top, left + width, top + height)
    }

    private fun onStripDrawn(strip: PAGXStrip, index: Int, column: Int) {
        if (strip.index != index || strip.column != column) {
            return
        }
        strip.ready = true
        strip.coverView.visibility = INVISIBLE
    }

    private fun attachStrip(strip: PAGXStrip) {
        val target = strip.target ?: return
        if (strip.attached || strip.index < 0) {
            return
        }
        if (!windowVisible || !aggregatedVisible || !isAttachedToWindow) {
            return
        }
        val texture = strip.textureView.surfaceTexture ?: return
        val stripWidth = strip.textureView.width
        val stripSize = strip.textureView.height
        if (stripWidth <= 0 || stripSize <= 0) {
            return
        }
        strip.attached = true
        target.attachSurfaceTexture(texture, stripWidth, stripSize)
    }

    private fun detachStrip(strip: PAGXStrip) {
        if (!strip.attached) {
            return
        }
        strip.attached = false
        strip.target?.detachSurface()
    }

    private fun loadScene(spec: PAGXSpec) {
        val generation = loadGeneration
        loader.execute {
            val loaded = readScene(spec)
            mainHandler.post {
                if (generation != loadGeneration || this.spec !== spec) {
                    loaded?.release()
                    return@post
                }
                if (loaded == null) {
                    degraded = true
                    showFallback()
                    notifyError(PAGXError.LOAD_FAILED, "Failed to load " + spec.asset)
                    invalidateAccessibility()
                    return@post
                }
                onSceneLoaded(loaded)
            }
        }
    }

    private fun readScene(spec: PAGXSpec): PAGXScene? {
        return PAGXScene.loadAsset(context.assets, spec.asset)
    }

    private fun onSceneLoaded(scene: PAGXScene) {
        this.scene = scene
        sceneLoaded = true
        val viewModel = scene.viewModel()
        if (viewModel != null) {
            for ((name, pending) in pendingValues) {
                applyValue(viewModel, name, pending.type, pending.value)
            }
        }
        applyTheme()
        if (scrollView != null || tallMode) {
            createStripTargets(scene)
        } else {
            createSingleTarget(scene)
        }
        resolveSlotRects()
        invalidateAccessibility()
        val driver = driverTarget()
        val freezeProgress = testFreezeProgress
        if (freezeProgress != null) {
            driver?.setPlaying(false)
            driver?.setProgress(freezeProgress)
        } else {
            val restoreProgress = pendingRestoreProgress
            val restorePlaying = pendingRestorePlaying
            pendingRestoreProgress = null
            pendingRestorePlaying = null
            if (restoreProgress != null) {
                // The host does not write the timeline state again, so the saved one is applied.
                playbackRequested = restorePlaying
                playbackProgress = restoreProgress
                driver?.setPlaying(restorePlaying ?: false)
                driver?.setProgress(restoreProgress)
            } else {
                // The render target starts playing on its own when the asset declares a default
                // timeline; only an explicit play() or pause() overrides that.
                playbackRequested?.let { driver?.setPlaying(it) }
                driver?.setProgress(playbackProgress)
            }
        }
        requestLayout()
        updateStrips()
        updateTallStrips()
        updateVisibility()
    }

    private fun createSingleTarget(scene: PAGXScene) {
        val created = PAGXRenderTarget(scene)
        target = created
        created.setFirstFrameListener(Runnable {
            onFirstFrame()
        })
        created.setDrawListener(Runnable {
            onSurfaceDrawn()
        })
    }

    /**
     * Creates one render target per strip. The first strip owns the clock of the scene and drives
     * the frames; the others follow those frames and draw the same content into their own windows.
     */
    private fun createStripTargets(scene: PAGXScene) {
        for ((index, strip) in stripList.withIndex()) {
            val created = PAGXRenderTarget(scene)
            strip.target = created
            created.setFirstFrameListener(Runnable {
                onFirstFrame()
            })
            if (index != 0) {
                created.setAdvancesScene(false)
            }
        }
        // Every strip is assigned again now that its target exists, so it shows the fallback image
        // until it has been drawn.
        for (strip in stripList) {
            strip.index = -1
            strip.ready = false
            strip.coverView.visibility = INVISIBLE
        }
    }

    private fun attachTarget() {
        if (scrollView != null || tallMode) {
            for (strip in stripList) {
                attachStrip(strip)
            }
            return
        }
        val target = this.target ?: return
        if (attached) {
            return
        }
        if (!windowVisible || !aggregatedVisible || !isAttachedToWindow) {
            return
        }
        val texture = textureView.surfaceTexture ?: return
        val width = textureView.width
        val height = textureView.height
        if (width <= 0 || height <= 0) {
            return
        }
        attached = true
        if (firstFrameDelivered) {
            // The surface had to be rebuilt after the first frame was delivered, so the fallback
            // image covers the new surface until it has been drawn.
            showFallback()
            awaitingRedraw = true
        }
        target.attachSurfaceTexture(texture, width, height)
        updateDisplay()
    }

    private fun detachTarget() {
        if (scrollView != null || tallMode) {
            for (strip in stripList) {
                detachStrip(strip)
            }
            return
        }
        if (!attached) {
            return
        }
        attached = false
        target?.detachSurface()
    }

    private fun updateDisplay() {
        val spec = this.spec ?: return
        if (spec.size.width <= 0 || width <= 0) {
            return
        }
        val density = resources.displayMetrics.density
        val scale = width.toFloat() / density / spec.size.width
        val zoom = scale * density
        val zoomChanged = zoom != displayZoom
        displayZoom = zoom
        displayOffsetX = 0f
        displayOffsetY = 0f
        if (scrollView != null || tallMode) {
            if (!zoomChanged) {
                return
            }
            // The strips are rebuilt at the new zoom, so they show the fallback image until they
            // have been drawn again.
            for (strip in stripList) {
                if (strip.index < 0) {
                    continue
                }
                strip.ready = false
                strip.coverView.visibility = VISIBLE
                strip.target?.setDisplay(displayZoom, strip.offsetX, strip.offsetY, RENDER_MODE_DIRECT)
            }
            return
        }
        target?.setDisplay(displayZoom, displayOffsetX, displayOffsetY, RENDER_MODE_PARTIAL)
    }

    private fun releaseLoadedScene() {
        attached = false
        dropRetainedSurface()?.release()
        for (strip in stripList) {
            strip.target?.release()
            strip.target = null
            strip.attached = false
            strip.ready = false
            strip.index = -1
            strip.column = 0
            strip.offsetX = 0f
            strip.offsetY = 0f
            strip.coverView.visibility = INVISIBLE
        }
        target?.release()
        target = null
        scene?.release()
        scene = null
        sceneLoaded = false
        displayZoom = 1f
        displayOffsetX = 0f
        displayOffsetY = 0f
        resolvedSlotRects.clear()
        warnedSlots.clear()
        assignedStripHeight = 0
        pendingDesignTop = null
    }

    private fun onFirstFrame() {
        if (firstFrameDelivered) {
            return
        }
        firstFrameDelivered = true
        awaitingRedraw = false
        hideFallback()
        invalidateAccessibility()
        firstFrameListener?.invoke()
    }

    /**
     * Hides the fallback image once a surface that had to be rebuilt has been drawn again.
     */
    private fun onSurfaceDrawn() {
        if (!awaitingRedraw) {
            return
        }
        awaitingRedraw = false
        hideFallback()
    }

    private fun notifyError(code: Int, message: String) {
        Log.e(TAG, message)
        errorListener?.invoke(code, message)
    }

    private fun applyValue(viewModel: PAGXViewModel, name: String, type: Int, value: Any?): Boolean {
        val declaredType = viewModel.propertyType(name)
        if (declaredType != type) {
            val message = "Field " + name + " has type " + declaredType + ", not " + type + "."
            if (isDebuggable()) {
                throw IllegalArgumentException(message)
            }
            Log.w(TAG, message)
            return false
        }
        return when (type) {
            PAGXViewModel.TYPE_STRING -> viewModel.setString(name, value as String?)
            PAGXViewModel.TYPE_NUMBER -> {
                if (value == null) {
                    viewModel.reset(name)
                } else {
                    viewModel.setNumber(name, value as Double)
                }
            }
            PAGXViewModel.TYPE_BOOLEAN -> {
                if (value == null) {
                    viewModel.reset(name)
                } else {
                    viewModel.setBoolean(name, value as Boolean)
                }
            }
            PAGXViewModel.TYPE_COLOR -> {
                if (value == null) {
                    viewModel.reset(name)
                } else {
                    viewModel.setColor(name, value as Int)
                }
            }
            PAGXViewModel.TYPE_IMAGE -> viewModel.setImage(name, value as PAGXImage?)
            else -> false
        }
    }

    private fun applyTheme() {
        val spec = this.spec ?: return
        if (spec.themeFields.isEmpty()) {
            return
        }
        val viewModel = scene?.viewModel() ?: return
        val current = theme ?: PAGXTheme.viewProvider?.invoke(context)
        for ((field, token) in spec.themeFields) {
            if (explicitFields.contains(field)) {
                continue
            }
            val color = current?.colors?.get(token)
            if (color != null) {
                viewModel.setColor(field, color)
            } else {
                if (isDebuggable() && warnedThemeTokens.add(token)) {
                    Log.w(TAG, "The theme has no color for the token $token of the field $field.")
                }
                viewModel.reset(field)
            }
        }
    }

    private fun isDebuggable(): Boolean {
        return (context.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0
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
