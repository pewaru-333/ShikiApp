package org.application.shikiapp.shared.network.client

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import org.application.shikiapp.shared.utils.data.YggbridgeNativeLoader
import java.io.IOException

internal object DesktopYggdrasilClient : YggdrasilClient {
    private val mutex = Mutex()
    private val native by lazy { YggbridgeNativeLoader.load() }

    private var startedPeers: List<String>? = null

    override fun address(): String = native.address().orEmpty()

    override fun privateKeyPem(): String = native.privateKeyPem().orEmpty()

    override suspend fun start(peers: List<String>, privateKeyPem: String?) {
        val normalizedPeers = peers
            .mapNotNullTo(LinkedHashSet()) { it.trim().takeIf(String::isNotEmpty) }
            .toList()

        withContext(Dispatchers.IO) {
            mutex.withLock {
                if (native.isStarted) {
                    if (startedPeers == normalizedPeers) return@withLock
                    native.stop()?.let { throw IOException(it) }
                }

                val peersJson = Json.encodeToString(normalizedPeers)
                native.start(peersJson, privateKeyPem.orEmpty())?.let { throw IOException(it) }
                startedPeers = normalizedPeers
            }
        }
    }

    override suspend fun startProxy(): Int = withContext(Dispatchers.IO) {
        native.startProxy()?.let { throw IOException(it) }
        native.proxyPort()
    }

    override suspend fun stopProxy() {
        withContext(Dispatchers.IO) {
            native.stopProxy()?.let { throw IOException(it) }
        }
    }

    override suspend fun request(
        method: String,
        url: String,
        headersJson: String,
        body: ByteArray,
        timeoutMillis: Long
    ): YggResponse = withContext(Dispatchers.IO) {
        val response = native.request(method, url, headersJson, body, timeoutMillis)
        YggResponse(response.statusCode(), response.headersJson(), response.body())
    }

    override suspend fun stop() {
        withContext(Dispatchers.IO) {
            mutex.withLock {
                if (native.isStarted) {
                    native.stop()
                }

                startedPeers = null
            }
        }
    }
}