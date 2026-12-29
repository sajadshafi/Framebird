package com.birdscode.framebird.camera

import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraMetadata
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.CaptureResult
import android.hardware.camera2.TotalCaptureResult
import android.util.Range
import androidx.camera.camera2.interop.Camera2CameraControl
import androidx.camera.camera2.interop.CaptureRequestOptions
import androidx.camera.camera2.interop.ExperimentalCamera2Interop
import androidx.camera.core.Camera
import com.birdscode.framebird.core.protocol.CameraControlId
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.video.CameraMath

/** The adjustments of one camera: remembers what was set, applies it, and reports what is in effect. */
@androidx.annotation.OptIn(ExperimentalCamera2Interop::class)
class CameraControls(private val camera: PhoneCamera) {
    private val ranges = camera.capabilities.controls.associateBy { it.control }
    private val chosen = mutableMapOf<CameraControlId, Int>() // absent: automatic, or the default

    // What automatic exposure and focus last decided.
    @Volatile private var measuredIso: Int? = null
    @Volatile private var measuredExposure: Long? = null
    @Volatile private var measuredFocus: Float? = null

    val measurements = object : CameraCaptureSession.CaptureCallback() {
        override fun onCaptureCompleted(session: CameraCaptureSession, request: CaptureRequest, result: TotalCaptureResult) {
            measuredIso = result.get(CaptureResult.SENSOR_SENSITIVITY) ?: measuredIso
            measuredExposure = result.get(CaptureResult.SENSOR_EXPOSURE_TIME) ?: measuredExposure
            measuredFocus = result.get(CaptureResult.LENS_FOCUS_DISTANCE) ?: measuredFocus
        }
    }

    @Synchronized
    fun set(value: ControlValue) {
        val range = ranges[value.control] ?: return // not offered, so not possible
        if (value.automatic) {
            chosen.remove(value.control)
        } else {
            chosen[value.control] = value.value.coerceIn(range.min, range.max)
        }
    }

    fun isOn(control: CameraControlId): Boolean = synchronized(this) { chosen[control] ?: 0 } != 0

    @Synchronized
    fun state(): List<ControlValue> = ranges.values.map { range ->
        val value = chosen[range.control]
        val measured = when (range.control) {
            CameraControlId.Iso -> measuredIso
            CameraControlId.ExposureTime -> measuredExposure?.let { (it / 1000).toInt() }
            CameraControlId.Focus -> measuredFocus?.let { CameraMath.focusPercent(it, camera.traits) }
            else -> null
        }
        ControlValue(
            range.control, automatic = range.hasAuto && value == null,
            value = value ?: (measured ?: range.default).coerceIn(range.min, range.max),
        )
    }

    /** Main thread. */
    @Synchronized
    fun apply(active: Camera, fps: Int) {
        val control = active.cameraControl
        if (CameraControlId.Zoom in ranges) control.setZoomRatio((chosen[CameraControlId.Zoom] ?: 100) / 100f)
        if (CameraControlId.Light in ranges) control.enableTorch((chosen[CameraControlId.Light] ?: 0) > 0)

        val options = CaptureRequestOptions.Builder()
            .setCaptureRequestOption(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(fps, fps))
        val traits = camera.traits
        val iso = chosen[CameraControlId.Iso]
        val exposure = chosen[CameraControlId.ExposureTime]
        if (iso != null || exposure != null) {
            // The sensor takes both or neither, so the other one keeps what automatic exposure chose last.
            options.setCaptureRequestOption(CaptureRequest.CONTROL_AE_MODE, CameraMetadata.CONTROL_AE_MODE_OFF)
                .setCaptureRequestOption(
                    CaptureRequest.SENSOR_SENSITIVITY,
                    (iso ?: measuredIso ?: traits.iso!!.first).coerceIn(traits.iso!!),
                )
                .setCaptureRequestOption(
                    CaptureRequest.SENSOR_EXPOSURE_TIME,
                    CameraMath.exposureNanos(
                        exposure ?: minOf(CameraMath.FRAME_MICROS.toLong(), (measuredExposure ?: 16_667_000L) / 1000).toInt(), traits,
                    ),
                )
                .setCaptureRequestOption(CaptureRequest.SENSOR_FRAME_DURATION, 1_000_000_000L / fps)
        } else if (CameraControlId.ExposureBias in ranges) {
            options.setCaptureRequestOption(
                CaptureRequest.CONTROL_AE_EXPOSURE_COMPENSATION,
                CameraMath.biasSteps(chosen[CameraControlId.ExposureBias] ?: 0, traits),
            )
        }
        chosen[CameraControlId.Focus]?.let {
            options.setCaptureRequestOption(CaptureRequest.CONTROL_AF_MODE, CameraMetadata.CONTROL_AF_MODE_OFF)
                .setCaptureRequestOption(CaptureRequest.LENS_FOCUS_DISTANCE, CameraMath.focusDioptres(it, traits))
        }
        Camera2CameraControl.from(control).setCaptureRequestOptions(options.build())
    }
}
