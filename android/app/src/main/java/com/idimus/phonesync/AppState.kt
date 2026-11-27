package com.idimus.phonesync

import android.content.Context
import android.content.SharedPreferences
import kotlinx.coroutines.flow.MutableStateFlow

const val PC_HTTP_PORT = 8765
const val DISCOVERY_PORT = 8766

data class PairedPc(val id: String, val name: String, val host: String, val port: Int, val token: String)
data class FoundPc(val id: String, val name: String, val host: String, val port: Int)
data class LastSync(val computer: String, val files: Int, val at: Long, val folder: String)

data class SyncProgress(
    val running: Boolean = false,
    val stage: String = "",
    val file: String = "",
    val done: Int = 0,
    val total: Int = 0,
    val bytesDone: Long = 0,
    val bytesTotal: Long = 0,
    val result: String? = null,
    val failed: Boolean = false,
)

// Process-wide state: the sync worker writes it, the UI reads it.
object AppState {
    val pc = MutableStateFlow<PairedPc?>(null)
    val lastSync = MutableStateFlow<LastSync?>(null)
    val progress = MutableStateFlow(SyncProgress())
    val autoSync = MutableStateFlow(false)
    // Disconnected keeps the pairing but stops every sync, manual and automatic.
    val pcConnected = MutableStateFlow(true)

    private var prefs: SharedPreferences? = null

    fun init(context: Context) {
        if (prefs != null) return
        val p = context.applicationContext.getSharedPreferences("phonesync", Context.MODE_PRIVATE)
        prefs = p
        pc.value = p.getString(KEY_PC, null)?.split('\t')?.takeIf { it.size == 5 }?.let {
            PairedPc(it[0], it[1], it[2], it[3].toIntOrNull() ?: PC_HTTP_PORT, it[4])
        }
        lastSync.value = p.getString(KEY_LAST_SYNC, null)?.split('\t')?.takeIf { it.size == 4 }?.let {
            LastSync(it[0], it[1].toIntOrNull() ?: 0, it[2].toLongOrNull() ?: 0, it[3])
        }
        autoSync.value = p.getBoolean(KEY_AUTO, false)
        pcConnected.value = p.getBoolean(KEY_CONNECTED, true)
    }

    fun setPcConnected(connected: Boolean) {
        prefs!!.edit().putBoolean(KEY_CONNECTED, connected).apply()
        pcConnected.value = connected
    }

    fun savePc(value: PairedPc?) {
        val text = value?.let { listOf(it.id, it.name, it.host, it.port, it.token).joinToString("\t") }
        prefs!!.edit().putString(KEY_PC, text).apply()
        if (value == null || value.id != pc.value?.id) setPcConnected(true)
        pc.value = value
    }

    fun recordSync(computer: String, files: Int, folder: String) {
        val sync = LastSync(computer, files, System.currentTimeMillis(), folder)
        prefs!!.edit().putString(KEY_LAST_SYNC, listOf(sync.computer, sync.files, sync.at, sync.folder).joinToString("\t")).apply()
        lastSync.value = sync
    }

    fun setAutoSync(enabled: Boolean) {
        prefs!!.edit().putBoolean(KEY_AUTO, enabled).apply()
        autoSync.value = enabled
    }

    private const val KEY_PC = "pc"
    private const val KEY_LAST_SYNC = "lastSync"
    private const val KEY_AUTO = "autoSync"
    private const val KEY_CONNECTED = "pcConnected"
}
