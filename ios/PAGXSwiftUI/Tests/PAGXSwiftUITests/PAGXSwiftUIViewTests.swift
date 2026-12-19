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

import SwiftUI
import UIKit
import XCTest

@testable import PAGXSwiftUI

private let ThemeWidth: CGFloat = 180
private let ThemeHeight: CGFloat = 60
// The center of the region the brand field paints.
private let BrandProbe = 30
private let Green: UInt32 = 0xFF00FF00
private let Red: UInt32 = 0xFFFF0000
private let AwaitTimeout: TimeInterval = 10

/// Holds the value the test writes into the component, so that changing it recomposes the view.
private final class BrandModel: ObservableObject {
    @Published var brand: UInt32 = Green
}

/// Reads the model on every composition pass, the way generated code reads its state.
private struct BrandHost: View {
    @ObservedObject var model: BrandModel
    let spec: PAGXSpec
    let onFirstFrame: () -> Void
    let onError: (Int, String) -> Void

    var body: some View {
        PAGXView(spec, values: [.value(.color("themeBrand"), model.brand)],
                 onFirstFrame: onFirstFrame, onError: onError)
            .frame(width: ThemeWidth, height: ThemeHeight)
    }
}

final class PAGXSwiftUIViewTests: XCTestCase {
    private var window: UIWindow!
    private var hostController: UIHostingController<BrandHost>!

    override func setUp() {
        super.setUp()
        continueAfterFailure = false
        XCTAssertTrue(PAGXFonts.register(
            path: Self.repositoryPath("resources/font/NotoSansSC-Regular.otf"),
            ttcIndex: 0, family: "Noto Sans CJK SC", style: "Regular"))
        window = UIWindow(frame: CGRect(x: 0, y: 0, width: ThemeWidth, height: ThemeHeight))
        window.rootViewController = UIViewController()
        window.makeKeyAndVisible()
    }

    override func tearDown() {
        hostController?.willMove(toParent: nil)
        hostController?.view.removeFromSuperview()
        hostController?.removeFromParent()
        hostController = nil
        window.isHidden = true
        window = nil
        super.tearDown()
    }

    /// Changing a value recomposes the component without loading the asset again.
    func testComposeRecompose() {
        let model = BrandModel()
        var firstFrames = 0
        var errors: [String] = []
        hostController = UIHostingController(
            rootView: BrandHost(model: model,
                                spec: Self.themeSpec(),
                                onFirstFrame: { firstFrames += 1 },
                                onError: { code, message in
                                    errors.append(String(code) + ":" + message)
                                }))
        hostController.view.frame = CGRect(x: 0, y: 0, width: ThemeWidth, height: ThemeHeight)
        guard let parent = window.rootViewController else {
            return XCTFail("The window has no root view controller.")
        }
        parent.addChild(hostController)
        parent.view.addSubview(hostController.view)
        hostController.didMove(toParent: parent)
        hostController.view.layoutIfNeeded()

        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        awaitBrand(Green, firstFrames: firstFrames, errorText: errors.joined(separator: ","))
        model.brand = Red
        // The published change reaches the component through the next update of the hosting
        // controller, which the run loop performs while the probe polls.
        awaitBrand(Red, firstFrames: firstFrames, errorText: errors.joined(separator: ","))
        XCTAssertEqual(1, firstFrames, "Changing a value reloaded the asset.")
    }

    /// The island renders at the screen density even though SwiftUI hosts representable views in a
    /// hierarchy that can keep contentScaleFactor at 1.
    func testRendersAtScreenDensity() {
        let screenScale = UIScreen.main.scale
        var firstFrames = 0
        var errors: [String] = []
        hostController = UIHostingController(
            rootView: BrandHost(model: BrandModel(),
                                spec: Self.themeSpec(),
                                onFirstFrame: { firstFrames += 1 },
                                onError: { code, message in
                                    errors.append(String(code) + ":" + message)
                                }))
        hostController.view.frame = CGRect(x: 0, y: 0, width: ThemeWidth, height: ThemeHeight)
        guard let parent = window.rootViewController else {
            return XCTFail("The window has no root view controller.")
        }
        parent.addChild(hostController)
        parent.view.addSubview(hostController.view)
        hostController.didMove(toParent: parent)
        hostController.view.layoutIfNeeded()

        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        guard let island = findIsland() else {
            return XCTFail("The hosted view has no island.")
        }
        let snapshot = island.snapshotFull(false)
        XCTAssertEqual(snapshot.scale, screenScale, accuracy: 0.001)
        XCTAssertEqual(snapshot.cgImage?.width, Int(ThemeWidth * screenScale))
        XCTAssertEqual(snapshot.cgImage?.height, Int(ThemeHeight * screenScale))
    }

    // MARK: - Samples

    /// The repository root, derived from the path of this file.
    private static func repositoryPath(_ relative: String) -> String {
        return URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .appendingPathComponent(relative).path
    }

    private static func themeSpec() -> PAGXSpec {
        let bundle = Bundle(path: repositoryPath("resources/pagx/pagxview"))
        XCTAssertNotNil(bundle)
        let slice = PAGXFallbackSlice(resource: "theme.png",
                                      rect: CGRect(x: 0, y: 0, width: ThemeWidth, height: ThemeHeight))
        return PAGXSpec(asset: "theme.pag",
                        subdirectory: nil,
                        bundle: bundle,
                        fallback: [slice],
                        size: CGSize(width: ThemeWidth, height: ThemeHeight),
                        scroll: .disabled,
                        requires: [],
                        hotspots: [],
                        slots: [],
                        themeFields: [:])
    }

    // MARK: - Probes

    /// Waits until the island shows the expected color in the area the brand field paints. Reading
    /// the surface right after a draw can still return the previous frame, so the probe keeps
    /// polling until the pixels match.
    /// Waits until the island has drawn its first frame into the window. The offscreen snapshot
    /// used by the pixel probe renders on demand, so it can succeed before the window surface has
    /// been drawn.
    private func awaitFirstFrame(firstFrames: () -> Int, errorText: () -> String) {
        let deadline = Date(timeIntervalSinceNow: AwaitTimeout)
        while Date() < deadline {
            if firstFrames() > 0 {
                return
            }
            RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.05))
        }
        XCTFail("The island never drew its first frame. errors: " + errorText() + ".")
    }

    private func awaitBrand(_ expected: UInt32, firstFrames: Int, errorText: String) {
        let deadline = Date(timeIntervalSinceNow: AwaitTimeout)
        var last = UInt32(0)
        var sawIsland = false
        while Date() < deadline {
            if let island = findIsland() {
                sawIsland = true
                if let pixels = Self.rgba(from: island.snapshotFull(false)) {
                    last = Self.color(of: pixels, at: BrandProbe, width: Int(ThemeWidth))
                    if last == expected {
                        return
                    }
                }
            }
            RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.05))
        }
        let expectedText = String(expected, radix: 16)
        let lastText = String(last, radix: 16)
        let framesText = String(firstFrames)
        let foundText = sawIsland ? "yes" : "no"
        XCTFail("Timed out waiting for the brand color " + expectedText + ": the last one was " +
                lastText + "; island found: " + foundText + "; first frames: " + framesText +
                "; errors: " + errorText + ".")
    }

    private func findIsland() -> PAGXUIView? {
        return Self.findIsland(in: hostController.view)
    }

    private static func findIsland(in view: UIView) -> PAGXUIView? {
        if let island = view as? PAGXUIView {
            return island
        }
        for subview in view.subviews {
            if let found = findIsland(in: subview) {
                return found
            }
        }
        return nil
    }

    /// Reads the pixels of an image as RGBA bytes in a top-left origin.
    private static func rgba(from image: UIImage) -> [UInt8]? {
        guard let cgImage = image.cgImage else {
            return nil
        }
        let width = cgImage.width
        let height = cgImage.height
        var bytes = [UInt8](repeating: 0, count: width * height * 4)
        guard let context = CGContext(data: &bytes,
                                      width: width,
                                      height: height,
                                      bitsPerComponent: 8,
                                      bytesPerRow: width * 4,
                                      space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else {
            return nil
        }
        context.translateBy(x: 0, y: CGFloat(height))
        context.scaleBy(x: 1, y: -1)
        context.draw(cgImage, in: CGRect(x: 0, y: 0, width: width, height: height))
        return bytes
    }

    private static func color(of pixels: [UInt8], at point: Int, width: Int) -> UInt32 {
        let index = (point * width + point) * 4
        guard index + 3 < pixels.count else {
            return 0
        }
        return (UInt32(pixels[index + 3]) << 24) | (UInt32(pixels[index]) << 16) |
            (UInt32(pixels[index + 1]) << 8) | UInt32(pixels[index + 2])
    }
}
