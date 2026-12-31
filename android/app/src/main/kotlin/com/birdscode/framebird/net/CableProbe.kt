package com.birdscode.framebird.net

import android.content.Context
import android.provider.Settings.Global
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.session.Dialer
import com.birdscode.framebird.core.transport.ReceiverAddress
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Notices a computer on the USB cable. With USB debugging on, Framebird on the computer makes
 * a port on this phone lead to its receiver; nothing announces that, so this looks. Main thread only.
 */
class CableProbe(
    private val context: Context,
    private val scope: CoroutineScope,
    private val dialer: Dialer,
    private val name: String,
) {
    private val _found = MutableStateFlow<ReceiverRecord?>(null)
    val found: StateFlow<ReceiverRecord?> = _found

    private var job: Job? = null
    val running get() = job != null

    /** Without USB debugging the cable only charges. */
    val possible get() = Global.getInt(context.contentResolver, Global.ADB_ENABLED, 0) != 0

    fun start() {
        if (job != null) return
        job = scope.launch {
            while (true) {
                _found.value = if (possible) withContext(Dispatchers.IO) { look() } else null
                delay(INTERVAL_MILLIS)
            }
        }
    }

    fun stop() {
        job?.cancel()
        job = null
        _found.value = null
    }

    private fun look(): ReceiverRecord? = try {
        // Only the handshake: it proves who answers, and refuses at once if nobody does.
        val dialed = dialer.dial(ReceiverAddress.CABLE, null)
        dialed.link.close()
        ReceiverRecord(name, dialed.computer.advertisedId, ReceiverAddress.CABLE, compatible = true)
    } catch (_: Exception) { // TLS providers also throw unchecked ones
        null
    }

    private companion object {
        val INTERVAL_MILLIS = TimeUnit.SECONDS.toMillis(2)
    }
}
