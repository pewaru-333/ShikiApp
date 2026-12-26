package org.application.shikiapp.shared.notifications

import androidx.compose.runtime.Composable
import org.application.shikiapp.shared.models.data.NewEpisodesEvent

interface NotificationController {
    val isSupported: Boolean

    suspend fun sync()
    suspend fun show(events: List<NewEpisodesEvent>)
    suspend fun checkNow(): Int
}

@Composable
expect fun rememberNotificationController(): NotificationController
