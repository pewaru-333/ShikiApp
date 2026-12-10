@file:OptIn(ExperimentalMaterial3ExpressiveApi::class)

package org.application.shikiapp.shared.utils.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.MutableTransitionState
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.UriHandler
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import io.ktor.http.URLBuilder
import io.ktor.util.generateNonceSuspend
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.application.shikiapp.shared.di.AppConfig
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.network.client.AnimeLibAuth
import org.application.shikiapp.shared.network.client.ApiRoutes
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.getFullscreenDialogProperties
import org.application.shikiapp.shared.utils.navigation.ExternalUriHandler
import org.application.shikiapp.shared.utils.rememberToastState
import org.jetbrains.compose.resources.getString
import org.jetbrains.compose.resources.stringResource
import shikiapp.composeapp.generated.resources.*

@Composable
fun rememberAuthLauncher(uriHandler: UriHandler): AuthLauncher {
    val mutex = remember(::Mutex)
    val scope = rememberCoroutineScope()
    val toast = rememberToastState()
    val isWebView = preferAuthWebView()

    var preparing by remember { mutableStateOf(false) }
    var authUri by remember { mutableStateOf(BLANK) }
    var active by remember { mutableStateOf(false) }
    var ready by remember { mutableStateOf(false) }
    var proxyPort by remember { mutableStateOf<Int?>(null) }

    val visibility = remember { MutableTransitionState(false) }
    val dialogVisible = visibility.currentState || visibility.targetState || !visibility.isIdle

    LaunchedEffect(active) {
        visibility.targetState = active
    }

    LaunchedEffect(dialogVisible) {
        if (!dialogVisible) return@LaunchedEffect

        snapshotFlow { visibility.isIdle && visibility.currentState }
            .first { it }

        mutex.withLock {
            ready = false

            try {
                proxyPort = Network.startAuthProxy()
                ready = true
                awaitCancellation()
            } catch (error: CancellationException) {
                throw error
            } catch (_: Exception) {
                active = false
                toast.onShow(Res.string.text_error_login_page)
            } finally {
                ready = false
                withContext(NonCancellable) {
                    try {
                        Network.stopAuthProxy()
                    } catch (_: Exception) {

                    }
                }
            }
        }
    }

    if (dialogVisible) {
        Dialog(
            onDismissRequest = { active = false },
            properties = getFullscreenDialogProperties()
        ) {
            AnimatedVisibility(
                visibleState = visibility,
                modifier = Modifier.fillMaxSize(),
                enter = fadeIn(tween(200)),
                exit = fadeOut(tween(180))
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxSize()
                        .background(MaterialTheme.colorScheme.surface)
                        .safeDrawingPadding()
                        .imePadding()
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth()
                            .heightIn(min = 64.dp)
                            .padding(16.dp, 8.dp)
                    ) {
                        Text(
                            text = stringResource(Res.string.text_login),
                            modifier = Modifier.weight(1f),
                            style = MaterialTheme.typography.titleLarge
                        )
                        TextButton(
                            onClick = { active = false },
                            content = { Text(stringResource(Res.string.text_dismiss)) }
                        )
                    }
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .weight(1f)
                            .fillMaxWidth()
                    ) {
                        if (ready) {
                            AuthWebView(
                                url = authUri,
                                proxyPort = proxyPort,
                                onCallback = { url ->
                                    scope.launch {
                                        if (active) {
                                            active = false
                                            ExternalUriHandler.onNewUri(url)
                                        }
                                    }
                                },
                                onError = {
                                    scope.launch {
                                        if (active) {
                                            active = false
                                            toast.onShow(Res.string.text_error_login_page)
                                        }
                                    }
                                }
                            )
                        } else {
                            LoadingIndicator()
                        }
                    }
                }
            }
        }
    }

    return object : AuthLauncher {
        override val usesWebView get() = isWebView || Network.requiresAuthProxy
        override val isAvailable = isAuthLoginAvailable()
        override val isLaunching get() = preparing || active || dialogVisible

        override fun launch() {
            if (!isAvailable || isLaunching) return
            preparing = true

            scope.launch {
                try {
                    authUri = if (AppConfig.usePkce) {
                        val state = generateNonceSuspend(40)
                        val verifier = generateNonceSuspend(64)
                        Preferences.saveAuthAttempt(state, verifier)
                        ApiRoutes.authUri(AppConfig.baseUrl, state, verifier)
                    } else {
                        ApiRoutes.authUri(Network.baseUrlResolver.resolve())
                    }

                    if (!isAuthLoginAvailable()) {
                        toast.onShow(Res.string.text_error_login_page)
                        return@launch
                    }
                    if (usesWebView) active = true
                    else uriHandler.openUri(authUri)
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    toast.onShow(Res.string.text_error_login_page)
                } finally {
                    preparing = false
                }
            }
        }
    }
}

@Composable
fun AnimeLibLoginScreen(code: String?, state: String?, error: String?, onBack: () -> Unit) {
    val toast = rememberToastState()

    Box(Modifier.fillMaxSize(), Alignment.Center) {
        LoadingIndicator()
    }

    LaunchedEffect(code, state, error) {
        val builder = URLBuilder(ApiRoutes.REDIRECT_URI_LIB)
        val parameters = builder.parameters

        if (code != null) parameters.append("code", code)
        if (state != null) parameters.append("state", state)
        if (error != null) parameters.append("error", error)

        if (AnimeLibAuth.handleCallback(builder.buildString()) == false) {
            toast.onShow(
                text = getString(
                    resource = if (error == "access_denied") Res.string.text_login_cancelled
                    else Res.string.text_error_login
                )
            )
        }

        onBack()
    }
}

internal fun isAuthCallback(url: String): Boolean =
    url.substringBefore('?').substringBefore('#') ==
        AppConfig.redirectUri.substringBefore('?').substringBefore('#')

internal expect fun isAuthLoginAvailable(): Boolean

@Composable
internal expect fun preferAuthWebView(): Boolean

@Composable
internal expect fun AuthWebView(
    url: String,
    proxyPort: Int?,
    onCallback: (String) -> Unit,
    onError: () -> Unit
)
