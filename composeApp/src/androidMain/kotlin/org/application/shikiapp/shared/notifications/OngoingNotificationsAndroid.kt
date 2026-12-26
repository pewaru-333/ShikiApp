package org.application.shikiapp.shared.notifications

import android.Manifest
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.os.Build
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.application.shikiapp.shared.R
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.data.NewEpisodesEvent
import org.application.shikiapp.shared.network.client.ApiRoutes
import org.jetbrains.compose.resources.getString
import shikiapp.composeapp.generated.resources.Res
import shikiapp.composeapp.generated.resources.notification_channel_description
import shikiapp.composeapp.generated.resources.notification_channel_name
import java.net.URL

private const val CHANNEL_ID = "ongoing_notifications"
private const val MAX_POSTER_SIZE = 256
private const val MAX_POSTER_BYTES = 2 * 1024 * 1024

@Composable
actual fun rememberNotificationController(): NotificationController {
    val context = LocalContext.current
    return remember(context) { AndroidNotificationController(context.applicationContext) }
}

class AndroidNotificationController(private val context: Context) : NotificationController {
    override val isSupported: Boolean = true

    override suspend fun sync() {
        if (Preferences.notifyOngoing.value) {
            OngoingNotificationsWorker.enqueue(context)
        } else {
            OngoingNotificationsWorker.cancel(context)
        }
    }

    override suspend fun show(events: List<NewEpisodesEvent>) = AndroidOngoingNotifications(context).show(events)

    override suspend fun checkNow(): Int {
        val events = OngoingNotificationsChecker(onEvents = { show(it) }).check(force = true)
        return events.sumOf { it.episodes.size }
    }
}

class AndroidOngoingNotifications(private val context: Context) {
    private val manager = NotificationManagerCompat.from(context)

    suspend fun show(events: List<NewEpisodesEvent>) {
        if (events.isEmpty() || !hasPermission()) return

        createChannelIfNeeded()

        events.forEach { event ->
            val text = OngoingNotifications.episodesText(event.episodes)
            val builder = NotificationCompat.Builder(context, CHANNEL_ID)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(event.title)
                .setContentText(text)
                .setStyle(NotificationCompat.BigTextStyle().bigText(text))
                .setAutoCancel(true)
                .setOnlyAlertOnce(true)

            loadLargeIcon(event.poster)?.let(builder::setLargeIcon)
            contentIntent(event.animeId)?.let(builder::setContentIntent)

            runCatching { manager.notify(event.animeId.hashCode(), builder.build()) }
        }
    }

    private fun hasPermission() = Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU ||
            ContextCompat.checkSelfPermission(context, Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED

    private suspend fun createChannelIfNeeded() {
        val systemManager = context.getSystemService(NotificationManager::class.java) ?: return
        if (systemManager.getNotificationChannel(CHANNEL_ID) != null) return

        val channel = NotificationChannel(
            CHANNEL_ID,
            getString(Res.string.notification_channel_name),
            NotificationManager.IMPORTANCE_DEFAULT
        ).apply {
            description = getString(Res.string.notification_channel_description)
        }

        systemManager.createNotificationChannel(channel)
    }

    private fun contentIntent(animeId: String): PendingIntent? {
        val url = "${ApiRoutes.workingBaseUrl.trimEnd('/')}/animes/$animeId"
        val intent = context.packageManager.getLaunchIntentForPackage(context.packageName)?.apply {
            action = Intent.ACTION_VIEW
            data = Uri.parse(url)
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
        } ?: return null

        return PendingIntent.getActivity(
            context,
            animeId.hashCode(),
            intent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )
    }

    private suspend fun loadLargeIcon(poster: String): Bitmap? = withContext(Dispatchers.IO) {
        if (poster.isBlank()) return@withContext null

        val url = when {
            poster.startsWith("https://") -> poster
            poster.contains("://") -> return@withContext null
            else -> "${ApiRoutes.workingBaseUrl.trimEnd('/')}/${poster.trimStart('/')}"
        }

        runCatching {
            val connection = URL(url).openConnection().apply {
                connectTimeout = 10_000
                readTimeout = 10_000
            }

            val bytes = connection.getInputStream().use { input ->
                val buffer = ByteArray(MAX_POSTER_BYTES)
                var offset = 0

                while (offset < buffer.size) {
                    val read = input.read(buffer, offset, buffer.size - offset)
                    if (read < 0) break
                    offset += read
                }

                if (offset == buffer.size && input.read() >= 0) null else buffer.copyOf(offset)
            } ?: return@runCatching null

            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)

            var sampleSize = 1
            while (bounds.outWidth / sampleSize > MAX_POSTER_SIZE || bounds.outHeight / sampleSize > MAX_POSTER_SIZE) {
                sampleSize *= 2
            }

            val options = BitmapFactory.Options().apply { inSampleSize = sampleSize }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
        }.getOrNull()
    }
}
