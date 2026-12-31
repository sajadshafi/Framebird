package com.birdscode.framebird.core.protocol

enum class CameraPosition { Back, Front }
enum class QualityPreset { Auto, Hd720p30, Hd1080p30, Hd1080p60 }
enum class ThermalLevel { Nominal, Fair, Serious, Critical }
enum class Orientation { Landscape, Portrait }
enum class AttachStatus { Accepted, Pairing, NotPaired, Busy, UnsupportedVersion, Declined }

/** Units are those of docs/protocol.md, e.g. zoom in hundredths and exposure time in microseconds. */
enum class CameraControlId {
    Brightness, Iso, ExposureBias, WhiteBalance, Focus, Zoom, Light, ExposureTime, Tint, Mirror, Flip
}

enum class ErrorCode {
    Unknown, UnsupportedVersion, CameraUnavailable, PermissionDenied, Busy, ThermalLimit, NeedsConfirmation;

    companion object {
        fun of(raw: Int): ErrorCode = entries.getOrElse(raw) { Unknown }
    }
}

/** A capture size, in landscape, and the highest frame rate offered at it. */
data class ModeCapability(val width: Int, val height: Int, val maxFps: Int)

data class ControlRange(
    val control: CameraControlId,
    val min: Int,
    val max: Int,
    val step: Int,
    val default: Int,
    val flags: Int = 0,
) {
    val hasAuto: Boolean get() = flags and HAS_AUTO != 0

    companion object {
        const val HAS_AUTO = 0x01
        const val OPTICAL_ZOOM = 0x02
        const val LOG_SCALE = 0x04
    }
}

data class CameraCapabilities(
    val camera: CameraPosition,
    val modes: List<ModeCapability>,
    val controls: List<ControlRange>,
) {
    fun control(id: CameraControlId): ControlRange? = controls.find { it.control == id }
}

/** With [automatic] the camera decides, and [value] only reports what it chose. */
data class ControlValue(val control: CameraControlId, val automatic: Boolean, val value: Int)

/** Resolution and frame rate as picked by the user; 0 means Auto. */
data class VideoChoice(
    val height: Int = 0,
    val fps: Int = 0,
    val orientation: Orientation = Orientation.Landscape,
) {
    val isAuto: Boolean get() = height == 0 || fps == 0
}

/** Byte arrays need content equality for messages to compare by value. */
class Blob(val bytes: ByteArray) {
    override fun equals(other: Any?): Boolean = other is Blob && bytes.contentEquals(other.bytes)
    override fun hashCode(): Int = bytes.contentHashCode()
    override fun toString(): String = "Blob(${bytes.size} bytes)" // contents may be secret

    companion object {
        val EMPTY = Blob(ByteArray(0))
    }
}

sealed interface Message {
    data class Hello(val version: Int, val clientName: String, val clientId: String) : Message

    data class HelloAck(
        val version: Int = Wire.VERSION,
        val deviceName: String = "",
        val deviceModel: String = "",
        val cameras: List<CameraPosition> = emptyList(),
        val presets: List<QualityPreset> = emptyList(),
        val capabilities: List<CameraCapabilities> = emptyList(),
        val appVersion: String = "",
    ) : Message

    data class StartStream(val camera: CameraPosition, val quality: QualityPreset) : Message
    data object StopStream : Message
    data class StreamFormat(val width: Int, val height: Int, val fps: Int, val sps: Blob, val pps: Blob) : Message
    data class VideoFrame(val ptsMicros: Long, val keyframe: Boolean, val avcc: Blob) : Message
    data object RequestKeyframe : Message
    data class SetCamera(val camera: CameraPosition) : Message
    data class SetQuality(val quality: QualityPreset) : Message
    data class Ping(val nonce: Long, val sentMicros: Long) : Message
    data class Pong(val nonce: Long, val sentMicros: Long) : Message
    data class DeviceStatus(val batteryPercent: Int, val charging: Boolean, val thermal: ThermalLevel) : Message
    data class Error(val code: ErrorCode, val text: String) : Message
    data class Bye(val reason: String) : Message

    data class SetVideoMode(
        val width: Int,
        val height: Int,
        val fps: Int,
        val orientation: Orientation,
        val adaptive: Boolean,
    ) : Message

    data class SetControl(val camera: CameraPosition, val setting: ControlValue) : Message
    data class CameraState(val camera: CameraPosition, val controls: List<ControlValue>) : Message

    data class Attach(
        val version: Int,
        val platform: String,
        val deviceName: String,
        val deviceModel: String,
        val appVersion: String,
        val pair: Boolean,
        val commitment: Blob,
    ) : Message

    data class AttachReply(val status: AttachStatus, val computerName: String, val nonce: Blob) : Message
    data class PairReveal(val nonce: Blob) : Message
    data class PairConfirm(val matches: Boolean) : Message

    /** Only the fields the user changed are set. */
    data class PhoneRequest(
        val streaming: Boolean? = null,
        val camera: CameraPosition? = null,
        val video: VideoChoice? = null,
    ) : Message
}

object MessageCodec {
    private const val CODEC_H264 = 1
    private const val KEYFRAME = 0x01
    private const val VIDEO_HEADER = 9 // timestamp and flags
    private const val REQUEST_STREAMING = 0x01
    private const val REQUEST_CAMERA = 0x02
    private const val REQUEST_VIDEO = 0x04

    /** The whole packet, header included. */
    fun encode(message: Message): ByteArray {
        if (message is Message.VideoFrame) {
            // Many a second and large, so written straight into the packet.
            val length = VIDEO_HEADER + message.avcc.bytes.size
            return ByteWriter(Wire.HEADER_SIZE + length).also {
                PacketHeader(typeOf(message), length).write(it)
                it.payload(message)
            }.toByteArray()
        }
        val payload = ByteWriter().also { it.payload(message) }.toByteArray()
        return PacketHeader(typeOf(message), payload.size).encode() + payload
    }

    /** Returns null for unknown message types, which are skipped for forward compatibility. */
    fun decode(type: Int, payload: ByteArray): Message? = ByteReader(payload).message(type)

    fun typeOf(message: Message): Int = when (message) {
        is Message.Hello -> 1
        is Message.HelloAck -> 2
        is Message.StartStream -> 3
        is Message.StopStream -> 4
        is Message.StreamFormat -> 5
        is Message.VideoFrame -> 6
        is Message.RequestKeyframe -> 7
        is Message.SetCamera -> 8
        is Message.SetQuality -> 9
        is Message.Ping -> 10
        is Message.Pong -> 11
        is Message.DeviceStatus -> 12
        is Message.Error -> 13
        is Message.Bye -> 14
        is Message.SetVideoMode -> 15
        is Message.SetControl -> 16
        is Message.CameraState -> 17
        is Message.Attach -> 18
        is Message.AttachReply -> 19
        is Message.PairReveal -> 20
        is Message.PairConfirm -> 21
        is Message.PhoneRequest -> 22
    }

    private fun ByteWriter.payload(message: Message) {
        when (message) {
            is Message.Hello -> {
                u16(message.version)
                string(message.clientName)
                string(message.clientId)
            }
            is Message.HelloAck -> {
                u16(message.version)
                string(message.deviceName)
                string(message.deviceModel)
                list(message.cameras) { u8(it.ordinal) }
                list(message.presets) { u8(it.ordinal) }
                list(message.capabilities) { capabilities(it) }
                string(message.appVersion)
            }
            is Message.StartStream -> {
                u8(message.camera.ordinal)
                u8(message.quality.ordinal)
            }
            is Message.StreamFormat -> {
                u8(CODEC_H264)
                u16(message.width)
                u16(message.height)
                u16(message.fps)
                blob(message.sps.bytes)
                blob(message.pps.bytes)
            }
            is Message.VideoFrame -> {
                u64(message.ptsMicros)
                u8(if (message.keyframe) KEYFRAME else 0)
                bytes(message.avcc.bytes)
            }
            is Message.SetCamera -> u8(message.camera.ordinal)
            is Message.SetQuality -> u8(message.quality.ordinal)
            is Message.Ping -> {
                u64(message.nonce)
                u64(message.sentMicros)
            }
            is Message.Pong -> {
                u64(message.nonce)
                u64(message.sentMicros)
            }
            is Message.DeviceStatus -> {
                u8(message.batteryPercent)
                bool(message.charging)
                u8(message.thermal.ordinal)
            }
            is Message.Error -> {
                u16(message.code.ordinal)
                string(message.text)
            }
            is Message.Bye -> string(message.reason)
            is Message.SetVideoMode -> {
                u16(message.width)
                u16(message.height)
                u16(message.fps)
                u8(message.orientation.ordinal)
                bool(message.adaptive)
            }
            is Message.SetControl -> {
                u8(message.camera.ordinal)
                controlValue(message.setting)
            }
            is Message.CameraState -> {
                u8(message.camera.ordinal)
                list(message.controls) { controlValue(it) }
            }
            is Message.Attach -> {
                u16(message.version)
                string(message.platform)
                string(message.deviceName)
                string(message.deviceModel)
                string(message.appVersion)
                bool(message.pair)
                blob(message.commitment.bytes)
            }
            is Message.AttachReply -> {
                u8(message.status.ordinal)
                string(message.computerName)
                blob(message.nonce.bytes)
            }
            is Message.PairReveal -> blob(message.nonce.bytes)
            is Message.PairConfirm -> bool(message.matches)
            is Message.PhoneRequest -> {
                u8(
                    (if (message.streaming != null) REQUEST_STREAMING else 0) or
                        (if (message.camera != null) REQUEST_CAMERA else 0) or
                        (if (message.video != null) REQUEST_VIDEO else 0),
                )
                bool(message.streaming ?: false)
                u8((message.camera ?: CameraPosition.Back).ordinal)
                val video = message.video ?: VideoChoice()
                u16(video.height)
                u16(video.fps)
                u8(video.orientation.ordinal)
            }
            Message.StopStream, Message.RequestKeyframe -> Unit
        }
    }

    private fun ByteWriter.capabilities(camera: CameraCapabilities) {
        u8(camera.camera.ordinal)
        list(camera.modes) {
            u16(it.width)
            u16(it.height)
            u16(it.maxFps)
        }
        list(camera.controls) {
            u8(it.control.ordinal)
            u8(it.flags)
            i32(it.min)
            i32(it.max)
            i32(it.step)
            i32(it.default)
        }
    }

    private fun ByteWriter.controlValue(value: ControlValue) {
        u8(value.control.ordinal)
        bool(value.automatic)
        i32(value.value)
    }

    private fun ByteReader.message(type: Int): Message? = when (type) {
        1 -> Message.Hello(u16(), string(), string())
        2 -> Message.HelloAck(
            u16(), string(), string(), list { camera() }, list { enum(QualityPreset.entries) },
            if (remaining > 0) list { capabilities() } else emptyList(),
            if (remaining > 0) string() else "",
        )
        3 -> Message.StartStream(camera(), enum(QualityPreset.entries))
        4 -> Message.StopStream
        5 -> {
            if (u8() != CODEC_H264) throw ProtocolException("unknown codec")
            Message.StreamFormat(u16(), u16(), u16(), Blob(blob()), Blob(blob()))
        }
        6 -> Message.VideoFrame(u64(), u8() and KEYFRAME != 0, Blob(rest()))
        7 -> Message.RequestKeyframe
        8 -> Message.SetCamera(camera())
        9 -> Message.SetQuality(enum(QualityPreset.entries))
        10 -> Message.Ping(u64(), u64())
        11 -> Message.Pong(u64(), u64())
        12 -> Message.DeviceStatus(u8(), bool(), enum(ThermalLevel.entries))
        13 -> Message.Error(ErrorCode.of(u16()), string())
        14 -> Message.Bye(string())
        15 -> Message.SetVideoMode(u16(), u16(), u16(), enum(Orientation.entries), bool())
        16 -> Message.SetControl(camera(), controlValue())
        17 -> Message.CameraState(camera(), list { controlValue() })
        18 -> Message.Attach(u16(), string(), string(), string(), string(), bool(), Blob(blob()))
        19 -> Message.AttachReply(enum(AttachStatus.entries), string(), Blob(blob()))
        20 -> Message.PairReveal(Blob(blob()))
        21 -> Message.PairConfirm(bool())
        22 -> {
            val fields = u8()
            val streaming = bool()
            val camera = camera()
            val video = VideoChoice(u16(), u16(), enum(Orientation.entries))
            Message.PhoneRequest(
                streaming.takeIf { fields and REQUEST_STREAMING != 0 },
                camera.takeIf { fields and REQUEST_CAMERA != 0 },
                video.takeIf { fields and REQUEST_VIDEO != 0 },
            )
        }
        else -> null
    }

    private fun ByteReader.camera(): CameraPosition = enum(CameraPosition.entries)

    private fun ByteReader.capabilities() = CameraCapabilities(
        camera(),
        list { ModeCapability(u16(), u16(), u16()) },
        list {
            val control = enum(CameraControlId.entries)
            val flags = u8()
            ControlRange(control, min = i32(), max = i32(), step = i32(), default = i32(), flags = flags)
        },
    )

    private fun ByteReader.controlValue() = ControlValue(enum(CameraControlId.entries), bool(), i32())
}
