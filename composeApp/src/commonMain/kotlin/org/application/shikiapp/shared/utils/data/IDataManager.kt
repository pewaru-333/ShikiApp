package org.application.shikiapp.shared.utils.data

import io.ktor.client.request.prepareGet
import io.ktor.client.statement.readRawBytes
import io.ktor.http.HttpStatusCode
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.utils.BLANK
import kotlin.coroutines.cancellation.CancellationException
import kotlin.time.Clock

interface IDataManager {
    suspend fun saveImage(bytes: ByteArray, name: String): Boolean

    suspend fun downloadImage(url: String) = try {
        Network.baseClient.prepareGet(url).execute { response ->
            if (response.status != HttpStatusCode.OK) return@execute false

            val name = response.call.request.url.segments
                .lastOrNull()
                ?.takeIf(String::isNotBlank)
                ?: "img_${Clock.System.now().toEpochMilliseconds()}.jpg"

            saveImage(response.readRawBytes(), name)
        }
    } catch (e: CancellationException) {
        throw e
    } catch (_: Exception) {
        false
    }

    fun getImageName(name: String, extension: String): String {
        if (extension.isEmpty()) return name

        val suffix = ".$extension"
        return if (name.endsWith(suffix, ignoreCase = true)) name
        else name.substringBeforeLast('.') + suffix
    }

    fun getImageExtension(bytes: ByteArray, name: String) = getImageExtension(bytes)
        ?: name.substringAfterLast('.', BLANK).lowercase()

    fun getImageExtension(bytes: ByteArray): String? {
        if (bytes.size < 12) return null

        return when {
            bytes[0] == 0xFF.toByte() &&
                    bytes[1] == 0xD8.toByte() &&
                    bytes[2] == 0xFF.toByte() -> "jpg"

            bytes[0] == 0x89.toByte() &&
                    bytes[1] == 0x50.toByte() &&
                    bytes[2] == 0x4E.toByte() &&
                    bytes[3] == 0x47.toByte() &&
                    bytes[4] == 0x0D.toByte() &&
                    bytes[5] == 0x0A.toByte() &&
                    bytes[6] == 0x1A.toByte() &&
                    bytes[7] == 0x0A.toByte() -> "png"

            bytes[0] == 'G'.code.toByte() &&
                    bytes[1] == 'I'.code.toByte() &&
                    bytes[2] == 'F'.code.toByte() &&
                    bytes[3] == '8'.code.toByte() &&
                    (bytes[4] == '7'.code.toByte() || bytes[4] == '9'.code.toByte()) &&
                    bytes[5] == 'a'.code.toByte() -> "gif"

            bytes[0] == 'R'.code.toByte() &&
                    bytes[1] == 'I'.code.toByte() &&
                    bytes[2] == 'F'.code.toByte() &&
                    bytes[3] == 'F'.code.toByte() &&
                    bytes[8] == 'W'.code.toByte() &&
                    bytes[9] == 'E'.code.toByte() &&
                    bytes[10] == 'B'.code.toByte() &&
                    bytes[11] == 'P'.code.toByte() -> "webp"

            else -> null
        }
    }
}