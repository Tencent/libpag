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
import android.graphics.Rect
import android.graphics.SurfaceTexture
import android.view.TextureView
import android.view.View
import android.view.ViewGroup
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityNodeProvider
import android.widget.ImageView
import androidx.activity.ComponentActivity
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.click
import androidx.compose.ui.test.junit4.StateRestorationTester
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performScrollToIndex
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.libpag.pagx.PAGXFallbackSlice
import org.libpag.pagx.PAGXHotspotRect
import org.libpag.pagx.PAGXKey
import org.libpag.pagx.PAGXScroll
import org.libpag.pagx.PAGXSize
import org.libpag.pagx.PAGXSpec
import java.util.Collections
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.roundToInt

@RunWith(AndroidJUnit4::class)
class PAGXComposeViewTest {

    companion object {
        private const val VALUES_SIZE = 160
        private const val TINT_PROBE = 20
        private const val GREEN = 0xFF00FF00.toInt()
        private const val RED = 0xFFFF0000.toInt()
        private const val AWAIT_TIMEOUT_MS = 10000L
        // The default timeline of once.pag lasts 30 frames at 60 frames per second.
        private const val ONCE_DURATION_MS = 500L
        // The first frame is slowed down so that a timeline that counted the draw towards its
        // clock would be far past the start by the time the frame is shown.
        private const val FIRST_FRAME_DELAY_MS = 300L
        private const val FIRST_FRAME_PROGRESS_LIMIT = 0.1

        private const val ROLES_WIDTH = 375
        private const val ROLES_HEIGHT = 200
        private const val STAR_WIDTH = 100
        private const val STAR_HEIGHT = 20
        private const val LIST_WIDTH = 375
        private const val LIST_HEIGHT = 400
        private const val ITEM_COUNT = 30
        private const val LIST_TAG = "list"
        private const val SCROLL_WIDTH = 375
        private const val SCROLL_HEIGHT = 1800
        private const val SCROLL_VIEWPORT_WIDTH = 300
        private const val SCROLL_VIEWPORT_HEIGHT = 400
        private const val SCROLL_PADDING_TOP = 48
        private const val SCROLL_PADDING_BOTTOM = 24
        private const val SCROLL_WIDTH_OLD = 720
        private const val SCROLL_WIDTH_NEW = 1050
        private const val SCROLL_VIEWPORT_HEIGHT_OLD = 700
        private const val SCROLL_VIEWPORT_HEIGHT_NEW = 1200
        private const val SCROLL_PADDING_TOP_OLD = 110
        private const val SCROLL_PADDING_TOP_NEW = 74
        private const val SCROLL_PADDING_BOTTOM_PX = 50
        private const val SCROLL_DESIGN_TOP = 1133f
        private const val SCROLL_TAG = "scroll_island"
        private const val SCROLL_SHIFT = 500f
        private const val HOTSPOT_INSET = 0.15f
        private const val BUTTON_CLASS_NAME = "android.widget.Button"
        // The center of the first star of the star sample, in design pixels.
        private const val STAR_PROBE_X = 10
        private const val STAR_PROBE_Y = 10

        // Every position of the list writes its own color, so the color an island shows tells which
        // item it stands for.
        private fun tintFor(position: Int): Int =
            0xFF000000.toInt() or (((position * 8 + 16) and 0xFF) shl 16)

        private fun positionOf(color: Int): Int = (((color shr 16) and 0xFF) - 16) / 8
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

    /**
     * Covers the hit coordinates of a scroll island with content padding: a tap on a hotspot hits
     * it at the visual position of the hotspot before and after scrolling.
     */
    @Test
    fun compose_scroll_island_hotspot_hit() {
        val tapped = Collections.synchronizedList(ArrayList<String>())
        val scrollState = ScrollState(0)
        val firstFrames = AtomicInteger(0)
        rule.setContent {
            PAGXView(
                spec = scrollSpec(),
                modifier = Modifier.size(SCROLL_VIEWPORT_WIDTH.dp, SCROLL_VIEWPORT_HEIGHT.dp)
                    .testTag(SCROLL_TAG),
                scrollState = scrollState,
                contentPadding = PaddingValues(
                    top = SCROLL_PADDING_TOP.dp,
                    bottom = SCROLL_PADDING_BOTTOM.dp
                ),
                onHotspot = { tapped.add(it) },
                onFirstFrame = { firstFrames.incrementAndGet() }
            )
        }
        val island = awaitIsland()
        awaitFirstFrame(firstFrames)
        val scale = island.width.toFloat() / SCROLL_WIDTH
        val paddingTopPx = with(rule.density) { SCROLL_PADDING_TOP.dp.roundToPx() }.toFloat()

        // The top hotspot sits below the top content padding.
        val topLeft = Offset(
            (20f + 335f * HOTSPOT_INSET) * scale,
            paddingTopPx + (40f + 60f * HOTSPOT_INSET) * scale
        )
        val topCenter = Offset(187.5f * scale, paddingTopPx + 70f * scale)
        val topRight = Offset(
            (20f + 335f * (1f - HOTSPOT_INSET)) * scale,
            paddingTopPx + (40f + 60f * (1f - HOTSPOT_INSET)) * scale
        )
        awaitTapAt(topLeft, tapped, "hs_top")
        awaitTapAt(topCenter, tapped, "hs_top")
        awaitTapAt(topRight, tapped, "hs_top")

        // The middle hotspot is reached after scrolling, and its hit area keeps following it.
        val shiftPx = (SCROLL_SHIFT * scale).roundToInt()
        rule.runOnIdle { scrollState.dispatchRawDelta(shiftPx.toFloat()) }
        rule.waitForIdle()
        val scrolled = rule.runOnIdle { scrollState.value }
        assertTrue("The scroll island did not scroll.", scrolled > 0)
        val midLeft = Offset(
            (20f + 335f * HOTSPOT_INSET) * scale,
            paddingTopPx + (700f + 60f * HOTSPOT_INSET) * scale - scrolled
        )
        val midCenter = Offset(187.5f * scale, paddingTopPx + 730f * scale - scrolled)
        val midRight = Offset(
            (20f + 335f * (1f - HOTSPOT_INSET)) * scale,
            paddingTopPx + (700f + 60f * (1f - HOTSPOT_INSET)) * scale - scrolled
        )
        awaitTapAt(midLeft, tapped, "hs_mid")
        awaitTapAt(midCenter, tapped, "hs_mid")
        awaitTapAt(midRight, tapped, "hs_mid")

        // The bottom content padding is part of the scroll range, and the bottom hotspot is hit
        // where it ends up on screen.
        rule.runOnIdle { scrollState.dispatchRawDelta(100000f) }
        rule.waitForIdle()
        val bottomScroll = rule.runOnIdle { scrollState.value }
        val bottomCenter = Offset(
            187.5f * scale,
            paddingTopPx + 1750f * scale - bottomScroll
        )
        awaitTapAt(bottomCenter, tapped, "hs_bottom")
    }

    /**
     * Covers keeping the reading position in design coordinates when a scroll island changes
     * width with a non-zero content padding: the offset follows the new scale and the new top
     * padding instead of keeping the pixel offset.
     */
    @Test
    fun compose_scroll_island_keeps_reading_position_on_width_change() {
        val scrollState = ScrollState(0)
        val widthPx = mutableIntStateOf(SCROLL_WIDTH_OLD)
        val heightPx = mutableIntStateOf(SCROLL_VIEWPORT_HEIGHT_OLD)
        val topPaddingPx = mutableIntStateOf(SCROLL_PADDING_TOP_OLD)
        rule.setContent {
            val density = LocalDensity.current
            PAGXView(
                spec = scrollSpec(),
                modifier = Modifier.size(
                    with(density) { widthPx.intValue.toDp() },
                    with(density) { heightPx.intValue.toDp() }
                ).testTag(SCROLL_TAG),
                scrollState = scrollState,
                contentPadding = PaddingValues(
                    top = with(density) { topPaddingPx.intValue.toDp() },
                    bottom = with(density) { SCROLL_PADDING_BOTTOM_PX.toDp() }
                )
            )
        }
        val island = awaitIsland()
        assertEquals("The island has an unexpected width.", SCROLL_WIDTH_OLD, island.width)
        val oldScale = SCROLL_WIDTH_OLD.toFloat() / SCROLL_WIDTH
        val oldValue = (SCROLL_DESIGN_TOP * oldScale + SCROLL_PADDING_TOP_OLD).roundToInt()
        rule.runOnIdle { scrollState.dispatchRawDelta(oldValue.toFloat()) }
        rule.waitForIdle()
        val scrolled = rule.runOnIdle { scrollState.value }
        assertEquals("The scroll state did not reach the target offset.", oldValue, scrolled)
        val oldDesign = (scrolled - SCROLL_PADDING_TOP_OLD) / oldScale

        rule.runOnIdle {
            widthPx.intValue = SCROLL_WIDTH_NEW
            topPaddingPx.intValue = SCROLL_PADDING_TOP_NEW
        }
        rule.waitForIdle()
        val newScale = SCROLL_WIDTH_NEW.toFloat() / SCROLL_WIDTH
        val newValue = rule.runOnIdle { scrollState.value }
        val newDesign = (newValue - SCROLL_PADDING_TOP_NEW) / newScale
        assertEquals(
            "The reading position changed in design coordinates.",
            oldDesign, newDesign, 0.5f
        )
        assertEquals(
            "The offset does not follow the new scale and top padding.",
            (oldDesign * newScale + SCROLL_PADDING_TOP_NEW).roundToInt(), newValue
        )
    }

    /**
     * Covers clamping the reading position to the new scroll range when the island grows in
     * width and height while the scroll state is at the end of the old range.
     */
    @Test
    fun compose_scroll_island_clamps_reading_position_on_width_change() {
        val scrollState = ScrollState(0)
        val widthPx = mutableIntStateOf(SCROLL_WIDTH_OLD)
        val heightPx = mutableIntStateOf(SCROLL_VIEWPORT_HEIGHT_OLD)
        val topPaddingPx = mutableIntStateOf(SCROLL_PADDING_TOP_OLD)
        rule.setContent {
            val density = LocalDensity.current
            PAGXView(
                spec = scrollSpec(),
                modifier = Modifier.size(
                    with(density) { widthPx.intValue.toDp() },
                    with(density) { heightPx.intValue.toDp() }
                ).testTag(SCROLL_TAG),
                scrollState = scrollState,
                contentPadding = PaddingValues(
                    top = with(density) { topPaddingPx.intValue.toDp() },
                    bottom = with(density) { SCROLL_PADDING_BOTTOM_PX.toDp() }
                )
            )
        }
        val island = awaitIsland()
        assertEquals("The island has an unexpected width.", SCROLL_WIDTH_OLD, island.width)
        val oldScale = SCROLL_WIDTH_OLD.toFloat() / SCROLL_WIDTH
        rule.runOnIdle { scrollState.dispatchRawDelta(100000f) }
        rule.waitForIdle()
        val oldValue = rule.runOnIdle { scrollState.value }
        val oldDesign = (oldValue - SCROLL_PADDING_TOP_OLD) / oldScale

        rule.runOnIdle {
            widthPx.intValue = SCROLL_WIDTH_NEW
            heightPx.intValue = SCROLL_VIEWPORT_HEIGHT_NEW
            topPaddingPx.intValue = SCROLL_PADDING_TOP_NEW
        }
        rule.waitForIdle()
        val newScale = SCROLL_WIDTH_NEW.toFloat() / SCROLL_WIDTH
        val newContentHeight = (SCROLL_HEIGHT * newScale).roundToInt()
        val newMax = (newContentHeight + SCROLL_PADDING_TOP_NEW + SCROLL_PADDING_BOTTOM_PX -
            SCROLL_VIEWPORT_HEIGHT_NEW).coerceAtLeast(0)
        val unclamped = (oldDesign * newScale + SCROLL_PADDING_TOP_NEW).roundToInt()
        assertTrue("The case does not reach the end of the new range.", unclamped > newMax)
        val newValue = rule.runOnIdle { scrollState.value }
        assertEquals("The offset is not clamped to the new range.", newMax, newValue)
    }

    /**
     * Covers the same reading position for the scroll state the component remembers itself.
     */
    @Test
    fun compose_scroll_island_keeps_reading_position_with_remembered_state() {
        val widthPx = mutableIntStateOf(SCROLL_WIDTH_OLD)
        val heightPx = mutableIntStateOf(SCROLL_VIEWPORT_HEIGHT_OLD)
        val topPaddingPx = mutableIntStateOf(SCROLL_PADDING_TOP_OLD)
        rule.setContent {
            val density = LocalDensity.current
            PAGXView(
                spec = scrollSpec(),
                modifier = Modifier.size(
                    with(density) { widthPx.intValue.toDp() },
                    with(density) { heightPx.intValue.toDp() }
                ).testTag(SCROLL_TAG),
                contentPadding = PaddingValues(
                    top = with(density) { topPaddingPx.intValue.toDp() },
                    bottom = with(density) { SCROLL_PADDING_BOTTOM_PX.toDp() }
                )
            )
        }
        val island = awaitIsland()
        assertEquals("The island has an unexpected width.", SCROLL_WIDTH_OLD, island.width)
        val oldScale = SCROLL_WIDTH_OLD.toFloat() / SCROLL_WIDTH
        val oldValue = (SCROLL_DESIGN_TOP * oldScale + SCROLL_PADDING_TOP_OLD).roundToInt()
        rule.onNodeWithTag(SCROLL_TAG).performSemanticsAction(SemanticsActions.ScrollBy) {
            it(0f, oldValue.toFloat())
        }
        rule.waitForIdle()
        val scrolled = scrollOffset()
        assertEquals("The remembered state did not reach the target offset.", oldValue, scrolled)
        val oldDesign = (scrolled - SCROLL_PADDING_TOP_OLD) / oldScale

        rule.runOnIdle {
            widthPx.intValue = SCROLL_WIDTH_NEW
            topPaddingPx.intValue = SCROLL_PADDING_TOP_NEW
        }
        rule.waitForIdle()
        val newScale = SCROLL_WIDTH_NEW.toFloat() / SCROLL_WIDTH
        val newValue = scrollOffset()
        val newDesign = (newValue - SCROLL_PADDING_TOP_NEW) / newScale
        assertEquals(
            "The reading position of the remembered state changed in design coordinates.",
            oldDesign, newDesign, 0.5f
        )
        assertEquals(
            "The offset of the remembered state does not follow the new scale and top padding.",
            (oldDesign * newScale + SCROLL_PADDING_TOP_NEW).roundToInt(), newValue
        )
    }

    /**
     * Covers keeping the reading position in design coordinates when the activity is recreated
     * with a new width and content padding while the scroll state is remembered internally.
     */
    @Test
    fun compose_scroll_island_keeps_reading_position_across_recreation() {
        val restoration = StateRestorationTester(rule)
        var widthPx = SCROLL_WIDTH_OLD
        val heightPx = SCROLL_VIEWPORT_HEIGHT_OLD
        var topPaddingPx = SCROLL_PADDING_TOP_OLD
        restoration.setContent {
            val density = LocalDensity.current
            PAGXView(
                spec = scrollSpec(),
                modifier = Modifier.size(
                    with(density) { widthPx.toDp() },
                    with(density) { heightPx.toDp() }
                ).testTag(SCROLL_TAG),
                contentPadding = PaddingValues(
                    top = with(density) { topPaddingPx.toDp() },
                    bottom = with(density) { SCROLL_PADDING_BOTTOM_PX.toDp() }
                )
            )
        }
        val island = awaitIsland()
        assertEquals("The island has an unexpected width.", SCROLL_WIDTH_OLD, island.width)
        val oldScale = SCROLL_WIDTH_OLD.toFloat() / SCROLL_WIDTH
        val oldValue = (SCROLL_DESIGN_TOP * oldScale + SCROLL_PADDING_TOP_OLD).roundToInt()
        rule.onNodeWithTag(SCROLL_TAG).performSemanticsAction(SemanticsActions.ScrollBy) {
            it(0f, oldValue.toFloat())
        }
        rule.waitForIdle()
        val scrolled = scrollOffset()
        assertEquals("The remembered state did not reach the target offset.", oldValue, scrolled)
        val oldDesign = (scrolled - SCROLL_PADDING_TOP_OLD) / oldScale

        widthPx = SCROLL_WIDTH_NEW
        topPaddingPx = SCROLL_PADDING_TOP_NEW
        restoration.emulateSavedInstanceStateRestore()
        rule.waitForIdle()
        val restoredIsland = awaitIsland()
        assertEquals(
            "The recreated island has an unexpected width.",
            SCROLL_WIDTH_NEW, restoredIsland.width
        )
        val newScale = SCROLL_WIDTH_NEW.toFloat() / SCROLL_WIDTH
        val newValue = scrollOffset()
        val newDesign = (newValue - SCROLL_PADDING_TOP_NEW) / newScale
        assertEquals(
            "The reading position changed in design coordinates after recreation.",
            oldDesign, newDesign, 0.5f
        )
        assertEquals(
            "The restored offset does not follow the new scale and top padding.",
            (oldDesign * newScale + SCROLL_PADDING_TOP_NEW).roundToInt(), newValue
        )

        restoration.emulateSavedInstanceStateRestore()
        rule.waitForIdle()
        assertEquals(
            "The reading position changed when the window size stayed the same.",
            newValue, scrollOffset()
        )
    }

    /**
     * Covers clamping the reading position across recreation to the new scroll range when the
     * recreated island is wider and taller and the old offset was at the end of the old range.
     */
    @Test
    fun compose_scroll_island_clamps_reading_position_across_recreation() {
        val restoration = StateRestorationTester(rule)
        var widthPx = SCROLL_WIDTH_OLD
        var heightPx = SCROLL_VIEWPORT_HEIGHT_OLD
        var topPaddingPx = SCROLL_PADDING_TOP_OLD
        restoration.setContent {
            val density = LocalDensity.current
            PAGXView(
                spec = scrollSpec(),
                modifier = Modifier.size(
                    with(density) { widthPx.toDp() },
                    with(density) { heightPx.toDp() }
                ).testTag(SCROLL_TAG),
                contentPadding = PaddingValues(
                    top = with(density) { topPaddingPx.toDp() },
                    bottom = with(density) { SCROLL_PADDING_BOTTOM_PX.toDp() }
                )
            )
        }
        val island = awaitIsland()
        assertEquals("The island has an unexpected width.", SCROLL_WIDTH_OLD, island.width)
        val oldScale = SCROLL_WIDTH_OLD.toFloat() / SCROLL_WIDTH
        rule.onNodeWithTag(SCROLL_TAG).performSemanticsAction(SemanticsActions.ScrollBy) {
            it(0f, 100000f)
        }
        rule.waitForIdle()
        val oldValue = scrollOffset()
        val oldDesign = (oldValue - SCROLL_PADDING_TOP_OLD) / oldScale

        widthPx = SCROLL_WIDTH_NEW
        heightPx = SCROLL_VIEWPORT_HEIGHT_NEW
        topPaddingPx = SCROLL_PADDING_TOP_NEW
        restoration.emulateSavedInstanceStateRestore()
        rule.waitForIdle()
        awaitIsland()
        val newScale = SCROLL_WIDTH_NEW.toFloat() / SCROLL_WIDTH
        val newContentHeight = (SCROLL_HEIGHT * newScale).roundToInt()
        val newMax = (newContentHeight + SCROLL_PADDING_TOP_NEW + SCROLL_PADDING_BOTTOM_PX -
            SCROLL_VIEWPORT_HEIGHT_NEW).coerceAtLeast(0)
        val unclamped = (oldDesign * newScale + SCROLL_PADDING_TOP_NEW).roundToInt()
        assertTrue("The case does not reach the end of the new range.", unclamped > newMax)
        val newValue = scrollOffset()
        assertEquals("The offset is not clamped to the new range after recreation.", newMax, newValue)
    }

    /**
     * Covers the accessibility nodes of the hotspots: every visible hotspot is exposed as a button
     * that reads its label, carries the hotspot id as its view id and reports its rectangle, and
     * activating a node reports the hotspot.
     */
    @Test
    fun compose_hotspot_a11y() {
        val tapped = Collections.synchronizedList(ArrayList<String>())
        val showClaim = mutableStateOf(true)
        rule.setContent {
            PAGXView(
                spec = hotspotsSpec(),
                modifier = Modifier.size(ROLES_WIDTH.dp, ROLES_HEIGHT.dp),
                values = { set(PAGXKey.boolean("showClaim"), showClaim.value) },
                hotspotLabels = mapOf("hs_openDetail" to "Open the detail now"),
                onHotspot = { tapped.add(it) }
            )
        }
        val island = awaitIsland()
        val nodes = awaitHotspotNodes(
            island, listOf("hs_claimCoupon", "hs_openDetail", "hs_left", "hs_right")
        )
        for (node in nodes) {
            assertEquals(
                "The hotspot is not exposed as a button.", BUTTON_CLASS_NAME, node.className
            )
            assertTrue("The hotspot node is not clickable.", node.isClickable)
        }
        assertEquals(
            "The label of the asset is not read.", "Claim the coupon", nodes[0].contentDescription
        )
        assertEquals(
            "The label of the caller does not win.", "Open the detail now",
            nodes[1].contentDescription
        )
        assertEquals("The action name is not read.", "left", nodes[2].contentDescription)
        assertEquals("The action name is not read.", "right", nodes[3].contentDescription)
        val scale = island.width.toFloat() / ROLES_WIDTH
        assertNodeRect(nodes[0], 20f * scale, 40f * scale, 120f * scale, 48f * scale)
        assertNodeRect(nodes[1], 200f * scale, 40f * scale, 120f * scale, 48f * scale)
        assertNodeRect(nodes[2], 20f * scale, 140f * scale, 60f * scale, 40f * scale)
        assertNodeRect(nodes[3], 80f * scale, 140f * scale, 60f * scale, 40f * scale)
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        instrumentation.runOnMainSync {
            nodes[1].performAction(AccessibilityNodeInfo.ACTION_CLICK)
        }
        assertEquals(listOf("hs_openDetail"), awaitTapped(tapped, listOf("hs_openDetail")))
        rule.runOnIdle {
            showClaim.value = false
        }
        rule.waitForIdle()
        val hidden = awaitHotspotNodes(island, listOf("hs_openDetail", "hs_left", "hs_right"))
        assertEquals(
            listOf("hs_openDetail", "hs_left", "hs_right"),
            hidden.map { it.viewIdResourceName }
        )
    }

    /**
     * Covers the reuse of an island in a list: the island of an item that leaves the window keeps
     * its render surface and draws into the same surface when the item comes back, so it shows no
     * fallback image and is not loaded again, and every island shows the values of the item it
     * stands for after the list reused its node for another item.
     */
    @Test
    fun compose_list_reuse() {
        val firstFrames = Collections.synchronizedMap(HashMap<Int, Int>())
        val listState = LazyListState()
        rule.setContent {
            LazyColumn(
                state = listState,
                modifier = Modifier.size(LIST_WIDTH.dp, LIST_HEIGHT.dp).testTag(LIST_TAG)
            ) {
                items(ITEM_COUNT) { position ->
                    PAGXView(
                        spec = starSpec(),
                        modifier = Modifier.size(STAR_WIDTH.dp, STAR_HEIGHT.dp),
                        values = { set(PAGXKey.color("tint"), tintFor(position)) },
                        onFirstFrame = {
                            firstFrames[position] = (firstFrames[position] ?: 0) + 1
                        }
                    )
                }
            }
        }
        val island = awaitIsland()
        awaitColor(island, tintFor(0))
        val surfaceBefore = surfaceOf(island)
        assertNotNull("The island of the first item has no surface.", surfaceBefore)

        // The first item leaves the window and its island keeps its render surface.
        rule.onNodeWithTag(LIST_TAG).performScrollToIndex(ITEM_COUNT - 1)
        rule.waitForIdle()
        assertTrue(
            "The island gave up its render surface when its item left the window.",
            awaitOutOfWindow(island)
        )

        // It draws into the surface it kept when the item comes back, so it shows no fallback
        // image and is not loaded again.
        rule.onNodeWithTag(LIST_TAG).performScrollToIndex(0)
        rule.waitForIdle()
        val showedFallback = awaitBackWithoutFallback(island)
        assertFalse(
            "The island that kept its surface shows the fallback image again.",
            showedFallback || showsFallback(island)
        )
        assertTrue(
            "The island that kept its surface drew into a new surface when it came back.",
            surfaceOf(island) === surfaceBefore
        )
        awaitColor(island, tintFor(0))
        assertEquals("The island of the first item was loaded again.", 1, firstFrames[0])

        // Every island shows the values of the item it stands for after the list reused the nodes
        // of the items that left the window.
        rule.onNodeWithTag(LIST_TAG).performScrollToIndex(ITEM_COUNT - 1)
        rule.waitForIdle()
        awaitVisibleValues(listState)
    }

    /**
     * Covers the release of an island that leaves the composition: it gives up the render surface
     * it kept and the scene it loaded.
     */
    /**
     * With autoplay turned off the island stays on its first frame and the playback state reports
     * that it is not playing; playing the state then runs the timeline once to its end.
     */
    @Test
    fun compose_auto_play_off() {
        val firstFrames = AtomicInteger(0)
        val ended = AtomicInteger(0)
        var playback: PAGXPlaybackState? = null
        rule.setContent {
            val state = rememberPAGXPlaybackState(onPlaybackEnd = { ended.incrementAndGet() })
            playback = state
            PAGXView(
                spec = onceSpec(),
                modifier = Modifier.size(ROLES_WIDTH.dp, ROLES_HEIGHT.dp),
                playback = state,
                autoPlay = false,
                onFirstFrame = { firstFrames.incrementAndGet() }
            )
        }
        awaitFirstFrame(firstFrames)
        Thread.sleep(ONCE_DURATION_MS * 2)
        rule.runOnIdle {
            assertFalse("The state reports playing without play().", playback!!.isPlaying)
            assertEquals("The timeline advanced without play().", 0.0, playback!!.progress, 0.0)
        }
        assertEquals("The end was reported without playing.", 0, ended.get())

        rule.runOnIdle {
            playback!!.play()
            assertTrue("The state does not report playing after play().", playback!!.isPlaying)
        }
        awaitCount(ended, 1)
        rule.runOnIdle {
            assertFalse("The state still reports playing after the end.", playback!!.isPlaying)
            assertEquals("The timeline did not stop on its last frame.", 1.0, playback!!.progress, 0.001)
        }
        Thread.sleep(ONCE_DURATION_MS)
        assertEquals("The end was reported more than once.", 1, ended.get())
    }

    /**
     * The clock of the default timeline starts at the first frame: a slow first draw does not push
     * the timeline past its opening, and the first frame shows progress 0.
     */
    @Test
    fun compose_timeline_starts_at_first_frame() {
        val firstFrames = AtomicInteger(0)
        org.libpag.pagx.PAGXView.testFirstFrameDelay = FIRST_FRAME_DELAY_MS
        try {
            rule.setContent {
                PAGXView(
                    spec = onceSpec(),
                    modifier = Modifier.size(ROLES_WIDTH.dp, ROLES_HEIGHT.dp),
                    onFirstFrame = { firstFrames.incrementAndGet() }
                )
            }
            awaitFirstFrame(firstFrames)
            // The first advance after the first frame is one frame interval, not the time the
            // slow first draw took.
            val first = awaitFirstAdvanceProgress()
            assertTrue(
                "The timeline skipped the opening after the first frame: " + first,
                first > 0.0 && first < FIRST_FRAME_PROGRESS_LIMIT
            )
        } finally {
            org.libpag.pagx.PAGXView.testFirstFrameDelay = 0
        }
    }

    @Test
    fun compose_release() {
        val shown = mutableStateOf(true)
        rule.setContent {
            if (shown.value) {
                PAGXView(
                    spec = starSpec(),
                    modifier = Modifier.size(STAR_WIDTH.dp, STAR_HEIGHT.dp),
                    values = { set(PAGXKey.color("tint"), tintFor(0)) }
                )
            }
        }
        val island = awaitIsland()
        awaitColor(island, tintFor(0))
        rule.runOnIdle {
            shown.value = false
        }
        rule.waitForIdle()
        assertTrue(
            "The island kept its scene and its render surface after it left the composition.",
            awaitReleased(island)
        )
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

    private fun hotspotsSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "hotspots.pag",
            fallback = listOf(
                PAGXFallbackSlice("hotspots.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            hotspots = listOf(
                PAGXHotspotRect("hs_claimCoupon", 20f, 40f, 120f, 48f, "Claim the coupon"),
                PAGXHotspotRect("hs_openDetail", 200f, 40f, 120f, 48f, "Open the detail"),
                PAGXHotspotRect("hs_left", 20f, 140f, 60f, 40f),
                PAGXHotspotRect("hs_right", 80f, 140f, 60f, 40f)
            )
        )
    }

    private fun scrollSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "scroll.pag",
            fallback = listOf(
                PAGXFallbackSlice(
                    "scroll.png", 0f, 0f, SCROLL_WIDTH.toFloat(), SCROLL_HEIGHT.toFloat()
                )
            ),
            size = PAGXSize(SCROLL_WIDTH.toFloat(), SCROLL_HEIGHT.toFloat()),
            scroll = PAGXScroll.VERTICAL,
            hotspots = listOf(
                PAGXHotspotRect("hs_top", 20f, 40f, 335f, 60f),
                PAGXHotspotRect("hs_mid", 20f, 700f, 335f, 60f),
                PAGXHotspotRect("hs_bottom", 20f, 1720f, 335f, 60f)
            )
        )
    }

    private fun onceSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "once.pag",
            fallback = listOf(
                PAGXFallbackSlice("once.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
        )
    }

    private fun starSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "star.pag",
            fallback = listOf(
                PAGXFallbackSlice("star.png", 0f, 0f, STAR_WIDTH.toFloat(), STAR_HEIGHT.toFloat())
            ),
            size = PAGXSize(STAR_WIDTH.toFloat(), STAR_HEIGHT.toFloat())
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
        throw AssertionError(
            "Timed out waiting for the tint color " + Integer.toHexString(expected) +
                ": the last one was " + Integer.toHexString(last) + "."
        )
    }

    private fun awaitFirstAdvanceProgress(): Double {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Double>(1)
            instrumentation.runOnMainSync {
                holder[0] = islands().firstOrNull()?.testFirstAdvanceProgress
            }
            val progress = holder[0]
            if (progress != null && progress >= 0.0) {
                return progress
            }
            Thread.sleep(10)
        }
        throw AssertionError("The timeline never advanced after the first frame.")
    }

    /**
     * Waits until an island has been laid out and returns it.
     */
    private fun awaitIsland(): PAGXComposeRenderView {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<PAGXComposeRenderView>(1)
            instrumentation.runOnMainSync {
                holder[0] = islands().firstOrNull { it.width > 0 && it.height > 0 }
            }
            val island = holder[0]
            if (island != null) {
                return island
            }
            Thread.sleep(50)
        }
        throw AssertionError("No island was laid out.")
    }

    /**
     * Waits until the island shows the expected color at the center of its first star.
     */
    private fun awaitColor(island: PAGXComposeRenderView, expected: Int) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        var last = 0
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Int>(1)
            instrumentation.runOnMainSync {
                holder[0] = colorOf(island)
            }
            val color = holder[0]
            if (color != null) {
                last = color
                if (color == expected) {
                    return
                }
            }
            Thread.sleep(50)
        }
        throw AssertionError(
            "Timed out waiting for the color " + Integer.toHexString(expected) +
                ": the last one was " + Integer.toHexString(last) + "."
        )
    }

    /**
     * Waits until every island of the list shows the values of the item it stands for.
     */
    private fun awaitVisibleValues(state: LazyListState) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        var shown = emptyList<Int>()
        var visible = emptyList<Int>()
        while (System.currentTimeMillis() < deadline) {
            instrumentation.runOnMainSync {
                visible = state.layoutInfo.visibleItemsInfo.map { it.index }.sorted()
                shown = islands().mapNotNull { island ->
                    colorOf(island)?.let { color -> positionOf(color) }
                }.sorted()
            }
            if (visible.isNotEmpty() && visible == shown) {
                return
            }
            Thread.sleep(50)
        }
        throw AssertionError("The islands show " + shown + " for the items " + visible + ".")
    }

    /**
     * Waits until the island has left the window, and reports whether it kept its render surface
     * while it was out.
     */
    private fun awaitOutOfWindow(island: PAGXComposeRenderView): Boolean {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        var kept = false
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                holder[0] = !island.isAttachedToWindow && island.keepsSurface
            }
            if (holder[0] == true) {
                return true
            }
            kept = kept || holder[0] == true
            Thread.sleep(30)
        }
        return kept
    }

    /**
     * Waits until the island is attached again and reports whether it showed the fallback image
     * while it came back.
     */
    private fun awaitBackWithoutFallback(island: PAGXComposeRenderView): Boolean {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        var sawFallback = false
        while (System.currentTimeMillis() < deadline) {
            val attached = arrayOfNulls<Boolean>(1)
            val fallback = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                attached[0] = island.isAttachedToWindow
                fallback[0] = showsFallback(island)
            }
            if (attached[0] == true && fallback[0] == true) {
                sawFallback = true
            }
            if (attached[0] == true && fallback[0] == false) {
                return sawFallback
            }
            Thread.sleep(10)
        }
        return sawFallback
    }

    /**
     * Waits until the island gave up the render surface it kept and the scene it loaded.
     */
    private fun awaitReleased(island: PAGXComposeRenderView): Boolean {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                holder[0] = !island.isAttachedToWindow && !island.keepsSurface &&
                    !island.hasRenderTarget
            }
            if (holder[0] == true) {
                return true
            }
            Thread.sleep(30)
        }
        return false
    }

    private fun awaitHotspotNodes(
        island: PAGXComposeRenderView,
        expectedIds: List<String>
    ): List<AccessibilityNodeInfo> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var nodes: List<AccessibilityNodeInfo> = emptyList()
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<List<AccessibilityNodeInfo>>(1)
            instrumentation.runOnMainSync {
                holder[0] = hotspotAccessibilityNodes(island)
            }
            nodes = holder[0]!!
            if (nodes.map { it.viewIdResourceName } == expectedIds) {
                return nodes
            }
            Thread.sleep(50)
        }
        return nodes
    }

    private fun awaitCount(counter: AtomicInteger, expected: Int) {
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        while (System.currentTimeMillis() < deadline) {
            if (counter.get() >= expected) {
                return
            }
            Thread.sleep(50)
        }
        throw AssertionError("Timed out waiting for " + expected + " calls, got " + counter.get() + ".")
    }

    private fun awaitFirstFrame(firstFrames: AtomicInteger) {
        val deadline = System.currentTimeMillis() + AWAIT_TIMEOUT_MS
        while (System.currentTimeMillis() < deadline) {
            if (firstFrames.get() > 0) {
                return
            }
            Thread.sleep(50)
        }
        throw AssertionError("The island never drew its first frame.")
    }

    private fun awaitTapAt(
        point: Offset,
        tapped: MutableList<String>,
        expected: String
    ) {
        val deadline = System.currentTimeMillis() + 5000
        var last = emptyList<String>()
        while (System.currentTimeMillis() < deadline) {
            synchronized(tapped) { tapped.clear() }
            rule.onNodeWithTag(SCROLL_TAG).performTouchInput { click(point) }
            rule.waitForIdle()
            Thread.sleep(50)
            last = synchronized(tapped) { tapped.toList() }
            if (last == listOf(expected)) {
                return
            }
        }
        throw AssertionError(
            "The tap at " + point + " reported " + last + " instead of " + expected + "."
        )
    }

    private fun awaitTapped(tapped: List<String>, expected: List<String>): List<String> {
        val deadline = System.currentTimeMillis() + 5000
        var current = emptyList<String>()
        while (System.currentTimeMillis() < deadline) {
            current = synchronized(tapped) { tapped.toList() }
            if (current == expected) {
                return current
            }
            Thread.sleep(50)
        }
        return current
    }

    private fun assertNodeRect(
        node: AccessibilityNodeInfo,
        left: Float,
        top: Float,
        width: Float,
        height: Float
    ) {
        val rect = Rect()
        node.getBoundsInParent(rect)
        assertEquals("Unexpected hotspot left.", left, rect.left.toFloat(), 1f)
        assertEquals("Unexpected hotspot top.", top, rect.top.toFloat(), 1f)
        assertEquals("Unexpected hotspot width.", width, rect.width().toFloat(), 1f)
        assertEquals("Unexpected hotspot height.", height, rect.height().toFloat(), 1f)
    }

    private fun hotspotAccessibilityNodes(island: PAGXComposeRenderView): List<AccessibilityNodeInfo> {
        val host = findAccessibilityHost(island)
            ?: throw AssertionError("The island exposes no accessibility node provider.")
        val provider = host.accessibilityNodeProvider!!
        val root = provider.createAccessibilityNodeInfo(AccessibilityNodeProvider.HOST_VIEW_ID)
            ?: throw AssertionError("The accessibility host has no node.")
        root.setQueryFromAppProcessEnabled(host, true)
        val nodes = ArrayList<AccessibilityNodeInfo>()
        for (index in 0 until root.childCount) {
            val child = root.getChild(index)
                ?: throw AssertionError("The accessibility host has no child at " + index + ".")
            nodes.add(child)
        }
        return nodes
    }

    private fun findAccessibilityHost(view: ViewGroup): View? {
        for (index in 0 until view.childCount) {
            val child = view.getChildAt(index)
            if (child.accessibilityNodeProvider != null) {
                return child
            }
            if (child is ViewGroup) {
                val found = findAccessibilityHost(child)
                if (found != null) {
                    return found
                }
            }
        }
        return null
    }

    private fun scrollOffset(): Int {
        val node = rule.onNodeWithTag(SCROLL_TAG).fetchSemanticsNode()
        val range = node.config[SemanticsProperties.VerticalScrollAxisRange]
        return range.value().roundToInt()
    }

    private fun islands(): List<PAGXComposeRenderView> {
        val found = ArrayList<PAGXComposeRenderView>()
        collectIslands(rule.activity.window.decorView, found)
        return found
    }

    private fun collectIslands(view: View, found: MutableList<PAGXComposeRenderView>) {
        if (view is PAGXComposeRenderView) {
            found.add(view)
        }
        if (view is ViewGroup) {
            for (index in 0 until view.childCount) {
                collectIslands(view.getChildAt(index), found)
            }
        }
    }

    private fun colorOf(island: PAGXComposeRenderView): Int? {
        val texture = island.textureView
        if (!texture.isAvailable || texture.width <= 0 || texture.height <= 0) {
            return null
        }
        val bitmap = texture.getBitmap(texture.width, texture.height) ?: return null
        return bitmap.getPixel(
            STAR_PROBE_X * bitmap.width / STAR_WIDTH,
            STAR_PROBE_Y * bitmap.height / STAR_HEIGHT
        )
    }

    private fun surfaceOf(island: PAGXComposeRenderView): SurfaceTexture? =
        island.textureView.surfaceTexture

    private fun showsFallback(island: PAGXComposeRenderView): Boolean {
        for (index in 0 until island.childCount) {
            val child = island.getChildAt(index)
            if (child is ImageView && child.visibility == View.VISIBLE) {
                return true
            }
        }
        return false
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
