// swift-tools-version:5.9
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

import PackageDescription

let package = Package(
    name: "PAGXSwiftUI",
    platforms: [
        .iOS(.v13)
    ],
    products: [
        .library(name: "PAGXSwiftUI", targets: ["PAGXSwiftUI"])
    ],
    targets: [
        // While developing, the binary target points at the xcframework that
        // build_xcframework.sh builds next to this file. A release replaces it with a url and a
        // checksum of the xcframework of the same libpag version.
        .binaryTarget(name: "libpag", path: "libpag.xcframework"),
        .target(
            name: "PAGXSwiftUI",
            dependencies: ["libpag"]
        ),
        .testTarget(
            name: "PAGXSwiftUITests",
            dependencies: ["PAGXSwiftUI"]
        ),
    ]
)
