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

import android.app.Instrumentation
import android.app.UiModeManager
import android.content.Context
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Rect
import android.os.Build
import android.util.AttributeSet
import android.util.Log
import android.util.Xml
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.TextureView
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityNodeProvider
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.ScrollView
import android.widget.TextView
import androidx.recyclerview.widget.RecyclerView
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import androidx.core.widget.NestedScrollView
import androidx.lifecycle.Lifecycle
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.BeforeClass
import org.junit.Test
import org.junit.runner.RunWith
import java.io.StringReader
import java.util.Collections
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.abs
import kotlin.math.roundToInt

@RunWith(AndroidJUnit4::class)
class PAGXViewTest {

    companion object {
        private const val BASIC_WIDTH = 375
        private const val BASIC_HEIGHT = 200
        private const val VALUES_SIZE = 160
        private const val ROLES_WIDTH = 375
        private const val ROLES_HEIGHT = 200
        private const val SLOTS_VIEW_WIDTH = 750
        private const val SLOTS_VIEW_HEIGHT = 400
        private const val SLOT_NAME = "redeemInput"
        private const val SLOT_ID = "slot_redeemInput"
        private const val SHOW_SLOT_FIELD = "showSlot"
        private const val REGISTERED_FONT_FAMILY = "Noto Sans CJK SC"
        private const val MISSING_FONT_FAMILY = "PAGX Test Missing"

        // The CJK sample: two text layers with the same string and size, one per system family,
        // so a test can tell the registered faces apart from a fallback face.
        private const val CJK_FAMILY = "Noto Sans CJK SC"
        private const val CJK_SECOND_FAMILY = "Noto Serif CJK SC"
        private const val CJK_STYLE = "Regular"
        private const val CJK_WIDTH = 375
        private const val CJK_HEIGHT = 200
        private const val CJK_FIRST_TOP = 20
        private const val CJK_SECOND_TOP = 110
        private const val CJK_BAND_HEIGHT = 70

        // Role rectangles of the samples, as reported by the pagx command line tool.
        private const val CLAIM_CENTER_X = 80f
        private const val CLAIM_CENTER_Y = 64f
        private const val DETAIL_CENTER_X = 260f
        private const val DETAIL_CENTER_Y = 64f
        private const val EMPTY_X = 300f
        private const val EMPTY_Y = 160f
        private const val LEFT_EDGE_X = 79f
        private const val RIGHT_EDGE_X = 81f
        private const val PAIR_Y = 160f
        private const val SLOT_X = 36f
        private const val SLOT_Y = 72f
        private const val SLOT_WIDTH = 303f
        private const val SLOT_HEIGHT = 44f
        private const val CARD_LABEL_X = 180f
        private const val CARD_LABEL_Y = 48f
        private const val BUTTON_CLASS_NAME = "android.widget.Button"

        // Rectangles of the animated sample, as reported by the pagx command line tool.
        private const val MOTION_WIDTH = 375
        private const val MOTION_HEIGHT = 200
        private const val MOVER_START_X = 20
        private const val MOVER_END_X = 315
        private const val MOVER_TOP = 80
        private const val MOVER_SIZE = 40
        private const val MOVER_ROW_Y = 100
        private const val DOT_X = 30
        private const val DOT_Y = 150
        private const val DOT_SIZE = 20
        private const val MOTION_SLOT_X = 200f
        private const val MOTION_SLOT_Y = 140f
        private const val MOTION_SLOT_WIDTH = 155f
        private const val MOTION_SLOT_HEIGHT = 40f
        private const val MOTION_SLOT_NAME = "banner"
        private const val MOTION_SLOT_ID = "slot_banner"
        private const val MOTION_HOTSPOT_X = 40f
        private const val MOTION_HOTSPOT_Y = 100f
        private const val STATE_HOTSPOT_X = 40f
        private const val STATE_HOTSPOT_Y = 100f
        private const val RED = 0xFFFF3B30.toInt()
        private const val BLUE = 0xFF2D6CDF.toInt()
        private const val WHITE = 0xFFFFFFFF.toInt()
        private const val FREEZE_WAIT_MS = 600L
        // The first frame is slowed down so that a timeline that counted the draw towards its
        // clock would be far past the start by the time the frame is shown.
        private const val FIRST_FRAME_DELAY_MS = 300L
        // The half-second timeline of once.pag advances at most one frame interval of 16.7 ms on
        // its first step.
        private const val FIRST_FRAME_PROGRESS_LIMIT = 0.1

        // The playback samples move a square between MoverStartX and MoverEndX in half a second.
        // A ping-pong timeline needs twice that for one full period.
        private const val PLAYBACK_PERIOD_MS = 500L
        private const val PLAYBACK_TIMEOUT_MS = 10000L

        // The scrolling sample: 375 x 1800 design pixels shown in a 375 x 600 view, so the strips
        // cover the content in windows of 600 pixels.
        private const val SCROLL_WIDTH = 375
        private const val SCROLL_HEIGHT = 1800
        private const val SCROLL_VIEW_HEIGHT = 600
        private const val SCROLL_SLOT_NAME = "banner"
        private const val SCROLL_SLOT_ID = "slot_banner"
        private const val SCROLL_SLOT_X = 20f
        private const val SCROLL_SLOT_Y = 900f
        private const val SCROLL_SLOT_WIDTH = 335f
        private const val SCROLL_SLOT_HEIGHT = 60f
        private const val SCROLL_MARKER_TOP = 880f
        private const val SCROLL_MARKER_HEIGHT = 20f
        private const val SCROLL_TOP_HOTSPOT_TOP = 40f
        private const val SCROLL_BOTTOM_HOTSPOT_TOP = 1720f
        private const val SCROLL_HOTSPOT_HEIGHT = 60f
        private const val SCROLL_TOP_INSET = 47
        private const val SCROLL_BOTTOM_INSET = 34
        private const val SCROLL_STEP = 120
        private const val MARKER_COLOR = 0xFF00FF00.toInt()
        private const val BAND6_COLOR = 0xFF00897B.toInt()
        private const val SLOT_VIEW_COLOR = 0xFF101010.toInt()

        // The width a static island is resized to, and the size a scroll island is rotated to.
        private const val RESIZE_WIDTH = 768
        private const val ROTATE_WIDTH = 600
        private const val ROTATE_HEIGHT = 375
        // The middle of the second screen of the scrolling sample, in design pixels.
        private const val ROTATE_OFFSET = 900
        private const val ROTATE_DESIGN_TOP = 900
        private const val BAND9_COLOR = 0xFFFDD835.toInt()
        private const val BAND0_COLOR = 0xFFE53935.toInt()

        // The tall sample: 375 x 2400 design pixels inside an outer native scroll container. The
        // island is taller than two window heights, so it must not be drawn into one surface.
        private const val TALL_WIDTH = 375
        private const val TALL_HEIGHT = 2400
        private const val TALL_SLOT_NAME = "banner"
        private const val TALL_SLOT_ID = "slot_banner"
        private const val TALL_SLOT_X = 20f
        private const val TALL_SLOT_Y = 1200f
        private const val TALL_SLOT_WIDTH = 335f
        private const val TALL_SLOT_HEIGHT = 60f
        private const val TALL_MARKER_TOP = 1180f
        private const val TALL_MARKER_HEIGHT = 20f
        private const val TALL_MARKER_SAMPLE_X = 200
        // A column that is outside the marker and the slot, so every band can be probed by color.
        private const val TALL_BAND_SAMPLE_X = 1100
        private const val TALL_TOP_HOTSPOT_TOP = 40f
        private const val TALL_MID_HOTSPOT_TOP = 1150f
        private const val TALL_BOTTOM_HOTSPOT_TOP = 2300f
        private const val TALL_HOTSPOT_HEIGHT = 60f
        private const val TALL_STEP = 360
        // The island is shown three times its design size so that it is taller than two window
        // heights on the devices the tests run on.
        private const val TALL_VIEW_WIDTH = 1125
        private const val TALL_VIEW_HEIGHT = 7200
        private const val TALL_BAND_HEIGHT = 100f
        private val TALL_BAND_COLORS = intArrayOf(
            0xFFE53935.toInt(), 0xFFD81B60.toInt(), 0xFF8E24AA.toInt(), 0xFF5E35B1.toInt(),
            0xFF3949AB.toInt(), 0xFF1E88E5.toInt(), 0xFF00897B.toInt(), 0xFF43A047.toInt(),
            0xFF7CB342.toInt(), 0xFFFDD835.toInt(), 0xFFFB8C00.toInt(), 0xFFF4511E.toInt(),
            0xFF6D4C41.toInt(), 0xFF546E7A.toInt(), 0xFF00ACC1.toInt(), 0xFFC0CA33.toInt(),
            0xFFFFB300.toInt(), 0xFFF06292.toInt()
        )

        // The offsets and the progress the recreation test records before the activity is rebuilt.
        private const val RECREATE_OFFSET = 700
        private const val RECREATE_PROGRESS = 0.5
        private const val RECREATE_MOVER_X = 167
        private const val RECREATE_MOVER_LEFT_X = 100
        private const val RECREATE_FIRST_FRAMES = 2

        // The ten-screen scrolling sample. It repeats the structure of the three-screen one, so the
        // memory a page costs can be compared between the two lengths.
        private const val LONG_WIDTH = 375
        private const val LONG_HEIGHT = 6000
        private const val LONG_SLOT_NAME = "banner"
        private const val LONG_SLOT_ID = "slot_banner"
        private const val LONG_SLOT_X = 20f
        private const val LONG_SLOT_Y = 2700f
        private const val LONG_SLOT_WIDTH = 335f
        private const val LONG_SLOT_HEIGHT = 60f
        private const val LONG_TOP_HOTSPOT_TOP = 40f
        private const val LONG_MID_HOTSPOT_TOP = 2950f
        private const val LONG_BOTTOM_HOTSPOT_TOP = 5920f
        private const val LONG_HOTSPOT_HEIGHT = 60f
        private const val LONG_STEP = 240
        // A mounted render surface stores four bytes per pixel.
        private const val BYTES_PER_PIXEL = 4
        private const val MEMORY_TOLERANCE = 0.1

        // The tablet sample: 375 x 200 design pixels with fine detail, shown at four times its
        // design width so that a surface rendered below the scale of the view shows blurred edges.
        private const val TABLET_WIDTH = 375
        private const val TABLET_HEIGHT = 200
        private const val TABLET_ZOOM = 4
        private const val TABLET_PIXEL_WIDTH = TABLET_WIDTH * TABLET_ZOOM
        private const val TABLET_PIXEL_HEIGHT = TABLET_HEIGHT * TABLET_ZOOM
        private const val TABLET_REFERENCE = "tablet_4x.png"
        private const val TABLET_TOLERANCE = 0.005

        // The two islands of a list item, and the points the tests read their colors at.
        private const val STAR_WIDTH = 100
        private const val STAR_HEIGHT = 20
        private const val STAR_SAMPLE_X = 10
        private const val STAR_SAMPLE_Y = 10
        private const val BADGE_WIDTH = 60
        private const val BADGE_HEIGHT = 24
        private const val BADGE_SAMPLE_X = 5
        private const val BADGE_SAMPLE_Y = 12
        // The item the reuse test scrolls to, and how hard the fling test throws the list.
        private const val LIST_REUSE_POSITION = 29
        private const val LIST_FLING_VELOCITY = 12000
        private const val LIST_FLING_MS = 4000L
        // The default capacity of the recycled view pool of a list, which is also the number of
        // render surfaces a view keeps while it is out of the window.
        private const val LIST_POOL_CAPACITY = 5

        @BeforeClass
        @JvmStatic
        fun registerFont() {
            assertTrue(PAGXFonts.registerSystem("Noto Sans CJK SC", "Regular"))
        }
    }

    @Test
    fun fallback_then_first_frame() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val fallback = viewContext.assets.open("basic.png").use { BitmapFactory.decodeStream(it) }
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(basicSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.measure(
                    View.MeasureSpec.makeMeasureSpec(BASIC_WIDTH, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(BASIC_HEIGHT, View.MeasureSpec.EXACTLY)
                )
                pagxView.layout(0, 0, BASIC_WIDTH, BASIC_HEIGHT)
                val before = Bitmap.createBitmap(BASIC_WIDTH, BASIC_HEIGHT, Bitmap.Config.ARGB_8888)
                pagxView.draw(Canvas(before))
                assertBitmapsClose(fallback, before)
                activity.content.addView(pagxView, FrameLayout.LayoutParams(BASIC_WIDTH, BASIC_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val rendered = awaitTextureContent(view!!, BASIC_WIDTH, BASIC_HEIGHT)
            assertBitmapsClose(fallback, rendered)
            scenario.onActivity {
                assertFallbackHidden(view!!)
            }
        }
    }

    @Test
    fun scale_by_width() {
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                for (width in intArrayOf(375, 414, 360)) {
                    val view = PAGXView(InstrumentationRegistry.getInstrumentation().context)
                    view.setSpec(basicSpec())
                    view.measure(
                        View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED)
                    )
                    val expected = BASIC_HEIGHT.toFloat() * width / BASIC_WIDTH
                    assertEquals("Unexpected height for width $width.",
                        expected, view.measuredHeight.toFloat(), 1f)
                }
            }
        }
    }

    @Test
    fun values_all_types() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val fallback = viewContext.assets.open("values.png").use { BitmapFactory.decodeStream(it) }
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val redImage = Bitmap.createBitmap(4, 4, Bitmap.Config.ARGB_8888)
                redImage.eraseColor(0xFFFF0000.toInt())
                val pagxView = PAGXView(viewContext)
                pagxView.setValue(PAGXKey.color("tint"), 0xFF00FF00.toInt())
                pagxView.setValue(PAGXKey.number("opacity"), 0.0)
                pagxView.setValue(PAGXKey.boolean("visible"), false)
                pagxView.setValue(PAGXKey.image("photo"), PAGXImage.fromBitmap(redImage))
                pagxView.setValue(PAGXKey.string("title"), "Hello PAGX")
                pagxView.setSpec(valuesSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(VALUES_SIZE, VALUES_SIZE))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val rendered = awaitTextureContent(view!!, VALUES_SIZE, VALUES_SIZE)
            assertEquals(0xFF00FF00.toInt(), rendered.getPixel(20, 20))
            assertEquals(0, Color.alpha(rendered.getPixel(60, 20)))
            assertEquals(0, Color.alpha(rendered.getPixel(100, 20)))
            assertEquals(0xFFFF0000.toInt(), rendered.getPixel(20, 60))
            assertTrue("The string field did not update the text.",
                countVisible(rendered, 80, 120) > countVisible(fallback, 80, 120))
        }
    }

    @Test
    fun hotspot_tap() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        val pressed = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(hotspotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                pagxView.setOnHotspotPressedListener { id, isPressed ->
                    pressed.add(id + ":" + isPressed)
                }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val slop = ViewConfiguration.get(viewContext).scaledTouchSlop.toFloat()
            val longPressTimeout = ViewConfiguration.getLongPressTimeout().toLong()
            var pressedAfterSlideMove: List<String>? = null
            instrumentation.runOnMainSync {
                val pagxView = view!!
                tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
                tap(pagxView, DETAIL_CENTER_X, DETAIL_CENTER_Y)
                tap(pagxView, EMPTY_X, EMPTY_Y)
                val slideX = CLAIM_CENTER_X - 50f
                dispatchTouch(pagxView, MotionEvent.ACTION_DOWN, slideX, CLAIM_CENTER_Y, 0L, 0L)
                dispatchTouch(
                    pagxView, MotionEvent.ACTION_MOVE, slideX + slop + 1f, CLAIM_CENTER_Y, 0L, 20L
                )
                pressedAfterSlideMove = ArrayList(pressed)
                dispatchTouch(
                    pagxView, MotionEvent.ACTION_UP, slideX + slop + 1f, CLAIM_CENTER_Y, 0L, 40L
                )
                slide(pagxView, LEFT_EDGE_X, PAIR_Y, RIGHT_EDGE_X - LEFT_EDGE_X, 0f)
                hold(pagxView, DETAIL_CENTER_X, DETAIL_CENTER_Y, longPressTimeout + 200L)
            }
            assertEquals(
                listOf(
                    "hs_claimCoupon:true", "hs_claimCoupon:false",
                    "hs_openDetail:true", "hs_openDetail:false",
                    "hs_claimCoupon:true", "hs_claimCoupon:false"
                ),
                pressedAfterSlideMove
            )
            assertEquals(listOf("hs_claimCoupon", "hs_openDetail"), tapped)
            assertEquals(
                listOf(
                    "hs_claimCoupon:true", "hs_claimCoupon:false",
                    "hs_openDetail:true", "hs_openDetail:false",
                    "hs_claimCoupon:true", "hs_claimCoupon:false",
                    "hs_left:true", "hs_left:false",
                    "hs_openDetail:true", "hs_openDetail:false"
                ),
                pressed
            )
        }
    }

    @Test
    fun hotspot_hidden() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        val pressed = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(hotspotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                pagxView.setOnHotspotPressedListener { id, isPressed ->
                    pressed.add(id + ":" + isPressed)
                }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            instrumentation.runOnMainSync {
                val pagxView = view!!
                tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
                pagxView.setValue(PAGXKey.boolean("showClaim"), false)
                tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
                pagxView.setValue(PAGXKey.boolean("showClaim"), true)
                tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
            }
            assertEquals(listOf("hs_claimCoupon", "hs_claimCoupon"), tapped)
            assertEquals(
                listOf(
                    "hs_claimCoupon:true", "hs_claimCoupon:false",
                    "hs_claimCoupon:true", "hs_claimCoupon:false"
                ),
                pressed
            )
        }
    }

    @Test
    fun slot_layout() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val slot = View(viewContext)
                pagxView.setSlotView(SLOT_NAME, slot)
                pagxView.setSpec(slotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SLOTS_VIEW_WIDTH, SLOTS_VIEW_HEIGHT)
                )
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val scale = SLOTS_VIEW_WIDTH.toFloat() / ROLES_WIDTH
            val frame = awaitSlotFrame(
                instrumentation, slotView!!,
                SLOT_X * scale, SLOT_Y * scale, SLOT_WIDTH * scale, SLOT_HEIGHT * scale
            )
            assertEquals("Unexpected slot left.", SLOT_X * scale, frame.left.toFloat(), 1f)
            assertEquals("Unexpected slot top.", SLOT_Y * scale, frame.top.toFloat(), 1f)
            assertEquals("Unexpected slot width.", SLOT_WIDTH * scale, frame.width().toFloat(), 1f)
            assertEquals("Unexpected slot height.", SLOT_HEIGHT * scale, frame.height().toFloat(), 1f)
            scenario.onActivity {
                assertEquals(View.VISIBLE, slotView!!.visibility)
                assertEquals(SLOTS_VIEW_WIDTH, view!!.width)
            }
        }
    }

    @Test
    fun slot_touch() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var input: EditText? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val editText = EditText(viewContext)
                pagxView.setSlotView(SLOT_NAME, editText)
                pagxView.setSpec(slotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
                input = editText
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val frame = awaitSlotFrame(
                instrumentation, input!!, SLOT_X, SLOT_Y, SLOT_WIDTH, SLOT_HEIGHT
            )
            assertEquals("Unexpected slot left.", SLOT_X, frame.left.toFloat(), 1f)
            assertEquals("Unexpected slot top.", SLOT_Y, frame.top.toFloat(), 1f)
            instrumentation.runOnMainSync {
                tap(view!!, SLOT_X + 20f, SLOT_Y + 20f)
            }
            instrumentation.waitForIdleSync()
            assertTrue("The input in the slot did not take focus.", input!!.isFocused)
            assertEquals(emptyList<String>(), tapped)
            type(instrumentation, "abc")
            assertEquals("abc", input!!.text.toString())
            instrumentation.runOnMainSync {
                tap(view!!, CARD_LABEL_X, CARD_LABEL_Y)
            }
            instrumentation.waitForIdleSync()
            assertEquals(listOf("hs_card"), tapped)
            instrumentation.runOnMainSync {
                val manager = viewContext.getSystemService(Context.INPUT_METHOD_SERVICE)
                    as InputMethodManager
                manager.showSoftInput(input!!, 0)
            }
            instrumentation.waitForIdleSync()
            val afterKeyboard = awaitSlotFrame(
                instrumentation, input!!, SLOT_X, SLOT_Y, SLOT_WIDTH, SLOT_HEIGHT
            )
            assertEquals("The slot moved when the keyboard appeared.",
                SLOT_X, afterKeyboard.left.toFloat(), 1f)
            assertEquals("The slot moved when the keyboard appeared.",
                SLOT_Y, afterKeyboard.top.toFloat(), 1f)
            assertEquals("The slot changed size when the keyboard appeared.",
                SLOT_WIDTH, afterKeyboard.width().toFloat(), 1f)
            assertEquals("The slot changed size when the keyboard appeared.",
                SLOT_HEIGHT, afterKeyboard.height().toFloat(), 1f)
            scenario.onActivity {
                assertEquals(ROLES_WIDTH, view!!.width)
                assertEquals(ROLES_HEIGHT, view!!.height)
            }
            // A slot view that does not handle touches still keeps the hotspot out of the slot area.
            val plainSlot = View(viewContext)
            instrumentation.runOnMainSync {
                view!!.setSlotView(SLOT_NAME, plainSlot)
            }
            val plainFrame = awaitSlotFrame(
                instrumentation, plainSlot, SLOT_X, SLOT_Y, SLOT_WIDTH, SLOT_HEIGHT
            )
            assertEquals("Unexpected slot left.", SLOT_X, plainFrame.left.toFloat(), 1f)
            assertEquals("Unexpected slot top.", SLOT_Y, plainFrame.top.toFloat(), 1f)
            instrumentation.runOnMainSync {
                tap(view!!, SLOT_X + 20f, SLOT_Y + 20f)
            }
            instrumentation.waitForIdleSync()
            assertEquals(listOf("hs_card"), tapped)
        }
    }

    @Test
    fun a11y() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(hotspotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val nodes = awaitHotspotNodes(
                view!!, listOf("hs_claimCoupon", "hs_openDetail", "hs_left", "hs_right")
            )
            for (node in nodes) {
                assertEquals("The hotspot is not exposed as a button.",
                    BUTTON_CLASS_NAME, node.className)
                assertTrue("The hotspot node is not clickable.", node.isClickable)
            }
            assertNodeRect(nodes[0], 20f, 40f, 120f, 48f)
            assertNodeRect(nodes[1], 200f, 40f, 120f, 48f)
            assertNodeRect(nodes[2], 20f, 140f, 60f, 40f)
            assertNodeRect(nodes[3], 80f, 140f, 60f, 40f)
            instrumentation.runOnMainSync {
                nodes[1].performAction(AccessibilityNodeInfo.ACTION_CLICK)
            }
            assertEquals(listOf("hs_openDetail"), awaitTapped(tapped, listOf("hs_openDetail")))
            instrumentation.runOnMainSync {
                view!!.setValue(PAGXKey.boolean("showClaim"), false)
            }
            val hidden = awaitHotspotNodes(
                view!!, listOf("hs_openDetail", "hs_left", "hs_right")
            )
            assertEquals(
                listOf("hs_openDetail", "hs_left", "hs_right"),
                hidden.map { it.viewIdResourceName }
            )
        }
    }

    @Test
    fun hotspot_label() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(labelsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            assertEquals(
                mapOf(
                    "hs_claimCoupon" to "SAVE5 claim",
                    "hs_openDetail" to "Details",
                    "hs_openCategory_waimai" to "openCategory",
                    "hs_literalBraces" to "{couponTitle}"
                ),
                awaitHotspotLabels(
                    view!!,
                    mapOf(
                        "hs_claimCoupon" to "SAVE5 claim",
                        "hs_openDetail" to "Details",
                        "hs_openCategory_waimai" to "openCategory",
                        "hs_literalBraces" to "{couponTitle}"
                    )
                )
            )
            instrumentation.runOnMainSync {
                view!!.setValue(PAGXKey.string("couponTitle"), "SAVE10")
            }
            assertEquals(
                mapOf(
                    "hs_claimCoupon" to "SAVE10 claim",
                    "hs_openDetail" to "Details",
                    "hs_openCategory_waimai" to "openCategory",
                    "hs_literalBraces" to "{couponTitle}"
                ),
                awaitHotspotLabels(
                    view!!,
                    mapOf(
                        "hs_claimCoupon" to "SAVE10 claim",
                        "hs_openDetail" to "Details",
                        "hs_openCategory_waimai" to "openCategory",
                        "hs_literalBraces" to "{couponTitle}"
                    )
                )
            )
            instrumentation.runOnMainSync {
                view!!.setHotspotLabel("hs_openDetail", "Open details")
                view!!.setHotspotLabel("hs_openCategory_waimai", "Waimai")
            }
            assertEquals(
                mapOf(
                    "hs_claimCoupon" to "SAVE10 claim",
                    "hs_openDetail" to "Open details",
                    "hs_openCategory_waimai" to "Waimai",
                    "hs_literalBraces" to "{couponTitle}"
                ),
                awaitHotspotLabels(
                    view!!,
                    mapOf(
                        "hs_claimCoupon" to "SAVE10 claim",
                        "hs_openDetail" to "Open details",
                        "hs_openCategory_waimai" to "Waimai",
                        "hs_literalBraces" to "{couponTitle}"
                    )
                )
            )
        }
    }

    @Test
    fun degrade_requires() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val errors = ArrayList<String>()
        val tapped = ArrayList<String>()
        var firstFrameDelivered = false
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                pagxView.setOnFirstFrameListener { firstFrameDelivered = true }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                pagxView.setSpec(degradedSpec())
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            Thread.sleep(500)
            assertEquals(
                listOf(PAGXError.UNSUPPORTED_FEATURE),
                errors.map { it.substringBefore(":").toInt() }
            )
            assertTrue("The error does not name the missing capability.",
                errors[0].contains("futureFeature"))
            assertFalse("The degraded view drew a first frame.", firstFrameDelivered)
            scenario.onActivity {
                assertFallbackVisible(view!!)
            }
            instrumentation.runOnMainSync {
                val pagxView = view!!
                tap(pagxView, 50f, 160f)
                tap(pagxView, 260f, 160f)
                tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
            }
            assertEquals(
                listOf("hs_claimCoupon", "hs_openDetail"),
                awaitTapped(tapped, listOf("hs_claimCoupon", "hs_openDetail"))
            )
            val nodes = awaitHotspotNodes(view!!, listOf("hs_claimCoupon", "hs_openDetail"))
            assertEquals(
                listOf("Claim", "openDetail"),
                nodes.map { it.contentDescription?.toString() }
            )
            assertNodeRect(nodes[0], 20f, 140f, 60f, 40f)
            assertNodeRect(nodes[1], 200f, 140f, 120f, 40f)
        }
    }

    @Test
    fun degrade_load_failed() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val errors = ArrayList<String>()
        val tapped = ArrayList<String>()
        var firstFrameDelivered = false
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                pagxView.setOnFirstFrameListener { firstFrameDelivered = true }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                pagxView.setSpec(missingAssetSpec())
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            assertEquals(
                listOf(PAGXError.LOAD_FAILED),
                awaitErrors(errors, 1).map { it.substringBefore(":").toInt() }
            )
            assertTrue("The error does not name the asset.", errors[0].contains("missing.pag"))
            assertFalse("The degraded view drew a first frame.", firstFrameDelivered)
            scenario.onActivity {
                assertFallbackVisible(view!!)
            }
            instrumentation.runOnMainSync {
                val pagxView = view!!
                tap(pagxView, 50f, 160f)
                tap(pagxView, 260f, 160f)
                tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
            }
            assertEquals(
                listOf("hs_claimCoupon", "hs_openDetail"),
                awaitTapped(tapped, listOf("hs_claimCoupon", "hs_openDetail"))
            )
            val nodes = awaitHotspotNodes(view!!, listOf("hs_claimCoupon", "hs_openDetail"))
            assertNodeRect(nodes[0], 20f, 140f, 60f, 40f)
            assertNodeRect(nodes[1], 200f, 140f, 120f, 40f)
        }
    }

    @Test
    fun degrade_gpu_unavailable() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val errors = ArrayList<String>()
        val tapped = ArrayList<String>()
        var firstFrameDelivered = false
        PAGXRenderTarget.setTestForceGPUUnavailable(true)
        try {
            ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
                var view: PAGXView? = null
                scenario.onActivity { activity ->
                    val pagxView = PAGXView(viewContext)
                    pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                    pagxView.setOnFirstFrameListener { firstFrameDelivered = true }
                    pagxView.setOnHotspotListener { id -> tapped.add(id) }
                    pagxView.setSpec(declaredRectSpec())
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT)
                    )
                    view = pagxView
                }
                assertEquals(
                    listOf(PAGXError.GPU_UNAVAILABLE),
                    awaitErrors(errors, 1).map { it.substringBefore(":").toInt() }
                )
                assertFalse("The degraded view drew a first frame.", firstFrameDelivered)
                scenario.onActivity {
                    assertFallbackVisible(view!!)
                }
                instrumentation.runOnMainSync {
                    val pagxView = view!!
                    tap(pagxView, 50f, 160f)
                    tap(pagxView, 260f, 160f)
                    tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
                }
                assertEquals(
                    listOf("hs_claimCoupon", "hs_openDetail"),
                    awaitTapped(tapped, listOf("hs_claimCoupon", "hs_openDetail"))
                )
                val nodes = awaitHotspotNodes(view!!, listOf("hs_claimCoupon", "hs_openDetail"))
                assertNodeRect(nodes[0], 20f, 140f, 60f, 40f)
                assertNodeRect(nodes[1], 200f, 140f, 120f, 40f)
            }
        } finally {
            PAGXRenderTarget.setTestForceGPUUnavailable(false)
        }
    }

    @Test
    fun degrade_target_creation_failed() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val errors = ArrayList<String>()
        val tapped = ArrayList<String>()
        var firstFrameDelivered = false
        PAGXRenderTarget.setTestForceTargetCreationFailure(true)
        try {
            ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
                var view: PAGXView? = null
                scenario.onActivity { activity ->
                    val pagxView = PAGXView(viewContext)
                    pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                    pagxView.setOnFirstFrameListener { firstFrameDelivered = true }
                    pagxView.setOnHotspotListener { id -> tapped.add(id) }
                    pagxView.setSpec(declaredRectSpec())
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT)
                    )
                    view = pagxView
                }
                assertEquals(
                    listOf(PAGXError.LOAD_FAILED),
                    awaitErrors(errors, 1).map { it.substringBefore(":").toInt() }
                )
                assertTrue("The error does not name the render target.", errors[0].contains("render target"))
                assertFalse("The degraded view drew a first frame.", firstFrameDelivered)
                scenario.onActivity {
                    assertFallbackVisible(view!!)
                }
                instrumentation.runOnMainSync {
                    val pagxView = view!!
                    tap(pagxView, 50f, 160f)
                    tap(pagxView, 260f, 160f)
                    tap(pagxView, CLAIM_CENTER_X, CLAIM_CENTER_Y)
                }
                assertEquals(
                    listOf("hs_claimCoupon", "hs_openDetail"),
                    awaitTapped(tapped, listOf("hs_claimCoupon", "hs_openDetail"))
                )
                val nodes = awaitHotspotNodes(view!!, listOf("hs_claimCoupon", "hs_openDetail"))
                assertNodeRect(nodes[0], 20f, 140f, 60f, 40f)
                assertNodeRect(nodes[1], 200f, 140f, 120f, 40f)
            }
        } finally {
            PAGXRenderTarget.setTestForceTargetCreationFailure(false)
        }
    }

    @Test
    fun degrade_snapshot_shows_fallback() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val fallback = viewContext.assets.open("basic.png").use { BitmapFactory.decodeStream(it) }
        val errors = ArrayList<String>()
        PAGXRenderTarget.setTestForceGPUUnavailable(true)
        try {
            ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
                var view: PAGXView? = null
                scenario.onActivity { activity ->
                    val pagxView = PAGXView(viewContext)
                    pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                    pagxView.setSpec(mismatchedFallbackSpec())
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT)
                    )
                    view = pagxView
                }
                assertEquals(
                    listOf(PAGXError.GPU_UNAVAILABLE),
                    awaitErrors(errors, 1).map { it.substringBefore(":").toInt() }
                )
                // The island itself still renders offscreen, so the snapshot has to hold the
                // fallback image the degraded view shows on screen instead of the scene.
                val snapshotHolder = arrayOfNulls<Bitmap>(1)
                instrumentation.runOnMainSync { snapshotHolder[0] = view!!.snapshot() }
                assertBitmapsClose(fallback, snapshotHolder[0]!!)
            }
        } finally {
            PAGXRenderTarget.setTestForceGPUUnavailable(false)
        }
    }

    @Test
    fun first_frame_redelivery() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val redelivered = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(basicSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(BASIC_WIDTH, BASIC_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            // The listener is attached after the first frame was delivered, so it is called at once.
            instrumentation.runOnMainSync {
                view!!.setOnFirstFrameListener { redelivered.countDown() }
            }
            assertTrue(
                "The listener attached after the first frame was not called.",
                redelivered.await(5, TimeUnit.SECONDS)
            )
        }
    }

    @Test
    fun error_redelivery() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val errors = ArrayList<String>()
        val redelivered = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                pagxView.setSpec(missingAssetSpec())
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            awaitErrors(errors, 1)
            // The listener is attached after the error was delivered, so it is called at once.
            instrumentation.runOnMainSync {
                view!!.setOnErrorListener { code, message -> redelivered.add("$code:$message") }
            }
            assertEquals(
                listOf(PAGXError.LOAD_FAILED),
                awaitErrors(redelivered, 1).map { it.substringBefore(":").toInt() }
            )
        }
    }

    @Test
    fun freeze_progress() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrameImage = viewContext.assets.open("motion.png").use { BitmapFactory.decodeStream(it) }
        val stateImage = viewContext.assets.open("states.png").use { BitmapFactory.decodeStream(it) }
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        var view: PAGXView? = null
        var slotView: View? = null
        PAGXView.testFreezeProgress = 0.0
        try {
            ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
                scenario.onActivity { activity ->
                    val pagxView = PAGXView(viewContext)
                    val slot = View(viewContext)
                    pagxView.setSlotView(MOTION_SLOT_NAME, slot)
                    pagxView.setSpec(motionSpec())
                    pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                    pagxView.setOnHotspotListener { id -> tapped.add(id) }
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                    )
                    view = pagxView
                    slotView = slot
                }
                assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
                val frozen = awaitTextureContent(view!!, MOTION_WIDTH, MOTION_HEIGHT)
                assertBitmapsClose(firstFrameImage, frozen)
                assertEquals("The frozen square is not at the start.", RED, frozen.getPixel(MOVER_START_X + 1, MOVER_ROW_Y))
                assertEquals("The frozen square moved past the start.", WHITE, frozen.getPixel(MOVER_END_X, MOVER_ROW_Y))

                // A frozen view keeps its first frame while time passes and ignores play().
                Thread.sleep(FREEZE_WAIT_MS)
                instrumentation.runOnMainSync { view!!.play() }
                Thread.sleep(FREEZE_WAIT_MS)
                val later = awaitTextureContent(view!!, MOTION_WIDTH, MOTION_HEIGHT)
                assertBitmapsClose(firstFrameImage, later)

                // Values, hotspots and slots keep working while the timeline is frozen.
                instrumentation.runOnMainSync {
                    view!!.setValue(PAGXKey.boolean("showDot"), false)
                    tap(view!!, MOTION_HOTSPOT_X, MOTION_HOTSPOT_Y)
                }
                val withoutDot = awaitPixel(view!!, MOTION_WIDTH, MOTION_HEIGHT, DOT_X, DOT_Y, WHITE)
                assertEquals("The hotspot is not reported while frozen.", listOf("hs_mover"), tapped)
                val frame = awaitSlotFrame(
                    instrumentation, slotView!!,
                    MOTION_SLOT_X, MOTION_SLOT_Y, MOTION_SLOT_WIDTH, MOTION_SLOT_HEIGHT
                )
                assertEquals("Unexpected slot left.", MOTION_SLOT_X, frame.left.toFloat(), 1f)
                assertEquals("Unexpected slot top.", MOTION_SLOT_Y, frame.top.toFloat(), 1f)
            }

            // A state machine stays in its initial state while frozen.
            val stateFrame = CountDownLatch(1)
            var stateView: PAGXView? = null
            ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
                scenario.onActivity { activity ->
                    val pagxView = PAGXView(viewContext)
                    pagxView.setSpec(statesSpec())
                    pagxView.setOnFirstFrameListener { stateFrame.countDown() }
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                    )
                    stateView = pagxView
                }
                assertTrue("The first frame was not drawn.", stateFrame.await(10, TimeUnit.SECONDS))
                Thread.sleep(FREEZE_WAIT_MS)
                val frozen = awaitTextureContent(stateView!!, MOTION_WIDTH, MOTION_HEIGHT)
                assertBitmapsClose(stateImage, frozen)
            }
        } finally {
            PAGXView.testFreezeProgress = null
        }

        // Without the freeze the same asset plays on its own, so the checks above can fail.
        val playingFrame = CountDownLatch(1)
        var playingView: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(motionSpec())
                pagxView.setOnFirstFrameListener { playingFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                playingView = pagxView
            }
            assertTrue("The first frame was not drawn.", playingFrame.await(10, TimeUnit.SECONDS))
            val moved = awaitMovedSquare(playingView!!)
            assertTrue(
                "The square did not move without the freeze.",
                    moved.getPixel(MOVER_END_X, MOVER_ROW_Y) != WHITE ||
                    moved.getPixel(MOVER_START_X + 1, MOVER_ROW_Y) != RED
            )
        }
    }

    @Test
    fun playback_end() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val ended = AtomicInteger(0)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(onceSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnPlaybackEndListener { ended.incrementAndGet() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            awaitPlaybackEnd(ended, 1)

            // A timeline that plays once stops on its last frame and stays there.
            val last = awaitPixel(view!!, MOTION_WIDTH, MOTION_HEIGHT, MOVER_END_X + 1, MOVER_ROW_Y, RED)
            assertEquals("The square is not on its last frame.", RED, last.getPixel(MOVER_END_X + 1, MOVER_ROW_Y))
            assertEquals("The square left its last frame.", WHITE, last.getPixel(MOVER_START_X + 1, MOVER_ROW_Y))
            Thread.sleep(PLAYBACK_PERIOD_MS)
            val later = awaitTextureContent(view!!, MOTION_WIDTH, MOTION_HEIGHT)
            assertEquals("The square moved after the end.", RED, later.getPixel(MOVER_END_X + 1, MOVER_ROW_Y))
            assertEquals("The end was reported more than once.", 1, ended.get())

            // Playing again starts over and reports the end a second time.
            instrumentation.runOnMainSync { view!!.play() }
            awaitPlaybackEnd(ended, 2)
            val again = awaitPixel(view!!, MOTION_WIDTH, MOTION_HEIGHT, MOVER_END_X + 1, MOVER_ROW_Y, RED)
            assertEquals("The square did not stop again.", RED, again.getPixel(MOVER_END_X + 1, MOVER_ROW_Y))
        }
    }

    @Test
    fun timeline_starts_at_first_frame() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        var view: PAGXView? = null
        PAGXView.testFirstFrameDelay = FIRST_FRAME_DELAY_MS
        try {
            ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
                scenario.onActivity { activity ->
                    val pagxView = PAGXView(viewContext)
                    pagxView.setSpec(onceSpec())
                    pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                    )
                    view = pagxView
                }
                assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
                // The first frame shows the start of the timeline and the slow draw before it does
                // not count towards the clock.
                assertEquals(
                    "The first frame is past the start of the timeline.",
                    0.0,
                    view!!.testFirstFrameProgress,
                    0.0
                )
                // The first advance after the first frame is one frame interval, not the time the
                // slow first draw took.
                val first = awaitFirstAdvanceProgress(view!!)
                assertTrue(
                    "The timeline skipped the opening after the first frame: " + first,
                    first > 0.0 && first < FIRST_FRAME_PROGRESS_LIMIT
                )
            }
        } finally {
            PAGXView.testFirstFrameDelay = 0
        }
    }

    @Test
    fun auto_play_off() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val ended = AtomicInteger(0)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.autoPlay = false
                pagxView.setSpec(onceSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnPlaybackEndListener { ended.incrementAndGet() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))

            // Without autoplay the island stays on its first frame for longer than the timeline.
            Thread.sleep(PLAYBACK_PERIOD_MS * 2)
            var progress = -1.0
            instrumentation.runOnMainSync { progress = view!!.progress }
            assertEquals("The timeline advanced without play().", 0.0, progress, 0.0)
            val still = awaitTextureContent(view!!, MOTION_WIDTH, MOTION_HEIGHT)
            assertEquals("The square left its first frame.", RED, still.getPixel(MOVER_START_X + 1, MOVER_ROW_Y))
            assertEquals("The square reached its last frame.", WHITE, still.getPixel(MOVER_END_X + 1, MOVER_ROW_Y))
            assertEquals("The end was reported without playing.", 0, ended.get())

            // play() then follows the usual playback: the timeline plays once and stops at its end.
            instrumentation.runOnMainSync { view!!.play() }
            awaitPlaybackEnd(ended, 1)
            val last = awaitPixel(view!!, MOTION_WIDTH, MOTION_HEIGHT, MOVER_END_X + 1, MOVER_ROW_Y, RED)
            assertEquals("The square is not on its last frame.", WHITE, last.getPixel(MOVER_START_X + 1, MOVER_ROW_Y))
            Thread.sleep(PLAYBACK_PERIOD_MS)
            assertEquals("The end was reported more than once.", 1, ended.get())
        }
    }

    @Test
    fun playback_repeat_count() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val ended = AtomicInteger(0)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                // The asset loops forever, so a positive repeat count is the only thing that can end
                // it.
                pagxView.repeatCount = 2
                pagxView.setSpec(motionSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnPlaybackEndListener { ended.incrementAndGet() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            awaitPlaybackEnd(ended, 1)
            val last = awaitPixel(view!!, MOTION_WIDTH, MOTION_HEIGHT, MOVER_END_X + 1, MOVER_ROW_Y, RED)
            assertEquals("The square is not on its last frame.", RED, last.getPixel(MOVER_END_X + 1, MOVER_ROW_Y))
            assertEquals("The square left its last frame.", WHITE, last.getPixel(MOVER_START_X + 1, MOVER_ROW_Y))
            Thread.sleep(PLAYBACK_PERIOD_MS * 2)
            assertEquals("The end was reported more than once.", 1, ended.get())
        }
    }

    @Test
    fun playback_repeat_count_ping_pong() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val ended = AtomicInteger(0)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.repeatCount = 1
                pagxView.setSpec(pingPongSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnPlaybackEndListener { ended.incrementAndGet() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            awaitPlaybackEnd(ended, 1)

            // One period of a ping-pong timeline ends where it started.
            val last = awaitPixel(view!!, MOTION_WIDTH, MOTION_HEIGHT, MOVER_START_X + 1, MOVER_ROW_Y, RED)
            assertEquals("The square is not back at the start.", RED, last.getPixel(MOVER_START_X + 1, MOVER_ROW_Y))
            assertEquals("The square is not back at the start.", WHITE, last.getPixel(MOVER_END_X + 1, MOVER_ROW_Y))
        }
    }

    @Test
    fun playback_end_looping_asset() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val ended = AtomicInteger(0)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(motionSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnPlaybackEndListener { ended.incrementAndGet() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            Thread.sleep(PLAYBACK_PERIOD_MS * 3)
            assertEquals("A looping timeline reported its end.", 0, ended.get())
        }
    }

    @Test
    fun playback_end_state_machine() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val ended = AtomicInteger(0)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.repeatCount = 1
                pagxView.setSpec(statesSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnPlaybackEndListener { ended.incrementAndGet() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(MOTION_WIDTH, MOTION_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            Thread.sleep(PLAYBACK_PERIOD_MS * 3)
            assertEquals("A state machine reported its end.", 0, ended.get())
        }
    }

    @Test
    fun snapshot() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        var view: PAGXView? = null
        var slotView: View? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val slot = View(viewContext)
                slot.setBackgroundColor(Color.MAGENTA)
                pagxView.setSlotView(SLOT_NAME, slot)
                pagxView.setSpec(slotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val frame = awaitSlotFrame(
                instrumentation, slotView!!, SLOT_X, SLOT_Y, SLOT_WIDTH, SLOT_HEIGHT
            )
            assertEquals("Unexpected slot left.", SLOT_X, frame.left.toFloat(), 1f)
            val rendered = awaitTextureContent(view!!, ROLES_WIDTH, ROLES_HEIGHT)
            val snapshotHolder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync { snapshotHolder[0] = view!!.snapshot() }
            val snapshot = snapshotHolder[0]!!

            assertEquals("Unexpected snapshot width.", ROLES_WIDTH, snapshot.width)
            assertEquals("Unexpected snapshot height.", ROLES_HEIGHT, snapshot.height)
            // The PAGX part matches the window outside the slot, and the slot view is drawn on
            // top of it at its own position.
            assertBitmapsCloseOutside(rendered, snapshot, frame)
            assertEquals(
                "The slot view is missing from the snapshot.",
                Color.MAGENTA,
                snapshot.getPixel(frame.centerX().toInt(), frame.centerY().toInt())
            )
            assertTrue(
                "The window already shows the slot view.",
                rendered.getPixel(frame.centerX().toInt(), frame.centerY().toInt()) != Color.MAGENTA
            )
            // A full snapshot of a non-scrolling island covers the same area.
            val fullHolder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync { fullHolder[0] = view!!.snapshot(true) }
            val full = fullHolder[0]!!
            assertEquals("Unexpected full snapshot width.", ROLES_WIDTH, full.width)
            assertEquals("Unexpected full snapshot height.", ROLES_HEIGHT, full.height)
            assertBitmapsClose(snapshot, full)
        }
    }

    @Test
    fun background_foreground() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val errors = ArrayList<String>()
        var view: PAGXView? = null
        var firstFrameCount = 0
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(valuesSpec())
                pagxView.setOnFirstFrameListener {
                    firstFrameCount++
                    firstFrame.countDown()
                }
                pagxView.setOnErrorListener { code, message -> errors.add("$code:$message") }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(VALUES_SIZE, VALUES_SIZE))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            instrumentation.runOnMainSync {
                view!!.setValue(PAGXKey.color("tint"), 0xFF00FF00.toInt())
            }
            val before = awaitPixel(view!!, VALUES_SIZE, VALUES_SIZE, 20, 20, 0xFF00FF00.toInt())

            // The window goes away while the app is in the background and comes back afterwards.
            scenario.moveToState(Lifecycle.State.CREATED)
            Thread.sleep(FREEZE_WAIT_MS)
            scenario.moveToState(Lifecycle.State.RESUMED)

            val after = awaitPixel(view!!, VALUES_SIZE, VALUES_SIZE, 20, 20, 0xFF00FF00.toInt())
            assertBitmapsClose(before, after)
            scenario.onActivity {
                assertFallbackHidden(view!!)
                assertEquals("The first frame was delivered again.", 1, firstFrameCount)
            }
            assertEquals("The view reported an error.", emptyList<String>(), errors)
        }
    }

    @Test
    fun scroll_api() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val offsets = ArrayList<Int>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnContentScrollListener { y -> offsets.add(y) }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            instrumentation.runOnMainSync { view!!.scrollContentTo(SCROLL_VIEW_HEIGHT) }
            assertEquals(
                "The content did not scroll to the requested offset.",
                SCROLL_VIEW_HEIGHT,
                awaitContentScrollY(view!!, SCROLL_VIEW_HEIGHT)
            )
            assertEquals("The scroll listener was not called once.", listOf(SCROLL_VIEW_HEIGHT), offsets)
            // The second strip now starts at the top of the view, so it has to show the first band
            // of the second screen instead of the first band of the content.
            val strip = awaitStripBitmap(view!!, 1)
            assertEquals(
                "The second strip does not show the first band of the second screen.",
                BAND6_COLOR,
                strip.getPixel(10, 10)
            )
        }
    }

    @Test
    fun content_insets() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setContentInsets(SCROLL_TOP_INSET, SCROLL_BOTTOM_INSET)
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                val slot = View(viewContext)
                slot.setBackgroundColor(SLOT_VIEW_COLOR)
                pagxView.setSlotView(SCROLL_SLOT_NAME, slot)
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            // The content starts below the top inset, so the first hotspot moved down with it.
            awaitTap(
                view!!, 187f, SCROLL_TOP_INSET + SCROLL_TOP_HOTSPOT_TOP + 30f, tapped, "hs_top"
            )
            tapped.clear()
            instrumentation.runOnMainSync { tap(view!!, 187f, 20f) }
            instrumentation.waitForIdleSync()
            assertEquals("A tap inside the top inset hit a hotspot.", emptyList<String>(), tapped)

            val maxScroll = SCROLL_HEIGHT + SCROLL_TOP_INSET + SCROLL_BOTTOM_INSET - SCROLL_VIEW_HEIGHT
            instrumentation.runOnMainSync { view!!.scrollContentTo(maxScroll) }
            assertEquals(maxScroll, awaitContentScrollY(view!!, maxScroll))
            val hotspotTop = SCROLL_BOTTOM_HOTSPOT_TOP - (maxScroll - SCROLL_TOP_INSET)
            assertTrue(
                "The last hotspot is not above the bottom inset.",
                hotspotTop + SCROLL_HOTSPOT_HEIGHT <= SCROLL_VIEW_HEIGHT - SCROLL_BOTTOM_INSET
            )
            awaitTap(view!!, 187f, hotspotTop + SCROLL_HOTSPOT_HEIGHT / 2, tapped, "hs_bottom")

            // The slot keeps its place inside the content while the content itself moves.
            val slotScroll = 700 + SCROLL_TOP_INSET
            instrumentation.runOnMainSync { view!!.scrollContentTo(slotScroll) }
            assertEquals(slotScroll, awaitContentScrollY(view!!, slotScroll))
            assertSlotRect(
                slotView!!, SCROLL_SLOT_X, SCROLL_SLOT_Y, SCROLL_SLOT_WIDTH, SCROLL_SLOT_HEIGHT
            )
            assertMarkerSlotDistance(awaitStripBitmap(view!!, 1), 1, slotView!!)
        }
    }

    /**
     * Covers a slot view that is placed before the spec is set. The scroll container does not exist
     * yet at that point, so the view has to move into the content view once the structure is built,
     * otherwise it stays at the origin of the island and never follows the content.
     */
    @Test
    fun slot_before_spec() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val slot = View(viewContext)
                slot.setBackgroundColor(SLOT_VIEW_COLOR)
                pagxView.setSlotView(SCROLL_SLOT_NAME, slot)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            assertSlotRect(
                slotView!!, SCROLL_SLOT_X, SCROLL_SLOT_Y, SCROLL_SLOT_WIDTH, SCROLL_SLOT_HEIGHT
            )
            // The slot view has to scroll with the content, which only happens when it lives inside
            // the content view of the scroll container.
            instrumentation.runOnMainSync { view!!.scrollContentTo(700) }
            assertEquals(700, awaitContentScrollY(view!!, 700))
            assertSlotRect(
                slotView!!, SCROLL_SLOT_X, SCROLL_SLOT_Y, SCROLL_SLOT_WIDTH, SCROLL_SLOT_HEIGHT
            )
            assertMarkerSlotDistance(awaitStripBitmap(view!!, 1), 1, slotView!!)
        }
    }

    /**
     * Covers a child declared in XML: it names its slot with app:pagxSlot and is placed in it like
     * a view passed to setSlotView.
     */
    @Test
    fun slot_declared_in_xml() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val child = TextView(viewContext)
                child.layoutParams = pagxView.generateLayoutParams(
                    attributeSetOf(
                        "xmlns:android=\"http://schemas.android.com/apk/res/android\"",
                        "xmlns:app=\"http://schemas.android.com/apk/res-auto\"",
                        "android:layout_width=\"40px\"",
                        "android:layout_height=\"20px\"",
                        "app:pagxSlot=\"$SLOT_NAME\""
                    )
                )
                pagxView.addView(child)
                pagxView.setSpec(slotsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SLOTS_VIEW_WIDTH, SLOTS_VIEW_HEIGHT)
                )
                slotView = child
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val scale = SLOTS_VIEW_WIDTH.toFloat() / ROLES_WIDTH
            val frame = awaitSlotFrame(
                instrumentation, slotView!!,
                SLOT_X * scale, SLOT_Y * scale, SLOT_WIDTH * scale, SLOT_HEIGHT * scale
            )
            assertEquals("Unexpected slot left.", SLOT_X * scale, frame.left.toFloat(), 1f)
            assertEquals("Unexpected slot top.", SLOT_Y * scale, frame.top.toFloat(), 1f)
            assertEquals("Unexpected slot width.", SLOT_WIDTH * scale, frame.width().toFloat(), 1f)
            assertEquals("Unexpected slot height.", SLOT_HEIGHT * scale, frame.height().toFloat(), 1f)
        }
    }

    /**
     * Covers a child declared in XML that names no slot: a debug build refuses it, because a child
     * of a PAGXView has to declare which slot it belongs to.
     */
    @Test
    fun slot_missing_in_xml() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var thrown: Throwable? = null
            scenario.onActivity {
                val pagxView = PAGXView(viewContext)
                val child = TextView(viewContext)
                child.layoutParams = pagxView.generateLayoutParams(
                    attributeSetOf(
                        "xmlns:android=\"http://schemas.android.com/apk/res/android\"",
                        "android:layout_width=\"40px\"",
                        "android:layout_height=\"20px\""
                    )
                )
                thrown = try {
                    pagxView.addView(child)
                    null
                } catch (error: Throwable) {
                    error
                }
            }
            assertNotNull("A child without app:pagxSlot was accepted.", thrown)
            assertTrue(
                "Unexpected failure: " + thrown!!.javaClass.name,
                thrown is IllegalStateException
            )
        }
    }

    /**
     * Builds the attribute set of one XML element, so that a child can be declared the way a layout
     * file declares it without adding a resource for every case.
     */
    private fun attributeSetOf(vararg attributes: String): AttributeSet {
        val parser = Xml.newPullParser()
        val reader = StringReader("<view " + attributes.joinToString(" ") + " />")
        parser.setInput(reader)
        parser.next()
        return Xml.asAttributeSet(parser)
    }

    @Test
    fun strip_seam() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                val slot = View(viewContext)
                slot.setBackgroundColor(SLOT_VIEW_COLOR)
                pagxView.setSlotView(SCROLL_SLOT_NAME, slot)
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val reference = snapshotFull(view!!)
            assertEquals(SCROLL_WIDTH, reference.width)
            assertEquals(SCROLL_HEIGHT, reference.height)
            // Scrolling down leaves the first two strips visible and keeps the third one alive as
            // the next strip, so both strip boundaries are covered by the comparison.
            instrumentation.runOnMainSync { view!!.scrollContentTo(SCROLL_VIEW_HEIGHT / 2) }
            assertEquals(SCROLL_VIEW_HEIGHT / 2, awaitContentScrollY(view!!, SCROLL_VIEW_HEIGHT / 2))
            assertEquals(listOf(0, 1, 2), awaitStripIndexes(view!!, listOf(0, 1, 2)))
            for (index in 0..2) {
                val strip = awaitStripMatchingReference(view!!, index, reference)
                assertEquals("Unexpected strip width.", SCROLL_WIDTH, strip.width)
                assertEquals("Unexpected strip height.", SCROLL_VIEW_HEIGHT, strip.height)
            }
        }
    }

    @Test
    fun scroll_sync() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                val slot = View(viewContext)
                slot.setBackgroundColor(SLOT_VIEW_COLOR)
                pagxView.setSlotView(SCROLL_SLOT_NAME, slot)
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val reference = snapshotFull(view!!)

            // A fast scroll in steps: every step is captured and compared with the full render.
            var target = 0
            while (target <= SCROLL_HEIGHT - SCROLL_VIEW_HEIGHT) {
                val offset = target
                instrumentation.runOnMainSync { view!!.scrollContentTo(offset) }
                assertEquals(offset, awaitContentScrollY(view!!, offset))
                assertSlotRect(
                    slotView!!, SCROLL_SLOT_X, SCROLL_SLOT_Y, SCROLL_SLOT_WIDTH, SCROLL_SLOT_HEIGHT
                )
                val first = offset / SCROLL_VIEW_HEIGHT
                val last = (offset + SCROLL_VIEW_HEIGHT - 1) / SCROLL_VIEW_HEIGHT
                for (index in first..last) {
                    val strip = awaitStripMatchingReference(view!!, index, reference)
                    assertMarkerSlotDistance(strip, index, slotView!!)
                }
                target += SCROLL_STEP
            }

            // A real fling: strips are recycled while the content moves, and a strip that waits for
            // its redraw has to be covered by the fallback image instead of showing old content.
            val seenIndexes = HashSet<Int>()
            instrumentation.runOnMainSync {
                view!!.scrollContentTo(0)
                (view!!.contentScrollView as NestedScrollView).fling(8000)
            }
            var previous = -1
            var unchanged = 0
            val deadline = System.currentTimeMillis() + 8000
            while (System.currentTimeMillis() < deadline && unchanged < 10) {
                val holder = arrayOfNulls<Int>(1)
                instrumentation.runOnMainSync {
                    val pagxView = view!!
                    assertTrue("More than three strips are alive.", pagxView.strips.size <= 3)
                    for (strip in pagxView.strips) {
                        if (strip.index >= 0) {
                            seenIndexes.add(strip.index)
                        }
                        if (!strip.ready) {
                            assertTrue(
                                "A strip waiting for its redraw is not covered by the fallback.",
                                strip.coverView.visibility == View.VISIBLE
                            )
                        }
                    }
                    holder[0] = pagxView.contentScrollY
                }
                val offset = holder[0]!!
                unchanged = if (offset == previous) unchanged + 1 else 0
                previous = offset
                Thread.sleep(30)
            }
            assertTrue("The fling never scrolled.", previous > 0)
            assertTrue("The fling never recycled a strip.", seenIndexes.size >= 3)
            assertSlotRect(
                slotView!!, SCROLL_SLOT_X, SCROLL_SLOT_Y, SCROLL_SLOT_WIDTH, SCROLL_SLOT_HEIGHT
            )
            val settled = arrayOfNulls<List<Int>>(1)
            instrumentation.runOnMainSync { settled[0] = awaitLiveStripIndexes(view!!) }
            for (index in settled[0]!!) {
                val strip = awaitStripMatchingReference(view!!, index, reference)
                assertMarkerSlotDistance(strip, index, slotView!!)
            }
        }
    }

    @Test
    fun resize_rescale() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val firstFrameCount = AtomicInteger(0)
        val tapped = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val slot = View(viewContext)
                pagxView.setSlotView(SLOT_NAME, slot)
                pagxView.setSpec(slotsSpec())
                pagxView.setOnFirstFrameListener {
                    firstFrameCount.incrementAndGet()
                    firstFrame.countDown()
                }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(ROLES_WIDTH, ViewGroup.LayoutParams.WRAP_CONTENT)
                )
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            awaitSlotFrame(
                instrumentation, slotView!!, SLOT_X, SLOT_Y, SLOT_WIDTH, SLOT_HEIGHT
            )

            // A wider view scales the island by its width, so the height and the slot follow.
            instrumentation.runOnMainSync {
                view!!.layoutParams = FrameLayout.LayoutParams(
                    RESIZE_WIDTH, ViewGroup.LayoutParams.WRAP_CONTENT
                )
                view!!.requestLayout()
            }
            val scale = RESIZE_WIDTH.toFloat() / ROLES_WIDTH
            val expectedHeight = ROLES_HEIGHT * scale
            awaitViewSize(view!!, RESIZE_WIDTH, expectedHeight)
            val frame = awaitSlotFrame(
                instrumentation, slotView!!,
                SLOT_X * scale, SLOT_Y * scale, SLOT_WIDTH * scale, SLOT_HEIGHT * scale
            )
            assertEquals("Unexpected slot left.", SLOT_X * scale, frame.left.toFloat(), 1f)
            assertEquals("Unexpected slot top.", SLOT_Y * scale, frame.top.toFloat(), 1f)
            assertEquals("Unexpected slot width.", SLOT_WIDTH * scale, frame.width().toFloat(), 1f)
            assertEquals("Unexpected slot height.", SLOT_HEIGHT * scale, frame.height().toFloat(), 1f)

            // The hotspot is queried on the tap, so it follows the new scale without a reload.
            awaitTap(
                view!!, CARD_LABEL_X * scale, CARD_LABEL_Y * scale, tapped, "hs_card"
            )
            val rendered = awaitTextureContent(view!!, RESIZE_WIDTH, expectedHeight.roundToInt())
            assertTrue("The resized surface is empty.", countVisible(rendered) > 4)
            assertEquals(
                "The view reported a first frame again.", 1, firstFrameCount.get()
            )
        }
    }

    @Test
    fun rotate_scroll_position() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                val slot = View(viewContext)
                slot.setBackgroundColor(SLOT_VIEW_COLOR)
                pagxView.setSlotView(SCROLL_SLOT_NAME, slot)
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            instrumentation.runOnMainSync { view!!.scrollContentTo(ROTATE_OFFSET) }
            assertEquals(ROTATE_OFFSET, awaitContentScrollY(view!!, ROTATE_OFFSET))

            // Rotating changes the width and the visible height at once: the reading position stays
            // in design coordinates and every strip is rebuilt at the new height.
            instrumentation.runOnMainSync {
                view!!.layoutParams = FrameLayout.LayoutParams(ROTATE_WIDTH, ROTATE_HEIGHT)
                view!!.requestLayout()
            }
            awaitViewSize(view!!, ROTATE_WIDTH, ROTATE_HEIGHT.toFloat())
            val scale = ROTATE_WIDTH.toFloat() / SCROLL_WIDTH
            val designTop = awaitDesignTop(view!!, ROTATE_DESIGN_TOP)
            assertEquals(
                "The reading position moved in design pixels.",
                ROTATE_DESIGN_TOP.toFloat(), designTop, 1f
            )
            assertSlotRect(
                slotView!!,
                SCROLL_SLOT_X * scale, SCROLL_SLOT_Y * scale,
                SCROLL_SLOT_WIDTH * scale, SCROLL_SLOT_HEIGHT * scale
            )
            // A strip that waits for its redraw at the new height is covered by the fallback image
            // instead of showing the window it drew before.
            assertStripsCoveredWhilePending(view!!)
            assertStripFrames(view!!, ROTATE_HEIGHT, (SCROLL_HEIGHT * scale).roundToInt())
            // The strip that covers the top of the view shows the band the reading position points
            // at, so the strips were rebuilt for the new scale and height.
            val contentTop = (designTop * scale).toInt()
            val index = contentTop / ROTATE_HEIGHT
            val strip = awaitStripPixel(view!!, index, 10, contentTop - index * ROTATE_HEIGHT + 20, BAND9_COLOR)
            assertEquals(ROTATE_WIDTH, strip.width)
        }
    }

    /**
     * Covers a change of the visible height alone: the reading position stays where it was and the
     * strips are rebuilt for the new height, so a window that keeps its index is not left showing
     * the content of the old one.
     */
    @Test
    fun strip_height_change() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            awaitStripBitmap(view!!, 0)

            instrumentation.runOnMainSync {
                view!!.layoutParams = FrameLayout.LayoutParams(SCROLL_WIDTH, ROTATE_HEIGHT)
                view!!.requestLayout()
            }
            awaitViewSize(view!!, SCROLL_WIDTH, ROTATE_HEIGHT.toFloat())
            assertEquals("The reading position moved.", 0, awaitContentScrollY(view!!, 0))
            assertStripsCoveredWhilePending(view!!)
            // The first strip keeps its index across the change, so it has to be rebuilt for the
            // new height instead of keeping the window it drew before.
            assertStripFrames(view!!, ROTATE_HEIGHT, SCROLL_HEIGHT)
            assertEquals(listOf(0), awaitStripIndexes(view!!, listOf(0)))
            val strip = awaitStripPixel(view!!, 0, 10, 20, BAND0_COLOR)
            assertEquals(ROTATE_HEIGHT, strip.height)
        }
    }

    private fun awaitStripBitmapOrNull(view: PAGXView, index: Int): Bitmap? {
        return try {
            awaitStripBitmap(view, index)
        } catch (e: AssertionError) {
            null
        }
    }

    /**
     * Covers a static island that is taller than two window heights inside a native scroll
     * container: it must not be drawn into one tall render surface, a part that scrolls into view
     * shows the fallback image until it has been drawn, and hotspots and slots keep their places.
     */
    @Test
    fun tall_static_island() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = ArrayList<String>()
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var slotView: View? = null
            var container: ScrollView? = null
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(tallSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                val slot = View(viewContext)
                slot.setBackgroundColor(SLOT_VIEW_COLOR)
                pagxView.setSlotView(TALL_SLOT_NAME, slot)
                val scroll = ScrollView(activity)
                scroll.addView(pagxView, FrameLayout.LayoutParams(TALL_VIEW_WIDTH, TALL_VIEW_HEIGHT))
                activity.content.addView(
                    scroll,
                    FrameLayout.LayoutParams(TALL_VIEW_WIDTH, ViewGroup.LayoutParams.MATCH_PARENT)
                )
                view = pagxView
                slotView = slot
                container = scroll
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))

            // The island is taller than two window heights, so no render surface may be that tall.
            val windowHeight = awaitRootHeight(view!!)
            assertTrue(
                "The island is not taller than two window heights.",
                TALL_VIEW_HEIGHT > 2 * windowHeight
            )
            assertNoSurfaceTallerThan(view!!, 2 * windowHeight)
            assertEquals(
                "The island is not drawn with strips of the window height.",
                windowHeight,
                awaitStripHeight(view!!, 0)
            )

            // The slot sits at its island position scaled by the view width.
            val scale = TALL_VIEW_WIDTH.toFloat() / TALL_WIDTH
            assertSlotRect(
                slotView!!,
                TALL_SLOT_X * scale, TALL_SLOT_Y * scale,
                TALL_SLOT_WIDTH * scale, TALL_SLOT_HEIGHT * scale
            )

            // Scrolling the native container moves the island: a strip that has not been drawn at
            // its new window is covered by the fallback image, and the strips that are drawn show
            // the content of their own window.
            val maxScroll = TALL_VIEW_HEIGHT - windowHeight
            var offset = 0
            while (offset <= maxScroll) {
                val current = offset
                instrumentation.runOnMainSync { container!!.scrollTo(0, current) }
                // Give the view a frame to reassign its strips before checking that a strip which
                // waits for its redraw is covered by the fallback image.
                instrumentation.waitForIdleSync()
                Thread.sleep(30)
                assertStripsCoveredWhilePending(view!!)
                assertNoSurfaceTallerThan(view!!, 2 * windowHeight)
                assertTrue("More than three strips are alive.", view!!.strips.size <= 3)
                val indexes = liveStripIndexes(view!!)
                // The strips follow the visible part of the island instead of staying at the top.
                assertTrue(
                    "The strip that covers the top of the visible part is not alive: $indexes.",
                    indexes.contains(current / windowHeight)
                )
                for (index in indexes) {
                    assertTallStripShowsItsWindow(view!!, index, windowHeight, scale)
                    assertTallMarkerSlotDistance(
                        awaitStripBitmap(view!!, index), index, slotView!!, windowHeight, scale
                    )
                }
                offset += TALL_STEP
            }

            // The hotspots keep their island positions; each one is tapped while the part of the
            // island that holds it is visible.
            val scale2 = TALL_VIEW_WIDTH.toFloat() / TALL_WIDTH
            for (hotspot in listOf(
                TALL_TOP_HOTSPOT_TOP to "hs_top",
                TALL_MID_HOTSPOT_TOP to "hs_mid",
                TALL_BOTTOM_HOTSPOT_TOP to "hs_bottom"
            )) {
                val center = ((hotspot.first + TALL_HOTSPOT_HEIGHT / 2) * scale2).toInt()
                val scrollTo = (center - windowHeight / 2).coerceIn(0, maxScroll)
                instrumentation.runOnMainSync { container!!.scrollTo(0, scrollTo) }
                instrumentation.waitForIdleSync()
                awaitTap(
                    view!!, 187f * scale2, (hotspot.first + TALL_HOTSPOT_HEIGHT / 2) * scale2,
                    tapped, hotspot.second
                )
            }
        }
    }

    /**
     * Covers an activity rebuild: the scroll offset of a scroll island and the progress and the
     * playing state of an animated island come back, the values the host writes again are shown,
     * and the asset bytes come from the process cache instead of the file.
     */
    @Test
    fun recreate_restore() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        ActivityScenario.launch(PAGXRecreateTestActivity::class.java).use { scenario ->
            var activity: PAGXRecreateTestActivity? = null
            scenario.onActivity { activity = it }
            awaitFirstFrames(activity!!, RECREATE_FIRST_FRAMES)

            instrumentation.runOnMainSync {
                activity!!.scrollIsland.scrollContentTo(RECREATE_OFFSET)
                activity!!.motionIsland.pause()
                activity!!.motionIsland.progress = RECREATE_PROGRESS
            }
            assertEquals(RECREATE_OFFSET, awaitContentScrollY(activity!!.scrollIsland, RECREATE_OFFSET))
            val before = awaitPixel(
                activity!!.motionIsland, MOTION_WIDTH, MOTION_HEIGHT,
                RECREATE_MOVER_X + 1, MOVER_ROW_Y, RED
            )
            assertEquals(
                "The animated square is not at the saved progress.",
                WHITE,
                before.getPixel(RECREATE_MOVER_LEFT_X, MOVER_ROW_Y)
            )
            val readsBefore = PAGXScene.assetReadCount()

            scenario.recreate()

            var restored: PAGXRecreateTestActivity? = null
            scenario.onActivity { restored = it }
            awaitFirstFrames(restored!!, RECREATE_FIRST_FRAMES)

            // The scroll offset and the timeline state come back without the host writing them.
            assertEquals(
                "The scroll offset was not restored.",
                RECREATE_OFFSET,
                awaitContentScrollY(restored!!.scrollIsland, RECREATE_OFFSET)
            )
            assertEquals(
                "The timeline progress was not restored.",
                RECREATE_PROGRESS,
                restored!!.motionIsland.progress,
                0.01
            )
            val after = awaitPixel(
                restored!!.motionIsland, MOTION_WIDTH, MOTION_HEIGHT,
                RECREATE_MOVER_X + 1, MOVER_ROW_Y, RED
            )
            // A restored paused timeline stays where it was instead of playing on its own.
            Thread.sleep(FREEZE_WAIT_MS)
            val later = awaitTextureContent(restored!!.motionIsland, MOTION_WIDTH, MOTION_HEIGHT)
            assertBitmapsClose(after, later)
            assertEquals(
                "The value written again by the host is not shown.",
                WHITE,
                later.getPixel(DOT_X, DOT_Y)
            )
            assertEquals(
                "The asset bytes were read from the file again.",
                readsBefore,
                PAGXScene.assetReadCount()
            )
        }
    }

    /**
     * Covers the memory a page costs: scrolling a ten-screen page to its end must not cost
     * noticeably more than scrolling a three-screen one, because only the strips around the visible
     * area stay alive. The peak is the sum of the pixel bytes of the mounted render surfaces and the
     * number of windows that hold the shared device; the footprint of the whole process is only
     * recorded, because the fallback image and the document grow with the length of the page.
     */
    @Test
    fun strip_memory() {
        val shortPeak = awaitScrollPeak(scrollSpec(), SCROLL_HEIGHT, SCROLL_STEP)
        val longPeak = awaitScrollPeak(longSpec(), LONG_HEIGHT, LONG_STEP)
        Log.i(
            "PAGXViewTest",
            "strip_memory: 3 screens ${shortPeak.surfaceBytes} bytes in " +
                "${shortPeak.windowCount} windows, footprint ${shortPeak.footprintBytes}; " +
                "10 screens ${longPeak.surfaceBytes} bytes in ${longPeak.windowCount} windows, " +
                "footprint ${longPeak.footprintBytes}"
        )
        assertTrue("The three-screen page has no render surface.", shortPeak.surfaceBytes > 0)
        assertTrue("The ten-screen page has no render surface.", longPeak.surfaceBytes > 0)
        assertTrue("The three-screen page holds no window.", shortPeak.windowCount > 0)
        assertWithin(
            "The render surfaces of the ten-screen page cost ${longPeak.surfaceBytes} bytes and " +
                "the three-screen page ${shortPeak.surfaceBytes}.",
            longPeak.surfaceBytes.toDouble(),
            shortPeak.surfaceBytes.toDouble()
        )
        assertWithin(
            "The ten-screen page holds ${longPeak.windowCount} windows and the three-screen page " +
                "${shortPeak.windowCount}.",
            longPeak.windowCount.toDouble(),
            shortPeak.windowCount.toDouble()
        )
    }

    /**
     * Checks that the two costs differ by less than the tolerance the memory case allows.
     */
    private fun assertWithin(message: String, actual: Double, expected: Double) {
        val difference = abs(actual - expected) / expected
        assertTrue("$message The difference is $difference.", difference < MEMORY_TOLERANCE)
    }

    /**
     * Covers a list that reuses its item views: a hundred items, each holding two islands and a
     * text field, are flung, and every frame is checked while they move. An item that slides in
     * shows at most its fallback image and never an empty surface, the values of the item it now
     * stands for are shown once it has settled, and the surfaces that exist at the same time stay
     * within the visible items plus the recycled pool.
     */
    @Test
    fun list_reuse_fling() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        ActivityScenario.launch(PAGXListTestActivity::class.java).use { scenario ->
            var activity: PAGXListTestActivity? = null
            var windowsBefore = 0
            scenario.onActivity {
                activity = it
                windowsBefore = PAGXRenderTarget.deviceStats()[1]
            }
            val list = activity!!
            val settledAtTop = awaitListSettled(list, 0)
            assertTrue("The list shows no item.", settledAtTop.isNotEmpty())
            val topItem = settledAtTop.first()
            assertEquals("The list does not start at the first item.", 0, topItem.position)
            // The first item leaves the window and comes back: its islands keep their render
            // surfaces, so the picture is still there and nothing has to be rebuilt.
            val surfaceBefore = surfaceOf(topItem.starView)
            assertTrue("The island of the first item has no surface.", surfaceBefore != null)
            instrumentation.runOnMainSync {
                list.recyclerView.scrollBy(0, PAGXListTestActivity.ITEM_HEIGHT)
            }
            val keptWhileAway = awaitItemOutOfWindow(list, topItem.starView)
            assertTrue(
                "The island of the first item gave up its render surface when it left the window.",
                keptWhileAway
            )
            // The fallback image is only covered again once a rebuilt surface has been drawn, so it
            // has to be watched while the item comes back instead of after the list has settled.
            instrumentation.runOnMainSync { list.recyclerView.scrollToPosition(0) }
            val showedFallback = awaitItemBackWithoutFallback(list, topItem.starView)
            val back = awaitListSettled(list, 0)
            val returned = back.firstOrNull { it.starView === topItem.starView }
                ?: throw AssertionError("The island of the first item did not come back.")
            assertFalse(
                "The island that kept its surface shows the fallback image again.",
                showedFallback || showsFallback(returned.starView)
            )
            // The surface it kept is the one it draws into again, not a surface it had to rebuild.
            assertTrue(
                "The island that kept its surface drew into a new surface when it came back.",
                surfaceOf(returned.starView) === surfaceBefore
            )
            assertItemShowsItsValues(returned)

            var peakWindows = 0
            var seenPositions = 0
            var keptSurfaces = 0
            var peakKeeping = 0
            val seen = HashSet<PAGXView>()
            val kept = HashSet<PAGXView>()
            instrumentation.runOnMainSync { list.recyclerView.fling(0, LIST_FLING_VELOCITY) }
            val deadline = System.currentTimeMillis() + LIST_FLING_MS
            while (System.currentTimeMillis() < deadline) {
                val sample = sampleList(list, windowsBefore, seen, kept)
                peakWindows = maxOf(peakWindows, sample.windowCount)
                seenPositions = maxOf(seenPositions, sample.lastPosition + 1)
                keptSurfaces = maxOf(keptSurfaces, sample.keptSurfaces)
                peakKeeping = maxOf(peakKeeping, sample.keepingNow)
                for (item in sample.items) {
                    assertTrue(
                        "The item at ${item.position} is blank.",
                        item.showsFallback || item.surfaceAvailable
                    )
                }
                Thread.sleep(30)
            }
            assertTrue("The fling never scrolled.", seenPositions > 1)
            // A view that left the window keeps its render surface, so the list does not rebuild
            // one for every item that scrolls past.
            assertTrue(
                "No item view kept its render surface while it was out of the window.",
                keptSurfaces > 0
            )
            assertTrue(
                "The list kept $peakKeeping render surfaces at once, more than the pool holds.",
                peakKeeping <= PAGXView.RETAINED_SURFACE_LIMIT
            )
            val settled = awaitListSettled(list, -1)
            assertTrue("The list shows no item.", settled.isNotEmpty())
            for (item in settled) {
                assertItemShowsItsValues(item)
            }
            val visible = settled.size
            assertTrue(
                "The list holds $peakWindows windows for $visible visible items and a pool of " +
                    "$LIST_POOL_CAPACITY.",
                peakWindows <= visible * 2 + LIST_POOL_CAPACITY * 2
            )
        }
    }

    /**
     * Covers the values of a reused item view: the first item and the thirtieth write different
     * values, and after the list has scrolled far enough for the views to be reused, the item that
     * stands for the thirtieth shows the values of the thirtieth.
     */
    @Test
    fun list_values_after_reuse() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        ActivityScenario.launch(PAGXListTestActivity::class.java).use { scenario ->
            var activity: PAGXListTestActivity? = null
            scenario.onActivity { activity = it }
            val list = activity!!
            val first = awaitListSettled(list, 0)
            assertTrue("The list shows no item.", first.isNotEmpty())
            val firstItem = first.first()
            assertEquals("The list does not start at the first item.", 0, firstItem.position)
            assertItemShowsItsValues(firstItem)
            assertFalse(
                "The first and the thirtieth item write the same values.",
                PAGXListTestActivity.starColor(0) == PAGXListTestActivity.starColor(LIST_REUSE_POSITION)
            )

            instrumentation.runOnMainSync {
                list.recyclerView.scrollToPosition(LIST_REUSE_POSITION)
            }
            val reused = awaitListSettled(list, LIST_REUSE_POSITION)
            val item = reused.firstOrNull { it.position == LIST_REUSE_POSITION }
                ?: throw AssertionError("The list never showed item $LIST_REUSE_POSITION.")
            assertItemShowsItsValues(item)
            // The view that showed the first item is the one that now shows the thirtieth, so the
            // values of the first item must be gone from it.
            assertTrue(
                "The reused view still shows the values of the first item.",
                item.starView !== firstItem.starView || item.position == LIST_REUSE_POSITION
            )
            assertEquals(
                "The reused view shows the star color of another item.",
                PAGXListTestActivity.starColor(LIST_REUSE_POSITION),
                awaitItemPixel(item.starView, STAR_WIDTH, STAR_HEIGHT, STAR_SAMPLE_X, STAR_SAMPLE_Y,
                    PAGXListTestActivity.starColor(LIST_REUSE_POSITION)).getPixel(
                    STAR_SAMPLE_X, STAR_SAMPLE_Y
                )
            )
        }
    }

    /**
     * Covers a color written at run time: the same color written to a rectangle and to a polystar
     * has to read back exactly at the center of the shape.
     */
    @Test
    fun color_write_is_exact() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var rectangleView: PAGXView? = null
            var starView: PAGXView? = null
            scenario.onActivity { activity ->
                val rect = PAGXView(activity)
                rect.setSpec(PAGXThemeTestActivity.themeSpec())
                rect.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    rect,
                    FrameLayout.LayoutParams(
                        PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
                    )
                )
                val star = PAGXView(activity)
                star.setSpec(starSpec())
                activity.content.addView(
                    star, FrameLayout.LayoutParams(STAR_WIDTH, STAR_HEIGHT).apply {
                        topMargin = PAGXThemeTestActivity.THEME_HEIGHT
                    }
                )
                rectangleView = rect
                starView = star
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            instrumentation.runOnMainSync {
                rectangleView!!.setValue(
                    PAGXKey.color(PAGXThemeTestActivity.BRAND_FIELD),
                    PAGXThemeTestActivity.DARK_BRAND
                )
                starView!!.setValue(PAGXKey.color("tint"), PAGXThemeTestActivity.DARK_BRAND)
            }
            val rectangleBitmap = awaitPixel(
                rectangleView!!, PAGXThemeTestActivity.THEME_WIDTH,
                PAGXThemeTestActivity.THEME_HEIGHT, PAGXThemeTestActivity.BRAND_SAMPLE_X,
                PAGXThemeTestActivity.SAMPLE_Y, PAGXThemeTestActivity.DARK_BRAND
            )
            assertEquals(
                "The rectangle does not show the written color.",
                PAGXThemeTestActivity.DARK_BRAND,
                rectangleBitmap.getPixel(
                    PAGXThemeTestActivity.BRAND_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y
                )
            )
            val starBitmap = awaitPixel(
                starView!!, STAR_WIDTH, STAR_HEIGHT, STAR_SAMPLE_X, STAR_SAMPLE_Y,
                PAGXThemeTestActivity.DARK_BRAND
            )
            assertEquals(
                "The polystar does not show the written color.",
                PAGXThemeTestActivity.DARK_BRAND,
                starBitmap.getPixel(STAR_SAMPLE_X, STAR_SAMPLE_Y)
            )
        }
    }

    /**
     * Covers the theme fields of an island: the view takes the color of the token from the theme of
     * the host, follows a switch to the dark mode without any code of the host, keeps a value the
     * host wrote itself and falls back to the color of the asset when the theme has no such token.
     */
    @Test
    fun theme_switch() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val firstFrame = CountDownLatch(1)
        val nightMode = instrumentation.targetContext
            .getSystemService(Context.UI_MODE_SERVICE) as UiModeManager
        assertTrue(
            "Switching the night mode of an application needs Android 12 or later.",
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
        )
        try {
            ActivityScenario.launch(PAGXThemeTestActivity::class.java).use { scenario ->
                var view: PAGXView? = null
                scenario.onActivity { activity ->
                    PAGXTheme.viewProvider = { context -> themeFor(context) }
                    val pagxView = PAGXView(activity)
                    pagxView.setSpec(PAGXThemeTestActivity.themeSpec())
                    pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(
                            PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
                        )
                    )
                    view = pagxView
                }
                assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
                val pagxView = view!!
                // The theme of the host supplies both tokens, and the region no theme field drives
                // keeps the color of the asset.
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.LIGHT_BRAND, PAGXThemeTestActivity.LIGHT_ACCENT
                )
                awaitPixel(
                    pagxView, PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT,
                    PAGXThemeTestActivity.FIXED_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y,
                    PAGXThemeTestActivity.FIXED_COLOR
                )

                // A theme that has no color for a token leaves that field at the color of the asset.
                instrumentation.runOnMainSync {
                    pagxView.theme = PAGXTheme(
                        mapOf(
                            PAGXThemeTestActivity.BRAND_TOKEN to PAGXThemeTestActivity.DARK_BRAND
                        )
                    )
                }
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.DARK_BRAND,
                    PAGXThemeTestActivity.DEFAULT_ACCENT
                )
                instrumentation.runOnMainSync { pagxView.theme = null }
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.LIGHT_BRAND, PAGXThemeTestActivity.LIGHT_ACCENT
                )

                // Switching the application to the dark mode updates the island without any code of
                // the host.
                instrumentation.runOnMainSync {
                    nightMode.setApplicationNightMode(UiModeManager.MODE_NIGHT_YES)
                }
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.DARK_BRAND, PAGXThemeTestActivity.DARK_ACCENT
                )

                // A value the host wrote itself wins over the theme and survives a theme switch.
                instrumentation.runOnMainSync {
                    pagxView.setValue(
                        PAGXKey.color(PAGXThemeTestActivity.BRAND_FIELD),
                        PAGXThemeTestActivity.EXPLICIT_BRAND
                    )
                }
                awaitThemePixel(
                    pagxView, PAGXThemeTestActivity.BRAND_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y,
                    PAGXThemeTestActivity.EXPLICIT_BRAND
                )
                instrumentation.runOnMainSync {
                    nightMode.setApplicationNightMode(UiModeManager.MODE_NIGHT_NO)
                }
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.EXPLICIT_BRAND,
                    PAGXThemeTestActivity.LIGHT_ACCENT
                )
            }
        } finally {
            PAGXTheme.viewProvider = null
            instrumentation.runOnMainSync {
                nightMode.setApplicationNightMode(UiModeManager.MODE_NIGHT_NO)
            }
        }
    }

    /**
     * Covers writing null to a theme field: the field keeps the color declared by the asset from
     * then on, and a later theme switch no longer writes it.
     */
    @Test
    fun theme_null_value() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val firstFrame = CountDownLatch(1)
        try {
            ActivityScenario.launch(PAGXThemeTestActivity::class.java).use { scenario ->
                var view: PAGXView? = null
                scenario.onActivity { activity ->
                    PAGXTheme.viewProvider = { context -> themeFor(context) }
                    val pagxView = PAGXView(activity)
                    pagxView.setSpec(PAGXThemeTestActivity.themeSpec())
                    pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                    activity.content.addView(
                        pagxView,
                        FrameLayout.LayoutParams(
                            PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
                        )
                    )
                    view = pagxView
                }
                assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
                val pagxView = view!!
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.LIGHT_BRAND, PAGXThemeTestActivity.LIGHT_ACCENT
                )

                // Writing null restores the color of the asset, and the field counts as written by
                // the host from then on.
                instrumentation.runOnMainSync {
                    pagxView.setValue(PAGXKey.color(PAGXThemeTestActivity.BRAND_FIELD), null)
                }
                awaitThemeColor(
                    pagxView, PAGXThemeTestActivity.DEFAULT_BRAND,
                    PAGXThemeTestActivity.LIGHT_ACCENT
                )
                instrumentation.runOnMainSync {
                    pagxView.theme = PAGXTheme(
                        mapOf(
                            PAGXThemeTestActivity.BRAND_TOKEN to PAGXThemeTestActivity.DARK_BRAND,
                            PAGXThemeTestActivity.ACCENT_TOKEN to PAGXThemeTestActivity.DARK_ACCENT
                        )
                    )
                }
                // The region that follows the theme proves that the new frame reached the window,
                // and the field the host wrote null to has to keep the color of the asset in it.
                awaitThemePixel(
                    pagxView, PAGXThemeTestActivity.ACCENT_SAMPLE_X,
                    PAGXThemeTestActivity.SAMPLE_Y, PAGXThemeTestActivity.DARK_ACCENT
                )
                awaitThemePixel(
                    pagxView, PAGXThemeTestActivity.BRAND_SAMPLE_X,
                    PAGXThemeTestActivity.SAMPLE_Y, PAGXThemeTestActivity.DEFAULT_BRAND
                )
            }
        } finally {
            PAGXTheme.viewProvider = null
        }
    }

    /**
     * Covers the islands that only received their spec: the ones inside the items of a list and the
     * one inside a control of the host follow a theme switch as well.
     */
    @Test
    fun theme_in_list_and_control() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val nightMode = instrumentation.targetContext
            .getSystemService(Context.UI_MODE_SERVICE) as UiModeManager
        assertTrue(
            "Switching the night mode of an application needs Android 12 or later.",
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
        )
        try {
            ActivityScenario.launch(PAGXThemeTestActivity::class.java).use { scenario ->
                var control: PAGXThemeControl? = null
                var list: RecyclerView? = null
                scenario.onActivity { activity ->
                    PAGXTheme.viewProvider = { context -> themeFor(context) }
                    val themeControl = PAGXThemeControl(activity)
                    activity.content.addView(
                        themeControl,
                        FrameLayout.LayoutParams(
                            PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
                        )
                    )
                    val themeList = createThemeList(activity)
                    activity.content.addView(
                        themeList,
                        FrameLayout.LayoutParams(
                            PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.LIST_HEIGHT
                        ).apply { topMargin = PAGXThemeTestActivity.THEME_HEIGHT }
                    )
                    control = themeControl
                    list = themeList
                }
                val themeControl = control!!
                val themeList = list!!
                awaitThemeColor(
                    themeControl.island, PAGXThemeTestActivity.LIGHT_BRAND,
                    PAGXThemeTestActivity.LIGHT_ACCENT
                )
                assertTrue(
                    "The list shows no island.",
                    awaitThemeIslands(
                        themeList, PAGXThemeTestActivity.LIGHT_BRAND,
                        PAGXThemeTestActivity.LIGHT_ACCENT
                    ) > 0
                )

                instrumentation.runOnMainSync {
                    nightMode.setApplicationNightMode(UiModeManager.MODE_NIGHT_YES)
                }
                awaitThemeColor(
                    themeControl.island, PAGXThemeTestActivity.DARK_BRAND,
                    PAGXThemeTestActivity.DARK_ACCENT
                )
                assertTrue(
                    "The list shows no island.",
                    awaitThemeIslands(
                        themeList, PAGXThemeTestActivity.DARK_BRAND,
                        PAGXThemeTestActivity.DARK_ACCENT
                    ) > 0
                )

                // The items that slide in after the switch take the theme as well.
                instrumentation.runOnMainSync {
                    themeList.scrollToPosition(PAGXThemeTestActivity.LIST_ITEM_COUNT - 1)
                }
                assertTrue(
                    "The list shows no island.",
                    awaitThemeIslands(
                        themeList, PAGXThemeTestActivity.DARK_BRAND,
                        PAGXThemeTestActivity.DARK_ACCENT
                    ) > 0
                )
            }
        } finally {
            PAGXTheme.viewProvider = null
            instrumentation.runOnMainSync {
                nightMode.setApplicationNightMode(UiModeManager.MODE_NIGHT_NO)
            }
        }
    }

    @Test
    fun tablet_scale() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val reference = viewContext.assets.open(TABLET_REFERENCE).use { BitmapFactory.decodeStream(it) }
        val firstFrame = CountDownLatch(1)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var windowsBefore = 0
            scenario.onActivity { activity ->
                // The case needs a tablet sized window: the island is shown at four times its
                // design width, which does not fit into the window of a phone.
                val windowWidth = activity.resources.displayMetrics.widthPixels
                assumeTrue(
                    "The window is only $windowWidth pixels wide.",
                    windowWidth >= TABLET_PIXEL_WIDTH
                )
                windowsBefore = PAGXRenderTarget.deviceStats()[1]
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(tabletSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(
                        TABLET_PIXEL_WIDTH, ViewGroup.LayoutParams.WRAP_CONTENT
                    )
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            awaitViewSize(view!!, TABLET_PIXEL_WIDTH, TABLET_PIXEL_HEIGHT.toFloat())
            // The surface has to hold one pixel per screen pixel, otherwise the content is
            // stretched and the edges of the fine shapes blur.
            val texture = findTextureView(view!!)
            assertNotNull("The view has no render surface.", texture)
            assertEquals(TABLET_PIXEL_WIDTH, texture!!.width)
            assertEquals(TABLET_PIXEL_HEIGHT, texture.height)
            val rendered = awaitTextureContent(view!!, TABLET_PIXEL_WIDTH, TABLET_PIXEL_HEIGHT)
            val differing = assertBitmapsCloseWithin(reference, rendered, TABLET_TOLERANCE)
            val peak = samplePeak(view!!, windowsBefore)
            Log.i(
                "PAGXViewTest",
                "tablet_scale: $differing of ${reference.width * reference.height} pixels " +
                    "differ, ${peak.surfaceBytes} bytes in ${peak.windowCount} windows, " +
                    "footprint ${peak.footprintBytes} bytes"
            )
        }
    }

    /**
     * Returns the theme the host provides for the given context, the way the generated setup code
     * reads its colors from the resources of the application.
     */
    private fun themeFor(context: Context): PAGXTheme {
        val night = (context.resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) ==
            Configuration.UI_MODE_NIGHT_YES
        return if (night) {
            PAGXTheme(
                mapOf(
                    PAGXThemeTestActivity.BRAND_TOKEN to PAGXThemeTestActivity.DARK_BRAND,
                    PAGXThemeTestActivity.ACCENT_TOKEN to PAGXThemeTestActivity.DARK_ACCENT
                )
            )
        } else {
            PAGXTheme(
                mapOf(
                    PAGXThemeTestActivity.BRAND_TOKEN to PAGXThemeTestActivity.LIGHT_BRAND,
                    PAGXThemeTestActivity.ACCENT_TOKEN to PAGXThemeTestActivity.LIGHT_ACCENT
                )
            )
        }
    }

    /**
     * Waits until the two regions driven by theme fields show the given colors.
     */
    private fun awaitThemeColor(view: PAGXView, brand: Int, accent: Int) {
        awaitThemePixel(
            view, PAGXThemeTestActivity.BRAND_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y, brand
        )
        awaitThemePixel(
            view, PAGXThemeTestActivity.ACCENT_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y, accent
        )
    }

    /**
     * Waits until the given point of the theme sample shows the given color.
     */
    private fun awaitThemePixel(view: PAGXView, x: Int, y: Int, expected: Int) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var last = 0
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync {
                holder[0] = readTexture(
                    view, PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
                )
            }
            val bitmap = holder[0]
            if (bitmap != null && bitmap.width == PAGXThemeTestActivity.THEME_WIDTH &&
                bitmap.height == PAGXThemeTestActivity.THEME_HEIGHT
            ) {
                last = bitmap.getPixel(x, y)
                if (last == expected) {
                    return
                }
            }
            Thread.sleep(50)
        }
        throw AssertionError(
            "Timed out waiting for pixel ($x, $y) to become ${Integer.toHexString(expected)}, " +
                "last was ${Integer.toHexString(last)}."
        )
    }

    /**
     * Waits until every island the list shows has the given colors, and reports how many it shows.
     */
    private fun awaitThemeIslands(list: RecyclerView, brand: Int, accent: Int): Int {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 8000
        var last = 0
        while (System.currentTimeMillis() < deadline) {
            val islands = arrayOfNulls<PAGXView>(list.childCount)
            instrumentation.runOnMainSync {
                for (index in 0 until list.childCount) {
                    val child = list.getChildAt(index)
                    if (child is PAGXView) {
                        islands[index] = child
                    }
                }
            }
            val visible = islands.filterNotNull()
            last = visible.size
            if (visible.isNotEmpty() && visible.all { showsThemeColors(it, brand, accent) }) {
                return visible.size
            }
            Thread.sleep(50)
        }
        throw AssertionError("The list never showed its islands with the expected theme colors.")
    }

    /**
     * Reports whether the island shows the given colors in the regions its theme fields drive.
     */
    private fun showsThemeColors(view: PAGXView, brand: Int, accent: Int): Boolean {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<Bitmap>(1)
        instrumentation.runOnMainSync {
            holder[0] = readTexture(
                view, PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
            )
        }
        val bitmap = holder[0] ?: return false
        if (bitmap.width != PAGXThemeTestActivity.THEME_WIDTH ||
            bitmap.height != PAGXThemeTestActivity.THEME_HEIGHT
        ) {
            return false
        }
        val brandPixel =
            bitmap.getPixel(PAGXThemeTestActivity.BRAND_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y)
        val accentPixel =
            bitmap.getPixel(PAGXThemeTestActivity.ACCENT_SAMPLE_X, PAGXThemeTestActivity.SAMPLE_Y)
        return brandPixel == brand && accentPixel == accent
    }

    /**
     * Waits until the given island is back in the window, and reports whether the fallback image
     * covered it at any point on the way. An island that kept its render surface never shows the
     * fallback image again, so a single frame of it is enough to report it.
     */
    private fun awaitItemBackWithoutFallback(list: PAGXListTestActivity, view: PAGXView): Boolean {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 8000
        var sawFallback = false
        while (System.currentTimeMillis() < deadline) {
            val attached = arrayOfNulls<Boolean>(1)
            val fallback = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                var inWindow = false
                for (index in 0 until list.recyclerView.childCount) {
                    val child = list.recyclerView.getChildAt(index)
                    if (child is PAGXListItemView &&
                        (child.starView === view || child.badgeView === view)
                    ) {
                        inWindow = true
                    }
                }
                attached[0] = inWindow
                fallback[0] = showsFallback(view)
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
     * Waits until the given island has left the window, and reports whether it kept its render
     * surface while it was out.
     */
    private fun awaitItemOutOfWindow(list: PAGXListTestActivity, view: PAGXView): Boolean {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var kept = false
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                var attached = false
                for (index in 0 until list.recyclerView.childCount) {
                    val child = list.recyclerView.getChildAt(index)
                    if (child is PAGXListItemView &&
                        (child.starView === view || child.badgeView === view)
                    ) {
                        attached = true
                    }
                }
                holder[0] = !attached && view.keepsSurface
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
     * Waits until every visible item shows the values of the position it stands for, or until the
     * list has stopped moving. Returns the items that were visible at that moment.
     */
    private fun awaitListSettled(list: PAGXListTestActivity, position: Int): List<ItemSample> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 8000
        var items = emptyList<ItemSample>()
        while (System.currentTimeMillis() < deadline) {
            items = sampleListItems(list)
            if (position >= 0 && items.none { it.position == position }) {
                Thread.sleep(50)
                continue
            }
            if (items.isNotEmpty() && items.all { it.matchesValues }) {
                return items
            }
            Thread.sleep(50)
        }
        return items
    }

    /**
     * Reads the visible items and the number of windows the list holds right now. Every island
     * that has been seen is remembered, so the sample can also count the views that keep their
     * render surface while they are out of the window. A view gives the surface back as soon as it
     * is attached again, so the views that ever kept one are collected as well.
     */
    private fun sampleList(
        list: PAGXListTestActivity,
        windowsBefore: Int,
        seen: MutableSet<PAGXView>,
        kept: MutableSet<PAGXView>
    ): ListSample {
        val items = sampleListItems(list)
        for (item in items) {
            seen.add(item.starView)
            seen.add(item.item.badgeView)
        }
        val windows = PAGXRenderTarget.deviceStats()[1] - windowsBefore
        val lastPosition = items.maxOfOrNull { it.position } ?: -1
        var keeping = 0
        for (view in seen) {
            if (view.keepsSurface) {
                kept.add(view)
                keeping++
            }
        }
        return ListSample(items, windows, lastPosition, kept.size, keeping)
    }

    private class ListSample(
        val items: List<ItemSample>,
        val windowCount: Int,
        val lastPosition: Int,
        val keptSurfaces: Int,
        val keepingNow: Int
    )

    /**
     * What one visible item shows right now. The surface of an island is only read once it has
     * settled, because reading a texture right after it was handed back can still return the frame
     * of the surface it replaced.
     */
    private class ItemSample(
        val item: PAGXListItemView,
        val position: Int,
        val showsFallback: Boolean,
        val surfaceAvailable: Boolean,
        val matchesValues: Boolean
    ) {
        val starView: PAGXView
            get() = item.starView
    }

    private fun sampleListItems(list: PAGXListTestActivity): List<ItemSample> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<List<ItemSample>>(1)
        instrumentation.runOnMainSync {
            val samples = ArrayList<ItemSample>()
            for (index in 0 until list.recyclerView.childCount) {
                val child = list.recyclerView.getChildAt(index)
                val item = child as? PAGXListItemView ?: continue
                val position = list.recyclerView.getChildAdapterPosition(child)
                val starContent = readTexture(item.starView, STAR_WIDTH, STAR_HEIGHT)
                val badgeContent = readTexture(item.badgeView, BADGE_WIDTH, BADGE_HEIGHT)
                val starFallback = showsFallback(item.starView)
                val badgeFallback = showsFallback(item.badgeView)
                val starMatches = starContent?.getPixel(STAR_SAMPLE_X, STAR_SAMPLE_Y) ==
                    PAGXListTestActivity.starColor(position)
                val badgeMatches = badgeContent?.getPixel(BADGE_SAMPLE_X, BADGE_SAMPLE_Y) ==
                    PAGXListTestActivity.badgeColor(position) &&
                    countNearWhite(badgeContent) > 0
                samples.add(
                    ItemSample(
                        item,
                        position,
                        starFallback || badgeFallback,
                        hasSurface(item.starView) && hasSurface(item.badgeView),
                        starMatches && badgeMatches
                    )
                )
            }
            holder[0] = samples
        }
        return holder[0]!!
    }

    private fun hasSurface(view: PAGXView): Boolean {
        val texture = findTextureView(view) ?: return false
        return texture.isAvailable && texture.width > 0 && texture.height > 0
    }

    private fun surfaceOf(view: PAGXView): android.graphics.SurfaceTexture? {
        val texture = findTextureView(view) ?: return null
        return texture.surfaceTexture
    }

    private fun readTexture(view: PAGXView, width: Int, height: Int): Bitmap? {
        val texture = findTextureView(view) ?: return null
        if (!texture.isAvailable || texture.width <= 0 || texture.height <= 0) {
            return null
        }
        return texture.getBitmap(width, height)
    }

    private fun showsFallback(view: PAGXView): Boolean {
        for (index in 0 until view.childCount) {
            val child = view.getChildAt(index)
            if (child is ImageView && child.visibility == View.VISIBLE) {
                return true
            }
        }
        return false
    }

    private fun countNearWhite(bitmap: Bitmap): Int {
        var count = 0
        for (y in 0 until bitmap.height) {
            for (x in 0 until bitmap.width) {
                val pixel = bitmap.getPixel(x, y)
                if (Color.red(pixel) > 200 && Color.green(pixel) > 200 && Color.blue(pixel) > 200) {
                    count++
                }
            }
        }
        return count
    }

    private fun assertItemShowsItsValues(sample: ItemSample) {
        val position = sample.position
        assertEquals(
            "The star island of item $position shows another color.",
            PAGXListTestActivity.starColor(position),
            awaitItemPixel(
                sample.starView, STAR_WIDTH, STAR_HEIGHT, STAR_SAMPLE_X, STAR_SAMPLE_Y,
                PAGXListTestActivity.starColor(position)
            ).getPixel(STAR_SAMPLE_X, STAR_SAMPLE_Y)
        )
        val badge = awaitItemPixel(
            sample.item.badgeView, BADGE_WIDTH, BADGE_HEIGHT, BADGE_SAMPLE_X, BADGE_SAMPLE_Y,
            PAGXListTestActivity.badgeColor(position)
        )
        assertEquals(
            "The badge island of item $position shows another color.",
            PAGXListTestActivity.badgeColor(position),
            badge.getPixel(BADGE_SAMPLE_X, BADGE_SAMPLE_Y)
        )
        assertTrue(
            "The badge island of item $position shows no text.",
            countNearWhite(badge) > 0
        )
    }

    private fun awaitItemPixel(
        view: PAGXView,
        width: Int,
        height: Int,
        x: Int,
        y: Int,
        expected: Int
    ): Bitmap {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var last: Bitmap? = null
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync { holder[0] = readTexture(view, width, height) }
            val bitmap = holder[0]
            if (bitmap != null && bitmap.width == width && bitmap.height == height) {
                last = bitmap
                if (bitmap.getPixel(x, y) == expected) {
                    return bitmap
                }
            }
            Thread.sleep(50)
        }
        val actual = last?.let { Integer.toHexString(it.getPixel(x, y)) } ?: "no content"
        throw AssertionError(
            "Timed out waiting for pixel ($x, $y) to become ${Integer.toHexString(expected)}, " +
                "last was $actual."
        )
    }

    /**
     * Scrolls a page of the given design height to its end and returns the highest cost the render
     * surfaces of the view reached on the way.
     */
    private fun awaitScrollPeak(spec: PAGXSpec, designHeight: Int, step: Int): Peak {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        var peak = Peak(0, 0, 0)
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            var view: PAGXView? = null
            var windowsBefore = 0
            scenario.onActivity { activity ->
                windowsBefore = PAGXRenderTarget.deviceStats()[1]
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(spec)
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val maxScroll = designHeight - SCROLL_VIEW_HEIGHT
            var offset = 0
            while (offset <= maxScroll) {
                val current = offset
                instrumentation.runOnMainSync { view!!.scrollContentTo(current) }
                assertEquals(current, awaitContentScrollY(view!!, current))
                awaitStripsSettled(view!!)
                val sample = samplePeak(view!!, windowsBefore)
                peak = Peak(
                    maxOf(peak.surfaceBytes, sample.surfaceBytes),
                    maxOf(peak.windowCount, sample.windowCount),
                    maxOf(peak.footprintBytes, sample.footprintBytes)
                )
                offset += step
            }
        }
        return peak
    }

    /**
     * Waits until every strip that is assigned to a window has been drawn at it, so the sample
     * taken afterwards sees the surfaces the scroll position really costs.
     */
    private fun awaitStripsSettled(view: PAGXView) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            val settled = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                settled[0] = view.strips.none { it.index >= 0 && !it.ready && !it.released }
            }
            if (settled[0] == true) {
                return
            }
            Thread.sleep(50)
        }
    }

    /**
     * Returns what the mounted render surfaces of the view cost right now: the pixel bytes they
     * store, the number of windows this view holds on the shared device and the footprint of the
     * whole process.
     */
    private fun samplePeak(view: PAGXView, windowsBefore: Int): Peak {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<Long>(1)
        instrumentation.runOnMainSync {
            val surfaces = ArrayList<TextureView>()
            collectTextureViews(view, surfaces)
            var bytes = 0L
            for (surface in surfaces) {
                if (surface.visibility != View.VISIBLE) {
                    continue
                }
                bytes += surface.width.toLong() * surface.height.toLong() * BYTES_PER_PIXEL
            }
            holder[0] = bytes
        }
        val windows = PAGXRenderTarget.deviceStats()[1] - windowsBefore
        val memoryInfo = android.os.Debug.MemoryInfo()
        android.os.Debug.getMemoryInfo(memoryInfo)
        return Peak(holder[0]!!, windows, memoryInfo.totalPss.toLong() * 1024L)
    }

    private class Peak(val surfaceBytes: Long, val windowCount: Int, val footprintBytes: Long)

    /**
     * Waits until the activity has delivered the given number of first frames.
     */
    private fun awaitFirstFrames(activity: PAGXRecreateTestActivity, expected: Int) {
        val deadline = System.currentTimeMillis() + 10000
        while (System.currentTimeMillis() < deadline) {
            if (activity.firstFrameCount.get() >= expected) {
                return
            }
            Thread.sleep(50)
        }
        throw AssertionError("Only ${activity.firstFrameCount.get()} of $expected first frames arrived.")
    }

    private fun longSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "long.pag",
            fallback = listOf(
                PAGXFallbackSlice("long.png", 0f, 0f, LONG_WIDTH.toFloat(), LONG_HEIGHT.toFloat())
            ),
            size = PAGXSize(LONG_WIDTH.toFloat(), LONG_HEIGHT.toFloat()),
            scroll = PAGXScroll.VERTICAL,
            hotspots = listOf(
                PAGXHotspotRect("hs_top", 20f, LONG_TOP_HOTSPOT_TOP, 335f, LONG_HOTSPOT_HEIGHT),
                PAGXHotspotRect("hs_mid", 20f, LONG_MID_HOTSPOT_TOP, 335f, LONG_HOTSPOT_HEIGHT),
                PAGXHotspotRect(
                    "hs_bottom", 20f, LONG_BOTTOM_HOTSPOT_TOP, 335f, LONG_HOTSPOT_HEIGHT
                )
            ),
            slots = listOf(
                PAGXSlotRect(
                    LONG_SLOT_ID,
                    LONG_SLOT_NAME,
                    LONG_SLOT_X,
                    LONG_SLOT_Y,
                    LONG_SLOT_WIDTH,
                    LONG_SLOT_HEIGHT
                )
            )
        )
    }

    private fun tallSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "tall.pag",
            fallback = listOf(
                PAGXFallbackSlice("tall.png", 0f, 0f, TALL_WIDTH.toFloat(), TALL_HEIGHT.toFloat())
            ),
            size = PAGXSize(TALL_WIDTH.toFloat(), TALL_HEIGHT.toFloat()),
            hotspots = listOf(
                PAGXHotspotRect("hs_top", 20f, TALL_TOP_HOTSPOT_TOP, 335f, TALL_HOTSPOT_HEIGHT),
                PAGXHotspotRect("hs_mid", 20f, TALL_MID_HOTSPOT_TOP, 335f, TALL_HOTSPOT_HEIGHT),
                PAGXHotspotRect("hs_bottom", 20f, TALL_BOTTOM_HOTSPOT_TOP, 335f, TALL_HOTSPOT_HEIGHT)
            ),
            slots = listOf(
                PAGXSlotRect(
                    TALL_SLOT_ID,
                    TALL_SLOT_NAME,
                    TALL_SLOT_X,
                    TALL_SLOT_Y,
                    TALL_SLOT_WIDTH,
                    TALL_SLOT_HEIGHT
                )
            )
        )
    }

    /**
     * Returns the height of the window the view is attached to.
     */
    private fun awaitRootHeight(view: PAGXView): Int {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var height = 0
        while (System.currentTimeMillis() < deadline) {
            instrumentation.runOnMainSync { height = view.rootView.height }
            if (height > 0) {
                return height
            }
            Thread.sleep(50)
        }
        throw AssertionError("The window never got a height.")
    }

    /**
     * Checks that no render surface of the view is taller than the given limit. A surface that is
     * not shown never gets a texture, so it is left out.
     */
    private fun assertNoSurfaceTallerThan(view: PAGXView, limit: Int) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        instrumentation.runOnMainSync {
            val surfaces = ArrayList<TextureView>()
            collectTextureViews(view, surfaces)
            val shown = surfaces.filter { it.visibility == View.VISIBLE }
            assertFalse("The view has no render surface.", shown.isEmpty())
            for (surface in shown) {
                assertTrue(
                    "A render surface is ${surface.height} pixels tall, the limit is $limit.",
                    surface.height <= limit
                )
            }
        }
    }

    private fun collectTextureViews(view: View, surfaces: MutableList<TextureView>) {
        if (view is TextureView) {
            surfaces.add(view)
        }
        if (view is ViewGroup) {
            for (index in 0 until view.childCount) {
                collectTextureViews(view.getChildAt(index), surfaces)
            }
        }
    }

    private fun liveStripIndexes(view: PAGXView): List<Int> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<List<Int>>(1)
        instrumentation.runOnMainSync { holder[0] = awaitLiveStripIndexes(view) }
        return holder[0]!!
    }

    /**
     * Waits until the strip covers a window of the given height.
     */
    private fun awaitStripHeight(view: PAGXView, index: Int): Int {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var height = 0
        while (System.currentTimeMillis() < deadline) {
            instrumentation.runOnMainSync {
                val strip = view.strips.firstOrNull { it.index == index && it.ready }
                height = strip?.textureView?.height ?: 0
            }
            if (height > 0) {
                return height
            }
            Thread.sleep(50)
        }
        return height
    }

    /**
     * Checks that a strip shows the bands of the window it stands for: every band of the sample has
     * its own color, so a strip that shows another window or no content at all is recognizable.
     */
    private fun assertTallStripShowsItsWindow(
        view: PAGXView,
        index: Int,
        stripHeight: Int,
        scale: Float
    ) {
        val bandHeight = (TALL_BAND_HEIGHT * scale).toInt()
        val deadline = System.currentTimeMillis() + 5000
        var last = "no content"
        while (System.currentTimeMillis() < deadline) {
            val strip = awaitStripBitmapOrNull(view, index)
            if (strip != null) {
                var matches = true
                for (y in 0 until strip.height step bandHeight / 2) {
                    val contentY = index * stripHeight + y
                    if (contentY >= TALL_VIEW_HEIGHT) {
                        break
                    }
                    val band = contentY / bandHeight
                    val expected = tallBandColor(band)
                    val actual = strip.getPixel(TALL_BAND_SAMPLE_X, y)
                    if (actual != expected) {
                        last = "row $y of strip $index is ${Integer.toHexString(actual)}, " +
                            "expected ${Integer.toHexString(expected)}"
                        matches = false
                        break
                    }
                }
                if (matches) {
                    return
                }
            }
            Thread.sleep(50)
        }
        throw AssertionError("Strip $index never showed its own window: $last.")
    }

    private fun tallBandColor(band: Int): Int {
        return TALL_BAND_COLORS[band % TALL_BAND_COLORS.size]
    }

    /**
     * Measures the distance between the marker drawn by the scene and the slot view placed above
     * it inside a strip of the given height.
     */
    private fun assertTallMarkerSlotDistance(
        strip: Bitmap,
        index: Int,
        slotView: View,
        stripHeight: Int,
        scale: Float
    ) {
        val markerRow = firstRowWithColor(strip, TALL_MARKER_SAMPLE_X, MARKER_COLOR)
        if (markerRow < 0) {
            return
        }
        val markerTop = index * stripHeight + markerRow
        val slotTop = slotRectOf(slotView).top
        assertEquals(
            "The slot view and the rendered content moved apart.",
            TALL_MARKER_HEIGHT * scale,
            (slotTop - markerTop).toFloat(),
            1f
        )
    }

    private fun motionSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "motion.pag",
            fallback = listOf(
                PAGXFallbackSlice("motion.png", 0f, 0f, MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
            ),
            size = PAGXSize(MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat()),
            hotspots = listOf(PAGXHotspotRect("hs_mover", 20f, 80f, 40f, 40f)),
            // The declared rectangles differ from the asset on purpose, so the tests can check
            // that the scene takes over once it is loaded.
            slots = listOf(PAGXSlotRect(MOTION_SLOT_ID, MOTION_SLOT_NAME, 0f, 0f, 10f, 10f))
        )
    }

    private fun statesSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "states.pag",
            fallback = listOf(
                PAGXFallbackSlice("states.png", 0f, 0f, MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
            ),
            size = PAGXSize(MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
        )
    }

    private fun onceSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "once.pag",
            fallback = listOf(
                PAGXFallbackSlice("once.png", 0f, 0f, MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
            ),
            size = PAGXSize(MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
        )
    }

    private fun pingPongSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "pingpong.pag",
            fallback = listOf(
                PAGXFallbackSlice("pingpong.png", 0f, 0f, MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
            ),
            size = PAGXSize(MOTION_WIDTH.toFloat(), MOTION_HEIGHT.toFloat())
        )
    }

    private fun labelsSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "labels.pag",
            fallback = listOf(
                PAGXFallbackSlice("labels.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            hotspots = listOf(
                PAGXHotspotRect("hs_claimCoupon", 20f, 40f, 120f, 48f, "{couponTitle} claim"),
                PAGXHotspotRect("hs_openDetail", 200f, 40f, 120f, 48f, "Details"),
                PAGXHotspotRect("hs_openCategory_waimai", 20f, 140f, 120f, 40f),
                PAGXHotspotRect("hs_literalBraces", 200f, 140f, 120f, 40f, "{{couponTitle}}")
            )
        )
    }

    private fun degradedSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "hotspots.pag",
            fallback = listOf(
                PAGXFallbackSlice("hotspots.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            requires = setOf("viewModel", "futureFeature"),
            // The declared rectangles differ from the ones in the asset on purpose, so the test can
            // check that a degraded view hits the rectangles of the spec instead of the scene.
            hotspots = listOf(
                PAGXHotspotRect("hs_claimCoupon", 20f, 140f, 60f, 40f, "Claim"),
                PAGXHotspotRect("hs_openDetail", 200f, 140f, 120f, 40f)
            )
        )
    }

    private fun missingAssetSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "missing.pag",
            fallback = listOf(
                PAGXFallbackSlice("hotspots.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            hotspots = listOf(
                PAGXHotspotRect("hs_claimCoupon", 20f, 140f, 60f, 40f, "Claim"),
                PAGXHotspotRect("hs_openDetail", 200f, 140f, 120f, 40f)
            )
        )
    }

    private fun declaredRectSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "hotspots.pag",
            fallback = listOf(
                PAGXFallbackSlice("hotspots.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            // The declared rectangles differ from the ones in the asset on purpose, so the test can
            // check that a degraded view hits the rectangles of the spec instead of the scene.
            hotspots = listOf(
                PAGXHotspotRect("hs_claimCoupon", 20f, 140f, 60f, 40f, "Claim"),
                PAGXHotspotRect("hs_openDetail", 200f, 140f, 120f, 40f)
            )
        )
    }

    private fun mismatchedFallbackSpec(): PAGXSpec {
        // The fallback image is the one of another island on purpose, so a snapshot that still
        // renders the scene cannot pass for the fallback image.
        return PAGXSpec(
            asset = "hotspots.pag",
            fallback = listOf(
                PAGXFallbackSlice("basic.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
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
                PAGXHotspotRect("hs_claimCoupon", 20f, 40f, 120f, 48f),
                PAGXHotspotRect("hs_openDetail", 200f, 40f, 120f, 48f),
                PAGXHotspotRect("hs_left", 20f, 140f, 60f, 40f),
                PAGXHotspotRect("hs_right", 80f, 140f, 60f, 40f)
            )
        )
    }

    private fun slotsSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "slots.pag",
            fallback = listOf(
                PAGXFallbackSlice("slots.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            hotspots = listOf(PAGXHotspotRect("hs_card", 20f, 20f, 335f, 120f)),
            // The declared rectangle differs from the asset on purpose, so the tests can check that
            // the scene takes over once it is loaded.
            slots = listOf(PAGXSlotRect(SLOT_ID, SLOT_NAME, 0f, 0f, 10f, 10f))
        )
    }

    private fun tap(view: View, x: Float, y: Float) {
        dispatchTouch(view, MotionEvent.ACTION_DOWN, x, y, 0L, 0L)
        dispatchTouch(view, MotionEvent.ACTION_UP, x, y, 0L, 30L)
    }

    // Injected key events are dropped when they arrive back to back on the emulator, so each
    // character is sent on its own and given time to reach the input connection.
    private fun type(instrumentation: Instrumentation, text: String) {
        for (character in text) {
            val keyCode = KeyEvent.keyCodeFromString("KEYCODE_" + character.uppercaseChar())
            instrumentation.sendKeySync(KeyEvent(KeyEvent.ACTION_DOWN, keyCode))
            instrumentation.sendKeySync(KeyEvent(KeyEvent.ACTION_UP, keyCode))
            instrumentation.waitForIdleSync()
            Thread.sleep(100)
        }
    }

    private fun slide(view: View, x: Float, y: Float, dx: Float, dy: Float) {
        dispatchTouch(view, MotionEvent.ACTION_DOWN, x, y, 0L, 0L)
        dispatchTouch(view, MotionEvent.ACTION_MOVE, x + dx, y + dy, 0L, 20L)
        dispatchTouch(view, MotionEvent.ACTION_UP, x + dx, y + dy, 0L, 40L)
    }

    private fun hold(view: View, x: Float, y: Float, duration: Long) {
        dispatchTouch(view, MotionEvent.ACTION_DOWN, x, y, 0L, 0L)
        dispatchTouch(view, MotionEvent.ACTION_UP, x, y, 0L, duration)
    }

    private fun dispatchTouch(
        view: View,
        action: Int,
        x: Float,
        y: Float,
        downTime: Long,
        eventTime: Long
    ) {
        val event = MotionEvent.obtain(downTime, eventTime, action, x, y, 0)
        view.dispatchTouchEvent(event)
        event.recycle()
    }

    private fun awaitSlotFrame(
        instrumentation: Instrumentation,
        slotView: View,
        left: Float,
        top: Float,
        width: Float,
        height: Float
    ): Rect {
        val deadline = System.currentTimeMillis() + 5000
        var frame = Rect()
        while (System.currentTimeMillis() < deadline) {
            instrumentation.runOnMainSync {
                frame = Rect(slotView.left, slotView.top, slotView.right, slotView.bottom)
            }
            if (abs(frame.left - left) <= 1f && abs(frame.top - top) <= 1f &&
                abs(frame.width() - width) <= 1f && abs(frame.height() - height) <= 1f
            ) {
                return frame
            }
            Thread.sleep(50)
        }
        return frame
    }

    private fun awaitErrors(errors: List<String>, expected: Int): List<String> {
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            if (errors.size >= expected) {
                return errors
            }
            Thread.sleep(50)
        }
        return errors
    }

    private fun awaitTapped(tapped: List<String>, expected: List<String>): List<String> {
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            if (tapped == expected) {
                return tapped
            }
            Thread.sleep(50)
        }
        return tapped
    }

    private fun awaitHotspotNodes(view: PAGXView, expectedIds: List<String>): List<AccessibilityNodeInfo> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var nodes: List<AccessibilityNodeInfo> = emptyList()
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<List<AccessibilityNodeInfo>>(1)
            instrumentation.runOnMainSync {
                holder[0] = hotspotAccessibilityNodes(view)
            }
            nodes = holder[0]!!
            if (nodes.map { it.viewIdResourceName } == expectedIds) {
                return nodes
            }
            Thread.sleep(50)
        }
        return nodes
    }

    private fun awaitHotspotLabels(view: PAGXView, expected: Map<String, String>): Map<String, String> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var labels: Map<String, String> = emptyMap()
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Map<String, String>>(1)
            instrumentation.runOnMainSync {
                holder[0] = hotspotAccessibilityNodes(view).associate {
                    it.viewIdResourceName to (it.contentDescription?.toString() ?: "")
                }
            }
            labels = holder[0]!!
            if (labels == expected) {
                return labels
            }
            Thread.sleep(50)
        }
        return labels
    }

    private fun hotspotAccessibilityNodes(view: PAGXView): List<AccessibilityNodeInfo> {
        val host = findAccessibilityHost(view)
            ?: throw AssertionError("The view exposes no accessibility node provider.")
        val provider = host.accessibilityNodeProvider!!
        val root = provider.createAccessibilityNodeInfo(AccessibilityNodeProvider.HOST_VIEW_ID)
            ?: throw AssertionError("The accessibility host has no node.")
        root.setQueryFromAppProcessEnabled(host, true)
        val nodes = ArrayList<AccessibilityNodeInfo>()
        for (index in 0 until root.childCount) {
            val child = root.getChild(index)
                ?: throw AssertionError("The accessibility host has no child at $index.")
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

    private fun assertFallbackVisible(view: ViewGroup) {
        var found = false
        for (index in 0 until view.childCount) {
            val child = view.getChildAt(index)
            if (child is ImageView) {
                found = true
                assertTrue("The fallback image is not visible.", child.visibility == View.VISIBLE)
            }
            if (child is ViewGroup) {
                assertFallbackVisible(child)
            }
        }
        assertTrue("The view has no fallback image.", found)
    }

    private fun basicSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "basic.pag",
            fallback = listOf(PAGXFallbackSlice("basic.png", 0f, 0f, BASIC_WIDTH.toFloat(), BASIC_HEIGHT.toFloat())),
            size = PAGXSize(BASIC_WIDTH.toFloat(), BASIC_HEIGHT.toFloat())
        )
    }

    private fun tabletSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "tablet.pag",
            fallback = listOf(
                PAGXFallbackSlice(
                    "tablet.png", 0f, 0f, TABLET_WIDTH.toFloat(), TABLET_HEIGHT.toFloat()
                )
            ),
            size = PAGXSize(TABLET_WIDTH.toFloat(), TABLET_HEIGHT.toFloat())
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

    private fun valuesSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "values.pag",
            fallback = listOf(PAGXFallbackSlice("values.png", 0f, 0f, VALUES_SIZE.toFloat(), VALUES_SIZE.toFloat())),
            size = PAGXSize(VALUES_SIZE.toFloat(), VALUES_SIZE.toFloat())
        )
    }

    private fun awaitTextureContent(view: PAGXView, width: Int, height: Int): Bitmap {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var lastWidth = 0
        var lastHeight = 0
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync {
                val texture = findTextureView(view)
                if (texture != null && texture.isAvailable) {
                    holder[0] = texture.getBitmap(width, height)
                }
            }
            val bitmap = holder[0]
            if (bitmap != null) {
                lastWidth = bitmap.width
                lastHeight = bitmap.height
                if (bitmap.width == width && bitmap.height == height && countVisible(bitmap) > 4) {
                    return bitmap
                }
            }
            Thread.sleep(50)
        }
        throw AssertionError("Timed out waiting for the rendered content: ${lastWidth}x$lastHeight.")
    }

    private fun awaitPlaybackEnd(ended: AtomicInteger, expected: Int) {
        val deadline = System.currentTimeMillis() + PLAYBACK_TIMEOUT_MS
        while (System.currentTimeMillis() < deadline) {
            if (ended.get() >= expected) {
                return
            }
            Thread.sleep(50)
        }
        throw AssertionError(
            "The playback end was reported " + ended.get() + " times, expected " + expected + "."
        )
    }

    private fun awaitMovedSquare(view: PAGXView): Bitmap {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var last: Bitmap? = null
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync {
                val texture = findTextureView(view)
                if (texture != null && texture.isAvailable) {
                    holder[0] = texture.getBitmap(MOTION_WIDTH, MOTION_HEIGHT)
                }
            }
            val bitmap = holder[0]
            if (bitmap != null && bitmap.width == MOTION_WIDTH && bitmap.height == MOTION_HEIGHT) {
                last = bitmap
                if (bitmap.getPixel(MOVER_START_X + 1, MOVER_ROW_Y) != RED) {
                    return bitmap
                }
            }
            Thread.sleep(50)
        }
        return last ?: throw AssertionError("The view never rendered any content.")
    }

    private fun awaitFirstAdvanceProgress(target: PAGXView): Double {
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            val progress = target.testFirstAdvanceProgress
            if (progress >= 0.0) {
                return progress
            }
            Thread.sleep(10)
        }
        return -1.0
    }

    private fun awaitPixel(view: PAGXView, width: Int, height: Int, x: Int, y: Int, expected: Int): Bitmap {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var last: Bitmap? = null
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync {
                val texture = findTextureView(view)
                if (texture != null && texture.isAvailable) {
                    holder[0] = texture.getBitmap(width, height)
                }
            }
            val bitmap = holder[0]
            if (bitmap != null && bitmap.width == width && bitmap.height == height) {
                last = bitmap
                if (bitmap.getPixel(x, y) == expected) {
                    return bitmap
                }
            }
            Thread.sleep(50)
        }
        val actual = last?.let { Integer.toHexString(it.getPixel(x, y)) } ?: "no content"
        throw AssertionError(
            "Timed out waiting for pixel ($x, $y) to become ${Integer.toHexString(expected)}, last was $actual."
        )
    }

    private fun findTextureView(view: View): TextureView? {
        if (view is TextureView) {
            return view
        }
        if (view is ViewGroup) {
            for (index in 0 until view.childCount) {
                val result = findTextureView(view.getChildAt(index))
                if (result != null) {
                    return result
                }
            }
        }
        return null
    }

    private fun assertFallbackHidden(view: ViewGroup) {
        for (index in 0 until view.childCount) {
            val child = view.getChildAt(index)
            if (child is ImageView) {
                assertTrue("The fallback image is still visible.", child.visibility != View.VISIBLE)
            }
            if (child is ViewGroup) {
                assertFallbackHidden(child)
            }
        }
    }

    private fun assertBitmapsClose(expected: Bitmap, actual: Bitmap) {
        assertBitmapsCloseWithin(expected, actual, 0.002)
    }

    private fun assertBitmapsCloseWithin(expected: Bitmap, actual: Bitmap, ratio: Double): Int {
        assertEquals(expected.width, actual.width)
        assertEquals(expected.height, actual.height)
        val total = expected.width * expected.height
        var differing = 0
        var firstX = -1
        var firstY = -1
        for (y in 0 until expected.height) {
            for (x in 0 until expected.width) {
                if (channelDiff(expected.getPixel(x, y), actual.getPixel(x, y)) > 40) {
                    differing++
                    if (firstX < 0) {
                        firstX = x
                        firstY = y
                    }
                }
            }
        }
        assertTrue("The images differ in $differing of $total pixels, first at ($firstX, $firstY).",
            differing <= total * ratio)
        return differing
    }

    private fun assertBitmapsCloseOutside(expected: Bitmap, actual: Bitmap, excluded: Rect) {
        assertEquals(expected.width, actual.width)
        assertEquals(expected.height, actual.height)
        var differing = 0
        var firstX = -1
        var firstY = -1
        for (y in 0 until expected.height) {
            for (x in 0 until expected.width) {
                if (excluded.contains(x, y)) {
                    continue
                }
                if (channelDiff(expected.getPixel(x, y), actual.getPixel(x, y)) > 40) {
                    differing++
                    if (firstX < 0) {
                        firstX = x
                        firstY = y
                    }
                }
            }
        }
        assertTrue("The images differ outside the slot in $differing pixels, first at ($firstX, $firstY).",
            differing == 0)
    }

    private fun bandPixels(bitmap: Bitmap, top: Int, height: Int): IntArray {
        val pixels = IntArray(bitmap.width * height)
        bitmap.getPixels(pixels, 0, bitmap.width, 0, top, bitmap.width, height)
        return pixels
    }

    private fun inkCount(pixels: IntArray): Int {
        var count = 0
        for (pixel in pixels) {
            if (Color.red(pixel) < 200 || Color.green(pixel) < 200 || Color.blue(pixel) < 200) {
                count++
            }
        }
        return count
    }

    private fun countVisible(bitmap: Bitmap, top: Int = 0, bottom: Int = bitmap.height): Int {
        var count = 0
        for (y in top until bottom) {
            for (x in 0 until bitmap.width) {
                if (Color.alpha(bitmap.getPixel(x, y)) != 0) {
                    count++
                }
            }
        }
        return count
    }

    /**
     * Taps the given point until the hotspot reports it. A hit test is a blocking query with a short
     * timeout, so it can miss while the render thread is drawing the strips that were just
     * recycled.
     */
    private fun awaitTap(
        view: PAGXView,
        x: Float,
        y: Float,
        tapped: MutableList<String>,
        expected: String
    ) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            tapped.clear()
            instrumentation.runOnMainSync { tap(view, x, y) }
            instrumentation.waitForIdleSync()
            if (tapped == listOf(expected)) {
                return
            }
            Thread.sleep(100)
        }
        assertEquals(listOf(expected), tapped)
    }

    private fun channelDiff(first: Int, second: Int): Int {
        val alpha = abs(Color.alpha(first) - Color.alpha(second))
        val red = abs(Color.red(first) - Color.red(second))
        val green = abs(Color.green(first) - Color.green(second))
        val blue = abs(Color.blue(first) - Color.blue(second))
        return maxOf(alpha, red, green, blue)
    }

    private fun scrollSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "scroll.pag",
            fallback = listOf(
                PAGXFallbackSlice("scroll.png", 0f, 0f, SCROLL_WIDTH.toFloat(), SCROLL_HEIGHT.toFloat())
            ),
            size = PAGXSize(SCROLL_WIDTH.toFloat(), SCROLL_HEIGHT.toFloat()),
            scroll = PAGXScroll.VERTICAL,
            hotspots = listOf(
                PAGXHotspotRect("hs_top", 20f, SCROLL_TOP_HOTSPOT_TOP, 335f, SCROLL_HOTSPOT_HEIGHT),
                PAGXHotspotRect("hs_mid", 20f, 700f, 335f, SCROLL_HOTSPOT_HEIGHT),
                PAGXHotspotRect("hs_bottom", 20f, SCROLL_BOTTOM_HOTSPOT_TOP, 335f, SCROLL_HOTSPOT_HEIGHT)
            ),
            slots = listOf(
                PAGXSlotRect(
                    SCROLL_SLOT_ID,
                    SCROLL_SLOT_NAME,
                    SCROLL_SLOT_X,
                    SCROLL_SLOT_Y,
                    SCROLL_SLOT_WIDTH,
                    SCROLL_SLOT_HEIGHT
                )
            )
        )
    }

    private fun awaitContentScrollY(view: PAGXView, expected: Int): Int {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var current = -1
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Int>(1)
            instrumentation.runOnMainSync { holder[0] = view.contentScrollY }
            current = holder[0]!!
            if (current == expected) {
                return current
            }
            Thread.sleep(30)
        }
        return current
    }

    private fun awaitStripBitmap(view: PAGXView, index: Int): Bitmap {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var lastWidth = 0
        var lastHeight = 0
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Bitmap>(1)
            instrumentation.runOnMainSync {
                val strip = view.strips.firstOrNull { it.index == index && it.ready } ?: return@runOnMainSync
                val texture = strip.textureView
                if (texture.isAvailable && texture.width > 0 && texture.height > 0) {
                    holder[0] = texture.getBitmap(texture.width, texture.height)
                }
            }
            val bitmap = holder[0]
            if (bitmap != null) {
                lastWidth = bitmap.width
                lastHeight = bitmap.height
                if (countVisible(bitmap) > 4) {
                    return bitmap
                }
            }
            Thread.sleep(50)
        }
        throw AssertionError("Timed out waiting for strip $index: ${lastWidth}x$lastHeight.")
    }

    private fun awaitStripIndexes(view: PAGXView, expected: List<Int>): List<Int> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var indexes = emptyList<Int>()
        while (System.currentTimeMillis() < deadline) {
            instrumentation.runOnMainSync { indexes = awaitLiveStripIndexes(view) }
            if (indexes == expected) {
                return indexes
            }
            Thread.sleep(50)
        }
        return indexes
    }

    private fun awaitLiveStripIndexes(view: PAGXView): List<Int> {
        return view.strips.filter { it.index >= 0 }.map { it.index }.sorted()
    }

    private fun snapshotFull(view: PAGXView): Bitmap {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<Bitmap>(1)
        instrumentation.runOnMainSync { holder[0] = view.snapshot(true) }
        return holder[0]!!
    }

    private fun slotRectOf(slotView: View): Rect {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<Rect>(1)
        instrumentation.runOnMainSync {
            holder[0] = Rect(slotView.left, slotView.top, slotView.right, slotView.bottom)
        }
        return holder[0]!!
    }

    private fun assertSlotRect(slotView: View, left: Float, top: Float, width: Float, height: Float) {
        val frame = slotRectOf(slotView)
        assertEquals("Unexpected slot left.", left, frame.left.toFloat(), 1f)
        assertEquals("Unexpected slot top.", top, frame.top.toFloat(), 1f)
        assertEquals("Unexpected slot width.", width, frame.width().toFloat(), 1f)
        assertEquals("Unexpected slot height.", height, frame.height().toFloat(), 1f)
    }

    /**
     * Compares a strip with the window of the full render it covers. The slot view is drawn into
     * the full render but not into the strip, so the slot rectangle is left out.
     */
    /**
     * Compares a strip with the window of the full render it covers. The slot view is drawn into
     * the full render but not into the strip, so the slot rectangle is left out. The backdrop blur
     * of the sample is sampled on a grid that depends on the window, so a pixel may differ by one
     * step of a channel, including the rows next to a strip boundary.
     */
    private fun assertStripMatchesReference(reference: Bitmap, strip: Bitmap, index: Int) {
        val stats = stripViolations(reference, strip, index)
        assertTrue(
            "Strip $index differs from the full render in ${stats.first} pixels, " +
                "at most by ${stats.second}, first at ${stats.third}.",
            stats.first == 0
        )
    }

    private fun stripViolations(reference: Bitmap, strip: Bitmap, index: Int): Triple<Int, Int, String> {
        val top = index * SCROLL_VIEW_HEIGHT
        var differing = 0
        var maxDiff = 0
        var firstAt = "none"
        for (y in 0 until strip.height) {
            val contentY = top + y
            for (x in 0 until strip.width) {
                if (contentY >= SCROLL_SLOT_Y && contentY < SCROLL_SLOT_Y + SCROLL_SLOT_HEIGHT &&
                    x >= SCROLL_SLOT_X && x < SCROLL_SLOT_X + SCROLL_SLOT_WIDTH
                ) {
                    continue
                }
                val diff = channelDiff(reference.getPixel(x, contentY), strip.getPixel(x, y))
                if (diff > 1) {
                    if (differing == 0) {
                        firstAt = "($x,$contentY)"
                    }
                    differing++
                    maxDiff = maxOf(maxDiff, diff)
                }
            }
        }
        return Triple(differing, maxDiff, firstAt)
    }

    /**
     * Waits until the strip has been drawn at its window and the presented frame shows it. Reading
     * the texture right after the draw can still return the previous frame.
     */
    private fun awaitStripMatchingReference(view: PAGXView, index: Int, reference: Bitmap): Bitmap {
        val deadline = System.currentTimeMillis() + 5000
        var last = "no content"
        while (System.currentTimeMillis() < deadline) {
            val strip = awaitStripBitmapOrNull(view, index)
            if (strip != null) {
                val stats = stripViolations(reference, strip, index)
                if (stats.first == 0) {
                    return strip
                }
                last = "differing=${stats.first} max=${stats.second} firstAt=${stats.third}"
            }
            Thread.sleep(50)
        }
        throw AssertionError("Strip $index never matched the full render: $last.")
    }

    /**
     * Waits until the strip shows the expected color at the given point of its own window.
     */
    private fun awaitStripPixel(
        view: PAGXView,
        index: Int,
        x: Int,
        y: Int,
        expected: Int
    ): Bitmap {
        val deadline = System.currentTimeMillis() + 5000
        var last = "no content"
        while (System.currentTimeMillis() < deadline) {
            val strip = awaitStripBitmapOrNull(view, index)
            if (strip != null && strip.width > x && strip.height > y) {
                val actual = strip.getPixel(x, y)
                if (actual == expected) {
                    return strip
                }
                last = Integer.toHexString(actual)
            }
            Thread.sleep(50)
        }
        throw AssertionError(
            "Strip $index never showed ${Integer.toHexString(expected)} at ($x, $y), last was $last."
        )
    }

    /**
     * Checks that every strip that is assigned to a window covers a window of the given height,
     * starting at the offset its index stands for.
     */
    private fun assertStripFrames(view: PAGXView, stripHeight: Int, contentHeight: Int) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        instrumentation.runOnMainSync {
            for (strip in view.strips) {
                if (strip.index < 0) {
                    continue
                }
                val top = strip.index * stripHeight
                val expected = maxOf(1, minOf(stripHeight, contentHeight - top))
                assertEquals("Unexpected strip top.", top, strip.textureView.top)
                assertEquals("Unexpected strip height.", expected, strip.textureView.height)
                assertEquals("Unexpected strip left.", 0, strip.textureView.left)
            }
        }
    }

    /**
     * Waits until the view has been laid out at the given size, and returns its height.
     */
    private fun awaitViewSize(view: PAGXView, width: Int, height: Float): Int {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var lastWidth = 0
        var lastHeight = 0
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Int>(2)
            instrumentation.runOnMainSync {
                holder[0] = view.width
                holder[1] = view.height
            }
            lastWidth = holder[0]!!
            lastHeight = holder[1]!!
            if (lastWidth == width && abs(lastHeight - height) <= 1f) {
                return lastHeight
            }
            Thread.sleep(30)
        }
        throw AssertionError("The view never reached ${width}x${height}: ${lastWidth}x${lastHeight}.")
    }

    /**
     * Waits until the content offset that sits at the top of the view maps to the given design
     * coordinate, and returns that coordinate.
     */
    private fun awaitDesignTop(view: PAGXView, expected: Int): Float {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val deadline = System.currentTimeMillis() + 5000
        var designTop = 0f
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Float>(1)
            instrumentation.runOnMainSync {
                val width = view.width
                holder[0] = if (width > 0) {
                    view.contentScrollY.toFloat() * SCROLL_WIDTH / width
                } else {
                    0f
                }
            }
            designTop = holder[0]!!
            if (abs(designTop - expected) <= 1f) {
                return designTop
            }
            Thread.sleep(30)
        }
        return designTop
    }

    /**
     * Checks that a strip which has not been redrawn at its window yet is covered by the fallback
     * image. A strip that is already ready needs no cover.
     */
    private fun assertStripsCoveredWhilePending(view: PAGXView) {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        instrumentation.runOnMainSync {
            for (strip in view.strips) {
                if (strip.index < 0 || strip.ready) {
                    continue
                }
                assertTrue(
                    "A strip waiting for its redraw is not covered by the fallback.",
                    strip.coverView.visibility == View.VISIBLE
                )
            }
        }
    }

    /**
     * Measures the distance between the marker drawn by the scene and the slot view placed above
     * it, which is the offset between the rendered content and the native view.
     */
    private fun assertMarkerSlotDistance(strip: Bitmap, index: Int, slotView: View) {
        val markerRow = firstRowWithColor(strip, 10, MARKER_COLOR)
        if (markerRow < 0) {
            return
        }
        val markerTop = index * SCROLL_VIEW_HEIGHT + markerRow
        val slotTop = slotRectOf(slotView).top
        assertEquals(
            "The slot view and the rendered content moved apart.",
            SCROLL_MARKER_HEIGHT,
            (slotTop - markerTop).toFloat(),
            1f
        )
    }

    private fun firstRowWithColor(bitmap: Bitmap, x: Int, color: Int): Int {
        for (y in 0 until bitmap.height) {
            if (bitmap.getPixel(x, y) == color) {
                return y
            }
        }
        return -1
    }

    /**
     * Covers the font check: an island that needs a font the process-wide registry does not resolve
     * reports it through onError and still shows its content, while a style the registered family
     * does not carry is not reported.
     */
    @Test
    fun font_missing() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val errors = Collections.synchronizedList(ArrayList<Pair<Int, String>>())
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(fontsSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnErrorListener { code, message -> errors.add(code to message) }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val reported = awaitError(errors, PAGXError.FONT_MISSING)
            assertTrue("The missing font was not reported.", reported != null)
            assertTrue(
                "The message does not name the missing family.",
                reported!!.second.contains(MISSING_FONT_FAMILY)
            )
            assertFalse(
                "The message names a family the registry resolves.",
                reported.second.contains(REGISTERED_FONT_FAMILY)
            )
            // A missing font does not degrade the island.
            assertFalse("The island shows the fallback image.", showsFallback(view!!))
            assertNotNull(
                "The island drew no content.",
                awaitTextureContent(view!!, ROLES_WIDTH, ROLES_HEIGHT)
            )
        }
    }

    /**
     * Covers the font check for an island whose fonts the registry resolves: no error is reported.
     */
    @Test
    fun font_registered() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val errors = Collections.synchronizedList(ArrayList<Pair<Int, String>>())
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(valuesSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnErrorListener { code, message -> errors.add(code to message) }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(VALUES_SIZE, VALUES_SIZE))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            assertNotNull(
                "The island drew no content.",
                awaitTextureContent(view!!, VALUES_SIZE, VALUES_SIZE)
            )
            Thread.sleep(300)
            val reported = synchronized(errors) { errors.firstOrNull { it.first == PAGXError.FONT_MISSING } }
            assertTrue("A registered font was reported as missing: " + reported, reported == null)
        }
    }

    /**
     * Covers CJK text typeset with the faces of system fonts: both families resolve from the
     * system, no font is reported missing, and the two layers differ, which only happens when each
     * layer is typeset with its own registered face instead of a fallback face.
     */
    @Test
    fun cjk_system_font() {
        assertTrue(PAGXFonts.registerSystem(CJK_FAMILY, CJK_STYLE))
        assertTrue(PAGXFonts.registerSystem(CJK_SECOND_FAMILY, CJK_STYLE))
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val errors = Collections.synchronizedList(ArrayList<Pair<Int, String>>())
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(cjkSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnErrorListener { code, message -> errors.add(code to message) }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(CJK_WIDTH, CJK_HEIGHT))
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val rendered = awaitTextureContent(view!!, CJK_WIDTH, CJK_HEIGHT)
            assertFalse("The island shows the fallback image.", showsFallback(view!!))
            val first = bandPixels(rendered, CJK_FIRST_TOP, CJK_BAND_HEIGHT)
            val second = bandPixels(rendered, CJK_SECOND_TOP, CJK_BAND_HEIGHT)
            assertTrue("The first layer drew no CJK text.", inkCount(first) > 100)
            assertTrue("The second layer drew no CJK text.", inkCount(second) > 100)
            assertFalse(
                "Both layers were typeset with the same face, so a registered face was not used.",
                first.contentEquals(second)
            )
            Thread.sleep(300)
            val reported = synchronized(errors) { errors.firstOrNull { it.first == PAGXError.FONT_MISSING } }
            assertTrue("A font of the island was reported as missing: " + reported, reported == null)
        }
    }

    /**
     * Covers the slot visibility notification: hiding the layer of a slot through its ViewModel
     * hides the slot view and hands the touches of that area to the hotspot below it.
     */
    @Test
    fun slot_visibility() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        val tapped = Collections.synchronizedList(ArrayList<String>())
        var view: PAGXView? = null
        var slotView: View? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                val slot = View(viewContext)
                slot.setBackgroundColor(Color.MAGENTA)
                pagxView.setSlotView(SLOT_NAME, slot)
                pagxView.setSpec(slotVisibilitySpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                pagxView.setOnHotspotListener { id -> tapped.add(id) }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(ROLES_WIDTH, ROLES_HEIGHT))
                view = pagxView
                slotView = slot
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            val frame = awaitSlotFrame(
                instrumentation, slotView!!, SLOT_X, SLOT_Y, SLOT_WIDTH, SLOT_HEIGHT
            )
            assertEquals("Unexpected slot left.", SLOT_X, frame.left.toFloat(), 1f)
            // A tap inside a visible slot belongs to the slot view.
            instrumentation.runOnMainSync { tap(view!!, SLOT_X + 20f, SLOT_Y + 20f) }
            Thread.sleep(300)
            assertTrue("A tap inside the slot reached the hotspot.", tapped.isEmpty())

            instrumentation.runOnMainSync {
                view!!.setValue(PAGXKey.boolean(SHOW_SLOT_FIELD), false)
            }
            assertTrue(
                "The slot view is still visible.",
                awaitSlotVisibility(instrumentation, slotView!!, false)
            )
            instrumentation.runOnMainSync { tap(view!!, SLOT_X + 20f, SLOT_Y + 20f) }
            assertEquals(listOf("hs_card"), awaitTapped(tapped, listOf("hs_card")))

            instrumentation.runOnMainSync {
                view!!.setValue(PAGXKey.boolean(SHOW_SLOT_FIELD), true)
            }
            assertTrue(
                "The slot view did not come back.",
                awaitSlotVisibility(instrumentation, slotView!!, true)
            )
            synchronized(tapped) { tapped.clear() }
            instrumentation.runOnMainSync { tap(view!!, SLOT_X + 20f, SLOT_Y + 20f) }
            Thread.sleep(300)
            assertTrue("A tap inside the slot reached the hotspot again.", tapped.isEmpty())
        }
    }

    /**
     * Covers the memory warning: the strips that are not visible give up their render surfaces, the
     * visible window keeps drawing, and scrolling back rebuilds what was released.
     */
    @Test
    fun memory_warning_strips() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        var view: PAGXView? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(scrollSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(
                    pagxView,
                    FrameLayout.LayoutParams(SCROLL_WIDTH, SCROLL_VIEW_HEIGHT)
                )
                view = pagxView
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            // The second window keeps the visible window and the next one in the scroll direction
            // alive.
            instrumentation.runOnMainSync { view!!.scrollContentTo(SCROLL_VIEW_HEIGHT) }
            awaitContentScrollY(view!!, SCROLL_VIEW_HEIGHT)
            awaitStripsSettled(view!!)
            val before = attachedStripIndexes(view!!)
            assertTrue("The island keeps no strip alive.", before.size >= 2)
            assertTrue("The visible window is not drawn.", before.contains(1))

            instrumentation.runOnMainSync { PAGXRenderView.dispatchMemoryWarning() }
            val after = attachedStripIndexes(view!!)
            assertTrue("The visible window was released.", after.contains(1))
            assertTrue("No strip was released.", after.size < before.size)
            for (index in after) {
                assertTrue("A strip outside the visible window stayed alive.", index == 1)
            }
            // The window that is still shown draws its own content.
            awaitStripsSettled(view!!)

            instrumentation.runOnMainSync { view!!.scrollContentTo(0) }
            awaitContentScrollY(view!!, 0)
            awaitStripsSettled(view!!)
            val back = attachedStripIndexes(view!!)
            assertTrue("The first window was not drawn again.", back.contains(0))
        }
    }

    /**
     * Covers the memory warning for a view that keeps its render surface while it is out of the
     * window: the surface is released, and the view draws again when it comes back.
     */
    @Test
    fun memory_warning_retained_surface() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val viewContext = instrumentation.context
        val firstFrame = CountDownLatch(1)
        var view: PAGXView? = null
        var content: FrameLayout? = null
        ActivityScenario.launch(PAGXViewTestActivity::class.java).use { scenario ->
            scenario.onActivity { activity ->
                val pagxView = PAGXView(viewContext)
                pagxView.setSpec(basicSpec())
                pagxView.setOnFirstFrameListener { firstFrame.countDown() }
                activity.content.addView(pagxView, FrameLayout.LayoutParams(BASIC_WIDTH, BASIC_HEIGHT))
                view = pagxView
                content = activity.content
            }
            assertTrue("The first frame was not drawn.", firstFrame.await(10, TimeUnit.SECONDS))
            instrumentation.runOnMainSync { content!!.removeView(view!!) }
            assertTrue(
                "The view did not keep its render surface.",
                awaitKeepsSurface(instrumentation, view!!, true)
            )

            instrumentation.runOnMainSync { PAGXRenderView.dispatchMemoryWarning() }
            assertTrue(
                "The view still keeps its render surface.",
                awaitKeepsSurface(instrumentation, view!!, false)
            )

            instrumentation.runOnMainSync {
                content!!.addView(view!!, FrameLayout.LayoutParams(BASIC_WIDTH, BASIC_HEIGHT))
            }
            assertNotNull(
                "The view did not draw again.",
                awaitTextureContent(view!!, BASIC_WIDTH, BASIC_HEIGHT)
            )
            assertFalse("The view still shows the fallback image.", showsFallback(view!!))
        }
    }

    private fun fontsSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "fonts.pag",
            fallback = listOf(
                PAGXFallbackSlice("fonts.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat())
        )
    }

    private fun cjkSpec(): PAGXSpec {
        return PAGXSpec(
            asset = "cjk_noto.pag",
            fallback = listOf(
                PAGXFallbackSlice("cjk_noto.png", 0f, 0f, CJK_WIDTH.toFloat(), CJK_HEIGHT.toFloat())
            ),
            size = PAGXSize(CJK_WIDTH.toFloat(), CJK_HEIGHT.toFloat())
        )
    }

    private fun slotVisibilitySpec(): PAGXSpec {
        return PAGXSpec(
            asset = "slot_visibility.pag",
            fallback = listOf(
                PAGXFallbackSlice(
                    "slot_visibility.png", 0f, 0f, ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()
                )
            ),
            size = PAGXSize(ROLES_WIDTH.toFloat(), ROLES_HEIGHT.toFloat()),
            hotspots = listOf(PAGXHotspotRect("hs_card", 20f, 20f, 335f, 120f)),
            // The declared rectangle differs from the asset on purpose, so the test can check that
            // the scene takes over once it is loaded.
            slots = listOf(PAGXSlotRect(SLOT_ID, SLOT_NAME, 0f, 0f, 10f, 10f))
        )
    }

    private fun awaitError(errors: List<Pair<Int, String>>, code: Int): Pair<Int, String>? {
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            val found = synchronized(errors) { errors.firstOrNull { it.first == code } }
            if (found != null) {
                return found
            }
            Thread.sleep(50)
        }
        return null
    }

    private fun awaitSlotVisibility(
        instrumentation: Instrumentation,
        slotView: View,
        visible: Boolean
    ): Boolean {
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync {
                holder[0] = slotView.visibility == if (visible) View.VISIBLE else View.GONE
            }
            if (holder[0] == true) {
                return true
            }
            Thread.sleep(50)
        }
        return false
    }

    private fun attachedStripIndexes(view: PAGXView): List<Int> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val holder = arrayOfNulls<List<Int>>(1)
        instrumentation.runOnMainSync {
            holder[0] = view.strips.filter { it.index >= 0 && !it.released }.map { it.index }.sorted()
        }
        return holder[0]!!
    }

    private fun awaitKeepsSurface(
        instrumentation: Instrumentation,
        view: PAGXView,
        keeps: Boolean
    ): Boolean {
        val deadline = System.currentTimeMillis() + 5000
        while (System.currentTimeMillis() < deadline) {
            val holder = arrayOfNulls<Boolean>(1)
            instrumentation.runOnMainSync { holder[0] = view.keepsSurface }
            if (holder[0] == keeps) {
                return true
            }
            Thread.sleep(50)
        }
        return false
    }
}
