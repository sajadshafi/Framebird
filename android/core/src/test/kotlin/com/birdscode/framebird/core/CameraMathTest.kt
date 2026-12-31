package com.birdscode.framebird.core

import com.birdscode.framebird.core.protocol.CameraControlId
import com.birdscode.framebird.core.protocol.ControlRange
import com.birdscode.framebird.core.protocol.Orientation
import com.birdscode.framebird.core.video.CameraMath
import com.birdscode.framebird.core.video.CameraTraits
import com.birdscode.framebird.core.video.FrameLimiter
import com.birdscode.framebird.core.video.RotationPolicy
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CameraMathTest {
    private val full = CameraTraits(
        zoom = 1f..8f, hasTorch = true, biasSteps = -24..24, biasStep = 1 / 6f, iso = 50..3200,
        exposureNanos = 13_000L..500_000_000L, nearestFocus = 10f, manualFocus = true,
    )

    @Test
    fun `the preview is drawn no larger than 720p video, in the shape of its view`() {
        assertEquals(1080 to 600, CameraMath.previewSize(1080, 600))
        assertEquals(1280 to 720, CameraMath.previewSize(2560, 1440))
        assertEquals(728 to 1280, CameraMath.previewSize(1080, 1900))
        assertEquals(1280 to 1, CameraMath.previewSize(4000, 1))
    }

    @Test
    fun `pictures of another shape are cropped, not stretched`() {
        assertEquals(1f to 1f, CameraMath.videoCrop(1920, 1080, portrait = true))
        // 4:3, as most sensors are: 1440x1080 of which 1440x810 is used.
        assertEquals(0.75f to 1f, CameraMath.videoCrop(1440, 1080, portrait = true))
        assertEquals(1f to 0.75f, CameraMath.videoCrop(1440, 1080, portrait = false))
        val (width, height) = CameraMath.videoCrop(2400, 1080, portrait = false)
        assertEquals(1920f, 2400 * width, 0.5f)
        assertEquals(1f, height)
    }

    @Test
    fun `controls come from what the camera can do`() {
        val controls = CameraMath.controls(full).associateBy { it.control }
        assertEquals(ControlRange(CameraControlId.Zoom, 100, 800, 10, 100), controls[CameraControlId.Zoom])
        assertEquals(-400..400, controls.getValue(CameraControlId.ExposureBias).run { min..max })
        assertEquals(13..33_333, controls.getValue(CameraControlId.ExposureTime).run { min..max })
        assertTrue(controls.getValue(CameraControlId.Focus).hasAuto)
        assertEquals(
            listOf(CameraControlId.Mirror, CameraControlId.Flip),
            CameraMath.controls(CameraTraits(zoom = 1f..1f, nearestFocus = 5f)).map { it.control },
        )
    }

    @Test
    fun `units convert both ways`() {
        assertEquals(6, CameraMath.biasSteps(100, full))
        assertEquals(24, CameraMath.biasSteps(9999, full))
        assertEquals(10f, CameraMath.focusDioptres(0, full))
        assertEquals(0f, CameraMath.focusDioptres(100, full))
        for (percent in 0..100) assertEquals(percent, CameraMath.focusPercent(CameraMath.focusDioptres(percent, full), full))
        assertEquals(13_000L, CameraMath.exposureNanos(1, full))
    }

    @Test
    fun `the picture is upright however the phone is held`() {
        val phone = RotationPolicy(naturalIsPortrait = true)
        assertEquals(0, phone.rotationFor(Orientation.Portrait))
        assertEquals(270, phone.rotationFor(Orientation.Landscape)) // a guess until it's turned
        assertFalse(phone.isHeldFor(Orientation.Landscape))
        phone.onSensor(92)
        assertEquals(90, phone.rotationFor(Orientation.Landscape))
        phone.onSensor(50) // not clearly turned yet
        assertEquals(90, phone.rotationFor(Orientation.Landscape))
        phone.onSensor(-1)
        phone.onSensor(355)
        assertEquals(90, phone.rotationFor(Orientation.Landscape)) // remembered
        assertEquals(0, phone.rotationFor(Orientation.Portrait))
        assertEquals(0, RotationPolicy(naturalIsPortrait = false).rotationFor(Orientation.Landscape))
    }

    @Test
    fun `frame rates are limited evenly`() {
        fun count(from: Int, to: Int): Int {
            val limiter = FrameLimiter(to)
            return (0 until from * 10).count { limiter.accept(it * 1_000_000_000L / from + (it % 3) * 1_000_000L) }
        }
        assertEquals(300, count(30, 30))
        assertEquals(240.0, count(30, 24).toDouble(), 3.0)
        assertEquals(150.0, count(30, 15).toDouble(), 2.0)
        assertEquals(150, count(15, 30)) // can't add frames
    }
}
