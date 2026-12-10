package org.application.shikiapp.shared.network.client

import io.ktor.http.URLBuilder
import okio.ByteString.Companion.encodeUtf8
import org.application.shikiapp.shared.di.AppConfig

object ApiRoutes {
    val workingBaseUrl: String
        get() = Network.baseUrlResolver.workingUrl ?: AppConfig.baseUrl

    val tokenUrl: String
        get() = "$workingBaseUrl/oauth/token"

    const val REDIRECT_URI_LIB = "ru.libapp.oauth://type/callback"

    fun authUri(baseUrl: String, state: String? = null, verifier: String? = null): String {
        val builder = URLBuilder("${baseUrl.trimEnd('/')}/oauth/authorize")
        val parameters = builder.parameters

        parameters.append("client_id", AppConfig.clientId)
        parameters.append("redirect_uri", AppConfig.redirectUri)
        parameters.append("response_type", "code")
        parameters.append("scope", AppConfig.authScopes.joinToString(" "))

        if (state != null && verifier != null) {
            parameters.append("state", state)
            parameters.append("code_challenge", verifier.encodeUtf8().sha256().base64Url().trimEnd('='))
            parameters.append("code_challenge_method", "S256")
        }

        return builder.buildString()
    }
}