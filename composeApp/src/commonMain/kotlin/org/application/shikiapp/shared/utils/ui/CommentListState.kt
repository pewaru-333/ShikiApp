package org.application.shikiapp.shared.utils.ui

import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.text.input.TextFieldState
import androidx.compose.foundation.text.input.clearText
import androidx.compose.runtime.*
import androidx.compose.ui.focus.FocusRequester
import androidx.paging.compose.LazyPagingItems
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.launch
import kotlinx.coroutines.yield
import org.application.shikiapp.shared.events.CommentResult
import org.application.shikiapp.shared.models.ui.Comment
import kotlin.time.Clock

class CommentListState(
    val comments: LazyPagingItems<Comment>,
    val listState: LazyListState,
    private val draft: TextFieldState,
    val focusRequester: FocusRequester,
    private val scope: CoroutineScope
) {
    internal var action by mutableStateOf<CommentAction?>(null)
        private set
    val textFieldState: TextFieldState
        get() = (action as? CommentAction.Edit)?.input ?: draft

    var isOfftopic by mutableStateOf(false)
    var errorTrigger by mutableLongStateOf(0L)
        private set

    fun hideError() {
        errorTrigger = 0L
    }

    internal fun setAction(value: CommentAction?) {
        if (value is CommentAction.Edit) isOfftopic = value.comment.isOfftopic
        else if (action is CommentAction.Edit) isOfftopic = false

        action = value
        hideError()
        if (value != null) focusRequester.requestFocus()
    }

    fun onResult(result: CommentResult) {
        when (result) {
            CommentResult.Saved -> {
                if (action !is CommentAction.Edit) draft.clearText()
                setAction(null)
                isOfftopic = false
                listState.requestScrollToItem(0)
            }

            is CommentResult.Deleted -> {
                if (action?.comment?.id == result.id) setAction(null)
            }

            CommentResult.Error -> {
                errorTrigger = Clock.System.now().toEpochMilliseconds()
            }
        }
    }

    fun refresh() {
        scope.launch {
            if (comments.itemCount > 0) {
                listState.scrollToItem(0)
            }

            yield()

            comments.refresh()
        }
    }
}

@Composable
fun rememberCommentListState(
    list: LazyPagingItems<Comment>,
    onCommentEvent: Flow<CommentResult>,
    listState: LazyListState = rememberLazyListState(),
    scope: CoroutineScope = rememberCoroutineScope()
): CommentListState {
    val state = remember(list, scope) {
        CommentListState(
            comments = list,
            listState = listState,
            draft = TextFieldState(),
            focusRequester = FocusRequester(),
            scope = scope
        )
    }

    LaunchedEffect(state, onCommentEvent) {
        onCommentEvent.collect(state::onResult)
    }

    LaunchedEffect(list.itemCount) {
        if (listState.firstVisibleItemIndex <= 1) {
            listState.requestScrollToItem(0)
        }
    }

    return state
}