package org.application.shikiapp.shared.models.ui.mappers

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.application.shikiapp.shared.models.data.Club
import org.application.shikiapp.shared.models.data.ClubImages
import org.application.shikiapp.shared.models.ui.list.BasicContent
import org.application.shikiapp.shared.utils.ui.HtmlParser

suspend fun Club.mapper() = org.application.shikiapp.shared.models.ui.Club(
    name = name,
    image = logo.original,
    description = withContext(Dispatchers.Default) { HtmlParser.parseComment(descriptionHtml.orEmpty()) },
    mainTopicId = mainTopicId?.takeIf { it > 0L },
    isCensored = isCensored,
    joinPolicy = joinPolicy,
    commentPolicy = commentPolicy
)

fun Club.toContent() = BasicContent(
    id = id.toString(),
    title = name,
    poster = logo.main.orEmpty()
)

fun ClubImages.toContent() = BasicContent(
    id = id.toString(),
    title = mainUrl.orEmpty(),
    poster = originalUrl.orEmpty()
)