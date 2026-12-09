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

import Combine
import libpag

/// Playback of the default timeline of one island, held by the caller instead of the view. The
/// component binds the state to the island it displays and writes every change to the render
/// thread.
public final class PAGXPlaybackState: ObservableObject {
    /// The island a bound state drives. Implemented by the component, so that the state does not
    /// depend on the view that happens to display the island.
    protocol Target: AnyObject {
        func play()
        func pause()
        func seek(_ progress: Double)
        func currentProgress() -> Double
        var repeatCount: Int { get set }
    }

    private weak var target: Target?

    /// Whether the default timeline is playing. Reading it republishes to the caller.
    @Published public private(set) var isPlaying: Bool = false

    private let onPlaybackEnd: () -> Void

    /// Progress of the default timeline, from 0 to 1. It is read on demand and is not observed,
    /// because observing it would republish to the caller on every frame.
    public var progress: Double {
        return target?.currentProgress() ?? 0
    }

    /// Zero follows the loop setting of the asset; a positive value overrides it.
    public var repeatCount: Int = 0 {
        didSet {
            target?.repeatCount = repeatCount
        }
    }

    public init(onPlaybackEnd: @escaping () -> Void = {}) {
        self.onPlaybackEnd = onPlaybackEnd
    }

    /// Plays the default timeline.
    public func play() {
        isPlaying = true
        target?.play()
    }

    /// Pauses the default timeline.
    public func pause() {
        isPlaying = false
        target?.pause()
    }

    /// Moves the default timeline to the given progress, from 0 to 1.
    public func seek(_ progress: Double) {
        target?.seek(progress)
    }

    func bind(_ target: Target?) {
        self.target = target
        target?.repeatCount = repeatCount
    }

    func notifyPlaybackEnd() {
        isPlaying = false
        onPlaybackEnd()
    }
}
