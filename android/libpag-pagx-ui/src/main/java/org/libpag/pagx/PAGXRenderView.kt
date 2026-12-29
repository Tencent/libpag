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

import android.content.ComponentCallbacks2
import android.content.Context
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.os.Handler
import android.os.Looper
import android.util.AttributeSet
import android.util.Log
import android.view.TextureView
import android.view.View
import android.view.ViewGroup
import android.view.ViewTreeObserver
import android.widget.ImageView
import androidx.annotation.RestrictTo
import java.io.IOException
import java.util.Collections
import java.util.WeakHashMap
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
@RestrictTo(RestrictTo.Scope.LIBRARY_GROUP)
class PAGXStrip(val textureView: TextureView, val coverView: View) {
    var index: Int = -1
    var column: Int = 0
    var ready: Boolean = false
    var attached: Boolean = false
    // Set while the strip gave up its render surface under memory pressure and waits for its
    // window to become visible again.
    var released: Boolean = false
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
 * One visible hotspot of an island, in the coordinates of the render view.
 */
@RestrictTo(RestrictTo.Scope.LIBRARY_GROUP)
class HotspotEntry(val id: String, val rect: Rect, val label: String)

/**
 * Renders one PAGX island: it loads the .pag asset in the background, keeps the first-frame image
 * visible until the scene has been drawn, writes ViewModel values, switches colors with the host
 * theme, resolves the slot and hotspot rectangles and drives the default timeline.
 *
 * The view owns no render surface of its own. It creates the [textureView] of a static island, the
 * [strips] of a scroll island or of an island that is taller than two window heights and the
 * [fallbackViews] of the first-frame image, and the host decides which container holds them and
 * where they are placed. A host that shows a scroll island reports the content offset and the
 * height of one window with [updateStrips]; a host that shows an island taller than two window
 * heights reports the visible part with [setTallVisibleRange].
 */
@RestrictTo(RestrictTo.Scope.LIBRARY_GROUP)
open class PAGXRenderView : ViewGroup {

    constructor(context: Context) : super(context)

    constructor(context: Context, attrs: AttributeSet?) : super(context, attrs)

    companion object {
        private const val TAG = "PAGXView"
        private const val RENDER_MODE_PARTIAL = 1
        private const val RENDER_MODE_DIRECT = 0
        private const val HOTSPOT_ID_PREFIX = "hs_"
        private const val STRIP_COUNT = 3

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

        /**
         * Makes the first frame of every view loaded afterwards take the given number of
         * milliseconds to draw. Zero draws at the usual speed. Only for verification.
         */
        @JvmStatic
        var testFirstFrameDelay: Long
            get() = PAGXRenderTarget.testFirstFrameDelay()
            set(value) {
                PAGXRenderTarget.setTestFirstFrameDelay(value)
            }

        private val loader = Executors.newSingleThreadExecutor()
        private val mainHandler = Handler(Looper.getMainLooper())
        private var maxTextureSize = 0

        // The views that can release render surfaces, so that a memory warning reaches all of them.
        private val liveViews = Collections.newSetFromMap(WeakHashMap<PAGXRenderView, Boolean>())
        private var memoryCallbacksRegistered = false

        private val memoryCallbacks = object : ComponentCallbacks2 {
            override fun onTrimMemory(level: Int) {
                dispatchMemoryWarning()
            }

            override fun onConfigurationChanged(newConfig: Configuration) {
            }

            override fun onLowMemory() {
                dispatchMemoryWarning()
            }
        }

        private fun trackView(view: PAGXRenderView) {
            synchronized(liveViews) {
                liveViews.add(view)
                if (!memoryCallbacksRegistered) {
                    memoryCallbacksRegistered = true
                    view.context.applicationContext.registerComponentCallbacks(memoryCallbacks)
                }
            }
        }

        /**
         * Releases what every live view can rebuild: the render surfaces that are not visible and
         * the cached GPU resources. Called when the application is told about memory pressure.
         */
        internal fun dispatchMemoryWarning() {
            val views = synchronized(liveViews) { liveViews.toList() }
            for (view in views) {
                view.trimMemory()
            }
            PAGXRenderTarget.trimMemory()
        }

        private fun maxTextureSize(): Int {
            if (maxTextureSize == 0) {
                maxTextureSize = PAGXRenderTarget.maxTextureSize()
            }
            return maxTextureSize
        }
    }

    private class PendingValue(val type: Int, val value: Any?)

    private val fallbackViewList = ArrayList<ImageView>()
    private val fallbackBitmaps = ArrayList<Bitmap?>()
    private val stripList = ArrayList<PAGXStrip>()
    private val resolvedSlotRects = HashMap<String, RectF>()
    // Whether the layer of a declared slot is visible, keyed by the public slot name.
    private val slotVisibility = HashMap<String, Boolean>()
    private val warnedSlots = HashSet<String>()
    private val warnedThemeTokens = HashSet<String>()
    private val pendingValues = LinkedHashMap<String, PendingValue>()
    private val explicitFields = HashSet<String>()
    private val hotspotLabels = HashMap<String, String>()

    /**
     * The render surface of a static island. The host decides which container holds it.
     */
    val textureView = TextureView(context)

    /**
     * The strips of a scroll island or of an island that is taller than two window heights, or an
     * empty list for other islands. The host decides which container holds them.
     */
    val strips: List<PAGXStrip>
        get() = stripList

    /**
     * The first-frame image slices, in the order of [PAGXSpec.fallback]. The host decides which
     * container holds them.
     */
    val fallbackViews: List<ImageView>
        get() = fallbackViewList

    /**
     * The rectangles of the declared slots in island design pixels, falling back to the declared
     * rectangle while the scene is not loaded or has no layer for the slot.
     */
    val slotRects: Map<String, RectF>
        get() {
            val spec = this.spec ?: return emptyMap()
            val rects = LinkedHashMap<String, RectF>()
            for (declared in spec.slots) {
                val rect = slotRect(declared.name) ?: continue
                rects[declared.name] = rect
            }
            return rects
        }

    protected var tallMode: Boolean = false
    private var loadedSpec: PAGXSpec? = null

    /**
     * The island the view displays.
     */
    protected val spec: PAGXSpec?
        get() = loadedSpec
    private var scene: PAGXScene? = null
    private var target: PAGXRenderTarget? = null
    // The surface the host keeps while the view is out of the window, so that a list can hand it
    // back with setSurfaceTexture when it reuses the item view.
    private var retainedTexture: SurfaceTexture? = null
    // Set once a kept surface was handed back to the texture view, until the view is visible again
    // or leaves the window. The platform dispatches onWindowVisibilityChanged and
    // onVisibilityAggregated only after onAttachedToWindow, so the visibility passes that run
    // while the view comes back still read the flags of the window it just left and would release
    // the surface that was just restored.
    private var restoredSurface = false
    private var loadGeneration = 0
    private var degraded = false
    private var sceneLoaded = false
    private var attached = false
    private var hasScrollStrips = false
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
    // The timeline state saved by the host, applied once the scene has been loaded.
    private var pendingRestoreProgress: Double? = null
    private var pendingRestorePlaying: Boolean? = null
    // A static island that is taller than two window heights is drawn with strips of the window
    // height, so the visible part and the height of the window are reported by the host.
    private var tallStripHeight = 0
    private var tallColumnCount = 1
    private var tallColumnWidth = 0
    private var tallVisibleTop = 0
    private var tallVisibleBottom = 0
    private var tallScrollDirection = 0
    private var lastTallVisibleTop = 0
    private var tallRootHeight = 0
    // The height the scroll strips were assigned for. A new height moves every window, so all of
    // them are recycled and covered by the fallback image until they have been drawn again.
    private var assignedStripHeight = 0
    // The content offset, the window height and the direction the host last reported for a scroll
    // island.
    private var scrollContentTop = 0
    private var scrollViewportHeight = 0
    private var scrollDirection = 0
    private var hotspotEntries: List<HotspotEntry> = emptyList()

    private var firstFrameListener: (() -> Unit)? = null
    private var errorListener: ((code: Int, message: String) -> Unit)? = null
    // The last degrading error, so that a listener attached after it was delivered is called at
    // once. Zero while no degrading error was delivered.
    private var lastDegradingErrorCode = 0
    private var lastDegradingErrorMessage = ""
    private var playbackEndListener: (() -> Unit)? = null
    private var hotspotListener: ((id: String) -> Unit)? = null
    private var hotspotPressedListener: ((id: String, pressed: Boolean) -> Unit)? = null
    private var slotRectsListener: (() -> Unit)? = null
    private var windowVisible = true
    private var aggregatedVisible = true

    private val preDrawListener = ViewTreeObserver.OnPreDrawListener {
        updateTallVisibleRange()
        updateTallStrips()
        true
    }

    /**
     * Overrides the theme used for theme fields. Null falls back to [PAGXTheme.viewProvider].
     */
    var theme: PAGXTheme? = null
        set(value) {
            field = value
            applyTheme()
        }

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
     * The progress of the default timeline of the first frame the island drew, or -1 when no frame
     * has been drawn yet. Only for verification.
     */
    val testFirstFrameProgress: Double
        get() = driverTarget()?.firstFrameProgress() ?: -1.0

    /**
     * The progress of the default timeline right after the first advance that followed the first
     * frame, or -1 when that advance has not been made yet. Only for verification.
     */
    val testFirstAdvanceProgress: Double
        get() = driverTarget()?.firstAdvanceProgress() ?: -1.0

    /**
     * Zero follows the loop setting of the asset; a positive value overrides it.
     */
    var repeatCount: Int = 0
        set(value) {
            field = value
            driverTarget()?.setRepeatCount(value)
        }

    /**
     * Whether the default timeline starts playing once the asset has loaded. When false the island
     * stays on its first frame until [play] is called. The value is read when the asset finishes
     * loading, so a change only affects the next load; a [play] or [pause] made before that wins.
     */
    var autoPlay: Boolean = true

    /**
     * Whether the host keeps a render surface while the view is out of the window.
     */
    protected val hasRetainedSurface: Boolean
        get() = retainedTexture != null

    /**
     * The render target of a static island.
     */
    protected val renderTarget: PAGXRenderTarget?
        get() = target

    /**
     * The visible hotspots of the island, in the coordinates of the view.
     */
    protected val hotspots: List<HotspotEntry>
        get() = hotspotEntries

    /**
     * The content offset that sits at the top of the view, in pixels. Zero until the host reports
     * one with [updateStrips].
     */
    protected open val contentTop: Int
        get() = scrollContentTop

    /**
     * The height of one window of a scroll island, in pixels. Zero until the host reports one with
     * [updateStrips].
     */
    protected open val viewportHeight: Int
        get() = scrollViewportHeight

    init {
        textureView.isOpaque = false
        textureView.layoutParams = ViewGroup.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT
        )
        textureView.surfaceTextureListener = object : TextureView.SurfaceTextureListener {
            override fun onSurfaceTextureAvailable(texture: SurfaceTexture, width: Int, height: Int) {
                attachTarget()
            }

            override fun onSurfaceTextureSizeChanged(texture: SurfaceTexture, width: Int, height: Int) {
                attachTarget()
                target?.resize(width, height)
                updateDisplay()
            }

            override fun onSurfaceTextureDestroyed(texture: SurfaceTexture): Boolean {
                if (retainSurface(texture)) {
                    return false
                }
                detachTarget()
                return true
            }

            override fun onSurfaceTextureUpdated(texture: SurfaceTexture) {
            }
        }
    }

    /**
     * Sets the island to display. Loading happens in the background; the first-frame image stays
     * visible until the scene has been drawn.
     */
    fun setSpec(spec: PAGXSpec) {
        if (this.spec == spec) {
            return
        }
        loadedSpec = spec
        loadGeneration++
        releaseLoadedScene()
        firstFrameDelivered = false
        degraded = false
        lastDegradingErrorCode = 0
        lastDegradingErrorMessage = ""
        setupStructure(spec)
        buildFallback(spec)

        val unsupported = spec.requires - supportedFeatures
        if (unsupported.isNotEmpty()) {
            degrade(
                PAGXError.UNSUPPORTED_FEATURE,
                "Unsupported features: " + unsupported.joinToString(", ")
            )
            requestLayout()
            return
        }
        loadScene(spec)
        invalidateAccessibility()
        requestLayout()
    }

    /**
     * Sets a typed ViewModel value. A null value restores the value declared by the asset. Values
     * set before the scene is loaded are applied once loading finishes. A theme never writes a
     * field the host wrote, including with a null value.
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
     * Called when the first frame has been drawn and the fallback image has been hidden. A listener
     * attached after the first frame was delivered is called at once.
     */
    fun setOnFirstFrameListener(listener: (() -> Unit)?) {
        firstFrameListener = listener
        if (listener != null && firstFrameDelivered) {
            mainHandler.post { listener.invoke() }
        }
    }

    /**
     * Called when the island cannot be displayed or a required font is missing. A listener attached
     * after a degrading error was delivered is called at once.
     */
    fun setOnErrorListener(listener: ((code: Int, message: String) -> Unit)?) {
        errorListener = listener
        val code = lastDegradingErrorCode
        if (listener != null && code != 0) {
            val message = lastDegradingErrorMessage
            mainHandler.post { listener.invoke(code, message) }
        }
    }

    /**
     * Called when a non-looping default timeline reaches its end.
     */
    fun setOnPlaybackEndListener(listener: (() -> Unit)?) {
        playbackEndListener = listener
    }

    /**
     * Called when the rectangles of the slots change, so that a host can place its slot views
     * again.
     */
    fun setOnSlotRectsChangedListener(listener: (() -> Unit)?) {
        slotRectsListener = listener
    }

    /**
     * Assigns the strips of a scroll island to the windows of the content. [contentTop] is the
     * content offset that sits at the top of the visible area and [viewportHeight] is the height
     * of one window, both in pixels.
     */
    fun updateStrips(contentTop: Int, viewportHeight: Int) {
        scrollContentTop = contentTop
        scrollViewportHeight = viewportHeight
        val spec = this.spec ?: return
        if (!hasScrollStrips) {
            return
        }
        if (spec.size.width <= 0 || width <= 0 || viewportHeight <= 0) {
            return
        }
        updateDisplay()
        val pointScale = width / spec.size.width
        val contentHeight = max(1, (spec.size.height * pointScale).roundToInt())
        val stripHeight = viewportHeight
        val stripCount = (contentHeight + stripHeight - 1) / stripHeight
        val visibleTop = max(0, contentTop)
        val visibleBottom = min(contentHeight, contentTop + stripHeight)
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
        // A strip that gave up its render surface under memory pressure gets it back once its
        // window is visible again.
        for (strip in stripList) {
            if (strip.released && strip.index in first..last) {
                strip.released = false
                strip.ready = false
                strip.coverView.visibility = VISIBLE
                attachStrip(strip)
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
            requestStripLayout()
        }
    }

    /**
     * Reports the direction the content of a scroll island moves in, so that the strip next to the
     * visible windows is kept alive in that direction.
     */
    fun setScrollDirection(direction: Int) {
        scrollDirection = direction
    }

    /**
     * Reports the part of an island that is taller than two window heights which is inside the
     * window, in the coordinates of the view, and the height of the window. Both are in pixels.
     */
    fun setTallVisibleRange(top: Int, bottom: Int, rootHeight: Int) {
        tallRootHeight = rootHeight
        applyTallMode(width, height)
        trackTallVisibleRange(top, bottom)
        updateTallStrips()
    }

    /**
     * Returns the id of the hotspot under the point, in the coordinates of the view, or null when
     * no hotspot lies under it.
     */
    fun hitTest(x: Float, y: Float): String? {
        if (isInsideSlot(x, y)) {
            return null
        }
        if (degraded) {
            return hitTestDeclared(x, y)
        }
        if (hasScrollStrips) {
            return hitTestStrip(x, y)
        }
        if (tallMode) {
            return hitTestTallStrip(x, y)
        }
        return target?.hitTestHotspot(x, y)?.id()
    }

    /**
     * Called for every strip the view creates, so that the host can put its views into a container.
     */
    protected open fun onStripCreated(strip: PAGXStrip) {
    }

    /**
     * Called for every strip the view gives up, so that the host can take its views out of their
     * container.
     */
    protected open fun onStripReleased(strip: PAGXStrip) {
    }

    /**
     * Called before the set of strips changes, so that the host can build or tear down the
     * containers it holds them in.
     */
    protected open fun onStructureChanging() {
    }

    /**
     * Called after the set of strips changed, so that the host can adjust what lives next to them.
     */
    protected open fun onStructureChanged() {
    }

    /**
     * Places one view of a strip at the window it was assigned to, in the coordinates of the
     * container that holds the strips.
     */
    protected open fun placeStripView(view: View, left: Int, top: Int, width: Int, height: Int) {
    }

    /**
     * Called when the strips were assigned to other windows and their container needs a layout
     * pass.
     */
    protected open fun requestStripLayout() {
    }

    /**
     * Called when the first-frame image slices were rebuilt, so that the host can put them into a
     * container.
     */
    protected open fun onFallbackViewsChanged() {
    }

    /**
     * Whether a slot view covers the point, so that a tap on it is not reported as a hotspot tap.
     */
    protected open fun isInsideSlot(x: Float, y: Float): Boolean = false

    /**
     * Reads the part of an island that is taller than two window heights which is inside the
     * window, in the coordinates of the view.
     */
    protected open fun updateTallVisibleRange() {
    }

    /**
     * Called when the render surface of a static island was kept while the view was out of the
     * window, so that a host can register it in its pool.
     */
    protected open fun onSurfaceRetained() {
    }

    /**
     * Called when a kept render surface was handed back or given up, so that a host can drop it
     * from its pool.
     */
    protected open fun onSurfaceDropped() {
    }

    /**
     * Called when the view is attached to a window, before the theme and the visibility are
     * applied.
     */
    protected open fun restoreRetainedSurface() {
    }

    /**
     * Called when the visible hotspots changed, so that a host can refresh its accessibility
     * nodes.
     */
    protected open fun onHotspotsChanged() {
    }

    /**
     * Called when the loaded scene was released.
     */
    protected open fun onSceneReleased() {
    }

    /**
     * Assigns the strips of a scroll island again once the scene has been loaded.
     */
    protected open fun refreshStrips() {
        updateStrips(scrollContentTop, scrollViewportHeight)
    }

    /**
     * Renders the island offscreen at the given size and content offset, in pixels.
     */
    protected fun snapshotTarget(width: Int, height: Int, contentTop: Int): Bitmap {
        // A degraded view shows the fallback image on screen, so its snapshot holds the same image
        // and does not render the island offscreen.
        if (degraded) {
            return fallbackSnapshot(width, height, contentTop)
        }
        return driverTarget()?.snapshot(width, height, displayZoom, 0f, -contentTop.toFloat())
            ?: Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    }

    /**
     * Draws the fallback image of a degraded view into a bitmap of the given size, the way the
     * covers of the strips draw it.
     */
    private fun fallbackSnapshot(width: Int, height: Int, contentTop: Int): Bitmap {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val spec = this.spec ?: return bitmap
        if (spec.size.width <= 0) {
            return bitmap
        }
        val canvas = Canvas(bitmap)
        val pointScale = width / spec.size.width
        for (index in spec.fallback.indices) {
            val image = fallbackBitmaps.getOrNull(index) ?: continue
            val slice = spec.fallback[index]
            canvas.drawBitmap(
                image,
                null,
                RectF(
                    slice.x * pointScale,
                    slice.y * pointScale - contentTop,
                    (slice.x + slice.width) * pointScale,
                    (slice.y + slice.height) * pointScale - contentTop
                ),
                null
            )
        }
        return bitmap
    }

    /**
     * Applies the progress and the playing state the host saved for the default timeline.
     */
    protected fun restoreTimeline(progress: Double, playing: Boolean) {
        pendingRestoreProgress = progress
        pendingRestorePlaying = playing
    }

    /**
     * The progress of the default timeline, as the host saves it.
     */
    protected fun timelineProgress(): Double = driverTarget()?.progress() ?: playbackProgress

    /**
     * The playing state of the default timeline, as the host saves it.
     */
    protected fun timelinePlaying(): Boolean = driverTarget()?.isPlaying() ?: (playbackRequested ?: false)

    /**
     * Reports on the UI thread that a playback that does not loop reached its end. Returns whether
     * a listener is set.
     */
    protected fun dispatchPlaybackEnd(): Boolean {
        playbackRequested = false
        val listener = playbackEndListener ?: return false
        if (Looper.myLooper() == Looper.getMainLooper()) {
            listener.invoke()
        } else {
            mainHandler.post { listener.invoke() }
        }
        return true
    }

    /**
     * Reports a hotspot click on the UI thread. Returns whether a listener is set.
     */
    protected fun dispatchHotspotTap(id: String): Boolean {
        val listener = hotspotListener ?: return false
        if (Looper.myLooper() == Looper.getMainLooper()) {
            listener.invoke(id)
        } else {
            mainHandler.post { listener.invoke(id) }
        }
        return true
    }

    /**
     * Reports that a hotspot was pressed or released on the UI thread.
     */
    protected fun dispatchHotspotPressed(id: String, pressed: Boolean) {
        hotspotPressedListener?.invoke(id, pressed)
    }

    /**
     * Recomputes the visible hotspots of the island.
     */
    protected fun refreshHotspots() {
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

    /**
     * Recomputes the visible hotspots and tells the host to refresh its accessibility nodes.
     */
    protected fun invalidateAccessibility() {
        refreshHotspots()
        onHotspotsChanged()
    }

    /**
     * Attaches the render surfaces of the island to their targets.
     */
    protected fun attachTarget() {
        if (degraded) {
            return
        }
        if (hasScrollStrips || tallMode) {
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

    /**
     * Detaches the render surfaces of the island from their targets.
     */
    protected fun detachTarget() {
        if (hasScrollStrips || tallMode) {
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

    /**
     * Applies the scale of the island to the render targets.
     */
    protected fun updateDisplay() {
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
        if (hasScrollStrips || tallMode) {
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

    /**
     * Decides whether a static island is too tall for one render surface. An island taller than
     * two window heights, or than the largest texture the GPU supports, is drawn with strips of
     * the window height instead.
     */
    protected fun applyTallMode(width: Int, height: Int) {
        val spec = this.spec
        val limit = maxTextureSize()
        val windowHeight = windowHeight()
        val wantsTall = spec != null && !hasScrollStrips && width > 0 && height > 0 &&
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

    /**
     * Keeps the strips that intersect the visible part of a tall static island alive, plus the next
     * row in the direction of the scroll, and recycles the others into the windows that are
     * missing. A recycled strip is covered by the fallback image until it has been drawn at its
     * new window.
     */
    protected fun updateTallStrips() {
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
        // A strip that gave up its render surface under memory pressure gets it back once its
        // window is visible again.
        for (strip in stripList) {
            if (strip.released && strip.index in first..last) {
                strip.released = false
                strip.ready = false
                strip.coverView.visibility = VISIBLE
                attachStrip(strip)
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

    /**
     * Records the visible part of a tall static island and the direction the content moves in.
     */
    protected fun trackTallVisibleRange(top: Int, bottom: Int) {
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
     * Empties the visible part of a tall static island, so that no strip stays alive.
     */
    protected fun clearTallVisibleRange() {
        tallVisibleTop = 0
        tallVisibleBottom = 0
    }

    /**
     * Whether the layer of the named slot is visible. A slot whose layer is hidden shows no view,
     * so that the island decides what the area looks like.
     */
    protected fun isSlotVisible(name: String): Boolean = slotVisibility[name] ?: true

    /**
     * Called when the visibility of a slot layer changed, so that a host can hide or show the
     * views it placed in the slots.
     */
    protected open fun onSlotVisibilityChanged() {
    }

    /**
     * Called when the application is told about memory pressure, so that a host can release what
     * it keeps for views that are out of the window.
     */
    protected open fun onMemoryTrimmed() {
    }

    /**
     * Releases the render surfaces that are not visible. The surfaces that stay keep drawing, and
     * the strip that owns the clock of the scene keeps its surface so a timeline does not stop.
     */
    internal fun trimMemory() {
        releaseInvisibleStrips()
        onMemoryTrimmed()
    }

    private fun releaseInvisibleStrips() {
        val spec = this.spec ?: return
        val driver = stripList.firstOrNull() ?: return
        if (hasScrollStrips) {
            if (spec.size.width <= 0 || width <= 0 || scrollViewportHeight <= 0) {
                return
            }
            val pointScale = width / spec.size.width
            val contentHeight = max(1, (spec.size.height * pointScale).roundToInt())
            val visibleTop = max(0, scrollContentTop)
            val visibleBottom = min(contentHeight, scrollContentTop + scrollViewportHeight)
            if (visibleBottom <= visibleTop) {
                return
            }
            val first = visibleTop / scrollViewportHeight
            val last = max(first, (visibleBottom - 1) / scrollViewportHeight)
            if (driver.index >= 0 && driver.index !in first..last) {
                val holder = stripList.firstOrNull { it !== driver && it.index in first..last } ?: return
                val holderWindow = holder.index
                val driverWindow = driver.index
                // The strip that owns the clock moves onto a visible window, so that releasing the
                // surfaces of the other windows does not stop a timeline.
                assignStrip(driver, holderWindow, scrollViewportHeight, contentHeight)
                assignStrip(holder, driverWindow, scrollViewportHeight, contentHeight)
                releaseStrip(holder)
            }
            for (strip in stripList) {
                if (strip.index >= 0 && strip.index !in first..last && !strip.released) {
                    releaseStrip(strip)
                }
            }
            return
        }
        if (!tallMode || width <= 0 || height <= 0 || tallStripHeight <= 0) {
            return
        }
        if (tallVisibleBottom <= tallVisibleTop) {
            return
        }
        val rowCount = (height + tallStripHeight - 1) / tallStripHeight
        val first = tallVisibleTop / tallStripHeight
        val last = min(max(first, (tallVisibleBottom - 1) / tallStripHeight), rowCount - 1)
        if (driver.index >= 0 && driver.index !in first..last) {
            val holder = stripList.firstOrNull { it !== driver && it.index in first..last } ?: return
            val holderRow = holder.index
            val holderColumn = holder.column
            val driverRow = driver.index
            val driverColumn = driver.column
            assignTallStrip(driver, holderRow, holderColumn, spec)
            assignTallStrip(holder, driverRow, driverColumn, spec)
            releaseStrip(holder)
        }
        for (strip in stripList) {
            if (strip.index >= 0 && strip.index !in first..last && !strip.released) {
                releaseStrip(strip)
            }
        }
    }

    // Gives up the render surface of a strip while it keeps its window, so that the strip shows the
    // fallback image until its window becomes visible again and it is attached once more.
    private fun releaseStrip(strip: PAGXStrip) {
        strip.released = true
        strip.ready = false
        strip.coverView.visibility = VISIBLE
        detachStrip(strip)
    }

    /**
     * Returns the rectangle of the named slot in island design pixels, or null when the spec
     * declares no slot with that name.
     */
    protected fun slotRect(name: String): RectF? {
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

    /**
     * Keeps the render surface of a static island that leaves the window, so that a list can hand
     * it back when it reuses the item view. The surface stays attached to the render target, which
     * keeps drawing into it, so the picture is still there when the view comes back.
     */
    protected fun retainSurface(texture: SurfaceTexture): Boolean {
        if (target == null || !attached || hasScrollStrips || tallMode || retainedTexture != null) {
            return false
        }
        retainedTexture = texture
        onSurfaceRetained()
        return true
    }

    /**
     * Gives up the surface that was kept while the view was out of the window. The view rebuilds
     * its surface when it comes back and shows the fallback image until that surface has been
     * drawn.
     */
    protected fun releaseRetainedSurface() {
        val texture = dropRetainedSurface() ?: return
        detachTarget()
        texture.release()
        showFallback()
        awaitingRedraw = true
    }

    /**
     * Takes the kept surface out of the view without releasing it, so that a host can hand it back
     * to the texture view.
     */
    protected fun dropRetainedSurface(): SurfaceTexture? {
        val texture = retainedTexture ?: return null
        retainedTexture = null
        onSurfaceDropped()
        return texture
    }

    /**
     * Releases the loaded scene and every render surface the view keeps, so that a host that drops
     * the view for good leaves nothing behind. A scene that is still loading is dropped as well.
     */
    protected fun releaseIsland() {
        loadGeneration++
        loadedSpec = null
        releaseLoadedScene()
        firstFrameDelivered = false
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        trackView(this)
        viewTreeObserver.addOnPreDrawListener(preDrawListener)
        restoredSurface = hasRetainedSurface
        restoreRetainedSurface()
        applyTheme()
        updateVisibility()
    }

    override fun onDetachedFromWindow() {
        viewTreeObserver.removeOnPreDrawListener(preDrawListener)
        pushVisibility(false)
        restoredSurface = false
        if (!hasRetainedSurface) {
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

    override fun onConfigurationChanged(newConfig: Configuration?) {
        super.onConfigurationChanged(newConfig)
        applyTheme()
    }

    /**
     * The render view places none of the views it creates; the host decides where they go.
     */
    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
    }

    /**
     * Builds the strips the island needs. A scroll island gets one strip per window of the visible
     * height; every other island keeps a single render surface.
     */
    private fun setupStructure(spec: PAGXSpec) {
        val wantsScroll = spec.scroll == PAGXScroll.VERTICAL
        if (tallMode) {
            leaveTallMode()
        }
        val needsScrollStrips = wantsScroll && !hasScrollStrips
        if (!wantsScroll && hasScrollStrips) {
            for (strip in stripList) {
                strip.target?.release()
                strip.target = null
            }
            releaseStrips()
            hasScrollStrips = false
        }
        onStructureChanging()
        if (needsScrollStrips) {
            for (index in 0 until STRIP_COUNT) {
                val strip = createStrip(VISIBLE)
                stripList.add(strip)
                onStripCreated(strip)
            }
            hasScrollStrips = true
        }
        textureView.visibility = if (wantsScroll) GONE else VISIBLE
        onStructureChanged()
    }

    private fun createStrip(coverVisibility: Int): PAGXStrip {
        val stripTexture = TextureView(context)
        stripTexture.isOpaque = false
        stripTexture.visibility = GONE
        val cover = PAGXFallbackCoverView(context)
        cover.visibility = coverVisibility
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
        return strip
    }

    private fun releaseStrips() {
        for (strip in stripList) {
            onStripReleased(strip)
        }
        stripList.clear()
    }

    /**
     * Releases the render surface while the view is not visible and rebuilds it when it comes
     * back. The scene and its values stay loaded, and a timeline resumes where it stopped.
     */
    private fun updateVisibility() {
        val visible = windowVisible && aggregatedVisible && isAttachedToWindow
        pushVisibility(visible)
        if (visible) {
            restoredSurface = false
            attachTarget()
        } else if (!hasRetainedSurface && !restoredSurface) {
            detachTarget()
        }
    }

    /**
     * Tells every render target whether the view is visible, so that a memory warning can release
     * the window surfaces of the targets that are not visible.
     */
    private fun pushVisibility(visible: Boolean) {
        target?.setVisible(visible)
        for (strip in stripList) {
            strip.target?.setVisible(visible)
        }
    }

    /**
     * The target that owns the clock of the scene: the single render surface of a non-scrolling
     * island, or the first strip of a scroll island.
     */
    private fun driverTarget(): PAGXRenderTarget? {
        return target ?: stripList.firstOrNull()?.target
    }

    /**
     * The target used for scene queries: the single render surface of a non-scrolling island, or
     * the strip that owns the clock of a scroll island.
     */
    private fun queryTarget(): PAGXRenderTarget? {
        return target ?: stripList.firstOrNull()?.target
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
        val contentY = contentTop + y
        val stripHeight = viewportHeight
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
        val contentY = y + contentTop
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
        slotRectsListener?.invoke()
    }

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
        for (view in fallbackViewList) {
            (view.parent as? ViewGroup)?.removeView(view)
        }
        fallbackViewList.clear()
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
            fallbackViewList.add(imageView)
        }
        applyFallbackToCovers()
        showFallback()
        onFallbackViewsChanged()
    }

    private fun showFallback() {
        for (view in fallbackViewList) {
            view.visibility = VISIBLE
        }
    }

    private fun hideFallback() {
        for (view in fallbackViewList) {
            view.visibility = GONE
        }
    }

    private fun assignStrip(strip: PAGXStrip, index: Int, stripHeight: Int, contentHeight: Int) {
        val top = index * stripHeight
        val stripSize = max(1, min(stripHeight, contentHeight - top))
        strip.index = index
        strip.column = 0
        strip.ready = false
        strip.released = false
        strip.offsetX = 0f
        strip.offsetY = -top.toFloat()
        placeStripView(strip.textureView, 0, top, width, stripSize)
        placeStripView(strip.coverView, 0, top, width, stripSize)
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
        if (tallRootHeight > 0) {
            return tallRootHeight
        }
        val rootHeight = rootView?.height ?: 0
        if (rootHeight > 0) {
            return rootHeight
        }
        return resources.displayMetrics.heightPixels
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
            val strip = createStrip(INVISIBLE)
            stripList.add(strip)
            onStripCreated(strip)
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
        }
        releaseStrips()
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

    private fun assignTallStrip(strip: PAGXStrip, row: Int, column: Int, spec: PAGXSpec) {
        val top = row * tallStripHeight
        val left = column * tallColumnWidth
        val stripHeight = max(1, min(tallStripHeight, height - top))
        val stripWidth = max(1, min(tallColumnWidth, width - left))
        strip.index = row
        strip.column = column
        strip.ready = false
        strip.released = false
        strip.offsetX = -left.toFloat()
        strip.offsetY = -top.toFloat()
        placeStripView(strip.textureView, left, top, stripWidth, stripHeight)
        placeStripView(strip.coverView, left, top, stripWidth, stripHeight)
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

    private fun onStripDrawn(strip: PAGXStrip, index: Int, column: Int) {
        if (strip.index != index || strip.column != column) {
            return
        }
        strip.ready = true
        strip.coverView.visibility = INVISIBLE
    }

    private fun attachStrip(strip: PAGXStrip) {
        val target = strip.target ?: return
        if (degraded || strip.attached || strip.index < 0) {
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
                    degrade(PAGXError.LOAD_FAILED, "Failed to load " + spec.asset)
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
        reportMissingFonts(scene)
        val viewModel = scene.viewModel()
        if (viewModel != null) {
            for ((name, pending) in pendingValues) {
                applyValue(viewModel, name, pending.type, pending.value)
            }
        }
        applyTheme()
        if (hasScrollStrips || tallMode) {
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
                // timeline; an explicit play() or pause(), or autoPlay turned off, overrides that.
                val playing = playbackRequested ?: if (autoPlay) null else false
                playing?.let { driver?.setPlaying(it) }
                driver?.setProgress(playbackProgress)
            }
        }
        requestLayout()
        refreshStrips()
        updateTallStrips()
        updateVisibility()
    }

    private fun createSingleTarget(scene: PAGXScene) {
        val created = PAGXRenderTarget(scene)
        target = created
        if (!created.isCreated()) {
            degrade(PAGXError.LOAD_FAILED, "Failed to create the render target.")
            return
        }
        created.setGPUFailureListener(PAGXRenderTarget.GPUFailureListener {
            degrade(PAGXError.GPU_UNAVAILABLE, "Failed to create the GPU device or the window surface.")
        })
        created.setFirstFrameListener(Runnable {
            onFirstFrame()
        })
        created.setDrawListener(Runnable {
            onSurfaceDrawn()
        })
        created.setPlaybackEndListener(Runnable {
            dispatchPlaybackEnd()
        })
        created.setSlotVisibilityListener(PAGXRenderTarget.SlotVisibilityListener { changes ->
            applySlotVisibility(changes)
        })
        created.setRepeatCount(repeatCount)
        created.setVisible(windowVisible && aggregatedVisible && isAttachedToWindow)
    }

    /**
     * Creates one render target per strip. The first strip owns the clock of the scene and drives
     * the frames; the others follow those frames and draw the same content into their own windows.
     */
    private fun createStripTargets(scene: PAGXScene) {
        for ((index, strip) in stripList.withIndex()) {
            val created = PAGXRenderTarget(scene)
            strip.target = created
            if (!created.isCreated()) {
                degrade(PAGXError.LOAD_FAILED, "Failed to create the render target.")
                return
            }
            created.setGPUFailureListener(PAGXRenderTarget.GPUFailureListener {
                degrade(PAGXError.GPU_UNAVAILABLE, "Failed to create the GPU device or the window surface.")
            })
            created.setFirstFrameListener(Runnable {
                onFirstFrame()
            })
            if (index != 0) {
                created.setAdvancesScene(false)
            } else {
                created.setPlaybackEndListener(Runnable {
                    dispatchPlaybackEnd()
                })
                created.setSlotVisibilityListener(PAGXRenderTarget.SlotVisibilityListener { changes ->
                    applySlotVisibility(changes)
                })
                created.setRepeatCount(repeatCount)
            }
            created.setVisible(windowVisible && aggregatedVisible && isAttachedToWindow)
        }
        // Every strip is assigned again now that its target exists, so it shows the fallback image
        // until it has been drawn.
        for (strip in stripList) {
            strip.index = -1
            strip.ready = false
            strip.coverView.visibility = INVISIBLE
        }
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
        slotVisibility.clear()
        warnedSlots.clear()
        assignedStripHeight = 0
        onSceneReleased()
        onSlotVisibilityChanged()
        slotRectsListener?.invoke()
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
        if (code == PAGXError.LOAD_FAILED || code == PAGXError.UNSUPPORTED_FEATURE ||
            code == PAGXError.GPU_UNAVAILABLE) {
            lastDegradingErrorCode = code
            lastDegradingErrorMessage = message
        }
        errorListener?.invoke(code, message)
    }

    /**
     * Shows the fallback image, stops attaching render surfaces and reports why the island cannot
     * be displayed. A view that is already degraded keeps its first report.
     */
    private fun degrade(code: Int, message: String) {
        if (degraded) {
            return
        }
        degraded = true
        showFallback()
        notifyError(code, message)
        invalidateAccessibility()
    }

    /**
     * Tells the host which fonts the island needs and the process-wide registry does not resolve.
     * The island is still displayed: the shaper covers the text with its fallback fonts.
     */
    private fun reportMissingFonts(scene: PAGXScene) {
        val missing = scene.missingFonts()
        if (missing.isEmpty()) {
            return
        }
        val builder = StringBuilder("The island needs fonts that are not registered:")
        var index = 0
        while (index + 1 < missing.size) {
            builder.append(" ").append(missing[index]).append(" ").append(missing[index + 1]).append(";")
            index += 2
        }
        builder.append(" register them with PAGXFonts.registerSystem(family, style)")
        builder.append(" or PAGXFonts.register(path, ttcIndex, family, style).")
        val message = builder.toString()
        if (isDebuggable()) {
            Log.e(TAG, message)
        }
        errorListener?.invoke(PAGXError.FONT_MISSING, message)
    }

    private fun applySlotVisibility(changes: Array<String>) {
        val spec = this.spec ?: return
        var changed = false
        var index = 0
        while (index + 1 < changes.size) {
            val layerId = changes[index]
            val visible = changes[index + 1] == "1"
            index += 2
            val declared = spec.slots.firstOrNull { it.id == layerId } ?: continue
            if (slotVisibility[declared.name] != visible) {
                slotVisibility[declared.name] = visible
                changed = true
            }
        }
        if (changed) {
            onSlotVisibilityChanged()
        }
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
}
