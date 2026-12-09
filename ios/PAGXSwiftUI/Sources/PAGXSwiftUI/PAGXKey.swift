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

@_exported import libpag

/// A typed ViewModel field name. The factories live in constrained extensions, so that
/// `PAGXKey.string("x")` infers `PAGXKey<String>` without a type annotation.
public struct PAGXKey<Value>: Hashable {
    public let name: String
    public let type: PAGXValueType

    private init(name: String, type: PAGXValueType) {
        self.name = name
        self.type = type
    }
}

extension PAGXKey where Value == String {
    public static func string(_ name: String) -> PAGXKey<String> {
        return PAGXKey(name: name, type: .string)
    }
}

extension PAGXKey where Value == Double {
    public static func number(_ name: String) -> PAGXKey<Double> {
        return PAGXKey(name: name, type: .number)
    }
}

extension PAGXKey where Value == Bool {
    public static func boolean(_ name: String) -> PAGXKey<Bool> {
        return PAGXKey(name: name, type: .boolean)
    }
}

extension PAGXKey where Value == UInt32 {
    /// A color field. The value is an ARGB color, `0xAARRGGBB`.
    public static func color(_ name: String) -> PAGXKey<UInt32> {
        return PAGXKey(name: name, type: .color)
    }
}

extension PAGXKey where Value == PAGXImage {
    public static func image(_ name: String) -> PAGXKey<PAGXImage> {
        return PAGXKey(name: name, type: .image)
    }
}
