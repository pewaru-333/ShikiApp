package org.application.shikiapp.shared.models.ui.mappers

import org.application.shikiapp.shared.models.data.News
import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.ui.CommentContent
import org.application.shikiapp.shared.utils.ui.Formatter

suspend fun News.mapper(includePoster: Boolean = true): org.application.shikiapp.shared.models.ui.list.News {
    val posterUrl = if (includePoster) {
        when (val poster = Formatter.getLinks("$htmlBody\n$htmlFooter").third) {
            is CommentContent.VideoContent -> poster.previewUrl
            is CommentContent.ImageContent -> poster.previewUrl
            else -> BLANK
        }
    } else {
        null
    }

    return org.application.shikiapp.shared.models.ui.list.News(
        id = id,
        title = topicTitle,
        poster = posterUrl,
        date = Formatter.convertDate(createdAt),
        author = user.nickname,
        commentsCount = commentsCount
    )
}