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
 * Receiver of the values lambda of the PAGXView component. The lambda runs on every recomposition;
 * the component compares the values with the ones it already holds and only writes the ones that
 * changed to the render thread.
 */
interface PAGXValues {
    fun <T : Any> set(key: PAGXKey<T>, value: T?)
}
