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

/// Typed setter for the UIKit view. The extension is generic, so it is not exported to Objective-C
/// and does not go through key-value coding.
extension PAGXUIView {
    /// Sets a typed ViewModel value. Passing nil restores the value declared by the asset and the
    /// theme no longer writes the field. Returns false if the field is known not to exist or to have
    /// another type.
    @discardableResult
    public func setValue<V>(_ value: V?, for key: PAGXKey<V>) -> Bool {
        guard let value = value else {
            resetField(key.name)
            return true
        }
        switch key.type {
        case .string:
            guard let string = value as? String else {
                return false
            }
            return setString(string, forField: key.name)
        case .number:
            guard let number = value as? Double else {
                return false
            }
            return setNumber(number, forField: key.name)
        case .boolean:
            guard let boolean = value as? Bool else {
                return false
            }
            return setBoolean(boolean, forField: key.name)
        case .color:
            guard let color = value as? UInt32 else {
                return false
            }
            return setColorARGB(color, forField: key.name)
        case .image:
            guard let image = value as? PAGXImage else {
                return false
            }
            return setImage(image, forField: key.name)
        default:
            return false
        }
    }
}
