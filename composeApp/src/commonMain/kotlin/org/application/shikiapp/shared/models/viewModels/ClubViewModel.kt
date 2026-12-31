@file:OptIn(ExperimentalCoroutinesApi::class)

package org.application.shikiapp.shared.models.viewModels

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import androidx.navigation.toRoute
import androidx.paging.Pager
import androidx.paging.PagingConfig
import androidx.paging.cachedIn
import io.ktor.client.statement.HttpResponse
import io.ktor.http.HttpStatusCode
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.channels.ReceiveChannel
import kotlinx.coroutines.flow.*
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.application.shikiapp.shared.events.ContentDetailEvent
import org.application.shikiapp.shared.models.data.*
import org.application.shikiapp.shared.models.states.BaseDialogState
import org.application.shikiapp.shared.models.states.ClubState
import org.application.shikiapp.shared.models.ui.Club
import org.application.shikiapp.shared.models.ui.list.BasicContent
import org.application.shikiapp.shared.models.ui.list.News
import org.application.shikiapp.shared.models.ui.mappers.mapper
import org.application.shikiapp.shared.models.ui.mappers.toBasicContent
import org.application.shikiapp.shared.models.ui.mappers.toContent
import org.application.shikiapp.shared.network.calls.Clubs
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.network.paging.CommonPaging
import org.application.shikiapp.shared.network.response.Response
import org.application.shikiapp.shared.utils.ResourceText
import org.application.shikiapp.shared.utils.navigation.Screen
import org.jetbrains.compose.resources.StringResource
import shikiapp.composeapp.generated.resources.*
import kotlin.coroutines.cancellation.CancellationException
import org.application.shikiapp.shared.models.data.News as ClubTopic

class ClubViewModel(saved: SavedStateHandle) : ContentDetailViewModel<Club, ClubState>() {
    override val contentId = saved.toRoute<Screen.Club>().id

    private val mutex = Mutex()
    private val topicsPageSize = 15
    private val contentPageSize = 10

    val messages: ReceiveChannel<ResourceText>
        field = Channel<ResourceText>(Channel.BUFFERED)

    val topics by pager(topicsPageSize, News::id, true) { page, limit ->
        loadTopics(page, limit).map { it.mapper(includePoster = false) }
    }

    private val members by pager(contentPageSize, BasicContent::id, true) { page, limit ->
        Network.clubs.getMembers(contentId, page, limit).map(UserBasic::toContent)
    }

    private val characters by pager(contentPageSize, BasicContent::id) { page, limit ->
        Network.clubs.getCharacters(contentId, page, limit).map(BasicInfo::toBasicContent)
    }

    private val animes by pager(contentPageSize, BasicContent::id) { page, limit ->
        Network.clubs.getAnime(contentId, page, limit).map(AnimeBasic::toBasicContent)
    }

    private val manga by pager(contentPageSize, BasicContent::id) { page, limit ->
        Network.clubs.getManga(contentId, page, limit).map(MangaBasic::toBasicContent)
    }

    private val ranobe by pager(contentPageSize, BasicContent::id) { page, limit ->
        Network.clubs.getRanobe(contentId, page, limit).map(MangaBasic::toBasicContent)
    }

    private val clubs by pager(contentPageSize, BasicContent::id) { page, limit ->
        Network.clubs.getClubClubs(contentId, page, limit).map { it.toContent() }
    }

    private val images by pager(contentPageSize, BasicContent::id) { page, limit ->
        Network.clubs.getImages(contentId, page, limit).map(ClubImages::toContent)
    }

    val content = state
        .map { it.dialogState }
        .distinctUntilChanged()
        .flatMapLatest { dialogState ->
            when (dialogState) {
                BaseDialogState.Club.Menu.ANIME -> animes
                BaseDialogState.Club.Menu.MANGA -> manga
                BaseDialogState.Club.Menu.RANOBE -> ranobe
                BaseDialogState.Club.Menu.CHARACTERS -> characters
                BaseDialogState.Club.Menu.MEMBERS -> members
                BaseDialogState.Club.Menu.CLUBS -> clubs
                BaseDialogState.Club.Menu.IMAGES -> images
                else -> emptyFlow()
            }
        }

    override fun initState() = ClubState()

    override fun loadData() {
        viewModelScope.launch {
            mutex.withLock { reload() }
        }
    }

    override fun onEvent(event: ContentDetailEvent) {
        super.onEvent(event)

        when (event) {
            ContentDetailEvent.Club.JoinClub -> changeMemberStatus(MemberAction.JOIN)
            ContentDetailEvent.Club.LeaveClub -> changeMemberStatus(MemberAction.LEAVE)
            else -> Unit
        }
    }

    private fun <T : Any> pager(
        pageSize: Int,
        getId: (T) -> Any,
        refreshWhenChangeMember: Boolean = false,
        loadPage: suspend (page: Int, limit: Int) -> List<T>
    ) = lazy {
        val pages = Pager(
            pagingSourceFactory = { CommonPaging(getId) { page, _ -> loadPage(page, pageSize) } },
            config = PagingConfig(
                pageSize = pageSize,
                initialLoadSize = pageSize,
                enablePlaceholders = false
            )
        ).flow

        val source = if (!refreshWhenChangeMember) pages
        else state.map { it.isMember }
            .distinctUntilChanged()
            .flatMapLatest { pages }

        source.cachedIn(viewModelScope)
    }

    private suspend fun loadTopics(page: Int, limit: Int): List<ClubTopic> {
        val topics = Network.topics.getClubTopics(contentId, page, limit)
        if (page != 1) return topics

        val mainTopicId = (_response.value as? Response.Success)?.data?.mainTopicId ?: return topics
        return when (val index = topics.indexOfFirst { it.id == mainTopicId }) {
            0 -> topics
            -1 -> {
                val mainTopic = try {
                    Network.topics.getClubMainTopic(contentId, mainTopicId)
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    null
                }

                if (mainTopic == null) topics else listOf(mainTopic) + topics
            }
            else -> topics.toMutableList().also { it.add(0, it.removeAt(index)) }
        }
    }

    private suspend fun reload(): Boolean? {
        val hasClub = _response.value is Response.Success
        if (!hasClub) emit(Response.Loading)

        return try {
            val club = Network.clubs.getClub(contentId)
            val content = club.mapper()
            val isMember = club.userRole == "member" || club.userRole == "admin"

            updateState { it.copy(isMember = isMember) }
            emit(Response.Success(content))
            isMember
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            if (hasClub) messages.send(ResourceText.StringResource(Res.string.text_error_loading))
            else emit(Response.Error(e))
            null
        }
    }

    private fun changeMemberStatus(action: MemberAction) {
        viewModelScope.launch {
            if (state.value.isChangingMembership) return@launch
            updateState { it.copy(isChangingMembership = true) }

            try {
                mutex.withLock {
                    val response = action.request(Network.clubs, contentId)
                    if (response.status != HttpStatusCode.OK) {
                        messages.send(ResourceText.StringResource(action.errorMessage))
                        return@withLock
                    }

                    val isMember = reload() ?: return@withLock
                    val expected = action == MemberAction.JOIN
                    val message = if (isMember == expected) action.successMessage else action.errorMessage

                    messages.send(ResourceText.StringResource(message))
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                messages.send(ResourceText.StringResource(action.errorMessage))
            } finally {
                updateState { it.copy(isChangingMembership = false) }
            }
        }
    }

    private enum class MemberAction(
        val request: suspend (Clubs, Long) -> HttpResponse,
        val successMessage: StringResource,
        val errorMessage: StringResource
    ) {
        JOIN(
            request = Clubs::joinClub,
            successMessage = Res.string.text_successfully_joined_club,
            errorMessage = Res.string.text_unsuccessfully_joined_club
        ),
        LEAVE(
            request = Clubs::leaveClub,
            successMessage = Res.string.text_successfully_leave_club,
            errorMessage = Res.string.text_unsuccessfully_leave_club
        )
    }
}