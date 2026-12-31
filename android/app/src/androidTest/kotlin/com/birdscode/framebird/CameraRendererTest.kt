package com.birdscode.framebird

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PixelFormat
import android.media.Image
import android.media.ImageReader
import com.birdscode.framebird.video.CameraRenderer
import com.birdscode.framebird.video.Framing
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Test

/** Draws a circle where the camera would, and looks at what the encoder gets. */
class CameraRendererTest {
    @Test
    fun aCameraThatOnlyDelivers4by3IsNotStretched() = assertEquals(1.0, circleShape(1440, 1080, portrait = false), 0.02)

    @Test
    fun norWhenThePhoneIsHeldSideways() =
        assertEquals(1.0, circleShape(1080, 1440, portrait = true, Framing(rotation = 90)), 0.02)

    @Test
    fun aWidescreenCameraIsLeftAlone() = assertEquals(1.0, circleShape(1280, 720, portrait = false), 0.02)

    /** Width of the circle divided by its height, in the encoder's picture. */
    private fun circleShape(width: Int, height: Int, portrait: Boolean, framing: Framing = Framing()): Double {
        val renderer = CameraRenderer {}
        renderer.encoderFraming = framing
        ImageReader.newInstance(OUT_WIDTH, OUT_HEIGHT, PixelFormat.RGBA_8888, 3).use { reader ->
            renderer.setEncoder(CameraRenderer.EncoderTarget(reader.surface, OUT_WIDTH, OUT_HEIGHT, 30) { true })
            val ready = CompletableFuture<CameraRenderer.Input>()
            renderer.executor.execute { ready.complete(renderer.Input(width, height, portrait)) }
            val input = ready.get(5, TimeUnit.SECONDS)
            input.surface.lockCanvas(null).let { canvas ->
                canvas.drawCircle(width, height)
                input.surface.unlockCanvasAndPost(canvas)
            }
            val shape = poll(reader).use(::measure)
            renderer.setEncoder(null)
            renderer.executor.execute { input.release() }
            return shape
        }
    }

    private fun Canvas.drawCircle(width: Int, height: Int) {
        drawColor(Color.BLACK)
        drawCircle(width / 2f, height / 2f, 200f, Paint().apply { color = Color.WHITE })
    }

    private fun poll(reader: ImageReader): Image {
        repeat(200) {
            reader.acquireLatestImage()?.let { return it }
            Thread.sleep(20)
        }
        error("nothing was drawn")
    }

    private fun measure(image: Image): Double {
        val plane = image.planes[0]
        fun lit(x: Int, y: Int) = (plane.buffer.get(y * plane.rowStride + x * plane.pixelStride).toInt() and 0xff) > 128
        val across = (0 until OUT_WIDTH).count { lit(it, OUT_HEIGHT / 2) }
        val down = (0 until OUT_HEIGHT).count { lit(OUT_WIDTH / 2, it) }
        return across.toDouble() / down
    }

    private companion object {
        const val OUT_WIDTH = 1280
        const val OUT_HEIGHT = 720
    }
}
