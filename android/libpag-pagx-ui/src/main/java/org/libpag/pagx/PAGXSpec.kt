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

/**
 * Whether an island scrolls vertically inside the view or is shown as a whole.
 */
enum class PAGXScroll {
    NONE,
    VERTICAL
}

/**
 * The design size of an island in design pixels.
 */
data class PAGXSize(val width: Float, val height: Float)

/**
 * One slice of the first-frame image. [path] is relative to the asset directory; the rectangle is
 * in island design pixels.
 */
data class PAGXFallbackSlice(
    val path: String,
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float
)

/**
 * The rectangle of a hotspot in island design pixels. The rectangle is only used in degraded mode;
 * [label] is always used for accessibility. An empty label means that the action name is read.
 */
data class PAGXHotspotRect(
    val id: String,
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float,
    val label: String = ""
)

/**
 * The rectangle of a slot in island design pixels. [id] is the role layer id and [name] is the
 * public slot name.
 */
data class PAGXSlotRect(
    val id: String,
    val name: String,
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float
)

/**
 * Everything the view needs to display one island.
 *
 * @param asset path of the .pag file relative to the assets directory
 * @param fallback first-frame image slices, at least one
 * @param size island design size
 * @param scroll whether the island scrolls vertically
 * @param requires capability strings the asset depends on
 * @param hotspots hotspot rectangles used in degraded mode
 * @param slots slot rectangles used before the scene is loaded and in degraded mode
 * @param themeFields field name to token mapping for fields driven by the host theme
 */
data class PAGXSpec(
    val asset: String,
    val fallback: List<PAGXFallbackSlice>,
    val size: PAGXSize,
    val scroll: PAGXScroll = PAGXScroll.NONE,
    val requires: Set<String> = emptySet(),
    val hotspots: List<PAGXHotspotRect> = emptyList(),
    val slots: List<PAGXSlotRect> = emptyList(),
    val themeFields: Map<String, String> = emptyMap()
)

/**
 * A font family and style required by an island.
 */
data class PAGXFontRequirement(val family: String, val style: String)

/**
 * Error codes reported by [PAGXView.setOnErrorListener].
 */
object PAGXError {
    const val LOAD_FAILED = 1
    const val UNSUPPORTED_FEATURE = 2
    const val GPU_UNAVAILABLE = 3
    const val FONT_MISSING = 4
    const val CONTEXT_LOST = 5
}
