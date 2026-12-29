package com.birdscode.framebird.core.video

import com.birdscode.framebird.core.protocol.CameraControlId
import com.birdscode.framebird.core.protocol.ControlRange
import kotlin.math.roundToInt
import kotlin.math.roundToLong

/** What a camera reports about itself, in Android's units. Null means it can't be set by hand. */
data class CameraTraits(
    val zoom: ClosedFloatingPointRange<Float>? = null,
    val hasTorch: Boolean = false,
    /** Exposure compensation in steps, and the size of one step in EV. */
    val biasSteps: IntRange = 0..0,
    val biasStep: Float = 0f,
    val iso: IntRange? = null,
    val exposureNanos: LongRange? = null,
    /** Lens power in dioptres at the nearest distance; 0 for a fixed lens. */
    val nearestFocus: Float = 0f,
    val manualFocus: Boolean = false,
)

/** Translates between Android's camera units and the protocol's. */
object CameraMath {
    const val FRAME_MICROS = 33_333 // longer exposures would lower the frame rate

    fun controls(traits: CameraTraits): List<ControlRange> = buildList {
        traits.zoom?.takeIf { it.endInclusive > it.start }?.let {
            add(ControlRange(CameraControlId.Zoom, (it.start * 100).roundToInt(), (it.endInclusive * 100).roundToInt(), 10, 100))
        }
        if (traits.hasTorch) add(ControlRange(CameraControlId.Light, 0, 1, 1, 0))
        if (traits.biasStep > 0 && traits.biasSteps.first < traits.biasSteps.last) {
            val step = maxOf(1, (traits.biasStep * 100).roundToInt())
            add(ControlRange(CameraControlId.ExposureBias, bias(traits.biasSteps.first, traits), bias(traits.biasSteps.last, traits), step, 0))
        }
        val exposure = traits.exposureNanos
        if (traits.iso != null && exposure != null && traits.iso.first < traits.iso.last) {
            add(ControlRange(CameraControlId.Iso, traits.iso.first, traits.iso.last, 1, traits.iso.first, ControlRange.HAS_AUTO))
            val shortest = maxOf(1, ((exposure.first + 999) / 1000).toInt())
            val longest = minOf(FRAME_MICROS.toLong(), exposure.last / 1000).toInt()
            if (shortest < longest) {
                add(
                    ControlRange(
                        CameraControlId.ExposureTime, shortest, longest, 1, minOf(longest, 16_667).coerceAtLeast(shortest),
                        ControlRange.HAS_AUTO or ControlRange.LOG_SCALE,
                    ),
                )
            }
        }
        if (traits.manualFocus && traits.nearestFocus > 0) {
            add(ControlRange(CameraControlId.Focus, 0, 100, 1, 100, ControlRange.HAS_AUTO))
        }
        // Done while drawing, so every camera has them.
        add(ControlRange(CameraControlId.Mirror, 0, 1, 1, 0))
        add(ControlRange(CameraControlId.Flip, 0, 1, 1, 0))
    }

    private fun bias(steps: Int, traits: CameraTraits) = (steps * traits.biasStep * 100).roundToInt()

    fun biasSteps(hundredths: Int, traits: CameraTraits): Int =
        (hundredths / 100f / traits.biasStep).roundToInt().coerceIn(traits.biasSteps)

    fun exposureNanos(micros: Int, traits: CameraTraits): Long = (micros * 1000L).coerceIn(traits.exposureNanos!!)

    /** 0% is the nearest distance, 100% infinity. */
    fun focusDioptres(percent: Int, traits: CameraTraits): Float =
        traits.nearestFocus * (1 - percent.coerceIn(0, 100) / 100f)

    fun focusPercent(dioptres: Float, traits: CameraTraits): Int =
        if (traits.nearestFocus <= 0) 100
        else ((1 - dioptres / traits.nearestFocus) * 100).roundToLong().toInt().coerceIn(0, 100)
}
