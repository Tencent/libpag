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
import android.content.Context
import android.os.Bundle
import android.view.ViewGroup
import android.widget.FrameLayout
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import androidx.test.platform.app.InstrumentationRegistry

/**
 * Activity used by the list tests. It shows a list whose items each hold two islands, a row of
 * stars and a badge with a text field, the way generated code binds a list template: the same spec
 * for every item and the values of the item written on bind.
 */
class PAGXListTestActivity : Activity() {

    companion object {
        const val ITEM_COUNT = 100
        const val ITEM_WIDTH = 375
        const val ITEM_HEIGHT = 40
        // The list is only as tall as a few items, so the items that scroll out of it are
        // recycled instead of all hundred of them staying alive.
        const val LIST_HEIGHT = 400
        const val STAR_WIDTH = 100
        const val STAR_HEIGHT = 20
        const val BADGE_WIDTH = 60
        const val BADGE_HEIGHT = 24
        const val BADGE_LEFT = 120
        // The colors of the two islands cycle with the position, so an item that shows the values
        // of another item is recognizable.
        val STAR_COLORS = intArrayOf(
            0xFFFFB300.toInt(), 0xFF2D6CDF.toInt(), 0xFF34C759.toInt(), 0xFFFF3B30.toInt()
        )
        val BADGE_COLORS = intArrayOf(
            0xFF8E24AA.toInt(), 0xFF00897B.toInt(), 0xFFF4511E.toInt(), 0xFF3949AB.toInt()
        )

        fun starColor(position: Int): Int = STAR_COLORS[position % STAR_COLORS.size]

        fun badgeColor(position: Int): Int = BADGE_COLORS[position % BADGE_COLORS.size]

        fun label(position: Int): String = "item" + position
    }

    lateinit var recyclerView: RecyclerView
    lateinit var adapter: PAGXListAdapter

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val viewContext = InstrumentationRegistry.getInstrumentation().context
        recyclerView = RecyclerView(this)
        recyclerView.layoutManager = LinearLayoutManager(this)
        adapter = PAGXListAdapter(viewContext)
        recyclerView.adapter = adapter
        val content = FrameLayout(this)
        content.addView(
            recyclerView,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                LIST_HEIGHT
            )
        )
        setContentView(content)
    }
}

/**
 * One list item: a row of stars and a badge, each drawn by its own island.
 */
class PAGXListItemView(context: Context) : FrameLayout(context) {

    val starView = PAGXView(context)
    val badgeView = PAGXView(context)
    var position = RecyclerView.NO_POSITION

    init {
        addView(
            starView,
            FrameLayout.LayoutParams(PAGXListTestActivity.STAR_WIDTH, PAGXListTestActivity.STAR_HEIGHT)
        )
        addView(
            badgeView,
            FrameLayout.LayoutParams(
                PAGXListTestActivity.BADGE_WIDTH, PAGXListTestActivity.BADGE_HEIGHT
            ).apply { leftMargin = PAGXListTestActivity.BADGE_LEFT }
        )
    }
}

/**
 * Binds every item to the same two specs and writes the values of the item, the way generated code
 * binds a list template.
 */
class PAGXListAdapter(private val viewContext: Context) :
    RecyclerView.Adapter<PAGXListAdapter.Holder>() {

    private val starSpec = PAGXSpec(
        asset = "star.pag",
        fallback = listOf(
            PAGXFallbackSlice(
                "star.png", 0f, 0f,
                PAGXListTestActivity.STAR_WIDTH.toFloat(),
                PAGXListTestActivity.STAR_HEIGHT.toFloat()
            )
        ),
        size = PAGXSize(
            PAGXListTestActivity.STAR_WIDTH.toFloat(),
            PAGXListTestActivity.STAR_HEIGHT.toFloat()
        )
    )

    private val badgeSpec = PAGXSpec(
        asset = "badge.pag",
        fallback = listOf(
            PAGXFallbackSlice(
                "badge.png", 0f, 0f,
                PAGXListTestActivity.BADGE_WIDTH.toFloat(),
                PAGXListTestActivity.BADGE_HEIGHT.toFloat()
            )
        ),
        size = PAGXSize(
            PAGXListTestActivity.BADGE_WIDTH.toFloat(),
            PAGXListTestActivity.BADGE_HEIGHT.toFloat()
        )
    )

    class Holder(val item: PAGXListItemView) : RecyclerView.ViewHolder(item)

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): Holder {
        return Holder(PAGXListItemView(viewContext))
    }

    override fun onBindViewHolder(holder: Holder, position: Int) {
        val item = holder.item
        item.position = position
        item.starView.setSpec(starSpec)
        item.starView.setValue(PAGXKey.color("tint"), PAGXListTestActivity.starColor(position))
        item.badgeView.setSpec(badgeSpec)
        item.badgeView.setValue(PAGXKey.color("tint"), PAGXListTestActivity.badgeColor(position))
        item.badgeView.setValue(PAGXKey.string("label"), PAGXListTestActivity.label(position))
    }

    override fun getItemCount(): Int = PAGXListTestActivity.ITEM_COUNT
}
