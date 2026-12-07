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
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Rect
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
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import androidx.lifecycle.Lifecycle
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.BeforeClass
import org.junit.Test
import org.junit.runner.RunWith
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.math.abs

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
            differing <= total * 0.002)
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

    private fun channelDiff(first: Int, second: Int): Int {
        val alpha = abs(Color.alpha(first) - Color.alpha(second))
        val red = abs(Color.red(first) - Color.red(second))
        val green = abs(Color.green(first) - Color.green(second))
        val blue = abs(Color.blue(first) - Color.blue(second))
        return maxOf(alpha, red, green, blue)
    }
}
