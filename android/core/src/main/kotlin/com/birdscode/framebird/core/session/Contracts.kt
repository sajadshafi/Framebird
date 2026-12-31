package com.birdscode.framebird.core.session

import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.ErrorCode
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.protocol.Orientation
import com.birdscode.framebird.core.protocol.VideoChoice
import com.birdscode.framebird.core.transport.DeviceIdentity
import com.birdscode.framebird.core.transport.MessageLink
import com.birdscode.framebird.core.transport.ReceiverAddress
import com.birdscode.framebird.core.transport.StreamLink
import com.birdscode.framebird.core.transport.TlsConnector
import com.birdscode.framebird.core.video.VideoMode

data class CaptureConfig(val camera: CameraPosition, val mode: VideoMode, val orientation: Orientation, val bitrate: Int)

/** The camera and encoder. No method blocks; results arrive through the sink, on any thread. */
interface CaptureEngine {
    val capabilities: List<CameraCapabilities>

    /** Starts streaming, or switches to a new configuration with as few restarts as possible. */
    fun start(config: CaptureConfig, sink: CaptureSink)

    /** Nothing reaches the sink of an earlier [start] once the session has moved on. */
    fun stop()

    fun requestKeyframe()

    /** Remembered for that camera; applied now if it's running. */
    fun setControl(camera: CameraPosition, value: ControlValue)
}

interface CaptureSink {
    /** False while the network is behind. Skip encoding then, rather than queue video that is already old. */
    val ready: Boolean

    /** Comes before the first keyframe of each configuration. */
    fun onFormat(format: Message.StreamFormat)
    fun onFrame(frame: Message.VideoFrame)

    /** Capture has stopped by itself. */
    fun onFailure(code: ErrorCode)
}

/** Opens connections to computers. Blocking; throws IOException. */
interface Dialer {
    val phone: Fingerprint

    /** [expected] is null for a computer this phone doesn't know yet. */
    fun dial(address: ReceiverAddress, expected: Fingerprint?): Dialed
}

class Dialed(val link: MessageLink, val computer: Fingerprint)

class TlsDialer(identity: DeviceIdentity) : Dialer {
    private val connector = TlsConnector(identity)
    override val phone = identity.fingerprint

    override fun dial(address: ReceiverAddress, expected: Fingerprint?): Dialed {
        val connection = connector.connect(address, expected)
        return Dialed(StreamLink(connection), connection.computer)
    }
}

data class PhoneDescription(val name: String, val model: String, val appVersion: String)

data class PairedComputer(val fingerprint: Fingerprint, val name: String, val lastAddress: ReceiverAddress)

enum class Phase { Idle, Connecting, Pairing, Ready, Streaming, Reconnecting, Failed }

/** Why something isn't working. The app has a sentence and a next step for each. */
enum class Problem {
    Unreachable, NotPaired, PairingDeclined, PairingUnavailable, ComputerBusy, Incompatible, WrongComputer,
    DisconnectedByComputer, CameraUnavailable, CameraPermission, EncoderFailed,
}

data class SessionStatus(
    val phase: Phase = Phase.Idle,
    val computerName: String? = null,
    val computer: Fingerprint? = null,
    /** Connected through the USB cable rather than the network. */
    val overCable: Boolean = false,
    /** While pairing: compare with the one on the computer. */
    val pairingCode: String? = null,
    /** This side agreed; waiting for the computer's user. */
    val pairingConfirmed: Boolean = false,
    /** The user agreed to send video, from Start until either side stops. Survives reconnects. */
    val sending: Boolean = false,
    /** The computer asked for the camera, and the user hasn't agreed yet. */
    val startRequested: Boolean = false,
    val camera: CameraPosition = CameraPosition.Back,
    val video: VideoChoice = VideoChoice(),
    /** What is being sent right now; null until the first picture is encoded. */
    val active: VideoMode? = null,
    /** The active mode is lighter than chosen because the phone is warm. */
    val reducedByHeat: Boolean = false,
    /** The network isn't keeping up with the active mode. */
    val slowNetwork: Boolean = false,
    val controls: Map<CameraPosition, List<ControlValue>> = emptyMap(),
    val problem: Problem? = null,
) {
    val connected: Boolean get() = phase == Phase.Ready || phase == Phase.Streaming
}

data class SessionTiming(
    val attachTimeoutMillis: Int = 6_000,
    val pairingTimeoutMillis: Int = 100_000,
    val helloTimeoutMillis: Int = 10_000,
    val linkTimeoutMillis: Int = 5_000,
    val backoffMillis: List<Long> = listOf(500, 1_000, 2_000, 3_000, 4_000),
    val maxAttempts: Int = 10,
)
