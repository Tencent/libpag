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
 * A typed ViewModel field name. Values set through a key are checked against the field type of the
 * document when the scene is loaded.
 */
class PAGXKey<T : Any> private constructor(val name: String, val type: Int) {

    companion object {
        @JvmStatic
        fun string(name: String): PAGXKey<String> = PAGXKey(name, PAGXViewModel.TYPE_STRING)

        @JvmStatic
        fun number(name: String): PAGXKey<Double> = PAGXKey(name, PAGXViewModel.TYPE_NUMBER)

        @JvmStatic
        fun boolean(name: String): PAGXKey<Boolean> = PAGXKey(name, PAGXViewModel.TYPE_BOOLEAN)

        @JvmStatic
        fun color(name: String): PAGXKey<Int> = PAGXKey(name, PAGXViewModel.TYPE_COLOR)

        @JvmStatic
        fun image(name: String): PAGXKey<PAGXImage> = PAGXKey(name, PAGXViewModel.TYPE_IMAGE)
    }

    override fun equals(other: Any?): Boolean {
        if (this === other) {
            return true
        }
        if (other !is PAGXKey<*>) {
            return false
        }
        return name == other.name && type == other.type
    }

    override fun hashCode(): Int = 31 * name.hashCode() + type

    override fun toString(): String = "PAGXKey($name, $type)"
}
