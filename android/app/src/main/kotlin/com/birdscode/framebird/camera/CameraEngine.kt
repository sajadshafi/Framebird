package com.birdscode.framebird.camera

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.hardware.camera2.CaptureRequest
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.util.Range
import android.util.Size
import android.view.OrientationEventListener
import android.view.Surface
import androidx.camera.camera2.interop.Camera2Interop
import androidx.camera.camera2.interop.ExperimentalCamera2Interop
import androidx.camera.core.Camera
import androidx.camera.core.Preview
import androidx.camera.core.resolutionselector.AspectRatioStrategy
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.lifecycle.awaitInstance
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraControlId
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.ErrorCode
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.protocol.Orientation
import com.birdscode.framebird.core.session.CaptureConfig
import com.birdscode.framebird.core.session.CaptureEngine
import com.birdscode.framebird.core.session.CaptureSink
import com.birdscode.framebird.core.video.RotationPolicy
import com.birdscode.framebird.video.AvcEncoder
import com.birdscode.framebird.video.CameraRenderer
import com.birdscode.framebird.video.EncoderChoice
import com.birdscode.framebird.video.Framing
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * Runs the camera while someone looks at the preview or video is being sent, and the
 * encoder only for the latter. Every method can be called from any thread and returns at once.
 *
 * CameraX wants its calls on the main thread; drawing and encoding have threads of their own.
 */
class CameraEngine(
    private val context: Context,
    private val onPreviewState: (Message.CameraState) -> Unit,
    private val log: (String) -> Unit,
) : CaptureEngine {
    private class Streaming(val config: CaptureConfig, val sink: CaptureSink)

    private val main = Handler(Looper.getMainLooper())
    private val worker = Handler(HandlerThread("framebird-capture").apply { start() }.looper)
    private val renderer = CameraRenderer(log)
    private val lifecycle = AlwaysOn()

    private var provider: ProcessCameraProvider? = null
    @Volatile private var cameras: Map<CameraPosition, PhoneCamera> = emptyMap()
    @Volatile private var controls: Map<CameraPosition, CameraControls> = emptyMap()
    @Volatile var encoderChoice: EncoderChoice? = null
        private set
    override val capabilities: List<CameraCapabilities> get() = cameras.values.map { it.capabilities }

    // What is wanted. Written from any thread, acted on by the reconcile functions.
    @Volatile private var streaming: Streaming? = null
    @Volatile private var previewWanted = false
    @Volatile private var previewCamera = CameraPosition.Back
    @Volatile private var displayRotation = Surface.ROTATION_0
    @Volatile private var orientation = Orientation.Landscape

    // Main thread.
    private data class Binding(val camera: CameraPosition, val size: Size)
    private var bound: Binding? = null
    private var active: Camera? = null
    private var readWithPermission = false

    // Worker thread.
    private var encoder: AvcEncoder? = null
    private var encoding: Streaming? = null
    private var encoderSize: Size? = null
    private var lastOutputNanos = 0L

    private val rotation = RotationPolicy(naturalIsPortrait())
    private val _heldCorrectly = MutableStateFlow(true)
    /** False when the phone has to be turned for an upright picture on the computer. */
    val heldCorrectly: StateFlow<Boolean> = _heldCorrectly
    private val sensor = object : OrientationEventListener(context) {
        override fun onOrientationChanged(degrees: Int) {
            synchronized(rotation) { rotation.onSensor(degrees) }
            updateFraming()
        }
    }

    /** Looks at the hardware. Needs no permission. Returns false if this phone can't work with Framebird. */
    suspend fun prepare(): Boolean {
        val found = ProcessCameraProvider.awaitInstance(context)
        val encoder = EncoderChoice.find() ?: return false
        encoderChoice = encoder
        provider = found
        log("encoder ${encoder.name}, hardware ${encoder.isHardware}")
        readCameras()
        reconcile()
        return cameras.isNotEmpty()
    }

    /** Main thread. */
    private fun readCameras() {
        readWithPermission = permitted()
        val list = CameraCatalog.read(context, provider ?: return, encoderChoice ?: return)
        controls = list.associate { it.position to CameraControls(it) }
        cameras = list.associateBy { it.position }
        for (camera in list) {
            log("camera ${camera.position}: " + camera.capabilities.modes.joinToString { "${it.width}x${it.height}@${it.maxFps}" })
        }
        if (previewCamera !in cameras) list.firstOrNull()?.let { previewCamera = it.position }
    }

    fun permitted() = context.checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED

    // ---- What is wanted ----------------------------------------------------------

    fun setPreview(surface: Surface) {
        renderer.setPreview(surface)
        previewWanted = true
        reconcile()
    }

    /** Returns once nothing draws on the surface any more. */
    fun clearPreview() {
        previewWanted = false
        renderer.detachPreview()
        reconcile()
    }

    fun setPreviewCamera(position: CameraPosition) {
        previewCamera = position
        reconcile()
    }

    fun setPreviewOrientation(display: Int, video: Orientation) {
        displayRotation = display
        if (streaming == null) orientation = video
        updateFraming()
    }

    /** Call when the user may have changed the camera permission. Main thread. */
    fun onPermissionChanged() {
        // Android keeps some details, like the focus range, to itself until then.
        if (permitted() && !readWithPermission) readCameras()
        reconcile()
    }

    override fun start(config: CaptureConfig, sink: CaptureSink) {
        previewCamera = config.camera
        streaming = Streaming(config, sink)
        reconcile()
    }

    override fun stop() {
        streaming = null
        reconcile()
    }

    override fun requestKeyframe() {
        worker.post { encoder?.requestKeyframe() }
    }

    override fun setControl(camera: CameraPosition, value: ControlValue) {
        controls[camera]?.set(value) ?: return
        updateFraming()
        main.removeCallbacks(applyControls)
        main.post(applyControls)
    }

    // ---- Making it so ------------------------------------------------------------

    private fun reconcile() {
        // Several changes in a row, like a new camera and its mode, restart capture once.
        main.removeCallbacks(updateCamera)
        main.postDelayed(updateCamera, SETTLE_MILLIS)
        worker.removeCallbacks(updateEncoder)
        // Stopping doesn't wait.
        worker.postDelayed(updateEncoder, if (streaming == null) 0 else SETTLE_MILLIS)
    }

    private val updateCamera = Runnable {
        val stream = streaming
        val permitted = permitted()
        if (!permitted) stream?.sink?.onFailure(ErrorCode.PermissionDenied)
        val camera = cameras[previewCamera]
        val wanted = if (camera != null && permitted && (previewWanted || stream != null)) {
            val mode = stream?.config?.mode
            Binding(camera.position, if (mode != null) Size(mode.width, mode.height) else smallest(camera))
        } else {
            null
        }
        if (wanted != bound) {
            provider?.unbindAll()
            active = null
            bound = wanted
            if (wanted == null) sensor.disable() else bind(camera!!, wanted.size, stream)
        }
    }

    private fun smallest(camera: PhoneCamera) = camera.capabilities.modes.minBy { it.height }.let { Size(it.width, it.height) }

    @androidx.annotation.OptIn(ExperimentalCamera2Interop::class)
    private fun bind(camera: PhoneCamera, size: Size, stream: Streaming?) {
        val controls = controls.getValue(camera.position)
        val builder = Preview.Builder().setResolutionSelector(
            ResolutionSelector.Builder()
                // CameraX prefers 4:3 unless told otherwise, whatever size is asked for.
                .setAspectRatioStrategy(AspectRatioStrategy.RATIO_16_9_FALLBACK_AUTO_STRATEGY)
                .setResolutionStrategy(ResolutionStrategy(size, ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER))
                .build(),
        )
        Camera2Interop.Extender(builder)
            .setSessionCaptureCallback(controls.measurements)
            .setCaptureRequestOption(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(CAMERA_FPS, CAMERA_FPS))
        val preview = builder.build()
        preview.setSurfaceProvider(renderer.executor) { request ->
            log("camera delivers ${request.resolution} for $size")
            val input = renderer.Input(request.resolution.width, request.resolution.height, camera.portraitWhenNatural)
            request.provideSurface(input.surface, renderer.executor) { input.release() }
        }
        try {
            active = provider!!.bindToLifecycle(lifecycle, camera.selector, preview)
        } catch (error: RuntimeException) {
            log("camera refused: ${error.javaClass.simpleName}")
            bound = null
            stream?.sink?.onFailure(ErrorCode.CameraUnavailable)
            return
        }
        sensor.enable()
        updateFraming()
        applyControls.run()
    }

    private val applyControls = Runnable {
        val camera = active ?: return@Runnable
        val controls = controls[bound?.camera] ?: return@Runnable
        controls.apply(camera, CAMERA_FPS)
        reportControls.run()
        // Again when automatic exposure and focus have settled.
        main.removeCallbacks(reportControls)
        main.postDelayed(reportControls, REPORT_MILLIS)
    }

    private val reportControls = Runnable {
        val position = bound?.camera ?: return@Runnable
        onPreviewState(Message.CameraState(position, controls.getValue(position).state()))
    }

    private fun updateFraming() {
        val controls = controls[previewCamera] ?: return
        // Android delivers the front camera mirrored, like a mirror on the wall.
        val mirror = controls.isOn(CameraControlId.Mirror) != (previewCamera == CameraPosition.Front)
        val flip = controls.isOn(CameraControlId.Flip)
        val turned = synchronized(rotation) {
            _heldCorrectly.value = rotation.isHeldFor(orientation)
            rotation.rotationFor(orientation)
        }
        renderer.encoderFraming = Framing(turned, mirror, flip)
        // On the phone the picture is upright for whoever looks at the screen.
        renderer.previewFraming = Framing((360 - displayRotation * 90) % 360, mirror, flip)
    }

    private val updateEncoder: Runnable = Runnable {
        val wanted = streaming
        val current = encoding
        if (wanted === current) return@Runnable
        if (wanted != null && wanted.config == current?.config && wanted.sink === current.sink) return@Runnable
        stopEncoder()
        if (wanted != null) startEncoder(wanted)
    }

    private fun startEncoder(stream: Streaming) {
        val config = stream.config
        val portrait = config.orientation == Orientation.Portrait
        val width = if (portrait) config.mode.height else config.mode.width
        val height = if (portrait) config.mode.width else config.mode.height
        val started = try {
            AvcEncoder(
                encoderChoice ?: return, width, height, config.mode.fps, config.bitrate,
                onFormat = { if (streaming === stream) stream.sink.onFormat(it) },
                onFrame = {
                    lastOutputNanos = System.nanoTime()
                    if (streaming === stream) stream.sink.onFrame(it)
                },
                onError = { worker.post { fail(stream, ErrorCode.Unknown) } },
            )
        } catch (error: Exception) {
            log("encoder refused ${width}x$height: ${error.javaClass.simpleName}")
            stream.sink.onFailure(ErrorCode.Unknown)
            return
        }
        encoding = stream
        encoder = started
        lastOutputNanos = System.nanoTime()
        orientation = config.orientation // together with the encoder's shape, or the picture would be squashed
        updateFraming()
        renderer.setEncoder(
            CameraRenderer.EncoderTarget(started.surface, width, height, config.mode.fps) {
                streaming === stream && stream.sink.ready
            },
        )
        worker.removeCallbacks(watch)
        worker.postDelayed(watch, WATCH_MILLIS)
    }

    private fun stopEncoder() {
        worker.removeCallbacks(watch)
        renderer.setEncoder(null)
        encoder?.release()
        encoder = null
        encoding = null
    }

    /** Notices a camera taken by another app and an encoder that went quiet; neither always reports it. */
    private val watch: Runnable = object : Runnable {
        override fun run() {
            val stream = encoding ?: return
            val now = System.nanoTime()
            if (!stream.sink.ready) lastOutputNanos = now // quiet on purpose
            when {
                now - maxOf(renderer.lastFrameNanos, startedNanos(stream)) > STALL_NANOS -> fail(stream, ErrorCode.CameraUnavailable)
                now - lastOutputNanos > STALL_NANOS -> fail(stream, ErrorCode.Unknown)
                else -> worker.postDelayed(this, WATCH_MILLIS)
            }
        }
    }

    private var watched: Streaming? = null
    private var watchedSince = 0L
    private fun startedNanos(stream: Streaming): Long {
        if (watched !== stream) {
            watched = stream
            watchedSince = System.nanoTime()
        }
        return watchedSince
    }

    private fun fail(stream: Streaming, code: ErrorCode) {
        if (streaming === stream) {
            log("capture failed: $code")
            stream.sink.onFailure(code)
        }
    }

    @Suppress("DEPRECATION") // the display's own position, needed before any window exists
    private fun naturalIsPortrait(): Boolean {
        val display = context.getSystemService(android.hardware.display.DisplayManager::class.java)
            .getDisplay(android.view.Display.DEFAULT_DISPLAY)
        val size = android.graphics.Point().also(display::getRealSize)
        return (size.y >= size.x) == (display.rotation % 2 == 0)
    }

    /** The engine decides when the camera runs, not a screen. */
    private class AlwaysOn : LifecycleOwner {
        private val registry = LifecycleRegistry(this)
        override val lifecycle: Lifecycle get() = registry

        init {
            Handler(Looper.getMainLooper()).post { registry.currentState = Lifecycle.State.RESUMED }
        }
    }

    private companion object {
        const val CAMERA_FPS = 30 // lower rates are thinned out while drawing
        const val SETTLE_MILLIS = 40L
        const val REPORT_MILLIS = 800L
        const val WATCH_MILLIS = 1_000L
        const val STALL_NANOS = 5_000_000_000L
    }
}
