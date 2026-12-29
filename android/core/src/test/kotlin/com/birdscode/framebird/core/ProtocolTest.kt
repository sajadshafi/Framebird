package com.birdscode.framebird.core

import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.pairing.Pairing
import com.birdscode.framebird.core.pairing.hexToBytes
import com.birdscode.framebird.core.pairing.toHex
import com.birdscode.framebird.core.protocol.*
import java.io.File
import kotlin.random.Random
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Test

private fun sequence(first: Int, count: Int = 32) = Blob(ByteArray(count) { (first + it).toByte() })
private fun blob(vararg bytes: Int) = Blob(ByteArray(bytes.size) { bytes[it].toByte() })

/** The same cases as core/tests/golden_tests.cpp, checked against the same file. */
class ProtocolTest {
    private val cases: Map<String, Message> = mapOf(
        "hello" to Message.Hello(1, "DESKTOP-1", "windows:DESKTOP-1"),
        "hello_ack" to Message.HelloAck(
            deviceName = "Zoë’s Pixel", deviceModel = "Pixel 8",
            cameras = listOf(CameraPosition.Back, CameraPosition.Front),
            presets = listOf(QualityPreset.Auto, QualityPreset.Hd720p30),
            capabilities = listOf(
                CameraCapabilities(
                    CameraPosition.Back,
                    listOf(ModeCapability(1280, 720, 30), ModeCapability(1920, 1080, 30)),
                    listOf(
                        ControlRange(CameraControlId.Zoom, min = 100, max = 800, step = 10, default = 100),
                        ControlRange(
                            CameraControlId.ExposureTime, min = 100, max = 33333, step = 1, default = 16667,
                            flags = ControlRange.HAS_AUTO or ControlRange.LOG_SCALE,
                        ),
                    ),
                ),
                CameraCapabilities(
                    CameraPosition.Front, listOf(ModeCapability(1280, 720, 30)),
                    listOf(ControlRange(CameraControlId.ExposureBias, min = -200, max = 200, step = 10, default = 0)),
                ),
            ),
            appVersion = "0.3.0 (build 7)",
        ),
        "hello_ack_empty" to Message.HelloAck(),
        "start_stream" to Message.StartStream(CameraPosition.Front, QualityPreset.Hd1080p30),
        "stop_stream" to Message.StopStream,
        "stream_format" to Message.StreamFormat(1280, 720, 30, blob(0x67, 0x42, 0xC0, 0x1F), blob(0x68, 0xCE)),
        "video_frame_key" to Message.VideoFrame(0x0123456789ABCDEF, true, blob(0, 0, 0, 2, 0x65, 0x88)),
        "video_frame_delta" to Message.VideoFrame(33333, false, blob(0, 0, 0, 1, 0x41)),
        "request_keyframe" to Message.RequestKeyframe,
        "set_camera" to Message.SetCamera(CameraPosition.Front),
        "set_quality" to Message.SetQuality(QualityPreset.Hd1080p60),
        "ping" to Message.Ping(7, -1),
        "pong" to Message.Pong(7, 1234567),
        "device_status" to Message.DeviceStatus(80, true, ThermalLevel.Serious),
        "error" to Message.Error(ErrorCode.NeedsConfirmation, "Tap Start"),
        "bye" to Message.Bye("Desktop disconnected"),
        "set_video_mode" to Message.SetVideoMode(1920, 1080, 24, Orientation.Portrait, false),
        "set_control" to Message.SetControl(CameraPosition.Back, ControlValue(CameraControlId.ExposureBias, false, -70)),
        "camera_state" to Message.CameraState(
            CameraPosition.Back,
            listOf(ControlValue(CameraControlId.Iso, true, 400), ControlValue(CameraControlId.Light, false, 1)),
        ),
        "attach" to Message.Attach(1, "android", "Pixel", "Pixel 8", "0.3.0", false, Blob.EMPTY),
        "attach_pairing" to Message.Attach(1, "android", "Pixel", "Pixel 8", "0.3.0", true, sequence(1)),
        "attach_reply_accepted" to Message.AttachReply(AttachStatus.Accepted, "DESKTOP-1", Blob.EMPTY),
        "attach_reply_pairing" to Message.AttachReply(AttachStatus.Pairing, "DESKTOP-1", sequence(64)),
        "pair_reveal" to Message.PairReveal(sequence(128)),
        "pair_confirm" to Message.PairConfirm(true),
        "phone_request_start" to Message.PhoneRequest(streaming = true),
        "phone_request_all" to Message.PhoneRequest(false, CameraPosition.Front, VideoChoice(1080, 0, Orientation.Portrait)),
    )

    private fun parse(packet: ByteArray): Message? {
        val header = PacketHeader.decode(packet.copyOf(Wire.HEADER_SIZE))
        assertEquals(packet.size - Wire.HEADER_SIZE, header.length)
        return MessageCodec.decode(header.type, packet.copyOfRange(Wire.HEADER_SIZE, packet.size))
    }

    @Test
    fun `every message matches the desktop byte for byte`() {
        val golden = File(System.getProperty("framebird.golden")).readLines().filter { it.isNotBlank() }
            .associate { it.substringBefore(' ') to it.substringAfter(' ') }
        assertEquals(golden.keys, cases.keys)
        for ((name, message) in cases) {
            assertEquals(name, golden[name], MessageCodec.encode(message).toHex())
            assertEquals(name, message, parse(golden.getValue(name).hexToBytes()!!))
        }
    }

    @Test
    fun `truncated and random payloads only ever fail with ProtocolException`() {
        for (message in cases.values) {
            val payload = MessageCodec.encode(message).drop(Wire.HEADER_SIZE).toByteArray()
            for (length in payload.indices) decodeOrRefuse(MessageCodec.typeOf(message), payload.copyOf(length))
        }
        val random = Random(1)
        repeat(20_000) { decodeOrRefuse(random.nextInt(0, 30), random.nextBytes(random.nextInt(0, 80))) }
    }

    private fun decodeOrRefuse(type: Int, payload: ByteArray) {
        try {
            MessageCodec.decode(type, payload)
        } catch (_: ProtocolException) {
        }
    }

    @Test
    fun `bad headers are refused`() {
        val good = PacketHeader(10, 16).encode()
        fun with(index: Int, value: Int) = good.copyOf().also { it[index] = value.toByte() }
        assertThrows(ProtocolException::class.java) { PacketHeader.decode(with(0, 0)) }
        assertThrows(ProtocolException::class.java) { PacketHeader.decode(with(4, 2)) }
        assertThrows(ProtocolException::class.java) { PacketHeader.decode(with(8, 0x7F)) } // too large
        assertThrows(ProtocolException::class.java) { PacketHeader.decode(with(8, 0xFF)) } // negative as an Int
    }

    @Test
    fun `unknown types are skipped, extra bytes ignored, bad values refused`() {
        assertNull(MessageCodec.decode(200, ByteArray(5)))
        assertEquals(Message.SetCamera(CameraPosition.Front), MessageCodec.decode(8, byteArrayOf(1, 9, 9)))
        assertThrows(ProtocolException::class.java) { MessageCodec.decode(8, byteArrayOf(7)) }
        assertThrows(ProtocolException::class.java) { MessageCodec.decode(21, byteArrayOf(2)) }
        assertThrows(ProtocolException::class.java) { MessageCodec.decode(14, byteArrayOf(0, 1, 0xFF.toByte())) } // not UTF-8
        assertEquals(Message.Error(ErrorCode.Unknown, ""), MessageCodec.decode(13, byteArrayOf(0, 99, 0, 0)))
    }

    @Test
    fun `long names are cut between characters`() {
        val message = Message.Bye("é".repeat(40_000))
        val back = parse(MessageCodec.encode(message)) as Message.Bye
        assertEquals("é".repeat(32_767), back.reason)
    }

    @Test
    fun `pairing codes match the desktop`() {
        val desktop = Fingerprint(ByteArray(32) { 0x11 })
        val phone = Fingerprint(ByteArray(32) { 0x22 })
        assertEquals("933187", Pairing.code(desktop, phone, sequence(64).bytes, sequence(128).bytes))
        assertEquals(
            "95d79873869b3aa443d1d278f7dfd3ef8fd2e0b4c8614f0b1b55ef2024001782",
            Pairing.commitment(sequence(128).bytes).toHex(),
        )
        assertEquals(desktop, Fingerprint.parse(desktop.hex))
        assertNull(Fingerprint.parse("zz".repeat(32)))
        assertArrayEquals(byteArrayOf(0x0A, -1), "0aFF".hexToBytes())
    }
}
