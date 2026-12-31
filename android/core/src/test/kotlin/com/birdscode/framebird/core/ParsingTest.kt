package com.birdscode.framebird.core

import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.pairing.toHex
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ModeCapability
import com.birdscode.framebird.core.protocol.ThermalLevel
import com.birdscode.framebird.core.transport.ReceiverAddress
import com.birdscode.framebird.core.video.Avc
import com.birdscode.framebird.core.video.DeliveryMonitor
import com.birdscode.framebird.core.video.QualityPolicy
import com.birdscode.framebird.core.video.RequestedMode
import com.birdscode.framebird.core.video.ThermalFilter
import com.birdscode.framebird.core.video.VideoMode
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class ParsingTest {
    private val id = "ab".repeat(16)
    private fun txt(vararg pairs: Pair<String, String?>) = pairs.associate { it.first to it.second?.toByteArray() }
    private val valid = txt("txtvers" to "1", "pv" to "1", "id" to id, "os" to "windows")

    @Test
    fun `a complete record is understood`() {
        val record = ReceiverRecord.parse("STUDIO", "10.0.0.5", 47391, valid)!!
        assertEquals("STUDIO", record.name)
        assertEquals(ReceiverAddress("10.0.0.5", 47391), record.address)
        assertTrue(record.compatible)
        assertFalse(ReceiverRecord.parse("STUDIO", "10.0.0.5", 47391, valid + txt("pv" to "2"))!!.compatible)
        assertEquals(id, ReceiverRecord.parse("A", "h", 1, txt("TXTVERS" to "1", "PV" to "1", "ID" to id.uppercase()))!!.advertisedId)
    }

    @Test
    fun `incomplete and invalid records are ignored`() {
        for (key in listOf("txtvers", "pv", "id")) {
            assertNull(key, ReceiverRecord.parse("A", "h", 1, valid - key))
            assertNull(key, ReceiverRecord.parse("A", "h", 1, valid + txt(key to null)))
            assertNull(key, ReceiverRecord.parse("A", "h", 1, valid + txt(key to "x")))
        }
        assertNull(ReceiverRecord.parse("A", null, 1, valid))
        assertNull(ReceiverRecord.parse("A", "h", 0, valid))
        assertEquals("Computer", ReceiverRecord.parse("\u0007 ", "h", 1, valid)!!.name)
    }

    @Test
    fun `a computer found twice is listed once`() {
        val first = ReceiverRecord.parse("B", "10.0.0.5", 1, valid)!!
        val second = first.copy(address = ReceiverAddress("10.0.0.6", 1))
        val other = ReceiverRecord.parse("a", "10.0.0.7", 1, valid + txt("id" to "cd".repeat(16)))!!
        assertEquals(listOf(other, second), ReceiverRecord.merge(listOf(first, second, other)))
    }

    @Test
    fun `typed addresses`() {
        assertEquals(ReceiverAddress("192.168.1.20", 47391), ReceiverRecord.parseAddress(" 192.168.1.20 "))
        assertEquals(ReceiverAddress("studio.local", 5000), ReceiverRecord.parseAddress("studio.local:5000"))
        for (bad in listOf("", "192.168.1", "192.168.1.256", "1.2.3.4:", "1.2.3.4:0", "1.2.3.4:70000", "a b", "http://x")) {
            assertNull(bad, ReceiverRecord.parseAddress(bad))
        }
    }

    private fun bytes(hex: String) = hex.replace(" ", "").chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    @Test
    fun `annex B becomes AVCC without parameter sets`() {
        val unit = bytes("00000001 0910  00000001 6742c01f  000001 68ce  00000001 6588aa00bb  000001 419a 00 00")
        assertEquals("000000056588aa00bb" + "00000002419a", Avc.toAvcc(unit).toHex())
        val sets = Avc.parameterSets(bytes("00000001 6742c01f"), bytes("00000001 68ce"))!!
        assertArrayEquals(bytes("6742c01f"), sets.sps)
        assertArrayEquals(bytes("68ce"), sets.pps)
        assertEquals(sets, Avc.parameterSets(unit))
        assertNull(Avc.parameterSets(bytes("00000001 6742c01f")))
        assertEquals(0, Avc.toAvcc(ByteArray(0)).size)
        assertEquals(0, Avc.toAvcc(bytes("000001")).size)
    }

    @Test
    fun `AVCC reuses the buffer only when every start code has room for a length`() {
        val plain = bytes("00000001 6588aa  00000001 419a")
        assertSame(plain, Avc.toAvcc(plain))
        assertEquals("000000036588aa" + "00000002419a", plain.toHex())
        // A short and a long start code add up to the same size, but the lengths wouldn't fit in place.
        val mixed = bytes("000001 6588aa  0000000001 419a")
        assertEquals("000000036588aa" + "00000002419a", Avc.toAvcc(mixed).toHex())
        val units = bytes("00000001 6742c01f 00000001 68ce 00000001 6588")
        assertEquals(Avc.parameterSets(units), Avc.parameterSets(units, Avc.split(units)))
    }

    private val camera = CameraCapabilities(
        CameraPosition.Back, listOf(ModeCapability(1920, 1080, 30), ModeCapability(1280, 720, 30)), emptyList(),
    )

    @Test
    fun `only offered modes are captured, and heat makes them lighter`() {
        fun resolve(height: Int, fps: Int, adaptive: Boolean, thermal: ThermalLevel) =
            QualityPolicy.resolve(RequestedMode(height * 16 / 9, height, fps, adaptive = adaptive), camera, thermal)

        assertEquals(VideoMode(1920, 1080, 24), resolve(1080, 24, false, ThermalLevel.Fair))
        assertEquals(VideoMode(1920, 1080, 30), resolve(2160, 60, false, ThermalLevel.Nominal))
        assertEquals(VideoMode(1280, 720, 30), resolve(480, 30, false, ThermalLevel.Nominal))
        assertEquals(VideoMode(1920, 1080, 30), resolve(1080, 30, false, ThermalLevel.Serious)) // chosen, so kept
        assertEquals(VideoMode(1280, 720, 30), resolve(1080, 30, true, ThermalLevel.Serious))
        assertEquals(VideoMode(1280, 720, 15), resolve(1080, 30, false, ThermalLevel.Critical))
        assertNull(QualityPolicy.resolve(RequestedMode(), camera.copy(modes = emptyList()), ThermalLevel.Nominal))
    }

    @Test
    fun `heat counts at once, cooling only after a while`() {
        val filter = ThermalFilter(recoveryMillis = 1000)
        assertTrue(filter.update(ThermalLevel.Serious, 0))
        assertFalse(filter.update(ThermalLevel.Nominal, 100))
        assertFalse(filter.update(ThermalLevel.Serious, 900)) // warm again: start over
        assertFalse(filter.update(ThermalLevel.Nominal, 1000))
        assertFalse(filter.update(ThermalLevel.Nominal, 1900))
        assertTrue(filter.update(ThermalLevel.Nominal, 2000))
        assertEquals(ThermalLevel.Nominal, filter.level)
    }

    @Test
    fun `slow delivery is reported after five seconds`() {
        val monitor = DeliveryMonitor()
        repeat(4) { monitor.onSecond(20, 30) }
        assertFalse(monitor.slow)
        monitor.onSecond(20, 30)
        assertTrue(monitor.slow)
        monitor.onSecond(29, 30)
        assertFalse(monitor.slow)
    }
}
