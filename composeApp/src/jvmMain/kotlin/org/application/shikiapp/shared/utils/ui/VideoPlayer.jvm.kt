package org.application.shikiapp.shared.utils.ui

import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.input.pointer.PointerIcon
import androidx.compose.ui.layout.onSizeChanged
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.SharedFlow
import org.application.shikiapp.shared.events.PlayerEvent
import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.player.DesktopPlayer
import org.application.shikiapp.shared.utils.player.ui.VideoFrameElement
import org.jetbrains.skia.Image
import java.awt.Point
import java.awt.Toolkit
import java.awt.image.BufferedImage

actual class VideoPlayerController(internal val windowManager: WindowManager) : VideoPlayer() {
    private val player = DesktopPlayer()
    internal val frames: SharedFlow<Unit>
        field = MutableSharedFlow<Unit>(
            extraBufferCapacity = 1,
            onBufferOverflow = BufferOverflow.DROP_OLDEST
        )

    actual override val feature = object : VideoPlayerFeature {
        override val isTV = false
        override val pictureInPicture = null
        override val showPlayPause = false
        override val doubleTapToSeek = false
        override val visibilityDelay = 3000L
        override val pointerIcon = PointerIcon(
            Toolkit.getDefaultToolkit().createCustomCursor(
                BufferedImage(1, 1, BufferedImage.TYPE_INT_ARGB), Point(0, 0), BLANK
            )
        )
    }

    actual override fun create() = player.create(Listener())
    actual override fun release() = player.close()
    actual override fun onEpisodeChange() = player.stopEpisode()

    actual override fun onLoadVideo(url: String) {
        if (player.isActive) player.load(url)
        else onEvent(PlayerEvent.Error)
    }

    actual override fun onPlay() = player.play()
    actual override fun onPause() = player.pause()

    actual override fun onSetVolume(volume: Float) {
        updateVolume(volume)
        player.volume(volume)
    }

    actual override fun onSetSpeed(speed: Float) = player.speed(speed)

    actual override fun onSeek(millis: Float) = player.seek(millis)
    actual override fun onLoadAudioTrack(index: Int) = player.audio(index)
    actual override fun onLoadSubtitleTrack(index: Int) = player.subtitle(index)

    internal fun <R> withImage(block: (Image?) -> R) = player.withImage(block)

    internal fun resize(width: Int, height: Int) = player.resize(width, height)
    internal fun zoom(value: Boolean) = player.zoom(value)

    internal fun toggleFullscreen() = windowManager.toggleFullscreen()

    private inner class Listener : DesktopPlayer.Listener {
        override fun options() = DesktopPlayer.Options(
            state.headers,
            state.subtitles,
            state.selectedSubtitlesTrack,
            state.audioTrack,
            playWhenReady,
            streamFormat,
            state.currentTime,
            state.volume,
            state.speed,
            state.isZoomed
        )

        override fun onState(value: DesktopPlayer.State) {
            state.isPlaying = value.playing()
            state.isLoading = value.loading()
            state.isVideoEnded = value.ended()
            state.currentTime = value.position()
            updateBuffer(value.buffered())

            val speed = value.speed()
            if (speed > 0f && speed != state.speed) {
                updateSpeed(speed)
            }

            if (value.duration() > 0f || !value.loading()) {
                state.totalTime = value.duration()
            }
            if (value.height() > 0) {
                state.currentQuality = value.height()
            }
        }

        override fun onSubtitle(name: String?) {
            state.selectedSubtitlesTrack = name
        }

        override fun onSubtitlesEmpty() {
            state.subtitles = emptyList()
            state.selectedSubtitlesTrack = null

            controls.hideSubtitles()
        }

        override fun onEvent(event: PlayerEvent) {
            if (event == PlayerEvent.Error && player.isActive) {
                playNext()
                return
            }

            this@VideoPlayerController.onEvent(event)
        }

        override fun onFrame() {
            frames.tryEmit(Unit)
        }
    }
}

@Composable
actual fun rememberVideoPlayerController(onEvent: (PlayerEvent) -> Unit): VideoPlayerController {
    val windowManager = LocalWindowManager.current
    val currentEvent by rememberUpdatedState(onEvent)

    return remember(windowManager) {
        VideoPlayerController(windowManager).apply {
            eventListener = { currentEvent(it) }
        }
    }
}

@Composable
actual fun VideoPlayer(controller: VideoPlayerController, modifier: Modifier) {
    LaunchedEffect(controller, controller.state.isZoomed) {
        controller.zoom(controller.state.isZoomed)
    }

    DisposableEffect(controller) {
        onDispose { controller.windowManager.exitFullscreen() }
    }

    Spacer(
        modifier = modifier
            .fillMaxSize()
            .onSizeChanged { controller.resize(it.width, it.height) }
            .clipToBounds()
            .then(VideoFrameElement(controller))
    )
}