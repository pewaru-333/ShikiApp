package org.application.shikiapp.shared.notifications

import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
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
import platform.UserNotifications.UNMutableNotificationContent
import platform.UserNotifications.UNNotification
import platform.UserNotifications.UNNotificationPresentationOptionBanner
import platform.UserNotifications.UNNotificationPresentationOptionList
import platform.UserNotifications.UNNotificationPresentationOptionSound
import platform.UserNotifications.UNNotificationPresentationOptions
import platform.UserNotifications.UNNotificationRequest
import platform.UserNotifications.UNNotificationResponse
import platform.UserNotifications.UNNotificationSound
import platform.UserNotifications.UNUserNotificationCenter
import platform.UserNotifications.UNUserNotificationCenterDelegateProtocol
import platform.darwin.NSObject
import platform.darwin.dispatch_async
import platform.darwin.dispatch_get_main_queue
import kotlin.time.Duration.Companion.minutes

private const val NOTIFICATION_PREFIX = "ongoing_"

@Composable
actual fun rememberNotificationController(): NotificationController {
    DisposableEffect(Unit) {
        UNUserNotificationCenter.currentNotificationCenter().delegate = IosNotificationDelegate
        onDispose { }
    }

    return IosNotificationController
}

object IosNotificationController : NotificationController {
    override val isSupported: Boolean = true

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var loopJob: Job? = null

    override suspend fun sync() {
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
        if (events.isEmpty()) return

        val center = UNUserNotificationCenter.currentNotificationCenter()

        events.forEach { event ->
            val content = UNMutableNotificationContent().apply {
                title = event.title
                body = OngoingNotifications.episodesText(event.episodes)
                sound = UNNotificationSound.defaultSound()
            }

            val lastEpisode = event.episodes.lastOrNull() ?: 0
            val request = UNNotificationRequest.requestWithIdentifier(
                identifier = "$NOTIFICATION_PREFIX${event.animeId}_$lastEpisode",
                content = content,
                trigger = null
            )

            center.addNotificationRequest(request, withCompletionHandler = null)
        }
    }

    override suspend fun checkNow(): Int {
        val events = OngoingNotificationsChecker(onEvents = { show(it) }).check(force = true)
        return events.sumOf { it.episodes.size }
    }
}

private object IosNotificationDelegate : NSObject(), UNUserNotificationCenterDelegateProtocol {
    override fun userNotificationCenter(
        center: UNUserNotificationCenter,
        willPresentNotification: UNNotification,
        withCompletionHandler: (UNNotificationPresentationOptions) -> Unit
    ) {
        withCompletionHandler(
            UNNotificationPresentationOptionBanner or
                    UNNotificationPresentationOptionList or
                    UNNotificationPresentationOptionSound
        )
    }

    override fun userNotificationCenter(
        center: UNUserNotificationCenter,
        didReceiveNotificationResponse: UNNotificationResponse,
        withCompletionHandler: () -> Unit
    ) {
        val identifier = didReceiveNotificationResponse.notification.request.identifier

        if (identifier.startsWith(NOTIFICATION_PREFIX)) {
            val animeId = identifier.removePrefix(NOTIFICATION_PREFIX).substringBeforeLast("_")
            val uri = "${ApiRoutes.workingBaseUrl.trimEnd('/')}/animes/$animeId"

            dispatch_async(dispatch_get_main_queue()) {
                ExternalUriHandler.onNewUri(uri)
            }
        }

        withCompletionHandler()
    }
}
