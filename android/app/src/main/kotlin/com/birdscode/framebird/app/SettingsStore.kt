package com.birdscode.framebird.app

import android.content.Context
import androidx.datastore.core.handlers.ReplaceFileCorruptionHandler
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.emptyPreferences
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.session.PairedComputer
import com.birdscode.framebird.core.transport.ReceiverAddress
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject

data class Settings(
    val welcomed: Boolean = false,
    val keepScreenOn: Boolean = true,
    /** Most recently used first. */
    val computers: List<PairedComputer> = emptyList(),
)

private val Context.dataStore by preferencesDataStore("settings", ReplaceFileCorruptionHandler { emptyPreferences() })

/** Everything Framebird keeps on the phone, besides its key. */
class SettingsStore(context: Context) {
    private val store = context.dataStore

    val settings: Flow<Settings> = store.data.map {
        Settings(it[WELCOMED] ?: false, it[KEEP_SCREEN_ON] ?: true, decode(it[COMPUTERS]))
    }

    suspend fun setWelcomed() { store.edit { it[WELCOMED] = true } }
    suspend fun setKeepScreenOn(on: Boolean) { store.edit { it[KEEP_SCREEN_ON] = on } }

    /** Adds a computer, or moves it to the front with its current name and address. */
    suspend fun remember(computer: PairedComputer) {
        store.edit { preferences ->
            val (same, others) = decode(preferences[COMPUTERS]).partition { it.fingerprint == computer.fingerprint }
            // The cable's address is always the same; the one on the network is worth keeping.
            val address = if (computer.lastAddress.overCable) same.firstOrNull()?.lastAddress else null
            preferences[COMPUTERS] = encode(listOf(computer.copy(lastAddress = address ?: computer.lastAddress)) + others)
        }
    }

    suspend fun forget(fingerprint: Fingerprint) {
        store.edit { preferences ->
            preferences[COMPUTERS] = encode(decode(preferences[COMPUTERS]).filter { it.fingerprint != fingerprint })
        }
    }

    private fun encode(computers: List<PairedComputer>) = JSONArray(
        computers.map {
            JSONObject().put("id", it.fingerprint.hex).put("name", it.name)
                .put("host", it.lastAddress.host).put("port", it.lastAddress.port)
        },
    ).toString()

    private fun decode(text: String?): List<PairedComputer> = try {
        val array = JSONArray(text ?: "[]")
        (0 until array.length()).mapNotNull { index ->
            array.getJSONObject(index).run {
                val fingerprint = Fingerprint.parse(getString("id")) ?: return@run null
                PairedComputer(fingerprint, getString("name"), ReceiverAddress(getString("host"), getInt("port")))
            }
        }
    } catch (_: JSONException) {
        emptyList()
    }

    private companion object {
        val WELCOMED = booleanPreferencesKey("welcomed")
        val KEEP_SCREEN_ON = booleanPreferencesKey("keep_screen_on")
        val COMPUTERS = stringPreferencesKey("computers")
    }
}
