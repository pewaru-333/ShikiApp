package org.application.shikiapp.shared.notifications

import kotlinx.serialization.builtins.ListSerializer
import kotlinx.serialization.json.Json
import org.application.shikiapp.shared.models.data.AnimeDetails
import org.application.shikiapp.shared.models.data.LocalNotificationEvent
import org.application.shikiapp.shared.models.data.NewEpisodesEvent
import org.application.shikiapp.shared.models.data.OngoingAnimeState
import org.application.shikiapp.shared.models.data.OngoingNotificationsResult
import org.application.shikiapp.shared.models.data.OngoingNotificationsSnapshot
import org.application.shikiapp.shared.models.data.WatchListAnime
import org.jetbrains.compose.resources.getString
import shikiapp.composeapp.generated.resources.Res
import shikiapp.composeapp.generated.resources.notification_episode_released
import shikiapp.composeapp.generated.resources.notification_episodes_released

object OngoingNotifications {
    const val PAGE_LIMIT = 50
    const val MAX_PAGES = 20
    const val HISTORY_LIMIT = 20
    const val EPISODE_RANGE_THRESHOLD = 5

    private val json = Json {
        ignoreUnknownKeys = true
    }

    fun diff(
        previous: OngoingNotificationsSnapshot,
        current: List<WatchListAnime>,
        userId: Long,
        now: Long,
        details: Map<String, AnimeDetails> = emptyMap()
    ): OngoingNotificationsResult {
        val stored = previous.animes.takeIf { previous.userId == userId }.orEmpty()

        val events = ArrayList<NewEpisodesEvent>()
        val animes = LinkedHashMap<String, OngoingAnimeState>(current.size)

        current.forEach { anime ->
            val aired = anime.episodesAired.coerceAtLeast(0)
            val watched = anime.userEpisodes.coerceAtLeast(0)
            val state = stored[anime.id]
            val title = details[anime.id]?.title ?: state?.title.orEmpty()
            val poster = details[anime.id]?.poster ?: state?.poster.orEmpty()

            animes[anime.id] = OngoingAnimeState(
                episodesAired = aired,
                userEpisodes = watched,
                title = title,
                poster = poster
            )

            if (state == null) return@forEach

            val baseline = maxOf(state.episodesAired, state.userEpisodes, watched)

            if (aired > baseline) {
                events += NewEpisodesEvent(
                    animeId = anime.id,
                    title = title,
                    poster = poster,
                    episodes = (baseline + 1..aired).toList()
                )
            }
        }

        return OngoingNotificationsResult(
            events = events,
            snapshot = OngoingNotificationsSnapshot(userId = userId, animes = animes)
        )
    }

    fun encode(snapshot: OngoingNotificationsSnapshot): String =
        json.encodeToString(OngoingNotificationsSnapshot.serializer(), snapshot)

    fun decode(raw: String): OngoingNotificationsSnapshot =
        runCatching { json.decodeFromString(OngoingNotificationsSnapshot.serializer(), raw) }
            .getOrDefault(OngoingNotificationsSnapshot())

    fun appendHistory(raw: String, events: List<NewEpisodesEvent>, now: Long): String {
        if (events.isEmpty()) return raw

        val fresh = events.map { event ->
            LocalNotificationEvent(
                animeId = event.animeId,
                title = event.title,
                poster = event.poster,
                episodes = event.episodes,
                createdAt = now
            )
        }

        return encodeHistory(fresh + decodeHistory(raw))
    }

    fun removeHistoryEvent(raw: String, animeId: String, createdAt: Long): String {
        val events = decodeHistory(raw)
        val filtered = events.filterNot { it.animeId == animeId && it.createdAt == createdAt }

        return if (filtered.size == events.size) raw else encodeHistory(filtered)
    }

    fun encodeHistory(events: List<LocalNotificationEvent>): String =
        json.encodeToString(ListSerializer(LocalNotificationEvent.serializer()), events.take(HISTORY_LIMIT))

    fun decodeHistory(raw: String): List<LocalNotificationEvent> =
        runCatching { json.decodeFromString(ListSerializer(LocalNotificationEvent.serializer()), raw) }
            .getOrDefault(emptyList())

    fun episodesArgument(episodes: List<Int>): String =
        if (episodes.size > EPISODE_RANGE_THRESHOLD && episodes.last() - episodes.first() == episodes.lastIndex) {
            "${episodes.first()}\u2013${episodes.last()}"
        } else {
            episodes.joinToString(", ")
        }

    suspend fun episodesText(episodes: List<Int>): String = when (episodes.size) {
        0 -> ""
        1 -> getString(Res.string.notification_episode_released, episodes.first())
        else -> getString(Res.string.notification_episodes_released, episodesArgument(episodes))
    }
}
