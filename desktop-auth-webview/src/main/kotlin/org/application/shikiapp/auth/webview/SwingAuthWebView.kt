package org.application.shikiapp.auth.webview

import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.awt.SwingPanel
import java.awt.BorderLayout
import javax.swing.JPanel
import javax.swing.SwingUtilities

@Composable
fun SwingAuthWebView(
    url: String,
    redirectUri: String,
    proxyPort: Int?,
    onCallback: (String) -> Unit,
    onError: () -> Unit
) {
    val callback by rememberUpdatedState(onCallback)
    val error by rememberUpdatedState(onError)
    val panel = remember { JPanel(BorderLayout()) }

    DisposableEffect(url, redirectUri, proxyPort) {
        val browser = try {
            DesktopAuthBrowser(url, redirectUri, proxyPort, callback, error)
        } catch (_: Exception) {
            SwingUtilities.invokeLater(error)
            return@DisposableEffect onDispose { }
        }

        panel.add(browser.panel, BorderLayout.CENTER)
        panel.revalidate()
        panel.repaint()

        onDispose {
            browser.close()
            panel.removeAll()
        }
    }

    SwingPanel(
        modifier = Modifier.fillMaxSize(),
        factory = { panel }
    )
}