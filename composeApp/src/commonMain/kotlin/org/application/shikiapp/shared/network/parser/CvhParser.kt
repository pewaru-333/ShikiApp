package org.application.shikiapp.shared.network.parser

import io.ktor.client.HttpClient
import io.ktor.client.plugins.expectSuccess
import io.ktor.client.request.get
import io.ktor.client.request.header
import io.ktor.client.request.parameter
import io.ktor.client.statement.bodyAsText
import io.ktor.http.HttpHeaders
import kotlinx.io.IOException
import org.application.shikiapp.shared.models.ui.PlaylistResult
import org.application.shikiapp.shared.models.ui.StreamFormat
import org.application.shikiapp.shared.models.ui.mappers.getQualityMap
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.basicJson

class CvhParser private constructor(client: HttpClient, override val token: String) : BaseParser(client) {
    override suspend fun searchById(id: String): CvhPlaylistResponse {
        val response = client.get("$API_HOST/playlist") {
            expectSuccess = true
            header(HttpHeaders.Origin, origin)
            header(HttpHeaders.Referrer, referer)
            parameter("id", id)
            parameter("pub", "747")
            parameter("aggr", "mali")
        }

        return basicJson.decodeFromString<CvhPlaylistResponse>(response.bodyAsText())
    }

    override suspend fun getPlaylistLink(parseUrl: String, quality: Int): PlaylistResult {
        val request = client.get("$API_HOST/video/$parseUrl") {
            expectSuccess = true
            header(HttpHeaders.Origin, origin)
            header(HttpHeaders.Referrer, referer)
        }
        val sources = basicJson.decodeFromString<CvhVideoResponse>(request.bodyAsText()).sources
        val qualityMap = sources.getQualityMap()
        val dash = sources.dashUrl?.takeIf(String::isNotBlank)
        val hls = sources.hlsUrl?.takeIf(String::isNotBlank)
        val url = qualityMap[quality]
            ?: hls
            ?: dash
            ?: qualityMap.maxByOrNull { it.key }?.value
            ?: throw IOException()

        val format = when (url) {
            dash -> StreamFormat.DASH
            hls -> StreamFormat.HLS
            else -> StreamFormat.MP4
        }

        return PlaylistResult(
            url = url,
            format = format,
            fallbackFormat = StreamFormat.MP4,
            qualityList = if (format == StreamFormat.MP4) qualityMap.keys.sortedDescending() else emptyList(),
            headers = buildMap {
                request.call.request.headers[HttpHeaders.UserAgent]?.let { put(HttpHeaders.UserAgent, it) }
            },
            fallbackUrls = buildList {
                for (value in qualityMap.values) {
                    if (value != url && value !in this) {
                        add(value)
                    }
                }
            }
        )
    }

    companion object {
        private const val API_HOST_ENC = "uggcf://cyncv.pqaivqrbuho.pbz/ncv/i1/cynlre/fi"
        private val API_HOST by lazy { cypher13(API_HOST_ENC) }
        private val origin by lazy { cypher13("uggcf://navzrtb.bet") }
        private val referer by lazy { "$origin/" }

        val instance: CvhParser by lazy { CvhParser(Network.watchClient, BLANK) }
    }
}