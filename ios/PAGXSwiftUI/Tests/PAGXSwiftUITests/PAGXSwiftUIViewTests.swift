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
// once.pag moves a square along one row from x 20 to x 315 in 30 frames at 60 frames per second.
private let OnceWidth: CGFloat = 375
private let OnceHeight: CGFloat = 200
private let OnceDuration: TimeInterval = 0.5
private let MoverStartX = 20
private let MoverEndX = 315
private let MoverRowY = 100
private let Mover: UInt32 = 0xFFFF3B30
private let White: UInt32 = 0xFFFFFFFF
// values.pag paints red, green and blue squares along its top row and a square filled with a blue
// image pattern below the red one, each 40 by 40.
private let ValuesSize: CGFloat = 160
private let Blue: UInt32 = 0xFF0000FF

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

/// Holds the width the hosting view proposes, so a test can change the width of an island.
private final class WidthModel: ObservableObject {
    @Published var width: CGFloat

    init(width: CGFloat) {
        self.width = width
    }
}

/// Hosts a static island with the maximum width of the container, the way a page places a
/// non-scrolling island.
private struct SizedHost: View {
    @ObservedObject var model: WidthModel
    let spec: PAGXSpec
    let onFirstFrame: () -> Void
    let onError: (Int, String) -> Void

    var body: some View {
        VStack(spacing: 0) {
            PAGXView(spec, onFirstFrame: onFirstFrame, onError: onError)
                .frame(maxWidth: .infinity)
            Color.clear.frame(height: 10)
        }
        .frame(width: model.width, height: 500, alignment: .top)
    }
}

final class PAGXSwiftUIViewTests: XCTestCase {
    private var window: UIWindow!
    private var hostController: UIHostingController<BrandHost>!
    private var hostedControllers: [UIViewController] = []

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
        for controller in hostedControllers {
            controller.willMove(toParent: nil)
            controller.view.removeFromSuperview()
            controller.removeFromParent()
        }
        hostedControllers.removeAll()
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

    /// A static island reports the aspect ratio of its design size for the proposed width, and a
    /// scroll island reports no intrinsic height.
    @available(iOS 16.0, *)
    func testSizeThatFitsProposalWidths() {
        let spec = Self.themeSpec()
        let cases: [(CGFloat, CGFloat)] = [(0, 0), (90, 30), (180, 60), (360, 120), (540, 180)]
        for (width, height) in cases {
            let fitted = PAGXViewRepresentable.fittedSize(
                proposal: ProposedViewSize(width: width, height: nil),
                spec: spec, currentSize: .zero)
            XCTAssertEqual(fitted?.width ?? -1, width, accuracy: 0.001,
                           "Unexpected width for a proposal of \(width).")
            XCTAssertEqual(fitted?.height ?? -1, height, accuracy: 0.001,
                           "Unexpected height for a proposal of \(width).")
        }
        // An unspecified width falls back to the width of the UIKit view, then to the design size.
        let unspecifiedWithView = PAGXViewRepresentable.fittedSize(
            proposal: .unspecified, spec: spec, currentSize: CGSize(width: 270, height: 0))
        XCTAssertEqual(unspecifiedWithView?.width ?? -1, 270, accuracy: 0.001)
        XCTAssertEqual(unspecifiedWithView?.height ?? -1, 90, accuracy: 0.001)
        let unspecifiedWithoutView = PAGXViewRepresentable.fittedSize(
            proposal: .unspecified, spec: spec, currentSize: .zero)
        XCTAssertEqual(unspecifiedWithoutView?.width ?? -1, ThemeWidth, accuracy: 0.001)
        XCTAssertEqual(unspecifiedWithoutView?.height ?? -1, ThemeHeight, accuracy: 0.001)
        let scroll = PAGXViewRepresentable.fittedSize(
            proposal: ProposedViewSize(width: 300, height: 200), spec: Self.scrollSpec(),
            currentSize: .zero)
        XCTAssertNil(scroll, "A scroll island reported an intrinsic height.")
    }

    /// A static island placed with only a maximum width takes its height from the design aspect
    /// ratio, and the height follows when the width changes without loading the asset again.
    @available(iOS 16.0, *)
    func testStaticIslandHeightFollowsWidth() {
        let model = WidthModel(width: 300)
        var firstFrames = 0
        var errors: [String] = []
        let root = SizedHost(model: model, spec: Self.themeSpec(),
                             onFirstFrame: { firstFrames += 1 },
                             onError: { code, message in
                                 errors.append(String(code) + ":" + message)
                             })
        let controller = hostInWindow(root, frame: CGRect(x: 0, y: 0, width: 500, height: 500))
        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        XCTAssertNotNil(awaitIslandSize(CGSize(width: 300, height: 100), in: controller.view),
                        "The static island did not take the height of its width ratio.")
        model.width = 450
        XCTAssertNotNil(awaitIslandSize(CGSize(width: 450, height: 150), in: controller.view),
                        "The static island did not follow the new width.")
        XCTAssertEqual(1, firstFrames, "Changing the width reloaded the asset.")
    }

    /// A scroll island is sized by its parent and does not ask for its own height.
    @available(iOS 16.0, *)
    func testScrollIslandSizeComesFromParent() {
        var firstFrames = 0
        var errors: [String] = []
        let root = PAGXView(Self.scrollSpec(),
                            onFirstFrame: { firstFrames += 1 },
                            onError: { code, message in
                                errors.append(String(code) + ":" + message)
                            })
            .frame(width: 300, height: 200)
        let controller = hostInWindow(root, frame: CGRect(x: 0, y: 0, width: 500, height: 500))
        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        XCTAssertNotNil(awaitIslandSize(CGSize(width: 300, height: 200), in: controller.view),
                        "The scroll island did not take the size of its parent.")
    }

    /// With autoplay turned off the island stays on its first frame and the playback state reports
    /// that it is not playing; playing the state then runs the timeline once to its end.
    func testAutoPlayOff() {
        var firstFrames = 0
        var ended = 0
        var errors: [String] = []
        let state = PAGXPlaybackState(onPlaybackEnd: { ended += 1 })
        let root = PAGXView(Self.onceSpec(),
                            onFirstFrame: { firstFrames += 1 },
                            onError: { code, message in
                                errors.append(String(code) + ":" + message)
                            })
            .playback(state)
            .autoPlay(false)
            .frame(width: OnceWidth, height: OnceHeight)
        let controller = hostInWindow(root, frame: CGRect(x: 0, y: 0, width: OnceWidth, height: OnceHeight))
        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        guard let island = Self.findIsland(in: controller.view) else {
            return XCTFail("The hosted view has no island.")
        }

        // Without autoplay the island stays on its first frame for longer than the timeline.
        RunLoop.current.run(until: Date(timeIntervalSinceNow: OnceDuration * 2))
        XCTAssertFalse(state.isPlaying, "The state reports playing without play().")
        XCTAssertEqual(0, ended, "The end was reported without playing.")
        XCTAssertEqual(moverColor(in: island, atDesignX: MoverStartX + 1), Mover,
                       "The square left its first frame.")
        XCTAssertEqual(moverColor(in: island, atDesignX: MoverEndX + 1), White,
                       "The square reached its last frame.")

        // Playing the state then follows the usual playback and stops on the last frame.
        state.play()
        XCTAssertTrue(state.isPlaying, "The state does not report playing after play().")
        let deadline = Date(timeIntervalSinceNow: AwaitTimeout)
        while ended == 0 && Date() < deadline {
            RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.05))
        }
        XCTAssertEqual(1, ended, "The end was not reported once.")
        XCTAssertFalse(state.isPlaying, "The state still reports playing after the end.")
        XCTAssertEqual(moverColor(in: island, atDesignX: MoverEndX + 1), Mover,
                       "The square is not on its last frame.")
        XCTAssertEqual(moverColor(in: island, atDesignX: MoverStartX + 1), White,
                       "The square left a trace on its first frame.")
    }

    /// The clock of the default timeline starts at the first frame: a slow first draw does not
    /// push the timeline past its opening, and the first frame shows progress 0.
    func testTimelineStartsAtFirstFrame() {
        var firstFrames = 0
        var errors: [String] = []
        let root = PAGXView(Self.onceSpec(),
                            onFirstFrame: { firstFrames += 1 },
                            onError: { code, message in
                                errors.append(String(code) + ":" + message)
                            })
            .frame(width: OnceWidth, height: OnceHeight)
        PAGXUIView.testFirstFrameDelay = 0.3
        defer { PAGXUIView.testFirstFrameDelay = 0 }
        let controller = hostInWindow(root, frame: CGRect(x: 0, y: 0, width: OnceWidth, height: OnceHeight))
        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        guard let island = Self.findIsland(in: controller.view) else {
            return XCTFail("The hosted view has no island.")
        }
        XCTAssertEqual(island.testFirstFrameProgress, 0.0, accuracy: 0.0,
                       "The first frame is past the start of the timeline.")
        // The first advance after the first frame is one frame interval, not the time the slow
        // first draw took.
        var first = -1.0
        let deadline = Date(timeIntervalSinceNow: AwaitTimeout)
        while first < 0 && Date() < deadline {
            first = island.testFirstAdvanceProgress
            RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.01))
        }
        XCTAssertGreaterThan(first, 0.0, "The timeline never advanced after the first frame.")
        XCTAssertLessThan(first, 0.1, "The timeline skipped the opening after the first frame.")
    }

    /// The default timeline follows the real time between display link ticks rather than the frame
    /// duration the link reports, because a ProMotion display can report the duration of a faster
    /// refresh rate than the one the link actually ticks at. The reported duration is shrunk here,
    /// so a clock built on it would take many times the length of the timeline to reach the end.
    func testTimelineFollowsTimeBetweenTicks() {
        var firstFrames = 0
        var endedAt: Date?
        var errors: [String] = []
        let state = PAGXPlaybackState(onPlaybackEnd: { endedAt = Date() })
        let root = PAGXView(Self.onceSpec(),
                            onFirstFrame: { firstFrames += 1 },
                            onError: { code, message in
                                errors.append(String(code) + ":" + message)
                            })
            .playback(state)
            .frame(width: OnceWidth, height: OnceHeight)
        Self.setDisplayLinkDuration(OnceDuration / 300)
        defer { Self.setDisplayLinkDuration(0) }
        _ = hostInWindow(root, frame: CGRect(x: 0, y: 0, width: OnceWidth, height: OnceHeight))
        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        let startedAt = Date()
        let deadline = Date(timeIntervalSinceNow: OnceDuration * 8)
        while endedAt == nil && Date() < deadline {
            RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.01))
        }
        guard let ended = endedAt else {
            return XCTFail("The timeline did not reach its end in real time.")
        }
        XCTAssertLessThan(ended.timeIntervalSince(startedAt), OnceDuration * 3,
                          "The timeline ran slower than real time.")
    }

    /// A snapshot of an asset that fills a shape with an image pattern renders in a test bundle
    /// without a host app, where the simulator GPU cannot read the render target while drawing.
    func testSnapshotWithImagePattern() {
        var firstFrames = 0
        var errors: [String] = []
        let root = PAGXView(Self.valuesSpec(),
                            onFirstFrame: { firstFrames += 1 },
                            onError: { code, message in
                                errors.append(String(code) + ":" + message)
                            })
            .frame(width: ValuesSize, height: ValuesSize)
        let controller = hostInWindow(root, frame: CGRect(x: 0, y: 0, width: ValuesSize, height: ValuesSize))
        awaitFirstFrame(firstFrames: { firstFrames }, errorText: { errors.joined(separator: ",") })
        guard let island = Self.findIsland(in: controller.view) else {
            return XCTFail("The hosted view has no island.")
        }
        let snapshot = island.snapshotFull(false)
        guard let width = snapshot.cgImage?.width, let pixels = Self.rgba(from: snapshot) else {
            return XCTFail("The snapshot has no pixels.")
        }
        let scale = Int((CGFloat(width) / ValuesSize).rounded())
        XCTAssertEqual(Self.color(of: pixels, x: 20 * scale, y: 20 * scale, width: width), Red,
                       "The color square is wrong.")
        XCTAssertEqual(Self.color(of: pixels, x: 60 * scale, y: 20 * scale, width: width), Green,
                       "The alpha square is wrong.")
        XCTAssertEqual(Self.color(of: pixels, x: 100 * scale, y: 20 * scale, width: width), Blue,
                       "The visible square is wrong.")
        XCTAssertEqual(Self.color(of: pixels, x: 20 * scale, y: 60 * scale, width: width), Blue,
                       "The image pattern square is wrong.")
    }

    /// The display link duration override lives on the render target, which the framework does not
    /// export, so it is reached through the Objective-C runtime.
    private static func setDisplayLinkDuration(_ duration: TimeInterval) {
        typealias Setter = @convention(c) (AnyClass, Selector, TimeInterval) -> Void
        let selector = NSSelectorFromString("testSetDisplayLinkDuration:")
        guard let targetClass = NSClassFromString("PAGXRenderTarget"),
              let method = class_getClassMethod(targetClass, selector) else {
            return XCTFail("The render target has no display link duration override.")
        }
        unsafeBitCast(method_getImplementation(method), to: Setter.self)(targetClass, selector, duration)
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

    private static func valuesSpec() -> PAGXSpec {
        let bundle = Bundle(path: repositoryPath("resources/pagx/pagxview"))
        XCTAssertNotNil(bundle)
        let slice = PAGXFallbackSlice(resource: "values.png",
                                      rect: CGRect(x: 0, y: 0, width: ValuesSize, height: ValuesSize))
        return PAGXSpec(asset: "values.pag",
                        subdirectory: nil,
                        bundle: bundle,
                        fallback: [slice],
                        size: CGSize(width: ValuesSize, height: ValuesSize),
                        scroll: .disabled,
                        requires: [],
                        hotspots: [],
                        slots: [],
                        themeFields: [:])
    }

    private static func onceSpec() -> PAGXSpec {
        let bundle = Bundle(path: repositoryPath("resources/pagx/pagxview"))
        XCTAssertNotNil(bundle)
        let slice = PAGXFallbackSlice(resource: "once.png",
                                      rect: CGRect(x: 0, y: 0, width: OnceWidth, height: OnceHeight))
        return PAGXSpec(asset: "once.pag",
                        subdirectory: nil,
                        bundle: bundle,
                        fallback: [slice],
                        size: CGSize(width: OnceWidth, height: OnceHeight),
                        scroll: .disabled,
                        requires: [],
                        hotspots: [],
                        slots: [],
                        themeFields: [:])
    }

    private static func scrollSpec() -> PAGXSpec {
        let bundle = Bundle(path: repositoryPath("resources/pagx/pagxview"))
        XCTAssertNotNil(bundle)
        let slice = PAGXFallbackSlice(resource: "scroll.png",
                                      rect: CGRect(x: 0, y: 0, width: 375, height: 1800))
        return PAGXSpec(asset: "scroll.pag",
                        subdirectory: nil,
                        bundle: bundle,
                        fallback: [slice],
                        size: CGSize(width: 375, height: 1800),
                        scroll: .vertical,
                        requires: [],
                        hotspots: [],
                        slots: [],
                        themeFields: [:])
    }

    // MARK: - Probes

    /// Waits until the island shows the expected color in the area the brand field paints. Reading
    /// the surface right after a draw can still return the previous frame, so the probe keeps
    /// polling until the pixels match.
    @discardableResult
    private func hostInWindow<Content: View>(_ rootView: Content,
                                             frame: CGRect) -> UIHostingController<Content> {
        let controller = UIHostingController(rootView: rootView)
        controller.view.frame = frame
        guard let parent = window.rootViewController else {
            XCTFail("The window has no root view controller.")
            return controller
        }
        parent.addChild(controller)
        parent.view.addSubview(controller.view)
        controller.didMove(toParent: parent)
        controller.view.layoutIfNeeded()
        hostedControllers.append(controller)
        return controller
    }

    private func awaitIslandSize(_ expected: CGSize, in view: UIView) -> PAGXUIView? {
        let deadline = Date(timeIntervalSinceNow: AwaitTimeout)
        var last = CGSize.zero
        while Date() < deadline {
            if let island = Self.findIsland(in: view) {
                last = island.bounds.size
                if abs(last.width - expected.width) <= 1 && abs(last.height - expected.height) <= 1 {
                    return island
                }
            }
            RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.05))
        }
        XCTFail("The island is \(last.width)x\(last.height) instead of " +
                "\(expected.width)x\(expected.height).")
        return nil
    }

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

    /// The color on the row the square of once.pag moves along, at a design x, read from an
    /// offscreen snapshot of the current frame.
    private func moverColor(in island: PAGXUIView, atDesignX x: Int) -> UInt32 {
        let snapshot = island.snapshotFull(false)
        guard let pixels = Self.rgba(from: snapshot), let width = snapshot.cgImage?.width else {
            return 0
        }
        let scale = CGFloat(width) / OnceWidth
        let row = Int(CGFloat(MoverRowY) * scale)
        let column = Int(CGFloat(x) * scale)
        let index = (row * width + column) * 4
        guard index + 3 < pixels.count else {
            return 0
        }
        return (UInt32(pixels[index + 3]) << 24) | (UInt32(pixels[index]) << 16) |
            (UInt32(pixels[index + 1]) << 8) | UInt32(pixels[index + 2])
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
        // A bitmap context stores its top row first, so drawing the image unflipped already gives a
        // top-left origin.
        context.draw(cgImage, in: CGRect(x: 0, y: 0, width: width, height: height))
        return bytes
    }

    private static func color(of pixels: [UInt8], at point: Int, width: Int) -> UInt32 {
        return color(of: pixels, x: point, y: point, width: width)
    }

    private static func color(of pixels: [UInt8], x: Int, y: Int, width: Int) -> UInt32 {
        let index = (y * width + x) * 4
        guard index + 3 < pixels.count else {
            return 0
        }
        return (UInt32(pixels[index + 3]) << 24) | (UInt32(pixels[index]) << 16) |
            (UInt32(pixels[index + 1]) << 8) | UInt32(pixels[index + 2])
    }
}
