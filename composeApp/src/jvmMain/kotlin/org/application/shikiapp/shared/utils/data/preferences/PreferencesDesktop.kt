package org.application.shikiapp.shared.utils.data.preferences

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.distinctUntilChangedBy
import kotlinx.coroutines.flow.map
import org.application.shikiapp.shared.AppConfig
import org.application.shikiapp.shared.platform.Platform
import java.io.File
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption.ATOMIC_MOVE
import java.nio.file.StandardCopyOption.REPLACE_EXISTING
import java.util.Properties

class PreferencesDesktop(appConfig: AppConfig) : IPreferences {
    private val lock = Any()
    private val userAgent = appConfig.userAgent
    private val prefsDir = if (Platform.isWindows()) {
        File(Platform.getAppData(), userAgent)
    } else {
        File(Platform.getUserHome(), ".config/$userAgent")
    }
    private val prefsFile = File(prefsDir, "preferences_${userAgent.lowercase()}.properties").toPath()
    private val values = MutableStateFlow(load())

    private fun load(): Map<String, String> {
        Files.createDirectories(prefsFile.parent)

        val properties = Properties()
        if (Files.exists(prefsFile)) {
            Files.newInputStream(prefsFile).use(properties::load)
        }

        return properties.stringPropertyNames().associateWith(properties::getProperty)
    }

    override fun getBoolean(key: String, defaultValue: Boolean) = getValue(key, defaultValue, String::toBooleanStrictOrNull)
    override fun getInt(key: String, defaultValue: Int) = getValue(key, defaultValue, String::toIntOrNull)
    override fun getLong(key: String, defaultValue: Long) = getValue(key, defaultValue, String::toLongOrNull)
    override fun getString(key: String, defaultValue: String) = values.value[key] ?: defaultValue

    override fun putBoolean(key: String, value: Boolean) = putString(key, value.toString())
    override fun putInt(key: String, value: Int) = putString(key, value.toString())
    override fun putLong(key: String, value: Long) = putString(key, value.toString())
    override fun putString(key: String, value: String) = setValue(key, value)

    override fun remove(key: String) = setValue(key, null)

    override fun flow(key: String): Flow<Unit> = values
        .distinctUntilChangedBy { it[key] }
        .map { }

    private fun <T> getValue(key: String, defaultValue: T, transform: (String) -> T?): T =
        values.value[key]?.let(transform) ?: defaultValue

    private fun setValue(key: String, value: String?) {
        synchronized(lock) {
            val previous = values.value
            if (previous[key] == value) return

            val updated = previous.toMutableMap()
            if (value == null) {
                updated.remove(key)
            } else {
                updated[key] = value
            }

            save(updated)
            values.value = updated
        }
    }

    private fun save(snapshot: Map<String, String>) {
        val properties = Properties().apply { putAll(snapshot) }
        val temporary = Files.createTempFile(prefsFile.parent, "preferences-", ".tmp")

        try {
            Files.newOutputStream(temporary).use { properties.store(it, null) }

            try {
                Files.move(temporary, prefsFile, ATOMIC_MOVE)
            } catch (_: AtomicMoveNotSupportedException) {
                Files.move(temporary, prefsFile, REPLACE_EXISTING)
            }
        } finally {
            Files.deleteIfExists(temporary)
        }
    }
}