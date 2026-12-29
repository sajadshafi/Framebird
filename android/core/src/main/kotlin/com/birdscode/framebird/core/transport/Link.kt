package com.birdscode.framebird.core.transport

import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.protocol.MessageCodec
import com.birdscode.framebird.core.protocol.PacketHeader
import com.birdscode.framebird.core.protocol.Wire
import java.io.EOFException
import java.io.InputStream
import java.io.OutputStream
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.thread
import kotlin.concurrent.withLock

/** Whole protocol messages to and from one computer. */
interface MessageLink {
    /** Queues a control message. Never blocks. */
    fun send(message: Message)

    /** Queues a stream format, in order with the video around it. */
    fun sendFormat(format: Message.StreamFormat)

    /** Queues a frame, or drops it and returns false when too much video is waiting. Never blocks. */
    fun offerVideo(frame: Message.VideoFrame): Boolean

    /** Frames accepted but not written to the network yet. */
    val queuedFrames: Int

    /** Forgets video that hasn't been sent, so stopping is immediate. */
    fun discardVideo()

    /** Blocks for the next message. Unknown types are skipped. Throws IOException when the link ends. */
    fun receive(): Message

    fun setReadTimeout(millis: Int)

    /** Writes queued control messages for at most [flushMillis], then hangs up. Blocks that long at worst. */
    fun close(flushMillis: Long = 0)
}

/**
 * A [MessageLink] over a pair of streams. One writer thread owns the output, so neither the
 * encoder nor the session ever waits for the network; control messages overtake video.
 */
class StreamLink(
    private val input: InputStream,
    private val output: OutputStream,
    private val onReadTimeout: (Int) -> Unit,
    private val onClose: () -> Unit,
) : MessageLink {

    constructor(connection: SecureConnection) :
        this(connection.input, connection.output, connection::setReadTimeout, connection::close)

    private class Video(val packet: ByteArray, val isFrame: Boolean)

    private val lock = ReentrantLock()
    private val changed = lock.newCondition()
    private val control = ArrayDeque<ByteArray>()
    private val video = ArrayDeque<Video>()
    private var writing = false
    private var closed = false
    private var frames = 0

    init {
        thread(name = "framebird-link-writer", isDaemon = true) { write() }
    }

    override val queuedFrames: Int get() = lock.withLock { frames }

    override fun send(message: Message) {
        val packet = MessageCodec.encode(message)
        lock.withLock {
            if (closed) return
            control.addLast(packet)
            changed.signalAll()
        }
    }

    override fun sendFormat(format: Message.StreamFormat) {
        val packet = MessageCodec.encode(format)
        lock.withLock {
            if (closed) return
            video.addLast(Video(packet, isFrame = false))
            changed.signalAll()
        }
    }

    override fun offerVideo(frame: Message.VideoFrame): Boolean {
        lock.withLock { if (closed || frames >= MAX_QUEUED_FRAMES) return false }
        val packet = MessageCodec.encode(frame)
        lock.withLock {
            if (closed) return false
            video.addLast(Video(packet, isFrame = true))
            frames++
            changed.signalAll()
        }
        return true
    }

    override fun discardVideo() = lock.withLock {
        video.clear()
        frames = 0
    }

    override fun receive(): Message {
        while (true) {
            val header = PacketHeader.decode(readExactly(Wire.HEADER_SIZE))
            val payload = readExactly(header.length)
            MessageCodec.decode(header.type, payload)?.let { return it }
        }
    }

    override fun setReadTimeout(millis: Int) = onReadTimeout(millis)

    override fun close(flushMillis: Long) {
        lock.withLock {
            discardVideo()
            var left = flushMillis * 1_000_000
            while (!closed && left > 0 && (control.isNotEmpty() || writing)) left = changed.awaitNanos(left)
            closed = true
            control.clear()
            changed.signalAll()
        }
        onClose()
    }

    private fun readExactly(count: Int): ByteArray {
        // Grows with what arrives, so a claimed length alone can't make us allocate megabytes.
        var buffer = ByteArray(minOf(count, READ_CHUNK))
        var filled = 0
        while (filled < count) {
            if (filled == buffer.size) buffer = buffer.copyOf(minOf(count, buffer.size * 2))
            val read = input.read(buffer, filled, buffer.size - filled)
            if (read < 0) throw EOFException("the computer closed the connection")
            filled += read
        }
        return buffer
    }

    private fun write() {
        try {
            while (true) {
                val packet = lock.withLock {
                    writing = false
                    changed.signalAll()
                    while (!closed && control.isEmpty() && video.isEmpty()) changed.await()
                    if (closed) return
                    writing = true
                    control.removeFirstOrNull() ?: video.removeFirst().also { if (it.isFrame) frames-- }.packet
                }
                output.write(packet)
                output.flush()
            }
        } catch (_: Exception) {
            close() // the reader notices and reports it
        }
    }

    private companion object {
        const val MAX_QUEUED_FRAMES = 4
        const val READ_CHUNK = 64 * 1024
    }
}
