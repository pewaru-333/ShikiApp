package org.application.shikiapp.shared.models.viewModels

import androidx.compose.foundation.text.input.TextFieldState
import androidx.compose.foundation.text.input.clearText
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.navigation.toRoute
import io.ktor.client.call.body
import io.ktor.client.plugins.ClientRequestException
import io.ktor.http.HttpStatusCode
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.*
import org.application.shikiapp.shared.models.data.CommentToCreate
import org.application.shikiapp.shared.models.states.CommentThreadState
import org.application.shikiapp.shared.models.ui.Comment
import org.application.shikiapp.shared.models.ui.mappers.mapper
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.network.response.Response
import org.application.shikiapp.shared.utils.navigation.Screen
import org.application.shikiapp.shared.models.data.Comment as CommentDto

class CommentThreadViewModel(saved: SavedStateHandle) : ViewModel() {
    private val reference = Regex("""\[(?:comment=|quote=c)(\d+)[;\]]""")
    private val replies = Regex("""\[replies=([\d,]+)]""")
    private val pending = ArrayDeque<Long>()

    val commentId = saved.toRoute<Screen.CommentThread>().id

    val input = TextFieldState()
    private var selectedComment: CommentDto? = null

    private val _state = MutableStateFlow(CommentThreadState())
    val state = _state
        .onStart { load() }
        .stateIn(viewModelScope, SharingStarted.Lazily, _state.value)

    private suspend fun getRelated(id: Long, target: CommentDto): CommentDto? = try {
        Network.topics.getComment(id).takeIf {
            it.id == id && it.commentableId == target.commentableId && it.commentableType == target.commentableType
        }
    } catch (e: ClientRequestException) {
        if (e.response.status == HttpStatusCode.NotFound || e.response.status == HttpStatusCode.Forbidden) null
        else throw e
    }

    fun retry() {
        if (_state.value.response is Response.Error) {
            load()
        }
    }

    private fun load() {
        _state.value = CommentThreadState()

        viewModelScope.launch {
            try {
                val target = Network.topics.getComment(commentId)
                if (target.id != commentId || target.commentableId <= 0) {
                    throw IllegalStateException()
                }

                val parent = reference.find(target.body)
                    ?.groupValues
                    ?.get(1)
                    ?.toLongOrNull()
                    ?.takeIf { it in 1 until commentId }
                    ?.let { getRelated(it, target) }

                val root = parent ?: target
                val selected = target.mapper()

                val ids = replies.find(root.body)
                    ?.groupValues
                    ?.get(1)
                    ?.splitToSequence(',')
                    .orEmpty()
                    .mapNotNullTo(HashSet()) { value ->
                        value.toLongOrNull()?.takeIf { it > root.id && it != commentId }
                    }
                    .sortedDescending()

                val rootComment = parent?.mapper() ?: selected
                selectedComment = target
                pending.addAll(ids)

                _state.value = CommentThreadState(
                    response = Response.Success(rootComment),
                    topicId = target.commentableId.takeIf { target.commentableType == "Topic" },
                    answers = if (parent == null) emptyList() else listOf(selected),
                    replyUser = selected,
                    hasMore = pending.isNotEmpty(),
                    scrollTo = commentId
                )

                loadMore()
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                ensureActive()
                _state.value = CommentThreadState(response = Response.Error(e))
            }
        }
    }

    fun loadMore() {
        val target = selectedComment ?: return
        if (_state.value.loadingMore || pending.isEmpty()) return
        _state.update {
            it.copy(
                loadingMore = true,
                loadFailed = false
            )
        }

        viewModelScope.launch {
            try {
                val ids = pending.take(4)
                val items = coroutineScope {
                    ids.map { id ->
                        async { getRelated(id, target)?.mapper() }
                    }.awaitAll().filterNotNull()
                }

                repeat(ids.size) { pending.removeFirst() }
                _state.update {
                    it.copy(
                        answers = mergeAnswers(it.answers, items),
                        hasMore = pending.isNotEmpty(),
                        loadingMore = false
                    )
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                ensureActive()
                _state.update {
                    it.copy(
                        loadingMore = false,
                        loadFailed = true
                    )
                }
            }
        }
    }

    private fun mergeAnswers(answers: List<Comment>, items: List<Comment>): List<Comment> {
        if (items.isEmpty()) return answers

        return buildList(answers.size + items.size) {
            var index = 0
            for (item in items.asReversed()) {
                while (index < answers.size && answers[index].id < item.id) {
                    add(answers[index++])
                }
                if (answers.getOrNull(index)?.id == item.id) index++
                add(item)
            }

            while (index < answers.size) {
                add(answers[index++])
            }
        }
    }

    fun replyTo(comment: Comment) {
        if (!_state.value.sending) {
            _state.update {
                it.copy(
                    replyUser = comment,
                    sendFailed = false
                )
            }
        }
    }

    fun hideError() = _state.update { it.copy(sendFailed = false) }

    fun onScrolled(id: Long) = _state.update {
        if (it.scrollTo == id) it.copy(scrollTo = null)
        else it
    }

    fun send() {
        val target = selectedComment ?: return
        val user = _state.value.replyUser ?: return
        val text = input.text.trim().toString()

        if (_state.value.sending || text.isEmpty()) return
        _state.update {
            it.copy(
                sending = true,
                sendFailed = false
            )
        }

        viewModelScope.launch {
            try {
                val request = CommentToCreate(
                    comment = CommentToCreate.Comment(
                        body = user.replyBody(text),
                        commentableId = target.commentableId.toString(),
                        commentableType = target.commentableType,
                        isOfftopic = "false"
                    )
                )
                val result = Network.profile.createComment(request)
                if (result.status != HttpStatusCode.Created) {
                    throw IllegalStateException("Ошибка при отправке комментария: ${result.status}")
                }

                val created = result.body<CommentDto>().mapper()

                input.clearText()
                _state.update {
                    it.copy(
                        answers = mergeAnswers(it.answers, listOf(created)),
                        scrollTo = created.id,
                        sending = false
                    )
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                ensureActive()
                _state.update {
                    it.copy(
                        sending = false,
                        sendFailed = true
                    )
                }
            }
        }
    }
}