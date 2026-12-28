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
import UIKit

/// The content of one slot, kept by name so that a slot is not rebuilt on every update.
struct PAGXSlotContent {
    let name: String
    let content: AnyView
}

/// Displays one PAGX island: a .pag asset, its first-frame image and the content placed in its
/// slots. The island scales by the width it is given; a scroll island scrolls inside the
/// component with the scroll container of the UIKit view.
public struct PAGXView: View {
    private let spec: PAGXSpec
    private let values: [PAGXAnyValue]
    private let onHotspot: (String) -> Void
    private let hotspotLabels: [String: String]
    private let scrollOffset: Binding<CGFloat>?
    private let onFirstFrame: () -> Void
    private let onError: (Int, String) -> Void
    private let slots: [PAGXSlotContent]
    private let playback: PAGXPlaybackState?
    private let autoPlayEnabled: Bool

    /// - Parameters:
    ///   - spec everything the island needs, see `PAGXSpec`
    ///   - values the ViewModel values to write; only the values that changed are written to the
    ///     render thread
    ///   - onHotspot called on the UI thread when a hotspot is clicked
    ///   - hotspotLabels accessibility labels that override the ones the asset declares
    ///   - scrollOffset scroll offset of a scroll island, in points
    ///   - onFirstFrame called when the first frame has been drawn and the fallback image is hidden
    ///   - onError called when the island cannot be displayed or a required font is missing
    public init(_ spec: PAGXSpec,
                values: [PAGXAnyValue] = [],
                onHotspot: @escaping (String) -> Void = { _ in },
                hotspotLabels: [String: String] = [:],
                scrollOffset: Binding<CGFloat>? = nil,
                onFirstFrame: @escaping () -> Void = {},
                onError: @escaping (Int, String) -> Void = { _, _ in }) {
        self.spec = spec
        self.values = values
        self.onHotspot = onHotspot
        self.hotspotLabels = hotspotLabels
        self.scrollOffset = scrollOffset
        self.onFirstFrame = onFirstFrame
        self.onError = onError
        self.slots = []
        self.playback = nil
        self.autoPlayEnabled = true
    }

    private init(_ base: PAGXView, slots: [PAGXSlotContent], playback: PAGXPlaybackState?,
                 autoPlay: Bool) {
        self.spec = base.spec
        self.values = base.values
        self.onHotspot = base.onHotspot
        self.hotspotLabels = base.hotspotLabels
        self.scrollOffset = base.scrollOffset
        self.onFirstFrame = base.onFirstFrame
        self.onError = base.onError
        self.slots = slots
        self.playback = playback
        self.autoPlayEnabled = autoPlay
    }

    /// Places native content in the named slot. The content is hosted in a view of the size of
    /// the slot rectangle of the island.
    public func slot<Content: View>(_ name: String, @ViewBuilder content: () -> Content) -> PAGXView {
        var slots = self.slots
        slots.removeAll { $0.name == name }
        slots.append(PAGXSlotContent(name: name, content: AnyView(content())))
        return PAGXView(self, slots: slots, playback: playback, autoPlay: autoPlayEnabled)
    }

    /// Binds the playback of the default timeline to a state held by the caller.
    public func playback(_ state: PAGXPlaybackState) -> PAGXView {
        return PAGXView(self, slots: slots, playback: state, autoPlay: autoPlayEnabled)
    }

    /// Sets whether the default timeline starts playing once the asset has loaded. The default is
    /// true. When false the island stays on its first frame until the bound `PAGXPlaybackState`
    /// plays it. The value is read when the asset finishes loading, so a change only affects the
    /// next load.
    public func autoPlay(_ enabled: Bool) -> PAGXView {
        return PAGXView(self, slots: slots, playback: playback, autoPlay: enabled)
    }

    public var body: some View {
        // SwiftUI keeps the view inside the safe area, so a scroll island needs no content insets.
        // The wrapper must not call ignoresSafeArea for that reason.
        return PAGXViewRepresentable(
            spec: spec,
            values: values,
            onHotspot: onHotspot,
            hotspotLabels: hotspotLabels,
            scrollOffset: scrollOffset,
            onFirstFrame: onFirstFrame,
            onError: onError,
            slots: slots,
            playback: playback,
            autoPlay: autoPlayEnabled
        )
    }
}

struct PAGXViewRepresentable: UIViewRepresentable {
    let spec: PAGXSpec
    let values: [PAGXAnyValue]
    let onHotspot: (String) -> Void
    let hotspotLabels: [String: String]
    let scrollOffset: Binding<CGFloat>?
    let onFirstFrame: () -> Void
    let onError: (Int, String) -> Void
    let slots: [PAGXSlotContent]
    let playback: PAGXPlaybackState?
    let autoPlay: Bool

    func makeCoordinator() -> Coordinator {
        return Coordinator()
    }

    /// The scale the island renders at. SwiftUI hosts representable views in a hierarchy that can keep
    /// contentScaleFactor at 1, so the density of the SwiftUI environment is used instead.
    private static func renderScale(_ displayScale: CGFloat) -> CGFloat {
        return displayScale > 0 ? displayScale : UIScreen.main.scale
    }

    func makeUIView(context: Context) -> PAGXUIView {
        let view = PAGXUIView()
        view.contentScaleFactor = Self.renderScale(context.environment.displayScale)
        let coordinator = context.coordinator
        // The callbacks go through the coordinator, so that a later update changes what they call
        // without assigning the properties of the view again, which would redeliver a first frame
        // or an error that has already been reported.
        view.onHotspot = { [weak coordinator] id in coordinator?.onHotspot?(id) }
        view.onFirstFrame = { [weak coordinator] in coordinator?.onFirstFrame?() }
        view.onError = { [weak coordinator] code, message in coordinator?.onError?(code, message) }
        // The callbacks are set before the spec, so that a first frame drawn while the view is
        // being created is still reported.
        coordinator.onHotspot = onHotspot
        coordinator.onFirstFrame = onFirstFrame
        coordinator.onError = onError
        view.autoPlay = autoPlay
        view.spec = spec
        coordinator.attach(view)
        return view
    }

    /// The size of a static island for a proposed width, or nil for a scroll island whose size comes
    /// from its parent.
    @available(iOS 16.0, *)
    func sizeThatFits(_ proposal: ProposedViewSize, uiView: PAGXUIView,
                      context: Context) -> CGSize? {
        return Self.fittedSize(proposal: proposal, spec: spec, currentSize: uiView.bounds.size)
    }

    /// Fits a static island to the proposed width by the aspect ratio of its design size. A scroll
    /// island has no size of its own. An unspecified width falls back to the width of the UIKit
    /// view and then to the design width.
    @available(iOS 16.0, *)
    static func fittedSize(proposal: ProposedViewSize, spec: PAGXSpec,
                           currentSize: CGSize) -> CGSize? {
        if spec.scroll == .vertical || spec.size.width <= 0 || spec.size.height <= 0 {
            return nil
        }
        let width: CGFloat
        if let proposed = proposal.width, proposed.isFinite {
            width = max(0, proposed)
        } else if currentSize.width > 0 {
            width = currentSize.width
        } else {
            width = spec.size.width
        }
        return CGSize(width: width, height: spec.size.height * width / spec.size.width)
    }

    func updateUIView(_ uiView: PAGXUIView, context: Context) {
        let coordinator = context.coordinator
        let renderScale = Self.renderScale(context.environment.displayScale)
        if uiView.contentScaleFactor != renderScale {
            uiView.contentScaleFactor = renderScale
            uiView.setNeedsLayout()
        }
        // Assigning the spec again is free while it stays equal: the view keeps the loaded scene
        // and only reloads when the spec really changes.
        uiView.autoPlay = autoPlay
        uiView.spec = spec
        coordinator.onHotspot = onHotspot
        coordinator.onFirstFrame = onFirstFrame
        coordinator.onError = onError
        coordinator.write(values, to: uiView)
        coordinator.write(hotspotLabels, to: uiView)
        coordinator.updateSlots(slots, in: uiView)
        // The theme of the environment is written on every update, so that a change of the
        // environment value reaches the view.
        uiView.theme = context.environment.pagxTheme
        coordinator.bind(playback, to: uiView)
        coordinator.writeScrollOffset(scrollOffset, to: uiView)
    }

    static func dismantleUIView(_ uiView: PAGXUIView, coordinator: Coordinator) {
        coordinator.detach()
        uiView.onHotspot = nil
        uiView.onFirstFrame = nil
        uiView.onError = nil
        uiView.onPlaybackEnd = nil
    }

    final class Coordinator: PAGXPlaybackState.Target {
        private weak var view: PAGXUIView?
        private var writtenValues: [PAGXAnyValue] = []
        private var writtenLabels: [String: String] = [:]
        private var slotHosts: [String: UIHostingController<AnyView>] = [:]
        private var scrollObserver: NSKeyValueObservation?
        private weak var observedScrollView: UIScrollView?
        private weak var playback: PAGXPlaybackState?
        var onHotspot: ((String) -> Void)?
        var onFirstFrame: (() -> Void)?
        var onError: ((Int, String) -> Void)?

        func attach(_ view: PAGXUIView) {
            self.view = view
        }

        func detach() {
            scrollObserver?.invalidate()
            scrollObserver = nil
            observedScrollView = nil
            for (name, host) in slotHosts {
                view?.setSlot(nil, forName: name)
                host.view.removeFromSuperview()
            }
            slotHosts.removeAll()
            playback?.bind(nil)
            playback = nil
            onHotspot = nil
            onFirstFrame = nil
            onError = nil
            view = nil
        }

        /// Writes the values that differ from the ones of the previous update. A field that is
        /// gone from the values restores the value declared by the asset.
        func write(_ values: [PAGXAnyValue], to view: PAGXUIView) {
            for value in values where !writtenValues.contains(where: { $0.matches(value) }) {
                apply(value, to: view)
            }
            // A field is only restored when its key left the values; a key whose value changed was
            // written by the loop above and must not be reset afterwards.
            for previous in writtenValues
            where !values.contains(where: { $0.name == previous.name && $0.type == previous.type }) {
                view.resetField(previous.name)
            }
            writtenValues = values
        }

        private func apply(_ value: PAGXAnyValue, to view: PAGXUIView) {
            guard let boxed = value.value else {
                view.resetField(value.name)
                return
            }
            switch value.type {
            case .string:
                view.setString(boxed as? String, forField: value.name)
            case .number:
                view.setNumber((boxed as? NSNumber)?.doubleValue ?? 0, forField: value.name)
            case .boolean:
                view.setBoolean((boxed as? NSNumber)?.boolValue ?? false, forField: value.name)
            case .color:
                view.setColorARGB((boxed as? NSNumber)?.uint32Value ?? 0, forField: value.name)
            case .image:
                view.setImage(boxed as? PAGXImage, forField: value.name)
            default:
                break
            }
        }

        /// Writes the labels that differ from the ones of the previous update.
        func write(_ labels: [String: String], to view: PAGXUIView) {
            for (id, label) in labels where writtenLabels[id] != label {
                view.setLabel(label, forHotspot: id)
            }
            writtenLabels = labels
        }

        /// Keeps one hosting controller per slot, so that the content of a slot is not rebuilt on
        /// every update.
        func updateSlots(_ slots: [PAGXSlotContent], in view: PAGXUIView) {
            let names = Set(slots.map { $0.name })
            for (name, host) in slotHosts where !names.contains(name) {
                view.setSlot(nil, forName: name)
                host.view.removeFromSuperview()
                slotHosts.removeValue(forKey: name)
            }
            for slot in slots {
                if let host = slotHosts[slot.name] {
                    host.rootView = slot.content
                } else {
                    let host = UIHostingController(rootView: slot.content)
                    host.view.backgroundColor = .clear
                    slotHosts[slot.name] = host
                    view.setSlot(host.view, forName: slot.name)
                }
            }
        }

        func bind(_ playback: PAGXPlaybackState?, to view: PAGXUIView) {
            guard playback !== self.playback else {
                return
            }
            self.playback?.bind(nil)
            self.playback = playback
            playback?.bind(self)
            view.onPlaybackEnd = { [weak playback] in
                playback?.notifyPlaybackEnd()
            }
        }

        /// Moves the scroll container of a scroll island to the offset of the binding, and keeps
        /// the binding in step with the container.
        func writeScrollOffset(_ offset: Binding<CGFloat>?, to view: PAGXUIView) {
            guard let binding = offset, let scrollView = view.scrollView else {
                return
            }
            if abs(scrollView.contentOffset.y - binding.wrappedValue) > 0.5 {
                scrollView.setContentOffset(
                    CGPoint(x: scrollView.contentOffset.x, y: binding.wrappedValue), animated: false)
            }
            if observedScrollView === scrollView {
                return
            }
            scrollObserver?.invalidate()
            observedScrollView = scrollView
            scrollObserver = scrollView.observe(\.contentOffset, options: [.new]) { scrollView, _ in
                let current = scrollView.contentOffset.y
                if abs(binding.wrappedValue - current) > 0.5 {
                    binding.wrappedValue = current
                }
            }
        }

        // MARK: PAGXPlaybackState.Target

        func play() {
            view?.play()
        }

        func pause() {
            view?.pause()
        }

        func seek(_ progress: Double) {
            view?.progress = progress
        }

        func currentProgress() -> Double {
            return view?.progress ?? 0
        }

        var repeatCount: Int {
            get { return view?.repeatCount ?? 0 }
            set { view?.repeatCount = newValue }
        }
    }
}
