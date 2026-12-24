package org.application.shikiapp.shared.notifications

import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.data.NewEpisodesEvent
import org.application.shikiapp.shared.models.data.AnimeDetails
import org.application.shikiapp.shared.models.data.WatchListAnime
import org.application.shikiapp.shared.network.client.GraphQL
import kotlin.time.Clock

class OngoingNotificationsChecker(
    private val fetchList: suspend () -> List<WatchListAnime> = { GraphQL.getWatchList() },
    private val fetchDetails: suspend (List<String>) -> List<AnimeDetails> = { GraphQL.getAnimeDetails(it) },
    private val onEvents: suspend (List<NewEpisodesEvent>) -> Unit
) {
    suspend fun check(force: Boolean = false): List<NewEpisodesEvent> = mutex.withLock {
        checkLocked(force)
    }

    private suspend fun checkLocked(force: Boolean): List<NewEpisodesEvent> {
        if (!Preferences.notifyOngoing.value || Preferences.token == null) return emptyList()

        val userId = Preferences.userId.value
        if (userId == 0L) return emptyList()

        val now = Clock.System.now().toEpochMilliseconds()
        val lastCheck = Preferences.notificationsLastCheck.value
        val interval = Preferences.notificationsInterval.value.duration.inWholeMilliseconds

        if (!force && lastCheck > 0L && now - lastCheck in 0L until interval) {
            return emptyList()
        }

        val previous = OngoingNotifications.decode(Preferences.notificationsSnapshot.value)
        val stored = previous.animes.takeIf { previous.userId == userId }.orEmpty()

        val current = fetchList()

        // Названия и постеры запрашиваются только для новых тайтлов и кэшируются в снимке,
        // чтобы не тянуть их на каждой проверке.
        val missingDetails = current
            .map { it.id }
            .filter { id -> stored[id]?.title.isNullOrEmpty() }

        val details = if (missingDetails.isEmpty()) {
            emptyMap()
        } else {
            fetchDetails(missingDetails).associateBy { it.id }
        }

        val result = OngoingNotifications.diff(
            previous = previous,
            current = current,
            userId = userId,
            now = now,
            details = details
        )

        Preferences.notificationsSnapshot.value = OngoingNotifications.encode(result.snapshot)
        Preferences.notificationsLastCheck.value = now

        if (result.events.isNotEmpty()) {
            Preferences.notificationsHistory.value = OngoingNotifications.appendHistory(
                raw = Preferences.notificationsHistory.value,
                events = result.events,
                now = now
            )
            onEvents(result.events)
        }

        return result.events
    }

    private companion object {
        val mutex = Mutex()
    }
}
