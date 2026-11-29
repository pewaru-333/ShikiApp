@file:OptIn(ExperimentalComposeUiApi::class)

package org.application.shikiapp.shared.utils.ui

import androidx.compose.runtime.*
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.unit.DpRect
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.WindowPlacement
import androidx.compose.ui.window.v2.WindowState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

val LocalWindowManager = staticCompositionLocalOf<WindowManager> { throw IllegalStateException() }

@Stable
class WindowManager(private val windowState: WindowState, private val scope: CoroutineScope) {
    private var bounds: DpRect? = null
    private var resize = false

    val isFullscreen: Boolean
        get() = windowState.placement == WindowPlacement.Fullscreen

    fun toggleFullscreen() {
        if (isFullscreen) {
            exitFullscreen()
        } else {
            bounds = if (windowState.placement == WindowPlacement.Floating) windowState.bounds
            else null

            windowState.requestPlacement(WindowPlacement.Fullscreen)
        }
    }

    fun exitFullscreen() {
        if (!isFullscreen) return

        val restoreBounds = bounds
        windowState.requestPlacement(WindowPlacement.Floating)

        scope.launch {
            snapshotFlow { windowState.placement }.first { it == WindowPlacement.Floating }

            if (restoreBounds == null) {
                windowState.requestPlacement(WindowPlacement.Maximized)
            } else {
                val dpDelta = if (resize) 1.dp else (-1).dp
                resize = !resize
                windowState.requestBounds(
                    restoreBounds.copy(
                        right = restoreBounds.right + dpDelta,
                        bottom = restoreBounds.bottom + dpDelta
                    )
                )
            }
        }
    }
}

@Composable
fun rememberWindowManager(windowState: WindowState): WindowManager {
    val scope = rememberCoroutineScope()

    return remember(windowState) { WindowManager(windowState, scope) }
}