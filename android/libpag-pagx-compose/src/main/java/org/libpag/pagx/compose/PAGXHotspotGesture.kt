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

import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput

/**
 * Reports a hotspot when a touch goes down and comes up inside the same hotspot without moving
 * further than the touch slop of the platform and without taking longer than its long press
 * timeout. The hotspot under the finger is asked for twice, once on the way down and once on the
 * way up, and both answers have to agree. A touch a slot content already consumed is left alone.
 */
internal fun Modifier.pagxHotspots(
    hitTest: (Float, Float) -> String?,
    onHotspot: (String) -> Unit,
    onHotspotPressed: ((String, Boolean) -> Unit)?
): Modifier {
    return pointerInput(hitTest, onHotspot, onHotspotPressed) {
        awaitEachGesture {
            val down = awaitFirstDown(requireUnconsumed = true)
            val downPosition = down.position
            val downTime = System.currentTimeMillis()
            val downId = hitTest(downPosition.x, downPosition.y)
            if (downId != null) {
                onHotspotPressed?.invoke(downId, true)
            }
            var moved = false
            var upPosition: Offset? = null
            while (true) {
                val event = awaitPointerEvent()
                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                if (!change.pressed) {
                    upPosition = change.position
                    break
                }
                if (!moved && (change.position - downPosition).getDistance() >
                    viewConfiguration.touchSlop
                ) {
                    moved = true
                }
            }
            if (downId != null) {
                onHotspotPressed?.invoke(downId, false)
            }
            val up = upPosition ?: return@awaitEachGesture
            if (moved || System.currentTimeMillis() - downTime >
                viewConfiguration.longPressTimeoutMillis
            ) {
                return@awaitEachGesture
            }
            val upId = hitTest(up.x, up.y)
            if (upId != null && upId == downId) {
                onHotspot(upId)
            }
        }
    }
}
