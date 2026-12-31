package org.application.shikiapp.shared.utils.navigation

import kotlinx.serialization.Serializable
import org.application.shikiapp.shared.utils.enums.LinkedType

@Serializable
sealed interface Screen {
    @Serializable
    data class Catalog(
        val studio: String? = null,
        val publisher: String? = null,
        val linkedType: LinkedType? = null,
        val genre: String? = null,
        val showOngoing: Boolean? = null
    ) : Screen

    @Serializable
    object News : Screen

    @Serializable
    object Calendar : Screen

    @Serializable
    object Profile : Screen

    @Serializable
    data class Login(val code: String? = null, val error: String? = null, val state: String? = null) : Screen

    @Serializable
    data class AnimeLibLogin(val code: String? = null, val state: String? = null, val error: String? = null) : Screen

    @Serializable
    data class Anime(val id: String) : Screen

    @Serializable
    data class Manga(val id: String) : Screen

    @Serializable
    data class Character(val id: String) : Screen

    @Serializable
    data class Person(val id: Long) : Screen

    @Serializable
    data class User(val id: Long = 0L, val nickname: String? = null) : Screen

    @Serializable
    data class Club(val id: Long) : Screen

    @Serializable
    data class NewsDetail(val id: Long) : Screen

    @Serializable
    data class CommentThread(val id: Long) : Screen

    @Serializable
    data class UserRates(
        val id: String? = null,
        val type: LinkedType? = null,
        val editable: Boolean = false
    ) : Screen

    @Serializable
    data class Watch(val contentId: String) : Screen
}