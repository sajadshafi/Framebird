package com.birdscode.framebird.core

import com.birdscode.framebird.core.protocol.*
import com.birdscode.framebird.core.transport.StreamLink
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.OutputStream
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Test

class LinkTest {
    /** A network that takes nothing until [open] is released. */
    private class SlowOutput : OutputStream() {
        val open = CountDownLatch(1)
        val writing = CountDownLatch(1)
        val written = ByteArrayOutputStream()

        override fun write(b: Int) = write(byteArrayOf(b.toByte()))
        override fun write(b: ByteArray, off: Int, len: Int) {
            writing.countDown()
            open.await(5, TimeUnit.SECONDS)
            synchronized(written) { written.write(b, off, len) }
        }
    }

    private fun frame(n: Long) = Message.VideoFrame(n, n == 0L, Blob(ByteArray(10)))
    private fun link(output: OutputStream, input: ByteArray = ByteArray(0)) =
        StreamLink(ByteArrayInputStream(input), output, {}, {})

    private fun messages(bytes: ByteArray): List<Message> {
        val reader = link(ByteArrayOutputStream(), bytes)
        return generateSequence { runCatching { reader.receive() }.getOrNull() }.toList()
    }

    @Test
    fun `the video queue is bounded and control messages overtake it`() {
        val output = SlowOutput()
        val link = link(output)
        link.send(Message.StopStream)
        output.writing.await()
        var accepted = 0L
        while (link.offerVideo(frame(accepted))) accepted++
        assertEquals(4, accepted)
        link.send(Message.Pong(1, 2))
        output.open.countDown()
        link.close(flushMillis = 0)

        val second = SlowOutput()
        val again = link(second)
        again.send(Message.StopStream)
        second.writing.await()
        again.offerVideo(frame(0))
        again.send(Message.Pong(1, 2))
        second.open.countDown()
        while (again.queuedFrames > 0) Thread.sleep(5)
        Thread.sleep(50)
        assertEquals(
            listOf(Message.StopStream, Message.Pong(1, 2), frame(0)),
            messages(synchronized(second.written) { second.written.toByteArray() }),
        )
        again.close()
    }

    @Test
    fun `closing says goodbye but doesn't wait for video`() {
        val output = SlowOutput()
        val link = link(output)
        repeat(3) { link.offerVideo(frame(it.toLong())) }
        output.writing.await()
        link.send(Message.Bye("x"))
        val closing = thread { link.close(flushMillis = 1000) }
        while (link.queuedFrames > 0) Thread.sleep(1)
        output.open.countDown()
        closing.join()
        val sent = messages(output.written.toByteArray())
        assertEquals(Message.Bye("x"), sent.last())
        assertEquals(2, sent.size) // the frame already on its way, and the goodbye
        assertFalse(link.offerVideo(frame(1)))
    }

    @Test
    fun `reading skips unknown messages and reports the end`() {
        val unknown = PacketHeader(99, 3).encode() + ByteArray(3)
        val big = Message.Bye("x".repeat(60_000))
        val link = link(ByteArrayOutputStream(), unknown + MessageCodec.encode(big))
        assertEquals(big, link.receive())
        assertThrows(EOFException::class.java) { link.receive() }
        // A huge claimed length must not allocate up front or be believed.
        assertThrows(EOFException::class.java) { link(ByteArrayOutputStream(), PacketHeader(6, Wire.MAX_PAYLOAD).encode()).receive() }
        link.close()
    }
}
