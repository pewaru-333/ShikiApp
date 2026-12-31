package org.application.shikiapp.shared.events

sealed interface CommentResult {
    data object Saved : CommentResult
    data class Deleted(val id: Long) : CommentResult
    data object Error : CommentResult
}