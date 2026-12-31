package org.application.shikiapp.shared.utils.ui

import androidx.compose.foundation.text.input.TextFieldState
import org.application.shikiapp.shared.models.ui.Comment
import org.application.shikiapp.shared.utils.extensions.flattenText

internal sealed interface CommentAction {
    val comment: Comment

    class Edit(override val comment: Comment) : CommentAction {
        val input = TextFieldState(comment.commentContent?.flattenText().orEmpty())
    }

    class Reply(override val comment: Comment) : CommentAction
}