package com.birdscode.framebird.video

import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLExt
import android.opengl.EGLSurface
import android.view.Surface

/** An OpenGL ES 2 context that can draw to encoder and screen surfaces. One thread only. */
internal class EglContext {
    private val display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
    private val config: EGLConfig
    private val context: android.opengl.EGLContext
    private val idle: EGLSurface // current whenever no window is

    init {
        val version = IntArray(2)
        check(EGL14.eglInitialize(display, version, 0, version, 1)) { "EGL isn't available" }
        val attributes = intArrayOf(
            EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8,
            EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
            EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT or EGL14.EGL_PBUFFER_BIT,
            EGLExt.EGL_RECORDABLE_ANDROID, 1, EGL14.EGL_NONE,
        )
        val configs = arrayOfNulls<EGLConfig>(1)
        val count = IntArray(1)
        check(EGL14.eglChooseConfig(display, attributes, 0, configs, 0, 1, count, 0) && count[0] > 0) { "no EGL config" }
        config = configs[0]!!
        context = EGL14.eglCreateContext(
            display, config, EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0,
        )
        check(context != EGL14.EGL_NO_CONTEXT) { "no EGL context" }
        idle = EGL14.eglCreatePbufferSurface(
            display, config, intArrayOf(EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE), 0,
        )
        makeIdle()
    }

    fun makeIdle() {
        EGL14.eglMakeCurrent(display, idle, idle, context)
    }

    fun release() {
        EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
        EGL14.eglDestroySurface(display, idle)
        EGL14.eglDestroyContext(display, context)
        EGL14.eglReleaseThread()
    }

    /** Throws if [surface] is already gone. */
    inner class Window(surface: Surface) {
        private val window = EGL14.eglCreateWindowSurface(display, config, surface, intArrayOf(EGL14.EGL_NONE), 0)

        init {
            check(window != null && window != EGL14.EGL_NO_SURFACE) { "the surface can't be drawn on" }
        }

        val width get() = query(EGL14.EGL_WIDTH)
        val height get() = query(EGL14.EGL_HEIGHT)

        /** Runs [draw] and shows the result. Returns false if the surface has gone. */
        fun draw(timestampNanos: Long? = null, draw: () -> Unit): Boolean {
            if (!EGL14.eglMakeCurrent(display, window, window, context)) return false
            EGL14.eglSwapInterval(display, 0) // never let the screen slow the encoder down
            draw()
            timestampNanos?.let { EGLExt.eglPresentationTimeANDROID(display, window, it) }
            return EGL14.eglSwapBuffers(display, window)
        }

        fun release() {
            makeIdle()
            EGL14.eglDestroySurface(display, window)
        }

        private fun query(what: Int) = IntArray(1).also { EGL14.eglQuerySurface(display, window, what, it, 0) }[0]
    }
}
