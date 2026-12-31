package org.application.shikiapp.shared.network.parser.yandex

import org.application.shikiapp.generated.common.AnimePlaybackQuery
import org.application.shikiapp.generated.common.AnimePlaybackQuery.Data.Anime
import org.application.shikiapp.generated.common.type.ExternalLinkKindEnum
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.utils.extensions.execute

internal object YandexMapping {
    private val idPattern = Regex("[a-fA-F0-9]{32}")

    suspend fun getAnime(id: String) = loadTitles(id = id).singleOrNull()

    fun kinopoiskId(anime: Anime) = anime.externalLinks.orEmpty()
        .firstOrNull { it.kind == ExternalLinkKindEnum.kinopoisk_hd }
        ?.url?.substringBefore('?')?.substringBefore('#')?.trimEnd('/')?.substringAfterLast('/')
        ?.takeIf(idPattern::matches)

    suspend fun episodeRange(anime: Anime, contentId: String, total: Int): IntRange? {
        if (anime.episodes == total) return 1..total
        if (anime.franchise.isNullOrBlank() || anime.episodes > total) return null

        val titles = mutableListOf<Anime>()
        var page = 1
        do {
            val items = loadTitles(franchise = anime.franchise, page = page++)
            items.filterTo(titles) { it.id == anime.id || kinopoiskId(it) == contentId }
        } while (items.size == 50)

        if (titles.sumOf { it.episodes } != total || titles.any { it.episodes <= 0 || it.airedOn?.date == null }) return null
        (val episodes, val airedOn) = titles.singleOrNull { it.id == anime.id } ?: return null
        if (anime.episodes > 0 && episodes != anime.episodes) return null

        val date = airedOn?.date.toString()
        if (titles.count { it.airedOn?.date == airedOn?.date } != 1) return null
        val offset = titles.sumOf { if (it.airedOn?.date.toString() < date) it.episodes else 0 }
        return offset + 1..offset + episodes
    }

    private suspend fun loadTitles(id: String? = null, franchise: String? = null, page: Int = 1) =
        Network.apollo.execute(AnimePlaybackQuery(id, franchise, page)).animes

    data class YandexSeason(
        val number: Int,
        val contentId: String,
        val count: Int
    )
}