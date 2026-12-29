package com.birdscode.framebird

import android.graphics.Color
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.video.AvcEncoder
import com.birdscode.framebird.video.EncoderChoice
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** The phone's real encoder. */
@RunWith(AndroidJUnit4::class)
class EncoderTest {
    private val choice = EncoderChoice.find()!!
    private val output = CopyOnWriteArrayList<Message>()
    private val errors = CopyOnWriteArrayList<Exception>()
    private val frames get() = output.filterIsInstance<Message.VideoFrame>()

    private fun encoder(width: Int, height: Int) =
        AvcEncoder(choice, width, height, 30, 2_500_000, { output += it }, { output += it }, { errors += it })

    private fun AvcEncoder.draw(count: Int) = repeat(count) {
        val canvas = surface.lockHardwareCanvas()
        canvas.drawColor(if (it % 2 == 0) Color.RED else Color.BLUE)
        surface.unlockCanvasAndPost(canvas)
        Thread.sleep(33)
    }

    private fun await(what: String, condition: () -> Boolean) {
        val deadline = System.nanoTime() + 5_000_000_000
        while (!condition()) {
            check(System.nanoTime() < deadline) { "never $what: $errors" }
            Thread.sleep(10)
        }
    }

    @Test
    fun announcesTheFormatThenAKeyframeWithRisingTimestamps() {
        for ((width, height) in listOf(1280 to 720, 720 to 1280)) {
            output.clear()
            val encoder = encoder(width, height)
            encoder.draw(20)
            await("20 frames") { frames.size >= 18 }
            encoder.release()

            val format = output.first() as Message.StreamFormat
            assertEquals(width to height, format.width to format.height)
            assertEquals(7, format.sps.bytes[0].toInt() and 0x1f)
            assertEquals(8, format.pps.bytes[0].toInt() and 0x1f)
            assertTrue(frames.first().keyframe)
            // Rising timestamps in output order also mean the encoder doesn't reorder.
            assertTrue(frames.zipWithNext().all { (a, b) -> a.ptsMicros < b.ptsMicros })
        }
        assertTrue(errors.isEmpty())
    }

    @Test
    fun makesAKeyframeOnRequest() {
        val encoder = encoder(1280, 720)
        encoder.draw(10)
        await("frames") { frames.size >= 8 }
        val before = frames.count { it.keyframe }
        encoder.requestKeyframe()
        encoder.draw(10)
        await("a keyframe") { frames.count { it.keyframe } > before }
        encoder.release()
    }

    @Test
    fun isSilentAfterReleaseAndCanBeMadeAgain() {
        repeat(8) { // leaked codecs would run out
            val encoder = encoder(1280, 720)
            encoder.draw(3)
            encoder.release()
            val count = output.size
            Thread.sleep(100)
            assertEquals(count, output.size)
            encoder.release()
            encoder.requestKeyframe()
        }
        assertTrue(errors.isEmpty())
        assertNotNull(choice.name)
    }
}
