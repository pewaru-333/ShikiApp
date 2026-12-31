package org.application.shikiapp.shared.models.states

import org.application.shikiapp.shared.models.ui.Comment
import org.application.shikiapp.shared.network.response.Response

data class CommentThreadState(
    val response: Response<Comment, Exception> = Response.Loading,
    val topicId: Long? = null,
    val answers: List<Comment> = emptyList(),
    val replyUser: Comment? = null,
    val hasMore: Boolean = false,
    val loadingMore: Boolean = false,
    val loadFailed: Boolean = false,
    val sending: Boolean = false,
    val sendFailed: Boolean = false,
    val scrollTo: Long? = null
)