package com.birdscode.framebird.core.pairing

import com.birdscode.framebird.core.protocol.Wire
import java.security.MessageDigest
import java.security.SecureRandom
import java.security.cert.X509Certificate

/** SHA-256 of a peer's certificate. TLS proves the peer holds the matching key. */
class Fingerprint(bytes: ByteArray) {
    private val value = bytes.copyOf()

    init {
        require(bytes.size == Wire.HASH_SIZE)
    }

    val bytes: ByteArray get() = value.copyOf()
    val hex: String get() = value.toHex()

    /** What a computer advertises about itself: enough to recognise it, never enough to trust it. */
    val advertisedId: String get() = hex.take(ADVERTISED_ID_LENGTH)

    override fun equals(other: Any?): Boolean =
        other is Fingerprint && MessageDigest.isEqual(value, other.value)

    override fun hashCode(): Int = value.contentHashCode()
    override fun toString(): String = "Fingerprint(…)" // stays out of logs

    companion object {
        const val ADVERTISED_ID_LENGTH = 32

        fun of(certificate: X509Certificate) = Fingerprint(sha256(certificate.encoded))

        fun parse(hex: String): Fingerprint? =
            hex.takeIf { it.length == Wire.HASH_SIZE * 2 }?.hexToBytes()?.let(::Fingerprint)
    }
}

/**
 * First-time pairing by comparing a short code. The phone commits to its nonce before it
 * sees the computer's, so a machine in the middle can't steer both screens to one code.
 * Mirrors core/src/session/pairing.cpp; see docs/protocol.md.
 */
object Pairing {
    private const val COMMIT_LABEL = "framebird-commit-v1"
    private const val CODE_LABEL = "framebird-pair-v1"

    fun newNonce(): ByteArray = ByteArray(Wire.HASH_SIZE).also { SecureRandom().nextBytes(it) }

    fun commitment(phoneNonce: ByteArray): ByteArray = sha256(COMMIT_LABEL.toByteArray(), phoneNonce)

    fun code(computer: Fingerprint, phone: Fingerprint, computerNonce: ByteArray, phoneNonce: ByteArray): String {
        val digest = sha256(CODE_LABEL.toByteArray(), computer.bytes, phone.bytes, computerNonce, phoneNonce)
        var number = 0L
        for (i in 0 until 4) number = (number shl 8) or (digest[i].toLong() and 0xFF)
        return (number % 1_000_000).toString().padStart(6, '0')
    }
}

private fun sha256(vararg parts: ByteArray): ByteArray =
    MessageDigest.getInstance("SHA-256").apply { parts.forEach(::update) }.digest()

fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it) }

fun String.hexToBytes(): ByteArray? {
    if (length % 2 != 0 || any { Character.digit(it, 16) < 0 || it.code > 127 }) return null
    return ByteArray(length / 2) { ((Character.digit(this[it * 2], 16) shl 4) or Character.digit(this[it * 2 + 1], 16)).toByte() }
}
