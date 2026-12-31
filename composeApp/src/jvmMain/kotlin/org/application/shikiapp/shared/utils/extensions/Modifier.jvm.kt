package org.application.shikiapp.shared.utils.extensions

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.PointerMatcher
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.key.*
import androidx.compose.ui.input.pointer.PointerButton
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.pointerInput
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.launch
import org.application.shikiapp.shared.utils.ui.VideoPlayerController
import java.awt.Point
import java.awt.event.MouseEvent

actual fun Modifier.playerKeyEvents(controller: VideoPlayerController) = onPreviewKeyEvent { event ->
    if (controller.controls.expandedEpisodes || event.isCtrlPressed || event.isAltPressed || event.isMetaPressed) {
        return@onPreviewKeyEvent false
    }

    when (event.type) {
        KeyEventType.KeyDown -> when (event.key) {
            Key.Tab -> { controller.controls.refreshInteractionMillis(); false }

            Key.DirectionUp, Key.DirectionDown -> {
                val volume = controller.state.volume
                val delta = if (event.key == Key.DirectionUp) 0.05f else -0.05f
                val next = (volume + delta).coerceIn(0f, 1f)

                if (next != volume) {
                    controller.setVolume(next)
                    controller.controls.showVolume()
                }
                true
            }

            Key.J, Key.F, Key.Spacebar, Key.DirectionLeft, Key.DirectionRight -> true
            else -> false
        }

        KeyEventType.KeyUp -> when (event.key) {
            Key.J -> { controller.showSubtitles(); true }
            Key.F -> { controller.toggleFullscreen(); true }
            Key.Spacebar -> { controller.togglePlayPause(); true }
            Key.DirectionLeft -> { controller.seek(-10f); true }
            Key.DirectionRight -> { controller.seek(10f); true }
            Key.DirectionUp, Key.DirectionDown -> true

            else -> false
        }

        else -> false
    }
}


@OptIn(ExperimentalFoundationApi::class)
actual fun Modifier.playerMouseEvents(controller: VideoPlayerController) = pointerInput(controller) {
    coroutineScope {
        launch {
            awaitPointerEventScope {
                var lastPosition: Point? = null

                while (true) {
                    val event = awaitPointerEvent(PointerEventPass.Main)
                    if (event.type != PointerEventType.Move) continue

                    val position = (event.nativeEvent as? MouseEvent)?.locationOnScreen ?: continue
                    if (position == lastPosition) continue

                    lastPosition = position
                    controller.controls.refreshInteractionMillis()
                }
            }
        }

        detectTapGestures(PointerMatcher.mouse(PointerButton.Primary)) {
            if (!controller.controls.isSliderDragging) {
                controller.togglePlayPause()
            }
        }
    }
}

@OptIn(ExperimentalComposeUiApi::class)
actual fun Modifier.playerFocusRequest(onRequest: () -> Unit) = pointerInput(Unit) {
    awaitPointerEventScope {
        while (true) {
            val event = awaitPointerEvent(PointerEventPass.Initial)
            if (event.type == PointerEventType.Press && event.button == PointerButton.Primary) {
                onRequest()
            }
        }
    }
}