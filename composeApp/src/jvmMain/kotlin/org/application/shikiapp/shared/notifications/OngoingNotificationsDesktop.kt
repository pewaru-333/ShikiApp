package org.application.shikiapp.shared.notifications

import androidx.compose.runtime.Composable
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Canvas
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.painter.Painter
import androidx.compose.ui.graphics.drawscope.CanvasDrawScope
import androidx.compose.ui.graphics.toAwtImage
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.LayoutDirection
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.data.NewEpisodesEvent
import org.application.shikiapp.shared.network.client.ApiRoutes
import org.application.shikiapp.shared.utils.navigation.ExternalUriHandler
import org.jetbrains.compose.resources.getString
import shikiapp.composeapp.generated.resources.Res
import shikiapp.composeapp.generated.resources.app_name
import java.awt.Image
import java.awt.SystemTray
import java.awt.TrayIcon
import java.awt.image.BufferedImage
import kotlin.time.Duration.Companion.minutes

fun Painter.toAwtImage(px: Int = 64): BufferedImage {
    val bitmap = ImageBitmap(px, px)
    val canvas = Canvas(bitmap)
    val painter = this
    val painterSize = Size(px.toFloat(), px.toFloat())

    CanvasDrawScope().draw(
        density = Density(1f),
        layoutDirection = LayoutDirection.Ltr,
        canvas = canvas,
        size = painterSize
    ) {
        with(painter) { draw(painterSize) }
    }

    return bitmap.toAwtImage()
}

@Composable
actual fun rememberNotificationController(): NotificationController = DesktopNotificationController

object DesktopNotificationController : NotificationController {
    override val isSupported: Boolean
        get() = SystemTray.isSupported()

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var loopJob: Job? = null
    private var trayIcon: TrayIcon? = null
    private var trayImage: Image? = null
    private var trayTitle: String = ""

    @Volatile
    private var lastAnimeId: String? = null

    fun attachTray(image: Image, title: String) {
        val icon = synchronized(this) {
            trayImage = image
            trayTitle = title

            trayIcon ?: createTrayIcon(image, title)?.also { trayIcon = it }
        }

        icon?.toolTip = title
    }

    override suspend fun sync() {
        if (!isSupported) return

        if (!Preferences.notifyOngoing.value) {
            loopJob?.cancel()
            loopJob = null
            return
        }

        if (loopJob?.isActive == true) return

        loopJob = scope.launch {
            while (isActive && Preferences.notifyOngoing.value) {
                try {
                    OngoingNotificationsChecker(onEvents = { show(it) }).check()
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    // Сетевые ошибки не должны останавливать цикл проверки
                }

                delay(10.minutes)
            }
        }
    }

    override suspend fun show(events: List<NewEpisodesEvent>) {
        if (events.isEmpty() || !isSupported) return

        events.forEach { event ->
            val icon = ensureTrayIcon() ?: return
            lastAnimeId = event.animeId
            icon.displayMessage(
                event.title,
                OngoingNotifications.episodesText(event.episodes),
                TrayIcon.MessageType.INFO
            )
        }
    }

    override suspend fun checkNow(): Int {
        val events = OngoingNotificationsChecker(onEvents = { show(it) }).check(force = true)
        return events.sumOf { it.episodes.size }
    }

    private suspend fun ensureTrayIcon(): TrayIcon? {
        synchronized(this) {
            trayIcon?.let { return it }
        }

        val image = synchronized(this) { trayImage } ?: return null
        val title = synchronized(this) { trayTitle }.ifBlank { getString(Res.string.app_name) }

        return synchronized(this) {
            trayIcon ?: createTrayIcon(image, title)?.also { trayIcon = it }
        }
    }

    private fun createTrayIcon(image: Image, title: String): TrayIcon? = runCatching {
        TrayIcon(image, title).apply {
            isImageAutoSize = true

            addActionListener {
                lastAnimeId?.let { animeId ->
                    ExternalUriHandler.onNewUri("${ApiRoutes.workingBaseUrl.trimEnd('/')}/animes/$animeId")
                }
            }

            SystemTray.getSystemTray().add(this)
        }
    }.getOrNull()
}
