package com.birdscode.framebird.core.session

import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.pairing.Pairing
import com.birdscode.framebird.core.protocol.AttachStatus
import com.birdscode.framebird.core.protocol.Blob
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.ErrorCode
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.protocol.QualityPreset
import com.birdscode.framebird.core.protocol.ThermalLevel
import com.birdscode.framebird.core.protocol.VideoChoice
import com.birdscode.framebird.core.protocol.Wire
import com.birdscode.framebird.core.transport.MessageLink
import com.birdscode.framebird.core.transport.ReceiverAddress
import com.birdscode.framebird.core.transport.WrongComputerException
import com.birdscode.framebird.core.video.DeliveryMonitor
import com.birdscode.framebird.core.video.QualityPolicy
import com.birdscode.framebird.core.video.RequestedMode
import com.birdscode.framebird.core.video.ThermalFilter
import com.birdscode.framebird.core.video.VideoMode
import java.io.IOException
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * The phone's side of a connection to one computer: dialling, pairing, the protocol,
 * reconnecting, and the rule that the camera is only sent after the user agreed on the phone.
 *
 * Commands may come from any thread and return at once. Connections run on [io].
 */
class SenderSession(
    private val scope: CoroutineScope,
    private val dialer: Dialer,
    private val capture: CaptureEngine,
    private val phone: PhoneDescription,
    private val onPaired: suspend (PairedComputer) -> Unit = {},
    private val timing: SessionTiming = SessionTiming(),
    private val io: CoroutineDispatcher = Dispatchers.IO,
    private val clockMillis: () -> Long = { System.nanoTime() / 1_000_000 },
    private val log: (String) -> Unit = {},
) {
    /** One user decision to connect, through all its reconnects. */
    private class Run(var fingerprint: Fingerprint?, var name: String, val address: () -> ReceiverAddress) {
        var job: Job? = null
        var link: MessageLink? = null
        var worked = false // the current link got as far as a session
    }

    private sealed interface End {
        data object Lost : End
        data class GiveUp(val problem: Problem) : End
    }

    private val lock = Any()
    private val _status = MutableStateFlow(SessionStatus())
    val status: StateFlow<SessionStatus> = _status.asStateFlow()

    // Guarded by lock.
    private var run: Run? = null
    private var consented               // the user agreed to send video; lasts until someone stops it
        get() = _status.value.sending
        set(value) = _status.update { it.copy(sending = value) }
    private var requested = RequestedMode()
    private var modeRequested = false    // by the computer, on this connection
    private var choseVideo = false       // on the phone
    private var device: Message.DeviceStatus? = null
    private var stream: Stream? = null
    private val thermal = ThermalFilter()

    // ---- Commands --------------------------------------------------------------

    /** Connects to a computer paired earlier. [address] is asked again for every attempt. */
    fun connect(computer: PairedComputer, address: () -> ReceiverAddress = { computer.lastAddress }) =
        begin(Run(computer.fingerprint, computer.name, address))

    /**
     * Connects to a new computer. Most let the phone in right away; one whose user wants to be
     * asked makes both users compare [SessionStatus.pairingCode] first.
     */
    fun pair(name: String, address: ReceiverAddress) = begin(Run(null, name) { address })

    private fun begin(next: Run) {
        disconnect()
        synchronized(lock) {
            run = next
            _status.update {
                it.copy(
                    phase = Phase.Connecting, computerName = next.name, computer = next.fingerprint,
                    overCable = false, problem = null, startRequested = false,
                )
            }
            next.job = scope.launch(io) { keepConnected(next) }
        }
    }

    fun disconnect() {
        val ended: Run?
        synchronized(lock) {
            ended = run
            run = null
            consented = false
            stopCapture()
            _status.update {
                it.copy(
                    phase = Phase.Idle, computerName = null, computer = null, pairingCode = null,
                    pairingConfirmed = false, startRequested = false, problem = null,
                )
            }
            ended?.job?.cancel()
            ended?.link?.send(Message.Bye("Phone disconnected"))
        }
        val link = ended?.link ?: return
        scope.launch(io) { link.close(FLUSH_MILLIS) }
    }

    /** The user's answer to "do both screens show the same code?". */
    fun confirmPairing(matches: Boolean) {
        synchronized(lock) {
            val link = run?.link ?: return
            if (_status.value.pairingCode == null || _status.value.pairingConfirmed) return
            link.send(Message.PairConfirm(matches))
            if (matches) _status.update { it.copy(pairingConfirmed = true) }
        }
        if (!matches) disconnect()
    }

    /** The user pressed Start, or agreed when the computer asked. */
    fun startStreaming() = synchronized(lock) {
        if (!_status.value.connected) return@synchronized
        consented = true
        _status.update { it.copy(startRequested = false, problem = null) }
        val status = _status.value
        // The computer answers with its mode and StartStream; what the phone shows is what gets sent.
        send(Message.PhoneRequest(streaming = true, camera = status.camera, video = status.video.takeIf { choseVideo }))
    }

    /** The user pressed Stop. While reconnecting this also gives up on the connection. */
    fun stopStreaming() {
        val giveUp = synchronized(lock) {
            consented = false
            stopCapture()
            _status.update { it.copy(startRequested = false, phase = if (it.phase == Phase.Streaming) Phase.Ready else it.phase) }
            send(Message.PhoneRequest(streaming = false))
            _status.value.phase == Phase.Reconnecting
        }
        if (giveUp) disconnect()
    }

    fun dismissStartRequest() = _status.update { it.copy(startRequested = false) }

    fun setCamera(camera: CameraPosition) = synchronized(lock) {
        if (capabilitiesOf(camera) == null) return@synchronized
        _status.update { it.copy(camera = camera) }
        send(Message.PhoneRequest(camera = camera))
        reconfigure()
    }

    fun setVideo(choice: VideoChoice) = synchronized(lock) {
        choseVideo = true
        _status.update { it.copy(video = choice) }
        send(Message.PhoneRequest(video = choice)) // the computer resolves Auto and answers with SetVideoMode
    }

    fun setControl(camera: CameraPosition, value: ControlValue) = synchronized(lock) {
        capture.setControl(camera, value)
        send(Message.SetControl(camera, value))
    }

    /** The camera's current adjustments, also while only the preview runs. */
    fun onCameraState(state: Message.CameraState) = synchronized(lock) {
        _status.update { it.copy(controls = it.controls + (state.camera to state.controls)) }
        send(state)
    }

    /** Call about once a second, and when something changes. */
    fun onDeviceStatus(status: Message.DeviceStatus) = synchronized(lock) {
        if (status != device) {
            device = status
            send(status)
        }
        if (thermal.update(status.thermal, clockMillis())) reconfigure()
    }

    // ---- Connection --------------------------------------------------------------

    private suspend fun keepConnected(run: Run) {
        var attempt = 0
        while (true) {
            run.worked = false
            val pairing = run.fingerprint == null
            var reason = Problem.Unreachable
            val end = try {
                runLink(run)
            } catch (error: WrongComputerException) {
                reason = Problem.WrongComputer
                End.Lost
            } catch (error: CancellationException) {
                throw error
            } catch (error: Exception) { // TLS providers also throw unchecked ones
                log("link ended: ${error.javaClass.simpleName}")
                End.Lost
            } finally {
                synchronized(lock) { run.link.also { run.link = null } }?.close()
            }

            synchronized(lock) {
                if (this.run !== run) return
                stopCapture()
                if (run.worked) attempt = 0
                attempt++
                val problem = (end as? End.GiveUp)?.problem ?: when {
                    pairing && run.fingerprint == null -> // the computer closes the connection when nobody answers
                        if (_status.value.pairingCode != null) Problem.PairingDeclined else Problem.Unreachable
                    attempt > timing.maxAttempts -> reason
                    else -> null
                }
                if (problem != null) {
                    this.run = null
                    consented = false
                    _status.update {
                        it.copy(
                            phase = Phase.Failed, problem = problem, pairingCode = null, pairingConfirmed = false,
                            startRequested = false,
                        )
                    }
                    return
                }
                _status.update {
                    it.copy(
                        phase = if (run.worked || it.phase == Phase.Reconnecting) Phase.Reconnecting else Phase.Connecting,
                        startRequested = false,
                    )
                }
            }
            delay(timing.backoffMillis[minOf(attempt - 1, timing.backoffMillis.lastIndex)])
        }
    }

    private suspend fun runLink(run: Run): End {
        val known = run.fingerprint
        val address = run.address()
        var dialed = dial(run, address, known) ?: return End.Lost
        var refused = attach(run, dialed)
        if (known == null && (refused as? End.GiveUp)?.problem == Problem.NotPaired) {
            // Its user wants to be asked. The same computer has to answer again.
            dialed.link.close()
            dialed = dial(run, address, dialed.computer) ?: return End.Lost
            refused = pairOver(run, dialed)
        }
        if (refused != null) return refused
        if (known == null) onPaired(PairedComputer(dialed.computer, run.name, address))
        val link = dialed.link

        link.setReadTimeout(timing.helloTimeoutMillis)
        while (true) {
            val message = link.receive()
            synchronized(lock) {
                if (this.run !== run) return End.Lost
                handle(run, link, message)?.let { return it }
            }
        }
    }

    /** Returns null if the user has moved on. */
    private fun dial(run: Run, address: ReceiverAddress, expected: Fingerprint?): Dialed? {
        val dialed = dialer.dial(address, expected)
        synchronized(lock) {
            if (this.run !== run) {
                dialed.link.close()
                return null
            }
            run.link = dialed.link
            _status.update { it.copy(overCable = address.overCable) }
        }
        dialed.link.setReadTimeout(timing.attachTimeoutMillis)
        return dialed
    }

    private fun attachMessage(pair: Boolean, commitment: ByteArray = ByteArray(0)) = Message.Attach(
        Wire.VERSION, "android", phone.name, phone.model, phone.appVersion, pair, Blob(commitment),
    )

    private fun refusal(status: AttachStatus, pairing: Boolean) = End.GiveUp(
        when (status) {
            AttachStatus.NotPaired -> Problem.NotPaired
            AttachStatus.Busy -> if (pairing) Problem.PairingUnavailable else Problem.ComputerBusy
            AttachStatus.UnsupportedVersion -> Problem.Incompatible
            else -> Problem.PairingDeclined
        },
    )

    private fun nameIn(reply: Message.AttachReply, run: Run) =
        reply.computerName.filterNot(Char::isISOControl).take(MAX_NAME).ifBlank { run.name }

    private fun attach(run: Run, dialed: Dialed): End? {
        dialed.link.send(attachMessage(pair = false))
        val reply = dialed.link.expect<Message.AttachReply>()
        if (reply.status != AttachStatus.Accepted) return refusal(reply.status, pairing = false)
        synchronized(lock) {
            if (this.run !== run) return End.Lost
            if (run.fingerprint == null) {
                run.fingerprint = dialed.computer
                run.name = nameIn(reply, run)
                _status.update { it.copy(computer = dialed.computer, computerName = run.name) }
            }
        }
        return null
    }

    private fun pairOver(run: Run, dialed: Dialed): End? {
        val link = dialed.link
        val nonce = Pairing.newNonce()
        link.send(attachMessage(pair = true, Pairing.commitment(nonce)))

        val offer = link.expect<Message.AttachReply>()
        if (offer.status != AttachStatus.Pairing || offer.nonce.bytes.size != Wire.HASH_SIZE) {
            return refusal(offer.status, pairing = true)
        }
        link.send(Message.PairReveal(Blob(nonce)))
        val code = Pairing.code(dialed.computer, dialer.phone, offer.nonce.bytes, nonce)
        val name = nameIn(offer, run)
        synchronized(lock) {
            if (this.run !== run) return End.Lost
            run.name = name
            _status.update { it.copy(phase = Phase.Pairing, computerName = name, pairingCode = code) }
        }

        link.setReadTimeout(timing.pairingTimeoutMillis)
        val verdict = link.expect<Message.AttachReply>()
        synchronized(lock) {
            if (this.run !== run) return End.Lost
            if (verdict.status != AttachStatus.Accepted) return refusal(verdict.status, pairing = true)
            // The computer can't decide alone: without the user's comparison its identity means nothing.
            if (!_status.value.pairingConfirmed) return End.GiveUp(Problem.PairingDeclined)
            run.fingerprint = dialed.computer
            _status.update { it.copy(computer = dialed.computer, pairingCode = null, pairingConfirmed = false, phase = Phase.Connecting) }
        }
        return null
    }

    private inline fun <reified T : Message> MessageLink.expect(): T =
        receive() as? T ?: throw IOException("expected ${T::class.java.simpleName}")

    // ---- Protocol (lock held) ------------------------------------------------------

    private fun send(message: Message) {
        if (_status.value.connected) run?.link?.send(message)
    }

    private fun handle(run: Run, link: MessageLink, message: Message): End? {
        if (!run.worked) {
            // Nothing before Hello counts.
            if (message is Message.Hello) return greet(run, link, message)
            return null
        }
        when (message) {
            is Message.Ping -> link.send(Message.Pong(message.nonce, message.sentMicros))
            is Message.SetVideoMode -> {
                modeRequested = true
                applyMode(RequestedMode(message.width, message.height, message.fps, message.orientation, message.adaptive))
            }
            is Message.SetQuality -> if (!modeRequested) applyMode(presetMode(message.quality))
            is Message.SetCamera -> selectCamera(message.camera)
            is Message.SetControl -> capture.setControl(message.camera, message.setting)
            is Message.StartStream -> {
                if (!modeRequested) applyMode(presetMode(message.quality))
                onStartRequested(link, message.camera)
            }
            is Message.StopStream -> {
                consented = false
                stopCapture()
                _status.update { it.copy(phase = Phase.Ready, startRequested = false) }
            }
            is Message.RequestKeyframe -> stream?.let { capture.requestKeyframe() }
            is Message.Bye -> return End.GiveUp(Problem.DisconnectedByComputer)
            is Message.Pong -> stream?.onPong(message.nonce)
            else -> Unit // messages only phones send
        }
        return null
    }

    private fun greet(run: Run, link: MessageLink, hello: Message.Hello): End? {
        if (hello.version != Wire.VERSION) {
            link.send(Message.Error(ErrorCode.UnsupportedVersion, ""))
            return End.GiveUp(Problem.Incompatible)
        }
        val capabilities = capture.capabilities
        link.send(
            Message.HelloAck(
                deviceName = phone.name, deviceModel = phone.model, cameras = capabilities.map { it.camera },
                presets = listOf(QualityPreset.Auto), capabilities = capabilities, appVersion = phone.appVersion,
            ),
        )
        link.setReadTimeout(timing.linkTimeoutMillis) // the computer pings every second
        run.worked = true
        modeRequested = false
        _status.update { it.copy(phase = Phase.Ready, problem = null) }
        device?.let(link::send)
        val status = _status.value
        if (consented) {
            // Reconnected while streaming: carry on as before.
            link.send(Message.PhoneRequest(true, status.camera, status.video.takeIf { choseVideo }))
        } else if (choseVideo) {
            link.send(Message.PhoneRequest(video = status.video))
        }
        return null
    }

    private fun presetMode(preset: QualityPreset) = when (preset) {
        QualityPreset.Auto, QualityPreset.Hd720p30 -> RequestedMode(adaptive = preset == QualityPreset.Auto)
        QualityPreset.Hd1080p30 -> RequestedMode(1920, 1080, 30, adaptive = false)
        QualityPreset.Hd1080p60 -> RequestedMode(1920, 1080, 60, adaptive = false)
    }

    private fun applyMode(mode: RequestedMode) {
        requested = mode
        _status.update {
            val choice = if (mode.adaptive) VideoChoice(orientation = mode.orientation)
            else VideoChoice(mode.height, mode.fps, mode.orientation)
            // Half-automatic choices look automatic from here; keep the one made on the phone.
            it.copy(video = if (mode.adaptive && it.video.isAuto) it.video.copy(orientation = mode.orientation) else choice)
        }
        reconfigure()
    }

    private fun selectCamera(camera: CameraPosition): Boolean {
        if (capabilitiesOf(camera) == null) {
            send(Message.Error(ErrorCode.CameraUnavailable, ""))
            return false
        }
        _status.update { it.copy(camera = camera) }
        reconfigure()
        return true
    }

    private fun onStartRequested(link: MessageLink, camera: CameraPosition) {
        if (!consented) {
            // Never on the computer's word alone.
            link.send(Message.Error(ErrorCode.NeedsConfirmation, ""))
            if (capabilitiesOf(camera) != null) _status.update { it.copy(camera = camera, startRequested = true) }
            return
        }
        if (!selectCamera(camera)) return
        if (stream == null) stream = Stream(link)
        _status.update { it.copy(phase = Phase.Streaming, startRequested = false, problem = null) }
        reconfigure()
    }

    private fun capabilitiesOf(camera: CameraPosition): CameraCapabilities? =
        capture.capabilities.find { it.camera == camera }

    // ---- Capture (lock held) ---------------------------------------------------------

    private fun reconfigure() {
        val stream = stream ?: return
        val status = _status.value
        val camera = capabilitiesOf(status.camera) ?: return
        val mode = QualityPolicy.resolve(requested, camera, thermal.level) ?: return
        val normal = QualityPolicy.resolve(requested, camera, ThermalLevel.Nominal)
        val config = CaptureConfig(status.camera, mode, requested.orientation, QualityPolicy.bitrate(mode))
        if (config == stream.config) return
        stream.config = config
        stream.delivery.reset()
        _status.update { it.copy(reducedByHeat = mode != normal, slowNetwork = false) }
        capture.start(config, stream)
    }

    private fun stopCapture() {
        val ended = stream ?: return
        stream = null
        ended.live = false
        capture.stop()
        ended.link.discardVideo()
        ended.ticker.cancel()
        _status.update { it.copy(active = null, reducedByHeat = false, slowNetwork = false) }
    }

    /** Carries one stream's video to its link. Called from the encoder's thread. */
    private inner class Stream(val link: MessageLink) : CaptureSink {
        var config: CaptureConfig? = null
        val delivery = DeliveryMonitor()
        @Volatile var live = true
        private val sent = AtomicInteger()
        private var needsKeyframe = true
        private var lastKeyframeRequest = 0L

        val ticker = scope.launch(io) {
            while (isActive) {
                delay(1_000)
                onSecond()
            }
        }

        // How far behind the computer is. It answers a ping only after everything sent before it, so an
        // overdue answer means video is piling up in buffers this app can't see.
        @Volatile private var awaitedPong = 0L // 0: none
        @Volatile private var pingedAt = 0L
        private var pings = 0L
        private val behind get() = awaitedPong != 0L && clockMillis() - pingedAt > MAX_LAG_MILLIS

        override val ready: Boolean get() = live && link.queuedFrames < MAX_WAITING_FRAMES && !behind

        fun onPong(nonce: Long) {
            if (nonce == awaitedPong) awaitedPong = 0
        }

        private fun measureLag() {
            val now = clockMillis()
            if (awaitedPong != 0L || now - pingedAt < PING_INTERVAL_MILLIS) return
            pingedAt = now
            awaitedPong = ++pings
            link.send(Message.Ping(pings, now * 1_000))
        }

        override fun onFormat(format: Message.StreamFormat) {
            synchronized(lock) {
                if (!live) return
                needsKeyframe = true
                link.sendFormat(format)
                // Shown in landscape terms, like the choices.
                val mode = VideoMode(maxOf(format.width, format.height), minOf(format.width, format.height), format.fps)
                _status.update { it.copy(active = mode) }
            }
        }

        override fun onFrame(frame: Message.VideoFrame) {
            if (!live) return
            if (needsKeyframe && !frame.keyframe) {
                askForKeyframe()
                return
            }
            if (link.offerVideo(frame)) {
                needsKeyframe = false
                sent.incrementAndGet()
                measureLag()
            } else {
                needsKeyframe = true // later frames refer to this one
                askForKeyframe()
            }
        }

        private fun askForKeyframe() {
            val now = clockMillis()
            if (link.queuedFrames < MAX_WAITING_FRAMES && now - lastKeyframeRequest >= KEYFRAME_INTERVAL_MILLIS) {
                lastKeyframeRequest = now
                capture.requestKeyframe()
            }
        }

        override fun onFailure(code: ErrorCode) {
            synchronized(lock) {
                if (!live) return
                consented = false
                stopCapture()
                _status.update {
                    it.copy(
                        phase = if (it.phase == Phase.Streaming) Phase.Ready else it.phase,
                        problem = when (code) {
                            ErrorCode.CameraUnavailable -> Problem.CameraUnavailable
                            ErrorCode.PermissionDenied -> Problem.CameraPermission
                            else -> Problem.EncoderFailed
                        },
                    )
                }
                send(Message.PhoneRequest(streaming = false))
                send(Message.Error(code, ""))
            }
        }

        private fun onSecond() = synchronized(lock) {
            if (!live) return@synchronized
            val frames = sent.getAndSet(0)
            if (_status.value.active != null) delivery.onSecond(frames, config?.mode?.fps ?: 0)
            _status.update { it.copy(slowNetwork = delivery.slow) }
        }
    }

    private companion object {
        const val FLUSH_MILLIS = 500L
        const val MAX_NAME = 64
        const val MAX_WAITING_FRAMES = 2
        const val MAX_LAG_MILLIS = 400L
        const val PING_INTERVAL_MILLIS = 200L
        const val KEYFRAME_INTERVAL_MILLIS = 300L
    }
}
