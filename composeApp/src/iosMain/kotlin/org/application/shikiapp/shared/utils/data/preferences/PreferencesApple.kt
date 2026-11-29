package org.application.shikiapp.shared.utils.data.preferences

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.distinctUntilChangedBy
import kotlinx.coroutines.flow.map
import platform.Foundation.NSBundle
import platform.Foundation.NSUserDefaults

class PreferencesApple : IPreferences {
    private val bundleId = NSBundle.mainBundle.bundleIdentifier.orEmpty()
    private val prefs = NSUserDefaults("$bundleId.preferences")
    private val updates = MutableStateFlow(Any())

    override fun getBoolean(key: String, defaultValue: Boolean) =
        if (prefs.objectForKey(key) == null) defaultValue
        else prefs.boolForKey(key)

    override fun putBoolean(key: String, value: Boolean) {
        if (prefs.objectForKey(key) != null && prefs.boolForKey(key) == value) return

        prefs.setBool(value, forKey = key)
        updates.value = Any()
    }

    override fun getInt(key: String, defaultValue: Int) = getLong(key, defaultValue.toLong()).toInt()
    override fun putInt(key: String, value: Int) = putLong(key, value.toLong())

    override fun getLong(key: String, defaultValue: Long) = if (prefs.objectForKey(key) != null) {
        prefs.integerForKey(key)
    } else {
        defaultValue
    }

    override fun putLong(key: String, value: Long) {
        if (prefs.objectForKey(key) != null && prefs.integerForKey(key) == value) return

        prefs.setInteger(value, forKey = key)
        updates.value = Any()
    }

    override fun getString(key: String, defaultValue: String) = prefs.stringForKey(key) ?: defaultValue
    override fun putString(key: String, value: String) {
        if (prefs.stringForKey(key) == value) return

        prefs.setObject(value, forKey = key)
        updates.value = Any()
    }

    override fun remove(key: String) {
        if (prefs.objectForKey(key) == null) return

        prefs.removeObjectForKey(key)
        updates.value = Any()
    }

    override fun flow(key: String): Flow<Unit> = updates
        .distinctUntilChangedBy { prefs.objectForKey(key) }
        .map { }
}