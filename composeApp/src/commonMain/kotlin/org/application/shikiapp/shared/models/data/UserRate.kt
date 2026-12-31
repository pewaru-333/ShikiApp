package org.application.shikiapp.shared.models.data

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

@Serializable
class UserRateItem(
    val id: Long,
    val score: Int,
    val status: String,
    val text: String?,
    // @SerialName("text_html") val textHtml: String?,
    val rewatches: Int,
    val episodes: Int?,
    val chapters: Int?,
    val volumes: Int?,
    @SerialName("created_at") val createdAt: String,
    @SerialName("updated_at") val updatedAt: String,
    val anime: AnimeBasic?,
    val manga: MangaBasic?
)

@Serializable
class UserRate(
    val id: Long,
    // @SerialName("user_id") val userId: Long?,
    // @SerialName("target_id") val targetId: Long?,
    // @SerialName("target_type") val targetType: String?,
    val score: Int,
    val status: String,
    val rewatches: Int?,
    val episodes: Int?,
    val volumes: Int?,
    val chapters: Int?,
    val text: String?
    // @SerialName("text_html") val textHtml: String?,
    // @SerialName("created_at") val createdAt: String?,
    // @SerialName("updated_at") val updatedAt: String?
)

@Serializable
data class NewRate(
    @SerialName("user_id") val userId: Long? = null,
    @SerialName("target_id") val targetId: Long? = null,
    @SerialName("target_type") val targetType: String? = null,
    val status: String? = null,
    val score: String? = null,
    val chapters: String? = null,
    val episodes: String? = null,
    val volumes: String? = null,
    val rewatches: String? = null,
    val text: String? = null
)