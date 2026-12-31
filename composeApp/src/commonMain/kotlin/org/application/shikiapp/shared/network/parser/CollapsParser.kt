package org.application.shikiapp.shared.network.parser

import com.fleeksoft.ksoup.Ksoup
import io.ktor.client.HttpClient
import io.ktor.client.request.get
import io.ktor.client.request.parameter
import io.ktor.client.statement.bodyAsText
import io.ktor.http.HttpHeaders
import io.ktor.http.hostWithPortIfSpecified
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.contentOrNull
import org.application.shikiapp.shared.models.ui.PlaylistResult
import org.application.shikiapp.shared.models.ui.SubtitleTrack
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.utils.basicJson

class CollapsParser private constructor(client: HttpClient, override val token: String) : BaseParser(client) {
    override suspend fun searchById(id: String): CollapsTitleDetails {
        val response = client.get("$API_HOST/franchise/details") {
            parameter("token", token)
            parameter("imdb_id", id.removePrefix("tt"))
        }

        return basicJson.decodeFromString<CollapsTitleDetails>(response.bodyAsText())
    }

    override suspend fun getPlaylistLink(parseUrl: String, quality: Int): PlaylistResult {
        val request = client.get(parseUrl)
        val html = request.bodyAsText()

        val url = request.call.request.url
        val seasonNum = url.parameters["season"]?.toIntOrNull()
        val episodeNum = url.parameters["episode"]

        val isMovie = !html.contains("seasons:")
        val mediaJson = extractMedia(html, isMovie) ?: throw Exception()
        (val hls, val dash, val dasha, val cc) = if (isMovie) {
            try {
                basicJson.decodeFromString<CollapsEpisodeData>(mediaJson.replace(Regex("""([{,]\s*)([a-zA-Z0-9_]+)\s*:"""), "$1\"$2\":"))
            } catch (e: Exception) {
                throw Exception(e)
            }
        } else {
            val seasonsData = try {
                basicJson.decodeFromString<List<CollapsSeasonData>>(mediaJson)
            } catch (e: Exception) {
                throw Exception(e)
            }

            val season = if (seasonNum != null) {
                seasonsData.find { it.season == seasonNum }
            } else {
                seasonsData.firstOrNull()
            } ?: throw Exception()

            if (episodeNum != null) {
                season.episodes.find { it.episode == episodeNum }
            } else {
                season.episodes.firstOrNull()
            } ?: throw Exception()
        }

        val subsList = cc.orEmpty().mapNotNull { obj ->
            val name = (obj["name"] as? JsonPrimitive)?.contentOrNull
                ?.trim()
                ?.takeIf(String::isNotEmpty)
                ?: return@mapNotNull null

            val url = (obj["url"] as? JsonPrimitive)?.contentOrNull
                ?.trim()
                ?.replace("\\/", "/")
                ?.takeIf(String::isNotEmpty)
                ?: return@mapNotNull null

            val normalized = if (url.startsWith("//")) "https:$url" else url

            SubtitleTrack(name, normalized)
        }

        val mediaList = listOfNotNull(dasha, dash, hls).mapNotNull { url ->
            val normalized = url.trim().replace("\\/", "/")
            when {
                normalized.isEmpty() -> null
                normalized.startsWith("//") -> "https:$normalized"
                else -> normalized
            }
        }

        if (mediaList.isEmpty()) throw Exception()

        return PlaylistResult(
            url = mediaList[0],
            fallbackUrls = mediaList.drop(1),
            subtitles = subsList,
            headers = buildMap {
                put(HttpHeaders.Origin, "${url.protocol.name}://${url.hostWithPortIfSpecified}")
                put(HttpHeaders.Referrer, url.toString().substringBefore('#'))
                request.call.request.headers[HttpHeaders.UserAgent]?.let { put(HttpHeaders.UserAgent, it) }
            }
        )
    }

    private fun extractMedia(html: String, isMovie: Boolean): String? {
        val targetKey = if (isMovie) "source:" else "seasons:"
        val openBracket = if (isMovie) '{' else '['
        val closeBracket = if (isMovie) '}' else ']'

        val scriptText = Ksoup.parse(html)
            .getElementsByTag("script")
            .firstOrNull { it.data().contains(targetKey) }
            ?.data() ?: return null

        val startIndex = scriptText.indexOf(targetKey)
        if (startIndex == -1) return null

        val blockStart = scriptText.indexOf(openBracket, startIndex)
        if (blockStart == -1) return null

        // По скобкам --> объект --> конец объекта --> конец списка/блока
        var brackets = 0
        var quoteChar: Char? = null
        var isEscaped = false

        for (i in blockStart until scriptText.length) {
            val char = scriptText[i]

            if (isEscaped) {
                isEscaped = false
                continue
            }

            if (char == '\\') {
                isEscaped = true
                continue
            }

            if (quoteChar != null) {
                if (char == quoteChar) {
                    quoteChar = null
                }
            } else {
                when (char) {
                    '"', '\'' -> quoteChar = char
                    openBracket -> brackets++
                    closeBracket -> {
                        if (--brackets == 0) {
                            return scriptText.substring(blockStart, i + 1)
                        }
                    }
                }
            }
        }

        return null
    }

    companion object {
        private const val API_HOST_ENC = "uggcf://ncvpbyyncf.pp"
        private const val TOKEN_ENC = "4p250s7np0n8p8n658p789186o9n58n5"

        private val API_HOST by lazy { cypher13(API_HOST_ENC) }
        private val DECRYPTED_TOKEN by lazy { cypher13(TOKEN_ENC) }

        val instance: CollapsParser by lazy { CollapsParser(Network.watchClient, DECRYPTED_TOKEN) }
    }
}