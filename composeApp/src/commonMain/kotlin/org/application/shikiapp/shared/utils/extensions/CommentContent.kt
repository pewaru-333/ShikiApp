package org.application.shikiapp.shared.utils.extensions

import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.ResourceText
import org.application.shikiapp.shared.utils.ui.CommentContent
import shikiapp.composeapp.generated.resources.*

fun List<CommentContent>.getLastMessage(): ResourceText = when (val last = lastOrNull()) {
    is CommentContent.ImageContent -> ResourceText.StringResource(Res.string.text_image)
    is CommentContent.QuoteContent -> ResourceText.StringResource(Res.string.text_quote)
    is CommentContent.SpoilerContent -> ResourceText.StringResource(Res.string.text_spoiler_l)
    is CommentContent.VideoContent -> ResourceText.StringResource(Res.string.text_video)
    is CommentContent.TextContent -> ResourceText.StaticString(last.text.text)
    is CommentContent.BanContent -> ResourceText.StaticString(last.reason.text)
    is CommentContent.ListContent, is CommentContent.ListItemContent -> last.items.getLastMessage()
    null -> ResourceText.StaticString(BLANK)
}

fun List<CommentContent>.flattenImages() = buildList {
    this@flattenImages.forEachDeep { item ->
        if (item is CommentContent.ImageContent) add(item)
    }
}

fun List<CommentContent>.flattenText() = buildString {
    this@flattenText.forEachDeep(withSpoilers = false) { item ->
        val text = when (item) {
            is CommentContent.TextContent -> item.text.text
            is CommentContent.BanContent -> item.reason.text
            else -> return@forEachDeep
        }

        if (text.isBlank()) return@forEachDeep
        if (isNotEmpty()) append(' ')
        append(text)
    }
}

private fun List<CommentContent>.forEachDeep(withSpoilers: Boolean = true, action: (CommentContent) -> Unit) {
    for (item in this) {
        if (!withSpoilers && item is CommentContent.SpoilerContent) continue

        action(item)
        if (item.items.isNotEmpty()) {
            item.items.forEachDeep(withSpoilers, action)
        }
    }
}