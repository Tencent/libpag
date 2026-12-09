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

import org.libpag.pagx.PAGXKey

/**
 * Records the values lambda of one composition pass. The component compares the recorded values
 * with the ones of the previous pass and only writes the ones that changed.
 */
internal class PAGXValueRecorder : PAGXValues {

    val values = LinkedHashMap<PAGXKey<*>, Any?>()

    fun clear() {
        values.clear()
    }

    override fun <T : Any> set(key: PAGXKey<T>, value: T?) {
        values[key] = value
    }
}

/**
 * Writes the values that differ from the previous pass. A key that is gone from the lambda
 * restores the value declared by the asset.
 */
@Suppress("UNCHECKED_CAST")
internal fun writeChangedValues(
    previous: Map<PAGXKey<*>, Any?>,
    current: Map<PAGXKey<*>, Any?>,
    write: (PAGXKey<Any>, Any?) -> Unit
) {
    for ((key, value) in current) {
        if (previous.containsKey(key) && previous[key] == value) {
            continue
        }
        write(key as PAGXKey<Any>, value)
    }
    for (key in previous.keys) {
        if (!current.containsKey(key)) {
            write(key as PAGXKey<Any>, null)
        }
    }
}
