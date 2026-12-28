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

import android.graphics.RectF
import android.view.ViewGroup
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.Measurable
import androidx.compose.ui.layout.MeasureScope
import androidx.compose.ui.layout.Placeable
import androidx.compose.ui.layout.findRootCoordinates
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.layout.positionInWindow
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import org.libpag.pagx.PAGXKey
import org.libpag.pagx.PAGXScroll
import org.libpag.pagx.PAGXSpec
import org.libpag.pagx.PAGXTheme
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Displays one PAGX island: a .pag asset, its first-frame image and the content placed in its
 * slots. The island scales by the width it is given; a scroll island scrolls inside the component
 * with the platform scroll of the composition.
 *
 * @param spec everything the island needs, see [PAGXSpec]
 * @param values the ViewModel values to write; the lambda runs on every recomposition and only the
 * values that changed are written to the render thread
 * @param onHotspot called on the UI thread when a hotspot is clicked
 * @param onHotspotPressed called when a hotspot is pressed or released
 * @param hotspotLabels accessibility labels that override the ones the asset declares
 * @param playback playback of the default timeline held by the caller
 * @param autoPlay whether the default timeline starts playing once the asset has loaded; when
 * false the island stays on its first frame until [PAGXPlaybackState.play] is called
 * @param scrollState scroll state of a scroll island; a state of the caller links the island with
 * an outer scroll container
 * @param contentPadding blank space above and below the content of a scroll island
 * @param onFirstFrame called when the first frame has been drawn and the fallback image is hidden
 * @param onError called when the island cannot be displayed or a required font is missing
 * @param slots the content of the slots, measured and placed by the component
 */
@Composable
fun PAGXView(
    spec: PAGXSpec,
    modifier: Modifier = Modifier,
    values: PAGXValues.() -> Unit = {},
    onHotspot: (String) -> Unit = {},
    onHotspotPressed: ((String, Boolean) -> Unit)? = null,
    hotspotLabels: Map<String, String> = emptyMap(),
    playback: PAGXPlaybackState? = null,
    autoPlay: Boolean = true,
    scrollState: ScrollState? = null,
    contentPadding: PaddingValues = PaddingValues(0.dp),
    onFirstFrame: () -> Unit = {},
    onError: (Int, String) -> Unit = { _, _ -> },
    slots: PAGXSlotScope.() -> Unit = {}
) {
    val context = LocalContext.current
    val density = LocalDensity.current.density
    val renderView = remember { PAGXComposeRenderView(context) }
    val currentOnFirstFrame by rememberUpdatedState(onFirstFrame)
    val currentOnError by rememberUpdatedState(onError)
    val currentOnHotspot by rememberUpdatedState(onHotspot)
    val currentOnHotspotPressed by rememberUpdatedState(onHotspotPressed)

    DisposableEffect(renderView) {
        renderView.setOnFirstFrameListener { currentOnFirstFrame() }
        renderView.setOnErrorListener { code, message -> currentOnError(code, message) }
        renderView.setOnHotspotListener { id -> currentOnHotspot(id) }
        renderView.setOnHotspotPressedListener { id, pressed ->
            currentOnHotspotPressed?.invoke(id, pressed)
        }
        onDispose {
            renderView.setOnFirstFrameListener(null)
            renderView.setOnErrorListener(null)
            renderView.setOnHotspotListener(null)
            renderView.setOnHotspotPressedListener(null)
        }
    }

    // The asset is loaded again only when the spec changes; a recomposition with the same spec
    // keeps the loaded scene.
    SideEffect {
        renderView.autoPlay = autoPlay
        renderView.setSpec(spec)
    }

    val recorder = remember { PAGXValueRecorder() }
    val previousValues = remember { LinkedHashMap<PAGXKey<*>, Any?>() }
    recorder.clear()
    with(recorder) {
        values()
    }
    SideEffect {
        writeChangedValues(previousValues, recorder.values) { key, value ->
            renderView.setValue(key, value)
        }
        previousValues.clear()
        previousValues.putAll(recorder.values)
    }

    val theme = LocalPAGXTheme.current ?: PAGXTheme.viewProvider?.invoke(context)
    SideEffect {
        renderView.theme = theme
    }

    val previousLabels = remember { HashMap<String, String>() }
    SideEffect {
        for ((id, label) in hotspotLabels) {
            if (previousLabels[id] != label) {
                renderView.setHotspotLabel(id, label)
            }
        }
        previousLabels.clear()
        previousLabels.putAll(hotspotLabels)
    }

    val playbackTarget = remember(renderView) { RenderPlaybackTarget(renderView) }
    DisposableEffect(playback, renderView) {
        playback?.bind(playbackTarget)
        renderView.setOnPlaybackEndListener { playback?.notifyPlaybackEnd() }
        onDispose {
            playback?.bind(null)
            renderView.setOnPlaybackEndListener(null)
        }
    }

    val slotRecorder = remember { PAGXSlotRecorder() }
    slotRecorder.clear()
    with(slotRecorder) {
        slots()
    }
    var slotVersion by remember { mutableIntStateOf(0) }
    DisposableEffect(renderView) {
        renderView.setOnSlotRectsChangedListener { slotVersion++ }
        onDispose {
            renderView.setOnSlotRectsChangedListener(null)
        }
    }
    val slotRects = remember(slotVersion) { renderView.slotRects }

    val content = @Composable {
        AndroidView(
            factory = {
                (renderView.parent as? ViewGroup)?.removeView(renderView)
                renderView
            },
            // A list reuses the node for another item: the island keeps its view and its render
            // surface and only waits for the values of the new item.
            onReset = { },
            onRelease = { view -> view.releaseForComposition() }
        )
        for (slot in slotRecorder.slots) {
            key(slot.name) {
                SlotContainer(slot.content)
            }
        }
    }
    val hitTest = { x: Float, y: Float -> renderView.hitTest(x, y - renderView.hostContentTop) }
    val isScroll = spec.scroll == PAGXScroll.VERTICAL

    if (!isScroll) {
        Layout(
            modifier = modifier
                .onGloballyPositioned { coordinates ->
                    val position = coordinates.positionInWindow()
                    val rootHeight = coordinates.findRootCoordinates().size.height
                    renderView.reportTallVisibleRange(
                        max(0, -position.y.roundToInt()),
                        min(coordinates.size.height, (rootHeight - position.y).roundToInt()),
                        rootHeight
                    )
                }
                .pagxHotspots(hitTest, onHotspot, onHotspotPressed),
            content = content,
            measurePolicy = { measurables, constraints ->
                val width = if (constraints.hasBoundedWidth) {
                    constraints.maxWidth
                } else {
                    max(1, (spec.size.width * density).roundToInt())
                }
                val pointScale = if (spec.size.width > 0f) width / spec.size.width else 0f
                val height = max(0, (spec.size.height * pointScale).roundToInt()).coerceIn(
                    constraints.minHeight,
                    if (constraints.hasBoundedHeight) constraints.maxHeight else Int.MAX_VALUE
                )
                val renderPlaceable = measurables[0].measure(Constraints.fixed(width, height))
                val placedSlots = placeSlots(measurables, slotRecorder, slotRects, pointScale)
                layout(width, height) {
                    renderPlaceable.place(0, 0)
                    for (placed in placedSlots) {
                        placed.placeable.place(placed.left, placed.top)
                    }
                }
            }
        )
        return
    }

    val state = scrollState ?: rememberScrollState()
    // Pointer coordinates are relative to the scrolled layout, which includes the content
    // padding, while the render component expects the coordinates of the viewport.
    val scrollHitTest = { x: Float, y: Float -> renderView.hitTest(x, y - state.value) }
    var viewportHeight by remember { mutableIntStateOf(0) }
    var contentWidth by remember { mutableIntStateOf(0) }
    val paddingTop = with(LocalDensity.current) { contentPadding.calculateTopPadding().roundToPx() }
    val paddingBottom = with(LocalDensity.current) { contentPadding.calculateBottomPadding().roundToPx() }
    Box(
        modifier = modifier
            .onSizeChanged { viewportHeight = it.height }
            .verticalScroll(state)
    ) {
        Layout(
            modifier = Modifier
                .onSizeChanged { contentWidth = it.width }
                .pagxHotspots(scrollHitTest, onHotspot, onHotspotPressed),
            content = content,
            measurePolicy = { measurables, constraints ->
                val width = max(1, constraints.maxWidth)
                val pointScale = if (spec.size.width > 0f) width / spec.size.width else 0f
                val contentHeight = max(1, (spec.size.height * pointScale).roundToInt())
                val renderPlaceable = measurables[0].measure(Constraints.fixed(width, contentHeight))
                val placedSlots = placeSlots(measurables, slotRecorder, slotRects, pointScale)
                layout(width, contentHeight + paddingTop + paddingBottom) {
                    renderPlaceable.place(0, paddingTop)
                    for (placed in placedSlots) {
                        placed.placeable.place(placed.left, placed.top + paddingTop)
                    }
                }
            }
        )
    }
    ScrollIslandSync(
        renderView, state, paddingTop, paddingBottom, viewportHeight, contentWidth,
        spec.size.width, spec.size.height, scrollState == null
    )
}

/**
 * Keeps the render component in step with the scroll state and the viewport of a scroll island.
 * The scroll state is read here, so that scrolling recomposes this component alone and does not
 * run the values and slots of the island again.
 */
@Composable
private fun ScrollIslandSync(
    renderView: PAGXComposeRenderView,
    state: ScrollState,
    paddingTop: Int,
    paddingBottom: Int,
    viewportHeight: Int,
    contentWidth: Int,
    designWidth: Float,
    designHeight: Float,
    usesInternalState: Boolean
) {
    var lastOffset by remember { mutableIntStateOf(0) }
    val anchor = remember { ScrollIslandAnchor() }
    var savedScale by rememberSaveable { mutableStateOf(0f) }
    var savedPaddingTop by rememberSaveable { mutableStateOf(0) }
    val offset = state.value
    val maxOffset = state.maxValue
    SideEffect {
        val scale = if (contentWidth > 0 && designWidth > 0f) {
            contentWidth / designWidth
        } else {
            0f
        }
        if (scale > 0f && viewportHeight > 0) {
            if (!anchor.initialized) {
                anchor.initialized = true
                if (usesInternalState && savedScale > 0f) {
                    anchor.scale = savedScale
                    anchor.paddingTop = savedPaddingTop
                } else {
                    anchor.scale = scale
                    anchor.paddingTop = paddingTop
                }
            }
            if (scale != anchor.scale || paddingTop != anchor.paddingTop) {
                val designOffset = (offset - anchor.paddingTop) / anchor.scale
                val contentHeight = max(1, (designHeight * scale).roundToInt())
                val newMaxOffset = max(
                    0,
                    contentHeight + paddingTop + paddingBottom - viewportHeight
                )
                anchor.scale = scale
                anchor.paddingTop = paddingTop
                anchor.pendingOffset =
                    (designOffset * scale + paddingTop).roundToInt().coerceIn(0, newMaxOffset)
            }
            savedScale = scale
            savedPaddingTop = paddingTop
            val target = anchor.pendingOffset
            if (target != null) {
                val delta = target - state.value
                if (delta != 0) {
                    state.dispatchRawDelta(delta.toFloat())
                }
                if (state.value == target || maxOffset >= target) {
                    anchor.pendingOffset = null
                }
            }
        }
        val currentOffset = state.value
        renderView.hostContentTop = currentOffset - paddingTop
        renderView.hostViewportHeight = viewportHeight
        if (currentOffset != lastOffset) {
            renderView.setScrollDirection(if (currentOffset > lastOffset) 1 else -1)
            lastOffset = currentOffset
        }
        renderView.updateStrips(currentOffset - paddingTop, viewportHeight)
    }
}

private class ScrollIslandAnchor {
    var initialized = false
    var scale = 0f
    var paddingTop = 0
    var pendingOffset: Int? = null
}

private class PlacedSlot(val placeable: Placeable, val left: Int, val top: Int)

private fun MeasureScope.placeSlots(
    measurables: List<Measurable>,
    recorder: PAGXSlotRecorder,
    slotRects: Map<String, RectF>,
    pointScale: Float
): List<PlacedSlot> {
    val placed = ArrayList<PlacedSlot>()
    for (index in recorder.slots.indices) {
        val measurable = measurables.getOrNull(index + 1) ?: break
        val rect = slotRects[recorder.slots[index].name]
        if (rect == null) {
            measurable.measure(Constraints.fixed(0, 0))
            continue
        }
        val width = max(0, (rect.width() * pointScale).roundToInt())
        val height = max(0, (rect.height() * pointScale).roundToInt())
        placed.add(
            PlacedSlot(
                measurable.measure(Constraints.fixed(width, height)),
                (rect.left * pointScale).roundToInt(),
                (rect.top * pointScale).roundToInt()
            )
        )
    }
    return placed
}

/**
 * Keeps one slot to one measurable, so that the layout can place it by the rectangle of its slot
 * layer.
 */
@Composable
private fun SlotContainer(content: @Composable () -> Unit) {
    Layout(content = content) { measurables, constraints ->
        val placeables = measurables.map { it.measure(constraints) }
        val width = (placeables.maxOfOrNull { it.width } ?: 0)
            .coerceIn(constraints.minWidth, constraints.maxWidth)
        val height = (placeables.maxOfOrNull { it.height } ?: 0)
            .coerceIn(constraints.minHeight, constraints.maxHeight)
        layout(width, height) {
            for (placeable in placeables) {
                placeable.place(0, 0)
            }
        }
    }
}

private class RenderPlaybackTarget(private val view: PAGXComposeRenderView) :
    PAGXPlaybackState.Target {

    override fun play() {
        view.play()
    }

    override fun pause() {
        view.pause()
    }

    override fun seek(progress: Double) {
        view.progress = progress
    }

    override fun currentProgress(): Double = view.progress

    override var repeatCount: Int
        get() = view.repeatCount
        set(value) {
            view.repeatCount = value
        }
}
