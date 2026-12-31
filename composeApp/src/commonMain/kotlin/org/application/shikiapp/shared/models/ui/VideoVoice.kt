package org.application.shikiapp.shared.models.ui

import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.ResourceText
import org.application.shikiapp.shared.utils.enums.VideoSource
import shikiapp.composeapp.generated.resources.Res
import shikiapp.composeapp.generated.resources.text_turned_off_short

data class EpisodeModel(
    val number: Int,
    val link: String,
    val title: String? = null,
    val audioTrack: AudioTrack? = null,
    val screenshot: String? = null
)

data class AudioTrack(
    val index: Int,
    val name: String,
    val language: String = BLANK
) {
    fun match(tracks: List<AudioTrack>): AudioTrack {
        if (tracks.isEmpty()) return this

        val code = language.substringBefore('-')
        return tracks.maxBy { (val i = index, val title = name, val lang = language) ->
            val sameName = name.isNotBlank() && name.equals(title, ignoreCase = true)
            val sameLanguage = code.isNotBlank() && code.equals(lang.substringBefore('-'), ignoreCase = true)
            val priority = if (sameName) 4 else 0
            priority + (if (sameLanguage) 2 else 0) + (if (i == index) 1 else 0)
        }
    }
}

data class SubtitleTrack(
    val name: String,
    val url: String
) {
    companion object {
        suspend fun off() = SubtitleTrack(
            url = BLANK,
            name = ResourceText.StringResource(Res.string.text_turned_off_short).asString()
        )
    }
}

data class VideoVoice(
    val id: String,
    val title: ResourceText,
    val hasDubbers: Boolean,
    val hasSubtitles: Boolean,
    val episodes: List<EpisodeModel>,
    val quality: ResourceText?,
    val lastEpisode: Int
) {
    val episodesCount: Int
        get() = episodes.size

    val hasEpisodes: Boolean
        get() = episodesCount > 0
}

data class VideoSourceData(
    val type: VideoSource,
    val voices: List<VideoVoice>
)

enum class StreamFormat { HLS, DASH, MP4 }

data class PlaylistResult(
    val url: String,
    val fallbackUrls: List<String> = emptyList(),
    val qualityList: List<Int> = emptyList(),
    val subtitles: List<SubtitleTrack> = emptyList(),
    val headers: Map<String, String> = emptyMap(),
    val format: StreamFormat? = null,
    val audioTracks: List<AudioTrack> = emptyList(),
    val fallbackFormat: StreamFormat? = null
)