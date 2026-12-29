package com.birdscode.framebird

import androidx.annotation.StringRes
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.unit.Density
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.birdscode.framebird.app.AppState
import com.birdscode.framebird.app.Hardware
import com.birdscode.framebird.app.Settings
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.CameraCapabilities
import com.birdscode.framebird.core.protocol.CameraControlId
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlRange
import com.birdscode.framebird.core.protocol.ModeCapability
import com.birdscode.framebird.core.session.PairedComputer
import com.birdscode.framebird.core.session.Phase
import com.birdscode.framebird.core.session.Problem
import com.birdscode.framebird.core.session.SessionStatus
import com.birdscode.framebird.core.transport.ReceiverAddress
import com.birdscode.framebird.core.video.VideoMode
import com.birdscode.framebird.ui.Actions
import com.birdscode.framebird.ui.AppScreen
import com.birdscode.framebird.ui.CameraAccess
import com.birdscode.framebird.ui.FramebirdTheme
import java.lang.reflect.Proxy
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

/** What the screens show for each state, and what the buttons ask for. No camera or network involved. */
@RunWith(AndroidJUnit4::class)
class AppScreenTest {
    @get:Rule val compose = createComposeRule()

    private val calls = mutableListOf<String>()
    private val actions = Proxy.newProxyInstance(Actions::class.java.classLoader, arrayOf(Actions::class.java)) { self, method, args ->
        when (method.name) { // Compose compares it
            "equals" -> self === args[0]
            "hashCode" -> 1
            "toString" -> "actions"
            "setPreview", "clearPreview" -> null // comes with the screen, not from a button
            else -> { calls += (listOf(method.name) + args.orEmpty()).joinToString(" "); null }
        }
    } as Actions

    private val computer = PairedComputer(Fingerprint(ByteArray(32) { 7 }), "Studio", ReceiverAddress("192.168.1.20", 47391))
    private val base = AppState(
        loaded = true, hardware = Hardware.Ready, settings = Settings(welcomed = true),
        cameras = listOf(CameraCapabilities(CameraPosition.Back, listOf(ModeCapability(1280, 720, 30)), emptyList())),
    )
    private var state by mutableStateOf(base)
    private var access by mutableStateOf(CameraAccess.Granted)

    private fun show(fontScale: Float = 1f) = compose.setContent {
        val density = LocalDensity.current
        CompositionLocalProvider(LocalDensity provides Density(density.density, fontScale)) {
            FramebirdTheme { AppScreen(state, access, "1.0", actions) }
        }
    }

    private fun string(@StringRes id: Int, vararg args: Any) =
        InstrumentationRegistry.getInstrumentation().targetContext.getString(id, *args)
    private fun text(@StringRes id: Int, vararg args: Any) = compose.onNodeWithText(string(id, *args))
    private fun session(phase: Phase, change: SessionStatus.() -> SessionStatus = { this }) {
        state = base.copy(session = SessionStatus(phase = phase, computerName = "Studio", computer = computer.fingerprint).change())
    }

    @Test
    fun permissionIsAskedForAndRecoverable() {
        state = base.copy(settings = Settings(welcomed = false))
        access = CameraAccess.Askable
        show()
        text(R.string.allow_camera).performScrollTo().performClick()
        state = base
        text(R.string.permission_needed).performScrollTo().assertIsDisplayed()
        access = CameraAccess.Blocked
        text(R.string.open_settings).performScrollTo().performClick()
        assertEquals(listOf("askForCamera", "openSystemSettings"), calls)
    }

    @Test
    fun aFoundComputerCanBeChosen() {
        val record = ReceiverRecord("Laptop", "ab".repeat(16), computer.lastAddress, compatible = true)
        state = base.copy(found = listOf(record))
        show()
        compose.onNodeWithText("Laptop").performScrollTo().performClick()
        assertTrue(calls.toString(), calls.single().startsWith("connect"))
    }

    @Test
    fun pairingNeedsAnAnswer() {
        session(Phase.Pairing) { copy(pairingCode = "012345") }
        show()
        compose.onNodeWithText("012 345").assertIsDisplayed()
        text(R.string.pair_match).performClick()
        text(R.string.pair_differ).performClick()
        assertEquals(listOf("confirmPairing true", "confirmPairing false"), calls)
        session(Phase.Pairing) { copy(pairingCode = "012345", pairingConfirmed = true) }
        text(R.string.pair_waiting).assertIsDisplayed()
        text(R.string.pair_match).assertDoesNotExist()
    }

    @Test
    fun theCameraStartsAndStopsOnlyFromButtons() {
        session(Phase.Ready)
        show()
        text(R.string.start).performScrollTo().performClick()
        session(Phase.Ready) { copy(startRequested = true) }
        text(R.string.request_body, "Studio").assertIsDisplayed()
        text(R.string.not_now).performClick()
        session(Phase.Streaming) { copy(sending = true, active = VideoMode(1280, 720, 30)) }
        text(R.string.state_streaming, "Studio").assertIsDisplayed()
        text(R.string.stop).performScrollTo().performClick()
        session(Phase.Reconnecting) { copy(sending = true) }
        text(R.string.stop).performScrollTo().performClick()
        assertEquals(listOf("start", "dismissStartRequest", "stop", "stop"), calls)
    }

    @Test
    fun problemsAreExplained() {
        show()
        val expected = mapOf(
            Problem.Unreachable to R.string.problem_unreachable, Problem.NotPaired to R.string.problem_not_paired,
            Problem.PairingDeclined to R.string.problem_declined, Problem.PairingUnavailable to R.string.problem_pairing_busy,
            Problem.ComputerBusy to R.string.problem_busy, Problem.Incompatible to R.string.problem_incompatible,
            Problem.WrongComputer to R.string.problem_wrong_computer, Problem.DisconnectedByComputer to R.string.problem_disconnected,
            Problem.CameraUnavailable to R.string.problem_camera, Problem.EncoderFailed to R.string.problem_encoder,
        )
        for ((problem, sentence) in expected) {
            session(Phase.Failed) { copy(problem = problem) }
            text(sentence, "Studio").performScrollTo().assertIsDisplayed()
        }
    }

    @Test
    fun onlyWhatThePhoneCanDoIsOffered() {
        val zoom = ControlRange(CameraControlId.Zoom, min = 100, max = 400, step = 1, default = 100)
        state = base.copy(
            cameras = listOf(CameraCapabilities(CameraPosition.Back, listOf(ModeCapability(1280, 720, 30)), listOf(zoom))),
            session = SessionStatus(phase = Phase.Ready, computerName = "Studio"),
        )
        show()
        text(R.string.quality).performScrollTo().performClick()
        text(R.string.lines, 720).assertExists()
        text(R.string.lines, 1080).assertDoesNotExist()
        text(R.string.fps, 60).assertDoesNotExist()
    }

    @Test
    fun anUnsupportedPhoneSaysSo() {
        state = base.copy(hardware = Hardware.Unsupported)
        show()
        text(R.string.unsupported).performScrollTo().assertIsDisplayed()
        text(R.string.start).assertDoesNotExist()
    }

    @Test
    fun everythingIsReachableWithLargeText() {
        session(Phase.Streaming) { copy(sending = true, slowNetwork = true, reducedByHeat = true) }
        show(fontScale = 2f)
        text(R.string.stop).performScrollTo().assertIsDisplayed()
        text(R.string.adjust).performScrollTo().assertIsDisplayed()
        text(R.string.settings).performScrollTo().performClick()
        text(R.string.share_diagnostics).performScrollTo().performClick()
        assertTrue("shareDiagnostics" in calls)
    }
}
