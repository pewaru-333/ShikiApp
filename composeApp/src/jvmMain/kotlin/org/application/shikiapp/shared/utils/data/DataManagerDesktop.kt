package org.application.shikiapp.shared.utils.data

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.application.shikiapp.shared.di.AppConfig
import org.application.shikiapp.shared.platform.Platform
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.Path
import java.nio.file.StandardCopyOption.ATOMIC_MOVE
import java.nio.file.StandardCopyOption.REPLACE_EXISTING
import kotlin.coroutines.cancellation.CancellationException
import kotlin.io.path.createDirectories
import kotlin.io.path.deleteIfExists
import kotlin.io.path.writeBytes

class DataManagerDesktop : IDataManager {
    private val picturesDir = Path.of(Platform.getUserHome(), "Pictures", AppConfig.userAgent)
        .toAbsolutePath()
        .normalize()

    override suspend fun saveImage(bytes: ByteArray, name: String): Boolean {
        if (name.isBlank() || name == "." || name == ".." || '/' in name || '\\' in name) {
            return false
        }

        val extension = getImageExtension(bytes) ?: return false
        val fileName = getImageName(name, extension)

        return withContext(Dispatchers.IO) {
            try {
                val relativePath = Path.of(fileName)
                if (relativePath.root != null) return@withContext false

                picturesDir.createDirectories()

                val file = picturesDir.resolve(relativePath)
                val temp = Files.createTempFile(picturesDir, "image-", ".tmp")

                try {
                    temp.writeBytes(bytes)
                    ensureActive()

                    try {
                        Files.move(temp, file, ATOMIC_MOVE)
                    } catch (_: AtomicMoveNotSupportedException) {
                        Files.move(temp, file, REPLACE_EXISTING)
                    }
                } finally {
                    temp.deleteIfExists()
                }

                true
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                false
            }
        }
    }
}