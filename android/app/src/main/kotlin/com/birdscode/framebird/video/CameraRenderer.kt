package com.birdscode.framebird.video

import android.graphics.SurfaceTexture
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.opengl.Matrix
import android.os.Handler
import android.os.HandlerThread
import android.view.Surface
import com.birdscode.framebird.core.video.CameraMath
import com.birdscode.framebird.core.video.FrameLimiter
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executor
import java.util.concurrent.TimeUnit

/** How to turn the camera's picture before showing it. [rotation] is in degrees clockwise. */
data class Framing(val rotation: Int = 0, val mirror: Boolean = false, val flip: Boolean = false)

/**
 * Copies camera frames to the screen and to the encoder on the GPU, each with its own
 * framing. Owns one thread; the public methods can be called from any other.
 */
class CameraRenderer(private val log: (String) -> Unit) {
    /** Where encoded video comes from. [accept] is asked before each frame is drawn. */
    class EncoderTarget(val surface: Surface, val width: Int, val height: Int, fps: Int, val accept: () -> Boolean) {
        internal val limiter = FrameLimiter(fps)
    }

    private val thread = HandlerThread("framebird-gl").apply { start() }
    private val handler = Handler(thread.looper)
    val executor = Executor { handler.post(it) }

    // GL thread only.
    private val egl by lazy { EglContext() }
    private val program by lazy { egl; Program() }
    private var input: Input? = null
    private var preview: EglContext.Window? = null
    private var encoder: Pair<EncoderTarget, EglContext.Window>? = null
    private val matrix = FloatArray(16)

    @Volatile var previewFraming = Framing()
    @Volatile var encoderFraming = Framing()

    /** When the camera last delivered, in System.nanoTime() terms. */
    @Volatile var lastFrameNanos = 0L
        private set

    /** A surface for the camera to draw on. Only the newest one is shown and encoded. GL thread only (see [executor]). */
    inner class Input(width: Int, height: Int, internal val portraitWhenNatural: Boolean) {
        internal val crop = CameraMath.videoCrop(width, height, portraitWhenNatural)
        internal val textureId = program.newTexture()
        internal val texture = SurfaceTexture(textureId)
        val surface = Surface(texture)

        init {
            texture.setDefaultBufferSize(width, height)
            texture.setOnFrameAvailableListener({ if (input === this) onFrame(this) }, handler)
            input = this
        }

        /** Call once the camera is done with it. */
        fun release() {
            if (input === this) input = null
            texture.setOnFrameAvailableListener(null)
            surface.release()
            texture.release()
            egl.makeIdle()
            program.deleteTexture(textureId)
        }
    }

    fun setPreview(surface: Surface?) = handler.post {
        preview?.release()
        preview = surface?.let { open(it) }
    }

    /** Blocks until nothing draws on the preview any more, as its owner is about to destroy it. */
    fun detachPreview() {
        val done = CountDownLatch(1)
        setPreview(null)
        handler.post { done.countDown() }
        done.await(1, TimeUnit.SECONDS)
    }

    fun setEncoder(target: EncoderTarget?) = handler.post {
        encoder?.second?.release()
        encoder = target?.let { t -> open(t.surface)?.let { t to it } }
    }

    private fun open(surface: Surface): EglContext.Window? = try {
        egl.Window(surface)
    } catch (error: RuntimeException) {
        log("surface refused: ${error.message}")
        null
    }

    private fun onFrame(input: Input) {
        val texture = input.texture
        egl.makeIdle()
        texture.updateTexImage()
        texture.getTransformMatrix(matrix)
        lastFrameNanos = System.nanoTime()

        encoder?.let { (target, window) ->
            // Asking the limiter last keeps its schedule when the network is what holds a frame back.
            if (target.accept() && target.limiter.accept(texture.timestamp)) {
                val drawn = window.draw(texture.timestamp) {
                    GLES20.glViewport(0, 0, target.width, target.height)
                    program.draw(input, matrix, encoderFraming)
                }
                if (!drawn) encoder = null.also { window.release() }
            }
        }
        preview?.let { window ->
            val framing = previewFraming
            val drawn = window.draw {
                GLES20.glViewport(0, 0, window.width, window.height)
                GLES20.glClearColor(0f, 0f, 0f, 1f)
                GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
                fit(window.width, window.height, portrait = input.portraitWhenNatural == (framing.rotation % 180 == 0))
                program.draw(input, matrix, framing)
            }
            if (!drawn) preview = null.also { window.release() }
        }
    }

    /** The whole 16:9 picture, as large as it fits. */
    private fun fit(width: Int, height: Int, portrait: Boolean) {
        val aspect = if (portrait) 9.0 / 16 else 16.0 / 9
        val w = minOf(width, (height * aspect).toInt())
        val h = minOf(height, (width / aspect).toInt())
        GLES20.glViewport((width - w) / 2, (height - h) / 2, w, h)
    }

    /** Draws the camera's texture over the whole viewport. */
    private class Program {
        private val id = GLES20.glCreateProgram()
        private val transform: Int

        private val corners = floatBuffer(-1f, -1f, 1f, -1f, -1f, 1f, 1f, 1f)
        private val coordinates = floatBuffer(0f, 0f, 1f, 0f, 0f, 1f, 1f, 1f)
        private val combined = FloatArray(16)
        private val framed = FloatArray(16)

        init {
            GLES20.glAttachShader(id, shader(GLES20.GL_VERTEX_SHADER, VERTEX))
            GLES20.glAttachShader(id, shader(GLES20.GL_FRAGMENT_SHADER, FRAGMENT))
            GLES20.glBindAttribLocation(id, 0, "position")
            GLES20.glBindAttribLocation(id, 1, "coordinate")
            GLES20.glLinkProgram(id)
            val linked = IntArray(1)
            GLES20.glGetProgramiv(id, GLES20.GL_LINK_STATUS, linked, 0)
            check(linked[0] != 0) { "shader link failed" }
            transform = GLES20.glGetUniformLocation(id, "transform")
        }

        fun newTexture(): Int {
            val texture = IntArray(1).also { GLES20.glGenTextures(1, it, 0) }[0]
            GLES20.glBindTexture(OES, texture)
            for (parameter in listOf(GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_TEXTURE_MAG_FILTER)) {
                GLES20.glTexParameteri(OES, parameter, GLES20.GL_LINEAR)
            }
            for (parameter in listOf(GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_TEXTURE_WRAP_T)) {
                GLES20.glTexParameteri(OES, parameter, GLES20.GL_CLAMP_TO_EDGE)
            }
            return texture
        }

        fun deleteTexture(texture: Int) = GLES20.glDeleteTextures(1, intArrayOf(texture), 0)

        fun draw(input: Input, camera: FloatArray, framing: Framing) {
            GLES20.glUseProgram(id)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
            GLES20.glBindTexture(OES, input.textureId)
            // Output position → natural position → its 16:9 middle → camera buffer. Mirroring and
            // flipping come first, so they mean left-right and up-down on the finished picture.
            Matrix.setIdentityM(framed, 0)
            Matrix.translateM(framed, 0, 0.5f, 0.5f, 0f)
            Matrix.scaleM(framed, 0, input.crop.first, input.crop.second, 1f)
            Matrix.rotateM(framed, 0, framing.rotation.toFloat(), 0f, 0f, 1f)
            Matrix.scaleM(framed, 0, if (framing.mirror) -1f else 1f, if (framing.flip) -1f else 1f, 1f)
            Matrix.translateM(framed, 0, -0.5f, -0.5f, 0f)
            Matrix.multiplyMM(combined, 0, camera, 0, framed, 0)

            GLES20.glUniformMatrix4fv(transform, 1, false, combined, 0)
            GLES20.glEnableVertexAttribArray(0)
            GLES20.glEnableVertexAttribArray(1)
            GLES20.glVertexAttribPointer(0, 2, GLES20.GL_FLOAT, false, 0, corners)
            GLES20.glVertexAttribPointer(1, 2, GLES20.GL_FLOAT, false, 0, coordinates)
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
        }

        private fun shader(type: Int, source: String): Int {
            val shader = GLES20.glCreateShader(type)
            GLES20.glShaderSource(shader, source)
            GLES20.glCompileShader(shader)
            val compiled = IntArray(1)
            GLES20.glGetShaderiv(shader, GLES20.GL_COMPILE_STATUS, compiled, 0)
            check(compiled[0] != 0) { "shader compile failed" }
            return shader
        }

        private fun floatBuffer(vararg values: Float) =
            ByteBuffer.allocateDirect(values.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer().apply {
                put(values)
                position(0)
            }

        private companion object {
            const val OES = GLES11Ext.GL_TEXTURE_EXTERNAL_OES
            const val VERTEX = """
                uniform mat4 transform;
                attribute vec4 position;
                attribute vec4 coordinate;
                varying vec2 at;
                void main() {
                    gl_Position = position;
                    at = (transform * vec4(coordinate.xy, 0.0, 1.0)).xy;
                }"""
            const val FRAGMENT = """
                #extension GL_OES_EGL_image_external : require
                #ifdef GL_FRAGMENT_PRECISION_HIGH
                precision highp float; // mediump can't address every pixel of a 1080p picture
                #else
                precision mediump float;
                #endif
                uniform samplerExternalOES camera;
                varying vec2 at;
                void main() { gl_FragColor = texture2D(camera, at); }"""
        }
    }
}
