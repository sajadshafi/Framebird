package com.birdscode.framebird.core.discovery

import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.Wire
import com.birdscode.framebird.core.transport.ReceiverAddress

/** A computer found on the network. Everything here is unauthenticated: it only helps to choose. */
data class ReceiverRecord(
    val name: String,
    /** Start of the certificate fingerprint, to recognise computers that are already paired. */
    val advertisedId: String,
    val address: ReceiverAddress,
    /** False when the computer needs a newer or older phone app. */
    val compatible: Boolean,
) {
    companion object {
        private const val MAX_NAME = 64

        /** Returns null if the service isn't a usable Framebird receiver. */
        fun parse(serviceName: String, host: String?, port: Int, txt: Map<String, ByteArray?>): ReceiverRecord? {
            if (host.isNullOrEmpty() || port !in 1..65535) return null
            // DNS-SD keys are case-insensitive.
            val values = txt.entries.associate { (key, value) -> key.lowercase() to value?.toString(Charsets.UTF_8) }
            if (values["txtvers"] != "1") return null
            val id = values["id"]?.lowercase() ?: return null
            if (id.length != Fingerprint.ADVERTISED_ID_LENGTH || id.any { Character.digit(it, 16) < 0 }) return null
            val version = values["pv"]?.toIntOrNull() ?: return null
            val name = serviceName.filterNot(Char::isISOControl).trim().take(MAX_NAME).ifEmpty { "Computer" }
            return ReceiverRecord(name, id, ReceiverAddress(host, port), compatible = version == Wire.VERSION)
        }

        /** One entry per computer; it may answer on several network interfaces. The newest wins. */
        fun merge(records: Collection<ReceiverRecord>): List<ReceiverRecord> =
            records.associateBy { it.advertisedId }.values.sortedBy { it.name.lowercase() }

        /** Reads what a user typed: `192.168.1.20`, `192.168.1.20:47391` or a host name. */
        fun parseAddress(text: String): ReceiverAddress? {
            val trimmed = text.trim()
            val host = trimmed.substringBefore(':')
            val port = if (':' in trimmed) trimmed.substringAfter(':').toIntOrNull() ?: return null else Wire.RECEIVER_PORT
            if (port !in 1..65535 || host.isEmpty() || host.length > 253) return null
            if (host.any { !(it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' || it == '.' || it == '-') }) return null
            // All digits and dots means an IPv4 address, which has to be a complete one.
            if (host.all { it.isDigit() || it == '.' }) {
                val parts = host.split('.')
                if (parts.size != 4 || parts.any { (it.toIntOrNull() ?: 256) > 255 }) return null
            }
            return ReceiverAddress(host, port)
        }
    }
}
