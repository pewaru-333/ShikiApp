package org.application.shikiapp.shared.network.client

import com.apollographql.apollo.ApolloClient
import org.application.shikiapp.generated.common.*
import org.application.shikiapp.generated.common.type.OrderEnum
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.ui.list.Content
import org.application.shikiapp.shared.models.ui.mappers.mapper
import org.application.shikiapp.shared.models.ui.mappers.toContent
import org.application.shikiapp.shared.utils.enums.Order
import org.application.shikiapp.shared.utils.extensions.execute
import org.application.shikiapp.shared.utils.extensions.getRandomTrending
import org.application.shikiapp.shared.utils.ui.Formatter

class GraphQL(private val apollo: ApolloClient) {

    // ============================================= Anime =============================================
    suspend fun getAnimeList(
        page: Int,
        limit: Int,
        order: Order = Order.RANKED,
        kind: String?,
        status: String?,
        season: String?,
        score: Int?,
        duration: String?,
        rating: String?,
        genre: String?,
        studio: String?,
        search: String?,
        myList: String? = null
    ) = apollo.execute(
        query = AnimeListQuery(
            page = page,
            limit = limit,
            order = OrderEnum.safeValueOf(order.name.lowercase()),
            kind = kind,
            status = status,
            season = season,
            score = score,
            duration = duration,
            rating = rating,
            genre = genre,
            studio = studio,
            mylist = myList?.takeIf { Preferences.token != null },
            search = search
        )
    ).animes.map(AnimeListQuery.Data.Anime::mapper)

    suspend fun getCalendarAnime(): Pair<List<Content>, List<Content>> {
        (val trending, val random) = apollo.execute(CalendarAnimeQuery(Formatter.getOngoingSeason()))

        return Pair(
            second = random.map(CalendarAnimeQuery.Data.Random::mapper),
            first = trending
                .getRandomTrending()
                .map(CalendarAnimeQuery.Data.Trending::mapper)
        )
    }

    suspend fun getAnimeGenres() = apollo.execute(AnimeGenresQuery()).genres

    // ============================================= Manga =============================================

    suspend fun getMangaList(
        page: Int,
        limit: Int,
        order: Order = Order.RANKED,
        kind: String?,
        status: String?,
        season: String?,
        score: Int?,
        genre: String?,
        publisher: String?,
        search: String?,
        myList: String? = null
    ) = apollo.execute(
        query = MangaListQuery(
            page = page,
            limit = limit,
            order = OrderEnum.safeValueOf(order.name.lowercase()),
            kind = kind,
            status = status,
            season = season,
            score = score,
            genre = genre,
            publisher = publisher,
            mylist = myList?.takeIf { Preferences.token != null },
            search = search
        )
    ).mangas.map(MangaListQuery.Data.Manga::mapper)

    suspend fun getMangaGenres() = apollo.execute(MangaGenresQuery()).genres

    // ============================================= Other =============================================

    suspend fun getCharacters(page: Int, limit: Int, search: String?) =
        apollo.execute(CharacterListQuery(page, limit, search)).characters.map(CharacterListQuery.Data.Character::mapper)

    suspend fun getPeople(
        page: Int,
        limit: Int,
        search: String?,
        isSeyu: Boolean?,
        isProducer: Boolean?,
        isMangaka: Boolean?
    ) = apollo.execute(
        query = PeopleQuery(
            page = page,
            limit = limit,
            search = search,
            isSeyu = isSeyu,
            isProducer = isProducer,
            isMangaka = isMangaka
        )
    ).people.map(PeopleQuery.Data.Person::mapper)

    suspend fun getUsers(page: Int, limit: Int, search: String?) =
        apollo.execute(UsersQuery(page, limit, search)).users.map(UsersQuery.Data.User::toContent)
}