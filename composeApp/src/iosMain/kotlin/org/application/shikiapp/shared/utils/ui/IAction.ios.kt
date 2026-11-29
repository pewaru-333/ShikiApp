package org.application.shikiapp.shared.utils.ui

import androidx.compose.runtime.Composable
import platform.Foundation.NSURL
import platform.UIKit.UIApplication

private object AppleLinkHandler : IAction {
    override fun onOpenLink(url: String) {
        val nativeUrl = NSURL.URLWithString(url) ?: return

        UIApplication.sharedApplication.openURL(
            url = nativeUrl,
            options = emptyMap<Any?, Any>(),
            completionHandler = null
        )
    }
}

@Composable
actual fun rememberLinkHandler(): IAction = AppleLinkHandler