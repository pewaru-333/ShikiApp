package org.application.shikiapp.shared.models.ui.mappers

import org.application.shikiapp.generated.common.WatchingDetailsQuery
import org.application.shikiapp.generated.common.WatchingListQuery
import org.application.shikiapp.shared.models.data.AnimeDetails
import org.application.shikiapp.shared.models.data.WatchListAnime
import org.application.shikiapp.shared.utils.ui.Formatter

fun WatchingListQuery.Data.Anime.toWatchList() = WatchListAnime(
    id = id,
    episodesAired = episodesAired,
    userEpisodes = userRate?.episodes ?: 0
)

fun WatchingDetailsQuery.Data.Anime.toAnimeDetails() = AnimeDetails(
    id = id,
    title = russian?.takeIf(String::isNotBlank) ?: name,
    poster = Formatter.replaceMissingAnimePoster(poster?.mainUrl, id)
)
