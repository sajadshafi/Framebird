package com.birdscode.framebird.camera

import android.content.Context
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCharacteristics as Traits
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CameraMetadata
import android.util.Size
import androidx.camera.camera2.interop.Camera2CameraInfo
import androidx.camera.camera2.interop.ExperimentalCamera2Interop
import androidx.camera.core.CameraInfo
import androidx.camera.core.CameraSelector
import androidx.camera.lifecycle.ProcessCameraProvider
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ModeCapability
import com.birdscode.framebird.core.video.CameraMath
import com.birdscode.framebird.core.video.CameraTraits
import com.birdscode.framebird.video.EncoderChoice

/** One of the phone's cameras: what it offers, and how its picture sits in the phone. */
class PhoneCamera(
    val position: CameraPosition,
    val traits: CameraTraits,
    val capabilities: CameraCapabilities,
    /** The picture is taller than wide while the phone is in its natural position. */
    val portraitWhenNatural: Boolean,
) {
    val selector: CameraSelector
        get() = if (position == CameraPosition.Back) CameraSelector.DEFAULT_BACK_CAMERA else CameraSelector.DEFAULT_FRONT_CAMERA
}

/** Finds the cameras and the modes that both camera and encoder can sustain. */
@androidx.annotation.OptIn(ExperimentalCamera2Interop::class)
object CameraCatalog {
    // Only what has been tested end to end. More modes need sustained tests first; see docs/android.md.
    private val MODES = listOf(Size(1280, 720), Size(1920, 1080))
    private const val FPS = 30

    fun read(context: Context, provider: ProcessCameraProvider, encoder: EncoderChoice): List<PhoneCamera> =
        CameraPosition.entries.mapNotNull { position ->
            val selector = if (position == CameraPosition.Back) CameraSelector.DEFAULT_BACK_CAMERA else CameraSelector.DEFAULT_FRONT_CAMERA
            if (!provider.hasCamera(selector)) return@mapNotNull null
            describe(context, position, provider.getCameraInfo(selector), encoder)
        }

    private fun describe(context: Context, position: CameraPosition, info: CameraInfo, encoder: EncoderChoice): PhoneCamera? {
        // Not through CameraX: it keeps what it read before the user granted the camera permission,
        // when Android still holds back the focus range.
        val camera = context.getSystemService(CameraManager::class.java)
            .getCameraCharacteristics(Camera2CameraInfo.from(info).cameraId)
        val sizes = camera[Traits.SCALER_STREAM_CONFIGURATION_MAP] ?: return null
        val rates = camera[Traits.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES].orEmpty()
        if (rates.none { it.upper >= FPS }) return null
        val offered = sizes.getOutputSizes(SurfaceTexture::class.java).orEmpty().toSet()
        val modes = MODES.filter { size ->
            size in offered && encoder.supports(size.width, size.height, FPS) &&
                // 0 means the camera doesn't say. A little slack, as 30 fps is often listed as 33.4 ms.
                sizes.getOutputMinFrameDuration(SurfaceTexture::class.java, size) <= 1_000_000_000L / FPS + 500_000
        }.map { ModeCapability(it.width, it.height, FPS) }
        if (modes.isEmpty()) return null

        if(modes.isExposureCompensationSupported) {
            val ability = camera[Traits.REQUEST_AVAILABLE_CAPABILITIES]
        }

        val abilities = camera[Traits.REQUEST_AVAILABLE_CAPABILITIES]?.toList().orEmpty()
        val manual = CameraMetadata.REQUEST_AVAILABLE_CAPABILITIES_MANUAL_SENSOR in abilities
        val focusModes = camera[Traits.CONTROL_AF_AVAILABLE_MODES]?.toList().orEmpty()
        val zoom = info.zoomState.value
        val exposure = info.exposureState
        val traits = CameraTraits(
            zoom = zoom?.let { it.minZoomRatio..it.maxZoomRatio },
            hasTorch = info.hasFlashUnit(),
            biasSteps = if (exposure.isExposureCompensationSupported) {
                exposure.exposureCompensationRange.run { lower..upper }
            } else {
                0..0
            },
            biasStep = exposure.exposureCompensationStep.toFloat(),
            iso = camera[Traits.SENSOR_INFO_SENSITIVITY_RANGE]
                ?.takeIf { manual }?.run { lower..upper },
            exposureNanos = camera[Traits.SENSOR_INFO_EXPOSURE_TIME_RANGE]
                ?.takeIf { manual }?.run { lower..upper },
            nearestFocus = camera[Traits.LENS_INFO_MINIMUM_FOCUS_DISTANCE] ?: 0f,
            manualFocus = manual && CameraMetadata.CONTROL_AF_MODE_OFF in focusModes,
        )
        return PhoneCamera(
            position, traits, CameraCapabilities(position, modes, CameraMath.controls(traits)),
            portraitWhenNatural = info.sensorRotationDegrees % 180 != 0,
        )
    }
}
