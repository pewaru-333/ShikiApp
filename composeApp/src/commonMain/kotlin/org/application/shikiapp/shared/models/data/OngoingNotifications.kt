package org.application.shikiapp.shared.models.data

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

@Serializable
data class OngoingNotificationsSnapshot(
    @SerialName("user_id") val userId: Long = 0L,
    @SerialName("animes") val animes: Map<String, OngoingAnimeState> = emptyMap()
)

@Serializable
data class OngoingAnimeState(
    @SerialName("episodes_aired") val episodesAired: Int,
    @SerialName("user_episodes") val userEpisodes: Int,
    @SerialName("title") val title: String = "",
    @SerialName("poster") val poster: String = ""
)

data class WatchListAnime(
    val id: String,
    val episodesAired: Int,
    val userEpisodes: Int
)

data class AnimeDetails(
    val id: String,
    val title: String,
    val poster: String
)

data class NewEpisodesEvent(
    val animeId: String,
    val title: String,
    val poster: String,
    val episodes: List<Int>
)

data class OngoingNotificationsResult(
    val events: List<NewEpisodesEvent>,
    val snapshot: OngoingNotificationsSnapshot
)

@Serializable
data class LocalNotificationEvent(
    @SerialName("anime_id") val animeId: String,
    @SerialName("title") val title: String,
    @SerialName("poster") val poster: String = "",
    @SerialName("episodes") val episodes: List<Int> = emptyList(),
    @SerialName("created_at") val createdAt: Long = 0L
)
