package com.birdscode.framebird.core.video

import com.birdscode.framebird.core.protocol.Orientation

/**
 * How far to turn the camera's picture so it's upright on the computer. Angles are degrees
 * the phone is turned clockwise from its natural position.
 */
class RotationPolicy(private val naturalIsPortrait: Boolean) {
    private var measured = 0

    /** [degrees] from the orientation sensor, or a negative number while the phone lies flat. */
    fun onSensor(degrees: Int) {
        if (degrees < 0) return
        val quarter = (degrees + 45) / 90 % 4 * 90
        // Only turn once clearly past the diagonal.
        val distance = Math.floorMod(degrees - quarter + 180, 360) - 180
        if (quarter != measured && kotlin.math.abs(distance) <= 45 - HYSTERESIS) measured = quarter
    }

    /** Remembers the last usable position per orientation, so a phone laid down doesn't turn the picture. */
    fun rotationFor(orientation: Orientation): Int = if (matches(measured, orientation)) {
        measured.also { last[orientation.ordinal] = it }
    } else {
        last[orientation.ordinal] ?: (if (matches(0, orientation)) 0 else 270) // 270: the usual way to hold a camera sideways
    }

    /** False when the user has to turn the phone to get an upright picture. */
    fun isHeldFor(orientation: Orientation): Boolean = matches(measured, orientation)

    private val last = arrayOfNulls<Int>(2)

    private fun matches(rotation: Int, orientation: Orientation): Boolean {
        val portrait = (rotation % 180 == 0) == naturalIsPortrait
        return portrait == (orientation == Orientation.Portrait)
    }

    private companion object {
        const val HYSTERESIS = 10
    }
}

/** Passes at most [fps] frames a second, spread evenly. */
class FrameLimiter(fps: Int) {
    private val interval = 1_000_000_000L / fps
    private var next = Long.MIN_VALUE

    fun accept(timestampNanos: Long): Boolean {
        // Cameras jitter, so a frame slightly early still counts for its slot.
        if (next != Long.MIN_VALUE && timestampNanos < next - interval / 4) return false
        val behind = next == Long.MIN_VALUE || timestampNanos - next > interval
        next = (if (behind) timestampNanos else next) + interval
        return true
    }
}
