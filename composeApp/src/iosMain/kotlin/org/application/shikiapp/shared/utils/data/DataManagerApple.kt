@file:OptIn(ExperimentalForeignApi::class)

package org.application.shikiapp.shared.utils.data

import kotlinx.cinterop.ExperimentalForeignApi
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.usePinned
import kotlinx.coroutines.suspendCancellableCoroutine
import platform.Foundation.NSData
import platform.Foundation.dataWithBytes
import platform.Photos.PHAssetCreationRequest
import platform.Photos.PHAssetResourceCreationOptions
import platform.Photos.PHAssetResourceTypePhoto
import platform.Photos.PHPhotoLibrary
import platform.UniformTypeIdentifiers.UTType
import platform.UniformTypeIdentifiers.UTTypeImage
import platform.UniformTypeIdentifiers.conformsToType

class DataManagerApple : IDataManager {
    override suspend fun saveImage(bytes: ByteArray, name: String): Boolean {
        if (bytes.isEmpty()) return false

        val data = bytes.usePinned { pinned ->
            NSData.dataWithBytes(pinned.addressOf(0), bytes.size.toULong())
        }

        val extension = getImageExtension(bytes, name)
        val fileName = getImageName(name, extension)

        val options = PHAssetResourceCreationOptions()
        options.originalFilename = fileName.ifBlank { null }

        val type = if (extension.isNotEmpty()) UTType.typeWithFilenameExtension(extension) else null
        if (type != null && type.conformsToType(UTTypeImage)) {
            options.uniformTypeIdentifier = type.identifier
        }

        return suspendCancellableCoroutine { continuation ->
            PHPhotoLibrary.sharedPhotoLibrary().performChanges(
                changeBlock = {
                    PHAssetCreationRequest.creationRequestForAsset()
                        .addResourceWithType(PHAssetResourceTypePhoto, data, options)
                },
                completionHandler = { success, _ ->
                    continuation.resume(success) { _, _, _ -> }
                }
            )
        }
    }
}