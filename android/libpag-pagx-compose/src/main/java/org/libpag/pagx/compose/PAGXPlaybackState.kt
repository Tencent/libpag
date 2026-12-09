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

import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue

/**
 * Playback of the default timeline of one island, held by the caller instead of the view. The
 * component binds the state to the island it displays and writes every change to the render thread.
 */
@Stable
class PAGXPlaybackState internal constructor() {

    /**
     * The island a bound state drives. Implemented by the component so that the state does not
     * depend on the view that happens to display the island.
     */
    internal interface Target {
        fun play()
        fun pause()
        fun seek(progress: Double)
        fun currentProgress(): Double
        var repeatCount: Int
    }

    private var target: Target? = null
    private var playing by mutableStateOf(false)

    internal var onPlaybackEnd: () -> Unit = {}

    /**
     * Whether the default timeline is playing. Reading it recomposes the caller.
     */
    val isPlaying: Boolean
        get() = playing

    /**
     * Progress of the default timeline, from 0 to 1. It is read from the render thread on demand
     * and is not observed, because observing it would recompose the caller on every frame.
     */
    val progress: Double
        get() = target?.currentProgress() ?: 0.0

    /**
     * Zero follows the loop setting of the asset; a positive value overrides it.
     */
    var repeatCount: Int = 0
        set(value) {
            field = value
            target?.repeatCount = value
        }

    /**
     * Plays the default timeline.
     */
    fun play() {
        playing = true
        target?.play()
    }

    /**
     * Pauses the default timeline.
     */
    fun pause() {
        playing = false
        target?.pause()
    }

    /**
     * Moves the default timeline to the given progress, from 0 to 1.
     */
    fun seek(progress: Double) {
        target?.seek(progress)
    }

    internal fun bind(target: Target?) {
        this.target = target
        target?.repeatCount = repeatCount
    }

    internal fun notifyPlaybackEnd() {
        playing = false
        onPlaybackEnd()
    }
}

/**
 * Creates a [PAGXPlaybackState] that survives recomposition. [onPlaybackEnd] is called when a
 * non-looping default timeline reaches its end.
 */
@Composable
fun rememberPAGXPlaybackState(onPlaybackEnd: () -> Unit = {}): PAGXPlaybackState {
    val state = remember { PAGXPlaybackState() }
    val currentOnPlaybackEnd by rememberUpdatedState(onPlaybackEnd)
    SideEffect {
        state.onPlaybackEnd = { currentOnPlaybackEnd() }
    }
    return state
}
