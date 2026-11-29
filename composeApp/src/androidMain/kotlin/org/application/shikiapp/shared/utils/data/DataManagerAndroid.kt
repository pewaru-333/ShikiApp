package org.application.shikiapp.shared.utils.data

import android.content.ContentResolver
import android.content.ContentValues
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import android.webkit.MimeTypeMap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.application.shikiapp.shared.di.AppConfig
import kotlin.coroutines.cancellation.CancellationException

class DataManagerAndroid(private val resolver: ContentResolver) : IDataManager {
    override suspend fun saveImage(bytes: ByteArray, name: String): Boolean {
        if (bytes.isEmpty() || name.isBlank() || name == "." || name == ".." || '/' in name || '\\' in name) {
            return false
        }

        val extension = getImageExtension(bytes, name)

        val mimeType = MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension)
        if (mimeType == null || !mimeType.startsWith("image/")) return false

        val fileName = getImageName(name, extension)

        return withContext(Dispatchers.IO) {
            var pendingUri: Uri? = null

            try {
                val values = ContentValues().apply {
                    put(MediaStore.MediaColumns.DISPLAY_NAME, fileName)
                    put(MediaStore.MediaColumns.MIME_TYPE, mimeType)
                }
                val collection = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    values.put(MediaStore.MediaColumns.RELATIVE_PATH, "${Environment.DIRECTORY_PICTURES}/${AppConfig.userAgent}")
                    values.put(MediaStore.MediaColumns.IS_PENDING, 1)
                    MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY)
                } else {
                    MediaStore.Images.Media.EXTERNAL_CONTENT_URI
                }

                val uri = resolver.insert(collection, values) ?: return@withContext false
                pendingUri = uri

                resolver.openOutputStream(uri)?.use { it.write(bytes) } ?: return@withContext false

                ensureActive()

                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    values.clear()
                    values.put(MediaStore.MediaColumns.IS_PENDING, 0)
                    if (resolver.update(uri, values, null, null) != 1) {
                        return@withContext false
                    }
                }

                pendingUri = null
                true
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                false
            } finally {
                if (pendingUri != null) {
                    try {
                        resolver.delete(pendingUri, null, null)
                    } catch (_: Exception) {
                    }
                }
            }
        }
    }
}