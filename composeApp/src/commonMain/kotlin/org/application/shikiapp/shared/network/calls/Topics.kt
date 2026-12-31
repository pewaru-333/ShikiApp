package org.application.shikiapp.shared.network.calls

import io.ktor.client.HttpClient
import io.ktor.client.call.body
import io.ktor.client.plugins.expectSuccess
import io.ktor.client.request.get
import io.ktor.client.request.parameter
import org.application.shikiapp.shared.models.data.Comment
import org.application.shikiapp.shared.models.data.News
import org.application.shikiapp.shared.models.data.Topic

class Topics(private val client: HttpClient) {
    suspend fun getNewsList(page: Int, limit: Int) = client.get("topics") {
        parameter("forum", "news")
        parameter("page", page)
        parameter("limit", limit)
    }.body<List<News>>()

    suspend fun getClubTopics(clubId: Long, page: Int, limit: Int, type: String? = null) = client.get("topics") {
        parameter("linked_type", "Club")
        parameter("linked_id", clubId)
        parameter("page", page)
        parameter("limit", limit)
        parameter("type", type)
    }.body<List<News>>()

    suspend fun getClubMainTopic(clubId: Long, topicId: Long) = getClubTopics(
        clubId = clubId,
        page = 1,
        limit = 1,
        type = "Topics::EntryTopics::ClubTopic"
    ).firstOrNull { it.id == topicId }

    suspend fun getTopic(id: Long) = client.get("topics/$id").body<News>()

    suspend fun getTopicsUpdates(page: Int, limit: Int) = client.get("topics/updates") {
        parameter("page", page)
        parameter("limit", limit)
    }.body<List<Topic>>()

    suspend fun getComment(id: Long) = client.get("comments/$id") { expectSuccess = true }.body<Comment>()

    suspend fun getComments(
        id: Long?,
        type: String,
        page: Int,
        limit: Int,
        desc: Int = 1
    ) = client.get("comments") {
        parameter("commentable_id", id)
        parameter("commentable_type", type)
        parameter("page", page)
        parameter("limit", limit)
        parameter("desc", desc)
    }.body<List<Comment>>()
}