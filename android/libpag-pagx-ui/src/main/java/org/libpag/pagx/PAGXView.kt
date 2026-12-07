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
import android.graphics.Rect
import android.graphics.RectF
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.AttributeSet
import android.util.Log
import android.view.MotionEvent
import android.view.TextureView
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.widget.Button
import android.widget.ImageView
import androidx.core.view.ViewCompat
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat
import androidx.customview.widget.ExploreByTouchHelper
import java.io.IOException
import java.util.concurrent.Executors
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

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
        private const val HOTSPOT_ID_PREFIX = "hs_"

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
    internal val textureView = TextureView(context)
    private val accessibilityHost = View(context)
    private val accessibilityHelper = HotspotAccessibilityHelper(accessibilityHost)
    private val slotViews = HashMap<String, View>()
    private val resolvedSlotRects = HashMap<String, RectF>()
    private val warnedSlots = HashSet<String>()
    private val pendingValues = LinkedHashMap<String, PendingValue>()
    private val explicitFields = HashSet<String>()
    private val hotspotLabels = HashMap<String, String>()
    private var hotspotEntries: List<HotspotEntry> = emptyList()

    private var spec: PAGXSpec? = null
    private var scene: PAGXScene? = null
    private var target: PAGXRenderTarget? = null
    private var loadGeneration = 0
    private var degraded = false
    private var sceneLoaded = false
    private var attached = false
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
        get() = 0

    /**
     * Default-timeline progress, from 0 to 1.
     */
    var progress: Double
        get() = playbackProgress
        set(value) {
            playbackProgress = value
            target?.setProgress(value)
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
     * Sets the island to display. Loading happens in the background; the first-frame image stays
     * visible until the scene has been drawn.
     */
    fun setSpec(spec: PAGXSpec) {
        if (this.spec === spec) {
            return
        }
        this.spec = spec
        loadGeneration++
        releaseLoadedScene()
        firstFrameDelivered = false
        degraded = false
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
        val previous = slotViews.remove(name)
        if (previous != null) {
            removeView(previous)
        }
        if (view != null) {
            slotViews[name] = view
            addView(view)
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
        target?.setPlaying(true)
    }

    /**
     * Pauses the default timeline.
     */
    fun pause() {
        playbackRequested = false
        target?.setPlaying(false)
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
        val height = if (full && spec != null && spec.size.width > 0) {
            max(1, (spec.size.height * width / spec.size.width).roundToInt())
        } else {
            max(1, this.height)
        }
        val bitmap = target?.snapshot(width, height)
            ?: Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        drawSlots(bitmap)
        return bitmap
    }

    /**
     * Scrolls a scroll island to the given content offset, in pixels.
     */
    fun scrollContentTo(y: Int, animated: Boolean = false) {
    }

    /**
     * Called with the content offset of a scroll island whenever it scrolls.
     */
    fun setOnContentScrollListener(listener: ((y: Int) -> Unit)?) {
    }

    /**
     * Sets the blank space above and below the content of a scroll island, in pixels.
     */
    fun setContentInsets(top: Int, bottom: Int) {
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
        val height = when (heightMode) {
            View.MeasureSpec.EXACTLY -> {
                if (spec != null && spec.scroll == PAGXScroll.NONE && contentHeight > heightSize) {
                    Log.w(TAG, "The view is shorter than the scaled island content.")
                }
                heightSize
            }
            View.MeasureSpec.AT_MOST -> min(contentHeight, heightSize)
            else -> contentHeight
        }
        setMeasuredDimension(width, height)
        measureChild(textureView, View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY))
        measureChild(accessibilityHost, View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY))
        if (spec != null && spec.size.width > 0) {
            val pointScale = width / spec.size.width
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

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        val width = right - left
        val height = bottom - top
        textureView.layout(0, 0, width, height)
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
        attachTarget()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (target != null && textureView.isAvailable && w > 0 && h > 0) {
            target?.resize(w, h)
        }
        attachTarget()
        updateDisplay()
        invalidateAccessibility()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        applyTheme()
        updateVisibility()
    }

    override fun onDetachedFromWindow() {
        detachTarget()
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
        } else {
            detachTarget()
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration?) {
        super.onConfigurationChanged(newConfig)
        applyTheme()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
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
        return target?.hitTestHotspot(x, y)?.id()
    }

    private fun hitTestDeclared(x: Float, y: Float): String? {
        val spec = this.spec ?: return null
        if (spec.size.width <= 0) {
            return null
        }
        val pointScale = width / spec.size.width
        for (index in spec.hotspots.indices.reversed()) {
            val declared = spec.hotspots[index]
            if (x >= declared.x * pointScale && x <= (declared.x + declared.width) * pointScale &&
                y >= declared.y * pointScale && y <= (declared.y + declared.height) * pointScale
            ) {
                return declared.id
            }
        }
        return null
    }

    private fun isInsideSlot(x: Float, y: Float): Boolean {
        for (view in slotViews.values) {
            if (view.visibility != VISIBLE || view.width <= 0 || view.height <= 0) {
                continue
            }
            if (x >= view.left && x <= view.right && y >= view.top && y <= view.bottom) {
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
        val target = this.target ?: return
        if (spec.slots.isEmpty()) {
            return
        }
        val layers = scene.layersByRole(PAGXRoleLayer.SLOT)
        for (declared in spec.slots) {
            val layer = layers.firstOrNull { it.id() == declared.id } ?: continue
            val bounds = target.globalLayoutBounds(layer) ?: continue
            if (bounds.width() <= 0f || bounds.height() <= 0f) {
                continue
            }
            resolvedSlotRects[declared.name] = RectF(
                (bounds.left - displayOffsetX) / displayZoom,
                (bounds.top - displayOffsetY) / displayZoom,
                (bounds.right - displayOffsetX) / displayZoom,
                (bounds.bottom - displayOffsetY) / displayZoom
            )
        }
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
            val target = this.target
            if (scene != null && target != null && sceneLoaded) {
                for (layer in scene.layersByRole(PAGXRoleLayer.HOTSPOT)) {
                    if (!target.isLayerVisible(layer)) {
                        continue
                    }
                    val bounds = target.globalLayoutBounds(layer) ?: continue
                    if (bounds.width() <= 0f || bounds.height() <= 0f) {
                        continue
                    }
                    val id = layer.id()
                    val island = RectF(
                        (bounds.left - displayOffsetX) / displayZoom,
                        (bounds.top - displayOffsetY) / displayZoom,
                        (bounds.right - displayOffsetX) / displayZoom,
                        (bounds.bottom - displayOffsetY) / displayZoom
                    )
                    val declared = spec.hotspots.firstOrNull { it.id == id }
                    entries.add(
                        HotspotEntry(
                            id,
                            island.toViewRect(pointScale),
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
        for (view in fallbackViews) {
            removeView(view)
        }
        fallbackViews.clear()
        for (slice in spec.fallback) {
            val imageView = ImageView(context)
            imageView.scaleType = ImageView.ScaleType.FIT_XY
            try {
                context.assets.open(slice.path).use { stream ->
                    imageView.setImageBitmap(BitmapFactory.decodeStream(stream))
                }
            } catch (e: IOException) {
                Log.w(TAG, "Missing fallback image: " + slice.path)
            }
            addView(imageView, fallbackViews.size)
            fallbackViews.add(imageView)
        }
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
        return try {
            context.assets.open(spec.asset).use { stream ->
                PAGXScene.loadBytes(stream.readBytes())
            }
        } catch (e: IOException) {
            null
        }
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
        val created = PAGXRenderTarget(scene)
        target = created
        created.setFirstFrameListener(Runnable {
            onFirstFrame()
        })
        resolveSlotRects()
        invalidateAccessibility()
        val freezeProgress = testFreezeProgress
        if (freezeProgress != null) {
            created.setPlaying(false)
            created.setProgress(freezeProgress)
        } else {
            // The render target starts playing on its own when the asset declares a default
            // timeline; only an explicit play() or pause() overrides that.
            playbackRequested?.let { created.setPlaying(it) }
            created.setProgress(playbackProgress)
        }
        requestLayout()
        updateVisibility()
    }

    private fun attachTarget() {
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
        target.attachSurfaceTexture(texture, width, height)
        updateDisplay()
    }

    private fun detachTarget() {
        if (!attached) {
            return
        }
        attached = false
        target?.detachSurface()
    }

    private fun updateDisplay() {
        val target = this.target ?: return
        val spec = this.spec ?: return
        if (spec.size.width <= 0 || width <= 0) {
            return
        }
        val density = resources.displayMetrics.density
        val scale = width.toFloat() / density / spec.size.width
        displayZoom = scale * density
        displayOffsetX = 0f
        displayOffsetY = 0f
        target.setDisplay(displayZoom, displayOffsetX, displayOffsetY, RENDER_MODE_PARTIAL)
    }

    private fun releaseLoadedScene() {
        attached = false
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
    }

    private fun onFirstFrame() {
        if (firstFrameDelivered) {
            return
        }
        firstFrameDelivered = true
        hideFallback()
        invalidateAccessibility()
        firstFrameListener?.invoke()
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
                viewModel.reset(field)
            }
        }
    }

    private fun isDebuggable(): Boolean {
        return (context.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0
    }

    private fun drawSlots(bitmap: Bitmap) {
        if (slotViews.isEmpty()) {
            return
        }
        val canvas = Canvas(bitmap)
        for (view in slotViews.values) {
            if (view.visibility != VISIBLE) {
                continue
            }
            val save = canvas.save()
            canvas.translate(view.left.toFloat(), view.top.toFloat())
            view.draw(canvas)
            canvas.restoreToCount(save)
        }
    }
}
