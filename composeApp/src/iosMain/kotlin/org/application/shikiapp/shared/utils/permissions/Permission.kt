package org.application.shikiapp.shared.utils.permissions

import androidx.compose.runtime.*
import androidx.lifecycle.compose.LifecycleResumeEffect
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import platform.Foundation.NSURL
import platform.Photos.*
import platform.UserNotifications.UNAuthorizationOptionAlert
import platform.UserNotifications.UNAuthorizationOptionBadge
import platform.UserNotifications.UNAuthorizationOptionSound
import platform.UserNotifications.UNAuthorizationStatusAuthorized
import platform.UserNotifications.UNAuthorizationStatusDenied
import platform.UserNotifications.UNAuthorizationStatusProvisional
import platform.UserNotifications.UNUserNotificationCenter
import platform.UIKit.UIApplication
import platform.UIKit.UIApplicationOpenSettingsURLString


@Stable
class Permission(private val delegate: PermissionDelegate) : PermissionState {
    override var showRationale by mutableStateOf(false)
    override var isGranted by mutableStateOf(delegate.isGranted())

    override fun launchRequest() {
        if (showRationale) {
            openSettings()
            return
        }

        delegate.request {
            refresh()
        }
    }

    override fun refresh() {
        isGranted = delegate.isGranted()
        showRationale = delegate.isDenied()
    }

    override fun openSettings() {
        val url = NSURL(string = UIApplicationOpenSettingsURLString)
        val application = UIApplication.sharedApplication

        if (application.canOpenURL(url)) {
            application.openURL(
                url = url,
                options = emptyMap<Any?, Any>(),
                completionHandler = null
            )
        }
    }
}

@Composable
actual fun rememberPermissionState(permission: PermissionType): PermissionState {
    val permissionState = remember(permission) {
        when (permission) {
            PermissionType.GALLERY -> Permission(GalleryPermissionDelegate())
            PermissionType.NOTIFICATIONS -> Permission(NotificationsPermissionDelegate())
        }
    }

    LifecycleResumeEffect(permission) {
        permissionState.refresh()
        onPauseOrDispose { }
    }

    return permissionState
}

interface PermissionDelegate {
    fun isGranted(): Boolean
    fun isDenied(): Boolean
    fun request(onResult: () -> Unit)
}

internal class NotificationsPermissionDelegate : PermissionDelegate {
    private var granted: Boolean = false
    private var denied: Boolean = false

    init {
        UNUserNotificationCenter.currentNotificationCenter()
            .getNotificationSettingsWithCompletionHandler { settings ->
                val status = settings?.authorizationStatus

                granted = status == UNAuthorizationStatusAuthorized || status == UNAuthorizationStatusProvisional
                denied = status == UNAuthorizationStatusDenied
            }
    }

    override fun isGranted(): Boolean = granted

    override fun isDenied(): Boolean = denied

    override fun request(onResult: () -> Unit) {
        UNUserNotificationCenter.currentNotificationCenter().requestAuthorizationWithOptions(
            options = UNAuthorizationOptionAlert or UNAuthorizationOptionSound or UNAuthorizationOptionBadge,
            completionHandler = { isGranted, _ ->
                granted = isGranted

                dispatch_async(dispatch_get_main_queue()) {
                    onResult()
                }
            }
        )
    }
}

internal class GalleryPermissionDelegate : PermissionDelegate {
    override fun isGranted() = PHPhotoLibrary.authorizationStatusForAccessLevel(PHAccessLevelAddOnly) == PHAuthorizationStatusAuthorized

    override fun isDenied(): Boolean {
        val status = PHPhotoLibrary.authorizationStatusForAccessLevel(PHAccessLevelAddOnly)
        return status == PHAuthorizationStatusDenied || status == PHAuthorizationStatusRestricted
    }

    override fun request(onResult: () -> Unit) = PHPhotoLibrary.requestAuthorizationForAccessLevel(PHAccessLevelAddOnly) { _ ->
        CoroutineScope(Dispatchers.Main).launch {
            onResult()
        }
    }
}