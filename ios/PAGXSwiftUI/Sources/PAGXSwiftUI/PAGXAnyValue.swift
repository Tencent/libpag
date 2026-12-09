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

/// One element of the `values` of a PAGXView. The value is type-checked against the key, so
/// `.value(numberKey, someInt)` does not compile.
public struct PAGXAnyValue {
    let name: String
    let type: PAGXValueType
    /// The value boxed as the object the UIKit view takes, or nil to restore the value of the
    /// asset. Numbers, booleans and colors are boxed in NSNumber.
    let value: Any?

    public static func value<V>(_ key: PAGXKey<V>, _ value: V?) -> PAGXAnyValue {
        return PAGXAnyValue(name: key.name, type: key.type, value: PAGXAnyValue.box(key.type, value))
    }

    private static func box<V>(_ type: PAGXValueType, _ value: V?) -> Any? {
        guard let value = value else {
            return nil
        }
        switch type {
        case .string:
            return value as? String
        case .number:
            return (value as? Double).map { NSNumber(value: $0) }
        case .boolean:
            return (value as? Bool).map { NSNumber(value: $0) }
        case .color:
            return (value as? UInt32).map { NSNumber(value: $0) }
        case .image:
            return value as? PAGXImage
        default:
            return nil
        }
    }

    /// Whether two elements write the same value to the same field.
    func matches(_ other: PAGXAnyValue) -> Bool {
        if name != other.name || type != other.type {
            return false
        }
        switch (value, other.value) {
        case (nil, nil):
            return true
        case (let first?, let second?):
            return (first as AnyObject).isEqual(second as AnyObject)
        default:
            return false
        }
    }
}
