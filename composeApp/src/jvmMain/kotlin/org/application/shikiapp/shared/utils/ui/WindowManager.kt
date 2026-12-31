package org.application.shikiapp.shared.utils.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.awt.ComposeWindow
import androidx.compose.ui.window.WindowPlacement
import org.application.shikiapp.shared.platform.Platform
import org.application.shikiapp.shared.platform.WindowsFullscreen
import java.awt.Rectangle

val LocalWindowManager = staticCompositionLocalOf<WindowManager> { throw IllegalStateException() }

class WindowManager(private val window: ComposeWindow) {
    private var fullscreen: WindowsFullscreen? = null
    private var previous: WindowPlacement? = null
    private var bounds: Rectangle? = null

    fun toggleFullscreen() {
        if (previous != null) {
            exitFullscreen()
            return
        }

        if (!window.isShowing || window.placement == WindowPlacement.Fullscreen) return
        previous = window.placement
        bounds = window.bounds

        if (Platform.isWindows()) {
            fullscreen = WindowsFullscreen.enter(window.windowHandle)
            if (fullscreen != null) {
                return
            }
        }

        window.placement = WindowPlacement.Fullscreen
    }

    fun exitFullscreen() {
        val placement = previous ?: return
        val savedBounds = bounds ?: return
        val isFullscreen = fullscreen

        if (window.isDisplayable) {
            if (isFullscreen == null) {
                window.placement = WindowPlacement.Floating

                if (placement == WindowPlacement.Maximized) window.placement = placement
                else window.bounds = savedBounds
            } else {
                if (!isFullscreen.restore()) return

                if (placement == WindowPlacement.Maximized && window.bounds != savedBounds) {
                    window.bounds = savedBounds
                    if (!isFullscreen.restore()) return
                }

                window.invalidate()
                window.validate()
            }
        }

        previous = null
        fullscreen = null
        bounds = null
    }
}

@Composable
fun rememberWindowManager(window: ComposeWindow) = remember(window) { WindowManager(window) }