package com.birdscode.framebird.core.protocol

import java.io.IOException
import java.nio.ByteBuffer
import java.nio.charset.CharacterCodingException
import java.nio.charset.CodingErrorAction

/** Framebird wire protocol v1. Mirrors core/include/framebird/protocol (C++); see docs/protocol.md. */
object Wire {
    const val MAGIC = 0x46425244 // "FBRD"
    const val VERSION = 1
    const val HEADER_SIZE = 12
    const val MAX_PAYLOAD = 8 * 1024 * 1024
    const val RECEIVER_PORT = 47391
    const val RECEIVER_SERVICE_TYPE = "_framebird-rx._tcp"
    const val HASH_SIZE = 32
}

/** The peer sent bytes that aren't valid protocol. The connection can't continue. */
class ProtocolException(message: String) : IOException(message)

/** Appends big-endian values. With the exact [capacity], nothing is copied twice. */
class ByteWriter(capacity: Int = 64) {
    private var out = ByteArray(capacity)
    var size = 0
        private set

    private fun reserve(count: Int): Int {
        if (count > out.size - size) out = out.copyOf(maxOf(size + count, out.size * 2))
        return size.also { size += count }
    }

    fun u8(value: Int) {
        val at = reserve(1)
        out[at] = value.toByte()
    }
    fun u16(value: Int) { u8(value ushr 8); u8(value) }
    fun u32(value: Int) { u16(value ushr 16); u16(value) }
    fun i32(value: Int) = u32(value)
    fun u64(value: Long) { u32((value ushr 32).toInt()); u32(value.toInt()) }
    fun bool(value: Boolean) = u8(if (value) 1 else 0)
    fun bytes(value: ByteArray) {
        val at = reserve(value.size)
        value.copyInto(out, at)
    }

    fun string(value: String) {
        var utf8 = value.toByteArray(Charsets.UTF_8)
        if (utf8.size > MAX_STRING) {
            var end = MAX_STRING
            while (end > 0 && utf8[end].toInt() and 0xC0 == 0x80) end-- // keep the last character whole
            utf8 = utf8.copyOf(end)
        }
        u16(utf8.size)
        bytes(utf8)
    }

    fun blob(value: ByteArray) { u32(value.size); bytes(value) }

    inline fun <T> list(values: List<T>, write: (T) -> Unit) {
        require(values.size <= 255) { "list too long" }
        u8(values.size)
        values.forEach(write)
    }

    /** What was written. The writer is done after this. */
    fun toByteArray(): ByteArray = if (size == out.size) out else out.copyOf(size)

    private companion object {
        const val MAX_STRING = 0xFFFF
    }
}

/** Reads big-endian values; throws [ProtocolException] on overrun or invalid data. */
class ByteReader(private val data: ByteArray) {
    private var offset = 0

    val remaining: Int get() = data.size - offset

    private fun take(count: Int): Int {
        if (count < 0 || count > remaining) throw ProtocolException("payload ends early")
        return offset.also { offset += count }
    }

    fun u8(): Int = data[take(1)].toInt() and 0xFF
    fun u16(): Int = (u8() shl 8) or u8()
    fun u32(): Int = (u16() shl 16) or u16()
    fun i32(): Int = u32()
    fun u64(): Long = (u32().toLong() shl 32) or (u32().toLong() and 0xFFFFFFFFL)

    fun bool(): Boolean = when (val raw = u8()) {
        0 -> false
        1 -> true
        else -> throw ProtocolException("$raw is not a bool")
    }

    fun bytes(count: Int): ByteArray {
        val start = take(count)
        return data.copyOfRange(start, start + count)
    }

    fun string(): String {
        val raw = bytes(u16())
        try {
            return Charsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT).decode(ByteBuffer.wrap(raw)).toString()
        } catch (_: CharacterCodingException) {
            throw ProtocolException("text is not UTF-8")
        }
    }

    fun blob(): ByteArray = bytes(u32()) // a length above Int.MAX_VALUE reads as negative, which take() refuses
    fun rest(): ByteArray = bytes(remaining)

    inline fun <T> list(read: () -> T): List<T> = List(u8()) { read() }

    inline fun <reified E : Enum<E>> enum(entries: List<E>, first: Int = 0): E {
        val raw = u8()
        return entries.getOrNull(raw - first) ?: throw ProtocolException("$raw is not a ${E::class.java.simpleName}")
    }
}

class PacketHeader(val type: Int, val length: Int) {
    fun write(out: ByteWriter) {
        out.u32(Wire.MAGIC)
        out.u8(Wire.VERSION)
        out.u8(type)
        out.u16(0) // reserved
        out.u32(length)
    }

    fun encode(): ByteArray = ByteWriter(Wire.HEADER_SIZE).also(::write).toByteArray()

    companion object {
        fun decode(bytes: ByteArray): PacketHeader {
            val reader = ByteReader(bytes)
            if (reader.u32() != Wire.MAGIC) throw ProtocolException("not a Framebird packet")
            val version = reader.u8()
            if (version != Wire.VERSION) throw ProtocolException("unsupported protocol version $version")
            val type = reader.u8()
            reader.u16() // reserved
            val length = reader.u32()
            if (length < 0 || length > Wire.MAX_PAYLOAD) throw ProtocolException("packet too large")
            return PacketHeader(type, length)
        }
    }
}
