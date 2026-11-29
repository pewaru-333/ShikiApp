package org.application.shikiapp.shared.utils.navigation

import org.application.shikiapp.shared.AppServices
import org.application.shikiapp.shared.network.client.ApiRoutes
import org.application.shikiapp.shared.platform.Platform
import java.io.BufferedReader
import java.io.File
import java.io.IOException
import java.net.*
import java.nio.file.Files
import java.util.Base64

// https://github.com/OpenHub-Store/GitHub-Store/blob/f6c83ddf49bf750e4c1491fb063c86ad2aee797c/composeApp/src/jvmMain/kotlin/zed/rainxch/githubstore/DesktopDeepLink.kt
object DesktopDeepLink {
    private const val PORT = 47632
    private const val MAX_URI_BYTES = 8192
    private val loopback = InetAddress.getByName("127.0.0.1")
    private val animeLibRedirect = URI(ApiRoutes.REDIRECT_URI_LIB)

    fun registerUriSchemeIfNeeded(services: AppServices) {
        val config = services.config
        val scheme = URI(config.redirectUri).scheme?.lowercase() ?: return
        val owner = if (config.userAgent == "DarkShiki") "ShikiRip" else config.userAgent
        val schemes = listOf(scheme, animeLibRedirect.scheme)
        if (Platform.isWindows()) registerWindows(owner, schemes)
        else if (Platform.isLinux()) registerLinux(owner, schemes)
    }

    private fun registerWindows(owner: String, schemes: List<String>) {
        val exePath = resolveAppPath() ?: return
        val script = DesktopDeepLink::class.java
            .getResourceAsStream("/deeplink-windows.txt")
            ?.bufferedReader()
            ?.use(BufferedReader::readText)
            ?: return

        runCommand(
            command = listOf(
                "powershell.exe",
                "-NoProfile",
                "-NonInteractive",
                "-EncodedCommand",
                Base64.getEncoder().encodeToString(script.toByteArray(Charsets.UTF_16LE))
            ),
            environment = mapOf(
                "SHIKI_EXE" to exePath,
                "SHIKI_OWNER" to owner,
                "SHIKI_SCHEMES" to schemes.joinToString(",")
            )
        )
    }

    private fun registerLinux(owner: String, schemes: List<String>) {
        val exePath = resolveAppPath() ?: return
        if ('=' in exePath) return

        val homeDir = Platform.getXdgDataHome()
            ?.let(::File)
            ?.takeIf(File::isAbsolute)
            ?: File(Platform.getUserHome(), ".local/share")

        val appsDir = File(homeDir, "applications")
        val desktopFile = File(appsDir, "$owner-deeplink.desktop")
        val mimeTypes = schemes.map { "x-scheme-handler/$it" }

        val template = DesktopDeepLink::class.java
            .getResourceAsStream("/deeplink-linux")
            ?.bufferedReader()
            ?.useLines { it.joinToString("\n") }
            ?: return

        val entry = template
            .replace("@OWNER@", owner)
            .replace("@MIME_TYPES@", mimeTypes.joinToString(separator = ";", postfix = ";"))
            .replace("@EXEC@", execCommand(exePath))

        try {
            if (Files.isSymbolicLink(desktopFile.toPath())) return

            if (!desktopFile.isFile || desktopFile.readText() != entry) {
                Files.createDirectories(appsDir.toPath())
                desktopFile.writeText(entry)
                runCommand(listOf("update-desktop-database", appsDir.absolutePath))
            }
        } catch (_: Exception) {
            return
        }

        val unassigned = mimeTypes.filter(::isLinuxHandlerUnassigned)
        if (unassigned.isNotEmpty()) {
            runCommand(
                command = buildList {
                    add("xdg-mime")
                    add("default")
                    add(desktopFile.name)
                    addAll(unassigned)
                }
            )
        }
    }

    private fun execCommand(path: String) = buildString(path.length + 2) {
        if ('%' in path) append("env ")
        append('"')
        for (character in path) {
            when (character) {
                '\\' -> repeat(4) { append('\\') }
                '"', '$', '`' -> append("\\\\").append(character)
                '%' -> append("%%")
                '\n' -> append("\\n")
                '\r' -> append("\\r")
                '\t' -> append("\\t")
                else -> append(character)
            }
        }
        append('"')
    }

    private fun isLinuxHandlerUnassigned(mimeType: String): Boolean = try {
        val process = ProcessBuilder("xdg-mime", "query", "default", mimeType)
            .redirectError(ProcessBuilder.Redirect.DISCARD)
            .start()

        try {
            val handler = process.inputStream.bufferedReader().use(BufferedReader::readText)
            process.waitFor() == 0 && handler.isBlank()
        } finally {
            if (process.isAlive) {
                process.destroyForcibly()
            }
        }
    } catch (_: IOException) {
        false
    } catch (_: InterruptedException) {
        Thread.currentThread().interrupt()
        false
    }

    fun tryForwardToRunningInstance(uri: String, redirectUri: String): Boolean {
        if (!isLoginUri(uri, URI(redirectUri))) return false

        val payload = "$uri\n".toByteArray(Charsets.UTF_8)
        if (payload.size > MAX_URI_BYTES) return false

        return try {
            Socket().use { socket ->
                socket.connect(InetSocketAddress(loopback, PORT), 500)
                socket.getOutputStream().write(payload)
            }
            true
        } catch (_: IOException) {
            false
        }
    }

    private fun isLoginUri(uri: String, redirectUri: URI): Boolean {
        val url = try {
            URI(uri)
        } catch (_: Exception) {
            return false
        }

        return if (url.rawQuery.isNullOrBlank() || url.rawFragment != null) false
        else url.matchesRedirect(redirectUri) || url.matchesRedirect(animeLibRedirect)
    }

    fun startInstanceListener(redirectUri: String, onUri: (String) -> Unit) {
        val expected = URI(redirectUri)
        val thread = Thread {
            try {
                ServerSocket(PORT, 50, loopback).use { server ->
                    while (true) {
                        val socket = server.accept()

                        try {
                            socket.use { client ->
                                client.soTimeout = 1000
                                val bytes = client.getInputStream().readNBytes(MAX_URI_BYTES + 1)
                                if (bytes.size <= MAX_URI_BYTES) {
                                    val uri = bytes.toString(Charsets.UTF_8)
                                        .removeSuffix("\n")
                                        .removeSuffix("\r")

                                    if (isLoginUri(uri, expected)) {
                                        onUri(uri)
                                    }
                                }
                            }
                        } catch (_: Exception) {
                        }
                    }
                }
            } catch (_: Exception) {
            }
        }

        thread.isDaemon = true
        thread.start()
    }

    private fun runCommand(command: List<String>, environment: Map<String, String> = emptyMap()) {
        val process: Process

        try {
            val pb = ProcessBuilder(command)
                .redirectErrorStream(true)
                .redirectOutput(ProcessBuilder.Redirect.DISCARD)

            if (environment.isNotEmpty()) {
                pb.environment().putAll(environment)
            }

            process = pb.start()
        } catch (_: Exception) {
            return
        }

        try {
            process.waitFor()
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
            process.destroyForcibly()
        }
    }

    private fun resolveAppPath(): String? {
        val appPath = Platform.getPackagedAppPath() ?: return null
        val file = File(appPath)
        return if (file.isAbsolute && file.isFile) file.path else null
    }

    private fun URI.matchesRedirect(expected: URI) =
        scheme.equals(expected.scheme, ignoreCase = true) &&
                rawAuthority.equals(expected.rawAuthority, ignoreCase = true) &&
                rawPath == expected.rawPath
}