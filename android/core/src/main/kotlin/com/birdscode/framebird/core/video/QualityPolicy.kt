package com.birdscode.framebird.core.video

import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.ModeCapability
import com.birdscode.framebird.core.protocol.Orientation
import com.birdscode.framebird.core.protocol.ThermalLevel

/** What the computer asked for. Sizes are landscape. [adaptive] means part of it was left on Auto. */
data class RequestedMode(
    val width: Int = 1280,
    val height: Int = 720,
    val fps: Int = 30,
    val orientation: Orientation = Orientation.Landscape,
    val adaptive: Boolean = true,
)

data class VideoMode(val width: Int, val height: Int, val fps: Int)

/** Decides what is actually captured, so the phone never announces a mode it isn't delivering. */
object QualityPolicy {
    private const val WARM_HEIGHT = 720
    private const val HOT_FPS = 15
    private const val BITS_PER_PIXEL = 0.07

    /** The closest mode the camera offers, reduced when the phone is too warm to keep it up. */
    fun resolve(requested: RequestedMode, camera: CameraCapabilities, thermal: ThermalLevel): VideoMode? {
        val offered = camera.modes.sortedBy { it.height }
        val fitting = offered.lastOrNull { it.height <= requested.height } ?: offered.firstOrNull() ?: return null
        val normal = fitting.at(requested.fps)
        val lighter = (offered.firstOrNull { it.height >= WARM_HEIGHT } ?: offered.first()).takeIf { it.height < normal.height }
        return when {
            thermal == ThermalLevel.Critical -> (lighter?.at(normal.fps) ?: normal).let { it.copy(fps = minOf(it.fps, HOT_FPS)) }
            thermal == ThermalLevel.Serious && requested.adaptive -> lighter?.at(normal.fps) ?: normal
            else -> normal
        }
    }

    private fun ModeCapability.at(fps: Int) = VideoMode(width, height, fps.coerceIn(1, maxFps))

    /** Matches the iPhone app, so both look alike on the computer. */
    fun bitrate(mode: VideoMode): Int = (mode.width.toDouble() * mode.height * mode.fps * BITS_PER_PIXEL).toInt()
}

/**
 * Follows the phone's temperature: worse takes effect at once, better only after it has
 * lasted, so the picture doesn't flip back and forth.
 */
class ThermalFilter(private val recoveryMillis: Long = 30_000) {
    var level = ThermalLevel.Nominal
        private set
    private var coolerSince: Long? = null

    /** Returns true if [level] changed. */
    fun update(measured: ThermalLevel, nowMillis: Long): Boolean {
        if (measured == level) {
            coolerSince = null
            return false
        }
        if (measured < level) {
            val since = coolerSince ?: nowMillis.also { coolerSince = it }
            if (nowMillis - since < recoveryMillis) return false
        }
        coolerSince = null
        level = measured
        return true
    }
}

/** Notices when the network keeps up poorly, from the frames delivered each second. */
class DeliveryMonitor {
    private var slowSeconds = 0

    /** True once delivery has stayed below 80% of the target for five seconds. */
    val slow: Boolean get() = slowSeconds >= SECONDS

    fun onSecond(delivered: Int, target: Int) {
        slowSeconds = if (delivered < target * THRESHOLD) slowSeconds + 1 else 0
    }

    fun reset() {
        slowSeconds = 0
    }

    private companion object {
        const val SECONDS = 5
        const val THRESHOLD = 0.8
    }
}
