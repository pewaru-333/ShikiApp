package org.application.shikiapp.shared.events

import org.application.shikiapp.shared.models.ui.AudioTrack
import org.application.shikiapp.shared.models.ui.PlaylistResult

sealed interface PlayerEvent {
    data object Play : PlayerEvent
    data object Pause : PlayerEvent
    data object Ended : PlayerEvent
    data object Error : PlayerEvent

    data class SelectEpisode(val number: Int) : PlayerEvent

    data class ChangeQuality(val quality: Int) : PlayerEvent

    sealed interface Command {
        data class LoadVideo(val playlist: PlaylistResult, val audioTrack: AudioTrack?) : Command
        data class LoadQuality(val playlist: PlaylistResult) : Command
    }
}