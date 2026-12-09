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
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

import libpag
import SwiftUI

private struct PAGXThemeKey: EnvironmentKey {
    static let defaultValue: PAGXTheme? = nil
}

extension EnvironmentValues {
    /// The theme every PAGXView below it takes its theme colors from. A view that finds no theme
    /// here falls back to `PAGXTheme.viewProvider`.
    public var pagxTheme: PAGXTheme? {
        get { self[PAGXThemeKey.self] }
        set { self[PAGXThemeKey.self] = newValue }
    }
}

extension View {
    /// Sets the theme the PAGXView components below this view take their theme colors from.
    public func pagxTheme(_ theme: PAGXTheme?) -> some View {
        return environment(\.pagxTheme, theme)
    }
}
