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

import androidx.compose.runtime.Composable

/**
 * Collects the slot contents of one composition pass in declaration order.
 */
internal class PAGXSlotRecorder : PAGXSlotScope {

    val slots = ArrayList<Slot>()

    class Slot(val name: String, val content: @Composable () -> Unit)

    fun clear() {
        slots.clear()
    }

    override fun slot(name: String, content: @Composable () -> Unit) {
        slots.add(Slot(name, content))
    }
}
