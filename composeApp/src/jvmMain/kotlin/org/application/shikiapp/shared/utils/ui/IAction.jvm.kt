package org.application.shikiapp.shared.utils.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import org.application.shikiapp.shared.platform.Platform
import java.awt.Desktop
import java.net.URI

private class DesktopLinkHandler : IAction {
    override fun onOpenLink(url: String) {
        try {
            val uri = URI(url)
            if (!uri.isAbsolute) return

            try {
                if (Desktop.isDesktopSupported()) {
                    val desktop = Desktop.getDesktop()
                    if (desktop.isSupported(Desktop.Action.BROWSE)) {
                        desktop.browse(uri)
                        return
                    }
                }
            } catch (_: Exception) {
            }

            if (Platform.isLinux()) {
                ProcessBuilder("xdg-open", uri.toASCIIString())
                    .redirectOutput(ProcessBuilder.Redirect.DISCARD)
                    .redirectError(ProcessBuilder.Redirect.DISCARD)
                    .start()
            }
        } catch (_: Exception) {
        }
    }
}

@Composable
actual fun rememberLinkHandler(): IAction = remember(::DesktopLinkHandler)