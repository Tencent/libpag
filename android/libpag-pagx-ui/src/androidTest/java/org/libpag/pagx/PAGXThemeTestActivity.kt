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

/**
 * Activity used by the theme tests. It keeps itself alive when the night mode of the application
 * changes, so the islands are updated by the configuration change instead of by a rebuilt activity.
 */
class PAGXThemeTestActivity : Activity() {

    companion object {
        const val THEME_WIDTH = 180
        const val THEME_HEIGHT = 60
        // The centers of the three regions of the sample: two of them follow theme fields and one
        // keeps the color declared by the document.
        const val BRAND_SAMPLE_X = 30
        const val ACCENT_SAMPLE_X = 90
        const val FIXED_SAMPLE_X = 150
        const val SAMPLE_Y = 30
        const val BRAND_FIELD = "themeBrand"
        const val ACCENT_FIELD = "themeAccent"
        const val BRAND_TOKEN = "brand"
        const val ACCENT_TOKEN = "accent"
        const val DEFAULT_BRAND = 0xFFFF8800.toInt()
        const val DEFAULT_ACCENT = 0xFF2D6CDF.toInt()
        const val FIXED_COLOR = 0xFF101010.toInt()
        const val LIGHT_BRAND = 0xFF34C759.toInt()
        const val LIGHT_ACCENT = 0xFF8E24AA.toInt()
        const val DARK_BRAND = 0xFFFF3B30.toInt()
        const val DARK_ACCENT = 0xFFFDD835.toInt()
        const val EXPLICIT_BRAND = 0xFF00FF00.toInt()
        const val LIST_ITEM_COUNT = 20
        const val LIST_HEIGHT = 200

        fun themeSpec(): PAGXSpec {
            return PAGXSpec(
                asset = "theme.pag",
                fallback = listOf(
                    PAGXFallbackSlice(
                        "theme.png", 0f, 0f, THEME_WIDTH.toFloat(), THEME_HEIGHT.toFloat()
                    )
                ),
                size = PAGXSize(THEME_WIDTH.toFloat(), THEME_HEIGHT.toFloat()),
                themeFields = mapOf(BRAND_FIELD to BRAND_TOKEN, ACCENT_FIELD to ACCENT_TOKEN)
            )
        }
    }

    lateinit var content: FrameLayout

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        content = FrameLayout(this)
        setContentView(content)
    }
}

/**
 * A control that shows an island inside itself. It only sets the spec of the island, so the island
 * follows the host theme through the view provider, the way an island inside a component of the
 * application does.
 */
class PAGXThemeControl(context: Context) : FrameLayout(context) {

    val island = PAGXView(context)

    init {
        addView(
            island,
            LayoutParams(PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT)
        )
        island.setSpec(PAGXThemeTestActivity.themeSpec())
    }
}

/**
 * A list whose items each show one island. It only sets the spec of the island, so every item
 * follows the host theme.
 */
class PAGXThemeListAdapter(private val viewContext: Context) :
    RecyclerView.Adapter<PAGXThemeListAdapter.Holder>() {

    class Holder(val island: PAGXView) : RecyclerView.ViewHolder(island)

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): Holder {
        val island = PAGXView(viewContext)
        island.layoutParams = RecyclerView.LayoutParams(
            PAGXThemeTestActivity.THEME_WIDTH, PAGXThemeTestActivity.THEME_HEIGHT
        )
        return Holder(island)
    }

    override fun onBindViewHolder(holder: Holder, position: Int) {
        holder.island.setSpec(PAGXThemeTestActivity.themeSpec())
    }

    override fun getItemCount(): Int = PAGXThemeTestActivity.LIST_ITEM_COUNT
}

/**
 * Builds the list the theme tests scroll, with a height that only shows a few items so the items
 * that leave it are recycled.
 */
fun createThemeList(context: Context): RecyclerView {
    val recyclerView = RecyclerView(context)
    recyclerView.layoutManager = LinearLayoutManager(context)
    recyclerView.adapter = PAGXThemeListAdapter(context)
    return recyclerView
}
