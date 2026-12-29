package com.birdscode.framebird.net

import android.annotation.SuppressLint
import android.content.Context
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.protocol.Wire
import java.net.Inet4Address
import java.util.concurrent.Executor
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/** Finds computers that accept Framebird phones on the local network. Main thread only. */
class ReceiverBrowser(
    context: Context,
    private val log: (String) -> Unit,
    private val serviceType: String = Wire.RECEIVER_SERVICE_TYPE,
) {
    private val nsd = context.getSystemService(NsdManager::class.java)
    private val mainThread: Executor = context.mainExecutor
    // Without it some phones drop multicast packets to save power. Held only while searching.
    private val multicast = context.getSystemService(WifiManager::class.java)
        .createMulticastLock("framebird-discovery").apply { setReferenceCounted(false) }

    private val records = LinkedHashMap<String, ReceiverRecord>() // by service name
    private val _found = MutableStateFlow<List<ReceiverRecord>>(emptyList())
    val found: StateFlow<List<ReceiverRecord>> = _found

    private var search: Search? = null

    fun start() {
        if (search != null) return
        records.clear()
        publish()
        multicast.acquire()
        search = Search().also { nsd.discoverServices(serviceType, NsdManager.PROTOCOL_DNS_SD, it) }
    }

    fun stop() {
        val ended = search ?: return
        search = null
        ended.end()
        multicast.release()
        records.clear()
        publish()
    }

    private fun publish() {
        _found.value = ReceiverRecord.merge(records.values)
    }

    private inner class Search : NsdManager.DiscoveryListener {
        private var started = false
        private val watchers = HashMap<String, Watcher>()
        private val waiting = ArrayDeque<NsdServiceInfo>() // older Android resolves one at a time
        private var resolving = false

        private val current get() = search === this

        fun end() {
            if (started) runCatching { nsd.stopServiceDiscovery(this) }
            watchers.values.forEach { it.end() }
            watchers.clear()
        }

        override fun onDiscoveryStarted(type: String) = mainThread.execute {
            started = true
            if (!current) end()
        }

        override fun onStartDiscoveryFailed(type: String, error: Int) = mainThread.execute {
            log("discovery failed: $error")
            if (current) {
                search = null
                multicast.release()
            }
        }

        override fun onServiceFound(info: NsdServiceInfo) = mainThread.execute { if (current) resolve(info) }

        override fun onServiceLost(info: NsdServiceInfo) = mainThread.execute {
            if (!current) return@execute
            watchers.remove(info.serviceName)?.end()
            records.remove(info.serviceName)
            publish()
        }

        override fun onDiscoveryStopped(type: String) = Unit
        override fun onStopDiscoveryFailed(type: String, error: Int) = Unit

        private fun resolve(info: NsdServiceInfo) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                if (info.serviceName !in watchers) watchers[info.serviceName] = Watcher(info)
            } else {
                waiting += info
                resolveNext()
            }
        }

        @Suppress("DEPRECATION")
        private fun resolveNext() {
            if (resolving || !current) return
            val next = waiting.removeFirstOrNull() ?: return
            resolving = true
            nsd.resolveService(next, object : NsdManager.ResolveListener {
                override fun onServiceResolved(info: NsdServiceInfo) = finish { add(info, info.host?.hostAddress) }
                override fun onResolveFailed(info: NsdServiceInfo, error: Int) = finish { log("resolve failed: $error") }
                private fun finish(block: () -> Unit) = mainThread.execute {
                    resolving = false
                    if (current) block()
                    resolveNext()
                }
            })
        }

        private fun add(info: NsdServiceInfo, host: String?) {
            val record = ReceiverRecord.parse(info.serviceName, host, info.port, info.attributes)
            if (record == null) records.remove(info.serviceName) else records[info.serviceName] = record
            publish()
        }

        /** Android 14+: keeps the address up to date for as long as the computer is there. */
        @SuppressLint("NewApi") // only created there
        private inner class Watcher(info: NsdServiceInfo) : NsdManager.ServiceInfoCallback {
            init {
                nsd.registerServiceInfoCallback(info, mainThread, this)
            }

            fun end() {
                runCatching { nsd.unregisterServiceInfoCallback(this) }
            }

            override fun onServiceUpdated(info: NsdServiceInfo) {
                if (!current) return
                // The receiver listens on IPv4.
                add(info, info.hostAddresses.firstOrNull { it is Inet4Address }?.hostAddress)
            }

            override fun onServiceInfoCallbackRegistrationFailed(error: Int) = log("resolve failed: $error")
            override fun onServiceLost() = Unit
            override fun onServiceInfoCallbackUnregistered() = Unit
        }
    }
}
