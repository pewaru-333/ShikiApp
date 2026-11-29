package org.application.shikiapp.shared.utils.player

import com.sun.net.httpserver.HttpExchange
import com.sun.net.httpserver.HttpServer
import io.ktor.http.*
import io.ktor.http.header.AcceptEncoding
import org.application.shikiapp.shared.utils.BLANK
import java.io.BufferedInputStream
import java.net.InetSocketAddress
import java.net.URI
import java.net.http.HttpClient
import java.net.http.HttpRequest
import java.net.http.HttpResponse
import java.time.Duration
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger

internal class MediaProxy(url: String, headers: Map<String, String>) : AutoCloseable {
    private val sequence = AtomicInteger()
    private val resources = ConcurrentHashMap<String, URI>()
    private val paths = ConcurrentHashMap<URI, String>()
    private val executor = Executors.newVirtualThreadPerTaskExecutor()
    private val source = URI.create(url).also {
        require(it.scheme == URLProtocol.HTTPS.name || it.scheme == URLProtocol.HTTP.name)
    }
    private val requestHeaders = headers.mapNotNull { (name, value) ->
        val normalizedName = name.lowercase()
        if (normalizedName in excludedHeaders) null
        else RequestHeader(name, value, normalizedName in credentialHeaders)
    }
    private val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
    private val client = HttpClient.newBuilder()
        .connectTimeout(Duration.ofSeconds(10))
        .followRedirects(HttpClient.Redirect.NEVER)
        .build()
    private val prefix = "/${UUID.randomUUID()}/"

    val url = "${URLProtocol.HTTP.name}://127.0.0.1:${server.address.port}${register(source)}"

    init {
        server.executor = executor
        server.createContext(prefix, ::serve)
        server.start()
    }

    private fun register(uri: URI): String {
        require(uri.host != null && (uri.scheme == URLProtocol.HTTPS.name || uri.scheme == URLProtocol.HTTP.name))

        return paths.computeIfAbsent(uri) { target ->
            val path = target.path
            val extension = when {
                path.endsWith(".m3u8", ignoreCase = true) -> ".m3u8"
                path.endsWith(".mp4", ignoreCase = true) -> ".mp4"
                else -> BLANK
            }

            val key = "${sequence.getAndIncrement()}$extension"
            resources[key] = target
            "$prefix$key"
        }
    }

    private fun serve(exchange: HttpExchange) {
        try {
            val method = exchange.requestMethod
            val isHead = method == HttpMethod.Head.value
            if (method != HttpMethod.Get.value && !isHead) {
                exchange.sendResponseHeaders(HttpStatusCode.MethodNotAllowed.value, -1)
                return
            }

            val resource = resources[exchange.requestURI.path.removePrefix(prefix)] ?: run {
                exchange.sendResponseHeaders(HttpStatusCode.NotFound.value, -1)
                return
            }

            var uri = resource
            var redirects = 0
            while (true) {
                val request = HttpRequest.newBuilder(uri).timeout(Duration.ofSeconds(20))
                val forwardCredentials = sameOrigin(uri)
                for ((name, value, requiresSameOrigin) in requestHeaders) {
                    if (!requiresSameOrigin || forwardCredentials) {
                        request.header(name, value)
                    }
                }

                request.header(HttpHeaders.AcceptEncoding, AcceptEncoding.Identity.acceptEncoding)
                exchange.requestHeaders.getFirst(HttpHeaders.Range)?.let {
                    request.header(HttpHeaders.Range, it)
                }

                if (isHead) {
                    request.method(HttpMethod.Head.value, HttpRequest.BodyPublishers.noBody())
                }

                val response = client.send(request.build(), HttpResponse.BodyHandlers.ofInputStream())
                response.body().use { input ->
                    val status = response.statusCode()
                    if (status in redirectStatuses) {
                        check(redirects < maxRedirects)
                        val location = response.headers()
                            .firstValue(HttpHeaders.Location)
                            .orElse(null)
                            ?: throw IllegalStateException()

                        val next = resolveUri(uri, location)
                        require(next.scheme == URLProtocol.HTTPS.name || next.scheme == URLProtocol.HTTP.name)
                        require(uri.scheme != URLProtocol.HTTPS.name || next.scheme == URLProtocol.HTTPS.name)
                        uri = next
                        redirects++
                        return@use
                    }

                    if (isHead) {
                        copyHeaders(exchange, response)
                        val type = exchange.responseHeaders.getFirst(HttpHeaders.ContentType)?.substringBefore(';')?.trim()?.lowercase()
                        if (status == HttpStatusCode.OK.value &&
                            (resource.hasPlaylistExtension() || uri.hasPlaylistExtension() || type in playlistTypes)
                        ) {
                            exchange.responseHeaders.remove(HttpHeaders.ContentLength)
                        }
                        exchange.sendResponseHeaders(status, -1)
                        return
                    }

                    val buffered = BufferedInputStream(input)
                    val isPlaylist = status == HttpStatusCode.OK.value && run {
                        buffered.mark(16)
                        val beginning = buffered.readNBytes(10).toString(Charsets.UTF_8).removePrefix("\uFEFF")
                        buffered.reset()
                        beginning.startsWith("#EXTM3U")
                    }

                    if (isPlaylist) {
                        val base = uri
                        val playlist = buffered.bufferedReader(Charsets.UTF_8)
                            .lineSequence()
                            .mapIndexed { index, line -> if (index == 0) line.removePrefix("\uFEFF") else line }
                            .joinToString(separator = "\n", postfix = "\n") { line ->
                                when {
                                    line.isBlank() -> line
                                    line.startsWith('#') -> uriAttribute.replace(line) { match ->
                                        val uri = register(resolveUri(base, match.groupValues[1]))
                                        "URI=\"$uri\""
                                    }
                                    else -> register(resolveUri(base, line.trim()))
                                }
                            }
                            .toByteArray(Charsets.UTF_8)

                        exchange.responseHeaders.set(HttpHeaders.ContentType, "application/vnd.apple.mpegurl")
                        exchange.sendResponseHeaders(HttpStatusCode.OK.value, playlist.size.toLong())
                        exchange.responseBody.write(playlist)
                    } else {
                        copyHeaders(exchange, response)
                        if (!exchange.responseHeaders.containsKey(HttpHeaders.ContentType)) {
                            exchange.responseHeaders.set(HttpHeaders.ContentType, ContentType.Application.OctetStream.toString())
                        }

                        val length = response.headers()
                            .firstValueAsLong(HttpHeaders.ContentLength)
                            .orElse(-1)

                        val responseLength = if (length > 0) length else if (length == 0L) -1 else 0
                        exchange.sendResponseHeaders(status, responseLength)
                        if (length != 0L) buffered.copyTo(exchange.responseBody)
                    }

                    return
                }
            }
        } catch (_: Exception) {
            if (exchange.responseCode == -1) {
                runCatching { exchange.sendResponseHeaders(HttpStatusCode.BadGateway.value, -1) }
            }
        } finally {
            exchange.close()
        }
    }

    private fun URI.hasPlaylistExtension() = path.endsWith(".m3u8", ignoreCase = true) ||
            path.endsWith(".m3u", ignoreCase = true)

    private fun resolveUri(base: URI, reference: String): URI {
        if (!reference.startsWith('?')) return base.resolve(reference)
        val path = base.toASCIIString().substringBefore('#').substringBefore('?')
        return URI.create(path + reference)
    }

    private fun sameOrigin(uri: URI) = uri.scheme.equals(source.scheme, true) &&
            uri.host.equals(source.host, true) &&
            defaultPort(uri) == defaultPort(source)

    private fun defaultPort(uri: URI) = if (uri.port >= 0) uri.port
    else if (uri.scheme == URLProtocol.HTTPS.name) URLProtocol.HTTPS.defaultPort
    else URLProtocol.HTTP.defaultPort

    private fun copyHeaders(exchange: HttpExchange, response: HttpResponse<*>) {
        for (name in listOf(HttpHeaders.ContentType, HttpHeaders.ContentLength, HttpHeaders.ContentRange, HttpHeaders.AcceptRanges)) {
            response.headers().firstValue(name).ifPresent { exchange.responseHeaders.set(name, it) }
        }
    }

    override fun close() {
        server.stop(0)
        executor.shutdownNow()
        client.shutdownNow()
    }

    private data class RequestHeader(val name: String, val value: String, val sameOrigin: Boolean)

    companion object {
        private const val maxRedirects = 5
        private val playlistTypes = setOf("application/vnd.apple.mpegurl", "application/x-mpegurl", "audio/mpegurl", "audio/x-mpegurl")
        private val uriAttribute = Regex("URI=\"([^\"]+)\"")
        private val excludedHeaders = listOf(HttpHeaders.Host, HttpHeaders.Connection, HttpHeaders.ContentLength, HttpHeaders.Range, HttpHeaders.AcceptEncoding, HttpHeaders.ProxyAuthorization)
            .mapTo(HashSet(), String::lowercase)
        private val credentialHeaders = listOf(HttpHeaders.Authorization, HttpHeaders.Cookie)
            .mapTo(HashSet(), String::lowercase)
        private val redirectStatuses = setOf(
            HttpStatusCode.MovedPermanently.value,
            HttpStatusCode.Found.value,
            HttpStatusCode.SeeOther.value,
            HttpStatusCode.TemporaryRedirect.value,
            HttpStatusCode.PermanentRedirect.value
        )
    }
}