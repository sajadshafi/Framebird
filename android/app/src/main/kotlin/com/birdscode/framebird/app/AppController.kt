package com.birdscode.framebird.app

import android.content.Context
import android.os.Build
import android.provider.Settings.Global
import android.view.Surface
import com.birdscode.framebird.BuildConfig
import com.birdscode.framebird.R
import com.birdscode.framebird.camera.CameraEngine
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.protocol.VideoChoice
import com.birdscode.framebird.core.session.PairedComputer
import com.birdscode.framebird.core.session.Phase
import com.birdscode.framebird.core.session.PhoneDescription
import com.birdscode.framebird.core.session.Problem
import com.birdscode.framebird.core.session.SenderSession
import com.birdscode.framebird.core.session.SessionStatus
import com.birdscode.framebird.core.transport.ReceiverAddress
import com.birdscode.framebird.diagnostics.Diagnostics
import com.birdscode.framebird.net.CableProbe
import com.birdscode.framebird.net.KeystoreDialer
import com.birdscode.framebird.net.ReceiverBrowser
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

enum class Hardware { Checking, Ready, Unsupported }

/** Everything the screens show. */
data class AppState(
    val loaded: Boolean = false,
    val hardware: Hardware = Hardware.Checking,
    val settings: Settings = Settings(),
    val session: SessionStatus = SessionStatus(),
    val found: List<ReceiverRecord> = emptyList(),
    val cameras: List<CameraCapabilities> = emptyList(),
    val heldCorrectly: Boolean = true,
)

/** Ties discovery, the session, the camera and settings together. Lives as long as the process; main thread only. */
class AppController(private val context: Context) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val diagnostics = Diagnostics()
    private val store = SettingsStore(context)
    private val browser = ReceiverBrowser(context, diagnostics::add)
    private val monitor = DeviceMonitor(context)
    private val dialer = KeystoreDialer()
    private val cable = CableProbe(context, scope, dialer, context.getString(R.string.computer_on_cable))
    private val hardware = MutableStateFlow(Hardware.Checking)

    private val engine = CameraEngine(context, onPreviewState = { session.onCameraState(it) }, log = diagnostics::add)
    private val session: SenderSession = SenderSession(
        scope, dialer, engine, PhoneDescription(phoneName(), Build.MODEL, BuildConfig.VERSION_NAME),
        onPaired = store::remember, log = diagnostics::add,
    )

    /** Every computer in reach, once: the cable is faster than the network. */
    private val found: StateFlow<List<ReceiverRecord>> = combine(cable.found, browser.found) { wired, others ->
        listOfNotNull(wired) + others.filter { it.advertisedId != wired?.advertisedId }
    }.stateIn(scope, SharingStarted.Eagerly, emptyList())

    val state: StateFlow<AppState> = combine(
        store.settings, session.status, found, hardware, engine.heldCorrectly,
    ) { settings, status, found, hardware, held ->
        AppState(true, hardware, settings, status, found, engine.capabilities, held)
    }.stateIn(scope, SharingStarted.Eagerly, AppState())

    private var visible = false
    private var leaving: Job? = null
    private var userDisconnected = false // don't connect again until asked

    init {
        scope.launch {
            val usable = try {
                engine.prepare()
            } catch (error: Exception) {
                diagnostics.add("camera setup failed: ${error.javaClass.simpleName}")
                false
            }
            hardware.value = if (usable) Hardware.Ready else Hardware.Unsupported
            updateSearch()
        }
        scope.launch {
            while (true) {
                if (session.status.value.connected) session.onDeviceStatus(monitor.read())
                delay(STATUS_MILLIS)
            }
        }
        scope.launch {
            session.status.map { it.phase to it.problem }.distinctUntilChanged().collect { (phase, problem) ->
                diagnostics.add("session $phase" + (problem?.let { ": $it" } ?: ""))
                updateSearch()
            }
        }
        scope.launch {
            session.status.map { Triple(it.active, it.reducedByHeat, it.slowNetwork) }.distinctUntilChanged()
                .collect { (mode, heat, slow) -> diagnostics.add("video $mode heat=$heat slow=$slow") }
        }
        scope.launch { cable.found.collect(::onCable) }
        scope.launch {
            browser.found.collect { found ->
                // A computer we gave up on is back.
                val status = session.status.value
                val last = lastComputer() ?: return@collect
                if (status.phase == Phase.Failed && status.problem == Problem.Unreachable && found.any { it.isSame(last) }) {
                    connectLast()
                }
            }
        }
    }

    // ---- Lifecycle ------------------------------------------------------------------

    fun onVisible() {
        leaving?.cancel()
        if (visible) return
        visible = true
        updateSearch()
        scope.launch {
            state.first { it.loaded && it.hardware != Hardware.Checking }
            // Give a plugged-in computer the chance to answer first.
            if (cable.possible) withTimeoutOrNull(CABLE_MILLIS) { cable.found.first { it != null } }
            if (session.status.value.phase in listOf(Phase.Idle, Phase.Failed) && !userDisconnected) connectLast()
        }
    }

    /** Without video to send there's no reason to stay connected while nobody is looking. */
    fun onHidden() {
        leaving?.cancel()
        leaving = scope.launch {
            delay(LEAVE_MILLIS) // a permission dialog or a rotation is not leaving
            visible = false
            updateSearch()
            if (!session.status.value.sending) session.disconnect()
        }
    }

    private fun updateSearch() {
        val status = session.status.value
        val phase = status.phase
        val able = hardware.value == Hardware.Ready && engine.permitted()
        // Also while connected over the network, to move to the cable when it's plugged in.
        if (visible && able && !status.sending && !(status.connected && status.overCable)) cable.start() else cable.stop()
        // While connected, the network belongs to the video.
        if (visible && phase != Phase.Ready && phase != Phase.Streaming) browser.start() else browser.stop()
    }

    fun setPreview(surface: Surface) = engine.setPreview(surface)
    fun clearPreview() = engine.clearPreview()
    fun setDisplayRotation(rotation: Int) = engine.setPreviewOrientation(rotation, session.status.value.video.orientation)
    fun onPermissionChanged() {
        engine.onPermissionChanged()
        updateSearch()
    }

    // ---- Computers ---------------------------------------------------------------------

    private fun lastComputer(): PairedComputer? = state.value.settings.computers.firstOrNull()

    private fun ReceiverRecord.isSame(computer: PairedComputer) = advertisedId == computer.fingerprint.advertisedId

    private fun addressOf(computer: PairedComputer) = found.value.find { it.isSame(computer) }?.address ?: computer.lastAddress

    /** Plugging in the cable is asking to connect. The camera still waits for Start. */
    private fun onCable(record: ReceiverRecord?) {
        if (record == null) {
            if (cable.running) userDisconnected = false // unplugged; the next time counts again
            return
        }
        val status = session.status.value
        val free = status.phase in listOf(Phase.Idle, Phase.Connecting, Phase.Failed, Phase.Ready) && !status.sending
        if (free && !userDisconnected) connect(record)
    }

    private fun connectLast() {
        lastComputer()?.let(::connect)
    }

    fun connect(computer: PairedComputer) {
        userDisconnected = false
        scope.launch {
            store.remember(computer.copy(lastAddress = addressOf(computer)))
        }
        // It may have a new address since, so look again at every attempt.
        session.connect(computer) { addressOf(computer) }
    }

    fun connect(record: ReceiverRecord) {
        val known = state.value.settings.computers.find { record.isSame(it) }
        if (known != null) connect(known) else pair(record.name, record.address)
    }

    fun pair(address: ReceiverAddress) = pair(address.host, address)

    private fun pair(name: String, address: ReceiverAddress) {
        userDisconnected = false
        session.pair(name, address)
    }

    /** Pairs again with a computer that no longer knows this phone. */
    fun pairAgain(computer: PairedComputer) = pair(computer.name, addressOf(computer))

    fun confirmPairing(matches: Boolean) = session.confirmPairing(matches)

    fun disconnect() {
        userDisconnected = true
        session.disconnect()
    }

    fun forget(fingerprint: Fingerprint) {
        if (session.status.value.computer == fingerprint) disconnect()
        scope.launch { store.forget(fingerprint) }
    }

    // ---- Video -----------------------------------------------------------------------------

    /** Only ever called from something the user pressed. */
    fun startStreaming() {
        session.startStreaming()
        if (session.status.value.sending) StreamService.start(context)
    }

    fun stopStreaming() = session.stopStreaming()
    fun dismissStartRequest() = session.dismissStartRequest()

    fun setCamera(camera: CameraPosition) {
        engine.setPreviewCamera(camera)
        session.setCamera(camera)
    }

    fun setVideo(choice: VideoChoice) = session.setVideo(choice)
    fun setControl(camera: CameraPosition, value: ControlValue) = session.setControl(camera, value)

    // ---- Settings ------------------------------------------------------------------------------

    fun setWelcomed() = scope.launch { store.setWelcomed() }.let {}
    fun setKeepScreenOn(on: Boolean) = scope.launch { store.setKeepScreenOn(on) }.let {}

    fun diagnostics(): String = diagnostics.export(
        listOf(
            "Framebird ${BuildConfig.VERSION_NAME} (${BuildConfig.VERSION_CODE})",
            "${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT})",
            "Encoder: ${engine.encoderChoice?.run { "$name, hardware=$isHardware" }}",
        ),
    )

    /** What the user called the phone, or its model. */
    private fun phoneName(): String =
        Global.getString(context.contentResolver, Global.DEVICE_NAME)?.takeIf { it.isNotBlank() } ?: Build.MODEL

    fun keepRunningWhile(condition: (SessionStatus) -> Boolean, end: () -> Unit): Job = scope.launch {
        session.status.first { !condition(it) }
        end()
    }

    private companion object {
        const val STATUS_MILLIS = 2_000L
        const val LEAVE_MILLIS = 1_500L
        const val CABLE_MILLIS = 800L
    }
}
