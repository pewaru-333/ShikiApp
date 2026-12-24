package org.application.shikiapp.shared.notifications

import org.application.shikiapp.shared.models.data.NewEpisodesEvent
import org.application.shikiapp.shared.models.data.OngoingAnimeState
import org.application.shikiapp.shared.models.data.OngoingNotificationsSnapshot
import org.application.shikiapp.shared.models.data.AnimeDetails
import org.application.shikiapp.shared.models.data.WatchListAnime
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class OngoingNotificationsTest {
    private val userId = 42L
    private val now = 1_000_000L

    private fun anime(
        id: String = "1",
        aired: Int,
        watched: Int = 0
    ) = WatchListAnime(
        id = id,
        episodesAired = aired,
        userEpisodes = watched
    )

    private fun details(id: String = "1") = AnimeDetails(
        id = id,
        title = "Тайтл $id",
        poster = "poster-$id"
    )

    private fun snapshot(vararg states: Pair<String, OngoingAnimeState>, userId: Long = this.userId) =
        OngoingNotificationsSnapshot(userId = userId, animes = states.toMap())

    private fun state(aired: Int, watched: Int = 0) = OngoingAnimeState(
        episodesAired = aired,
        userEpisodes = watched,
        title = "Тайтл 1",
        poster = "poster-1"
    )

    @Test
    fun firstRunFillsSnapshotWithoutEvents() {
        val result = OngoingNotifications.diff(
            previous = OngoingNotificationsSnapshot(),
            current = listOf(anime(id = "1", aired = 12, watched = 3), anime(id = "2", aired = 5)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(setOf("1", "2"), result.snapshot.animes.keys)
        assertEquals(12, result.snapshot.animes.getValue("1").episodesAired)
        assertEquals(userId, result.snapshot.userId)
    }

    @Test
    fun newEpisodeForUnwatchedAnimeProducesEvent() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 11, watched = 11)),
            current = listOf(anime(id = "1", aired = 12, watched = 11)),
            userId = userId,
            now = now
        )

        assertEquals(1, result.events.size)
        assertEquals(listOf(12), result.events.first().episodes)
        assertEquals("poster-1", result.events.first().poster)
        assertEquals("Тайтл 1", result.events.first().title)
        assertEquals("Тайтл 1", result.snapshot.animes.getValue("1").title)
    }

    @Test
    fun alreadyWatchedEpisodeDoesNotNotify() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 11, watched = 11)),
            current = listOf(anime(id = "1", aired = 12, watched = 12)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(12, result.snapshot.animes.getValue("1").episodesAired)
        assertEquals(12, result.snapshot.animes.getValue("1").userEpisodes)
    }

    @Test
    fun newAnimeIsBaselineOnly() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 12)),
            current = listOf(
                anime(id = "1", aired = 12, watched = 12),
                anime(id = "2", aired = 24)
            ),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(24, result.snapshot.animes.getValue("2").episodesAired)
    }

    @Test
    fun severalEpisodesAtOnce() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 12)),
            current = listOf(anime(id = "1", aired = 15, watched = 12)),
            userId = userId,
            now = now
        )

        assertEquals(listOf(listOf(13, 14, 15)), result.events.map { it.episodes })
    }

    @Test
    fun backlogUnwatchedEpisodesAreNotReported() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 5)),
            current = listOf(anime(id = "1", aired = 13, watched = 5)),
            userId = userId,
            now = now
        )

        assertEquals(listOf(listOf(13)), result.events.map { it.episodes })
    }

    @Test
    fun catchingUpDoesNotRepeatEvent() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 5)),
            current = listOf(anime(id = "1", aired = 12, watched = 7)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
    }

    @Test
    fun droppedAnimeIsRemovedFromSnapshot() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12), "2" to state(aired = 5)),
            current = listOf(anime(id = "1", aired = 12)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(setOf("1"), result.snapshot.animes.keys)
    }

    @Test
    fun episodesAiredDropIsTreatedAsNewBaseline() {
        val dropped = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 12)),
            current = listOf(anime(id = "1", aired = 10, watched = 12)),
            userId = userId,
            now = now
        )
        assertTrue(dropped.events.isEmpty())

        val restored = OngoingNotifications.diff(
            previous = dropped.snapshot,
            current = listOf(anime(id = "1", aired = 11, watched = 12)),
            userId = userId,
            now = now
        )
        assertTrue(restored.events.isEmpty())
    }

    @Test
    fun watchedAheadIsRespectedAsBaseline() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 15)),
            current = listOf(anime(id = "1", aired = 13, watched = 15)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
    }

    @Test
    fun otherUserSnapshotIsIgnored() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 11, watched = 0), userId = 7L),
            current = listOf(anime(id = "1", aired = 12, watched = 0)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(userId, result.snapshot.userId)
    }

    @Test
    fun lastEpisodeOfReleasedAnimeIsReported() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 11, watched = 11)),
            current = listOf(anime(id = "1", aired = 12, watched = 11)),
            userId = userId,
            now = now
        )

        assertEquals(listOf(listOf(12)), result.events.map { it.episodes })
        assertEquals(12, result.snapshot.animes.getValue("1").episodesAired)
    }

    @Test
    fun releasedAnimeStaysInSnapshotWithoutChanges() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 5)),
            current = listOf(anime(id = "1", aired = 12, watched = 5)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(setOf("1"), result.snapshot.animes.keys)
    }

    @Test
    fun detailsAreStoredOnceAndReused() {
        val first = OngoingNotifications.diff(
            previous = snapshot(),
            current = listOf(anime(id = "1", aired = 12)),
            userId = userId,
            now = now,
            details = mapOf("1" to details("1"))
        )

        assertEquals("Тайтл 1", first.snapshot.animes.getValue("1").title)

        val second = OngoingNotifications.diff(
            previous = first.snapshot,
            current = listOf(anime(id = "1", aired = 13)),
            userId = userId,
            now = now
        )

        assertEquals("Тайтл 1", second.events.single().title)
        assertEquals("poster-1", second.events.single().poster)
    }

    @Test
    fun animeWithoutChangesIsNotReported() {
        val result = OngoingNotifications.diff(
            previous = snapshot("1" to state(aired = 12, watched = 12)),
            current = listOf(anime(id = "1", aired = 12, watched = 12)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
    }

    @Test
    fun animeNotInSnapshotIsNotReported() {
        val result = OngoingNotifications.diff(
            previous = snapshot(),
            current = listOf(anime(id = "1", aired = 12)),
            userId = userId,
            now = now
        )

        assertTrue(result.events.isEmpty())
        assertEquals(12, result.snapshot.animes.getValue("1").episodesAired)
    }

    @Test
    fun historyKeepsNewestFirstAndIsLimited() {
        var raw = ""

        repeat(25) { i ->
            raw = OngoingNotifications.appendHistory(
                raw = raw,
                events = listOf(NewEpisodesEvent(animeId = "$i", title = "Тайтл $i", poster = "p$i", episodes = listOf(i))),
                now = 1000L + i
            )
        }

        val decoded = OngoingNotifications.decodeHistory(raw)

        assertEquals(OngoingNotifications.HISTORY_LIMIT, decoded.size)
        assertEquals("24", decoded.first().animeId)
        assertEquals("5", decoded.last().animeId)
        assertEquals(listOf(24), decoded.first().episodes)
    }

    @Test
    fun historyAppendsSeveralEventsAtOnce() {
        val raw = OngoingNotifications.appendHistory(
            raw = "",
            events = listOf(
                NewEpisodesEvent(animeId = "1", title = "A", poster = "", episodes = listOf(12)),
                NewEpisodesEvent(animeId = "2", title = "B", poster = "", episodes = listOf(5, 6))
            ),
            now = 42L
        )

        val decoded = OngoingNotifications.decodeHistory(raw)
        assertEquals(listOf("1", "2"), decoded.map { it.animeId })
        assertEquals(listOf(5, 6), decoded[1].episodes)
        assertEquals(42L, decoded[0].createdAt)
    }

    @Test
    fun historyRemovesSingleEvent() {
        val raw = OngoingNotifications.appendHistory(
            raw = "",
            events = listOf(
                NewEpisodesEvent(animeId = "1", title = "A", poster = "", episodes = listOf(12)),
                NewEpisodesEvent(animeId = "2", title = "B", poster = "", episodes = listOf(5))
            ),
            now = 42L
        )

        val updated = OngoingNotifications.removeHistoryEvent(raw, animeId = "1", createdAt = 42L)
        val decoded = OngoingNotifications.decodeHistory(updated)

        assertEquals(listOf("2"), decoded.map { it.animeId })
        assertEquals(raw, OngoingNotifications.removeHistoryEvent(raw, animeId = "3", createdAt = 42L))
    }

    @Test
    fun brokenHistoryReturnsEmptyList() {
        assertEquals(emptyList(), OngoingNotifications.decodeHistory("not a json"))
        assertEquals(emptyList(), OngoingNotifications.decodeHistory(""))
    }

    @Test
    fun encodeDecodeRoundTrip() {
        val snapshot = OngoingNotificationsSnapshot(
            userId = userId,
            animes = mapOf("1" to OngoingAnimeState(episodesAired = 12, userEpisodes = 5, title = "Тайтл 1", poster = "poster-1"))
        )

        assertEquals(snapshot, OngoingNotifications.decode(OngoingNotifications.encode(snapshot)))
    }

    @Test
    fun decodeBrokenStringReturnsEmptySnapshot() {
        assertEquals(OngoingNotificationsSnapshot(), OngoingNotifications.decode("not a json"))
        assertEquals(OngoingNotificationsSnapshot(), OngoingNotifications.decode(""))
    }

    @Test
    fun episodesArgumentListsShortRuns() {
        assertEquals("11, 12", OngoingNotifications.episodesArgument(listOf(11, 12)))
        assertEquals("6, 7, 8, 9, 10", OngoingNotifications.episodesArgument((6..10).toList()))
    }

    @Test
    fun episodesArgumentCollapsesLongConsecutiveRuns() {
        assertEquals("6\u20131100", OngoingNotifications.episodesArgument((6..1100).toList()))
    }

    @Test
    fun episodesArgumentKeepsSparseRunsExplicit() {
        assertEquals("6, 8, 9, 10, 11, 12, 13", OngoingNotifications.episodesArgument(listOf(6, 8, 9, 10, 11, 12, 13)))
    }
}
