package com.birdscode.framebird.ui

import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import com.birdscode.framebird.R
import com.birdscode.framebird.app.AppState
import com.birdscode.framebird.app.Hardware
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.Orientation
import com.birdscode.framebird.core.session.Phase
import com.birdscode.framebird.core.session.Problem
import com.birdscode.framebird.core.session.SessionStatus
import com.birdscode.framebird.core.video.CameraMath

private enum class Sheet { None, Quality, Adjust, Settings, Address }

@Composable
fun AppScreen(state: AppState, access: CameraAccess, version: String, actions: Actions) {
    Surface(Modifier.fillMaxSize(), color = Brand.Background, contentColor = Brand.TextPrimary) {
        Box(Modifier.safeDrawingPadding()) {
            when {
                !state.loaded -> Unit // a moment, while settings are read
                !state.settings.welcomed && access != CameraAccess.Granted -> WelcomeScreen(actions)
                else -> MainScreen(state, access, version, actions)
            }
        }
    }
}

@Composable
private fun WelcomeScreen(actions: Actions) = Column(
    Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(28.dp),
    verticalArrangement = Arrangement.spacedBy(20.dp, Alignment.CenterVertically),
) {
    Text(stringResource(R.string.welcome_title), Modifier.semantics { heading() }, style = MaterialTheme.typography.headlineMedium)
    Text(stringResource(R.string.welcome_body))
    Text(stringResource(R.string.welcome_privacy), color = Brand.TextSecondary)
    Text(stringResource(R.string.welcome_steps), color = Brand.TextSecondary)
    Button(actions::askForCamera, Modifier.fillMaxWidth().heightIn(min = 52.dp)) { Text(stringResource(R.string.allow_camera)) }
    TextButton(actions::finishWelcome, Modifier.fillMaxWidth()) { Text(stringResource(R.string.continue_without)) }
}

@Composable
private fun MainScreen(state: AppState, access: CameraAccess, version: String, actions: Actions) {
    var sheet by rememberSaveable { mutableStateOf(Sheet.None) }
    val session = state.session

    if (session.phase == Phase.Streaming && state.settings.keepScreenOn) KeepScreenOn()

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val wide = maxWidth > maxHeight
        val panel: @Composable (Modifier) -> Unit = { modifier ->
            Column(
                modifier.background(Brand.Surface).verticalScroll(rememberScrollState()).padding(16.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                StatusRow(session) { sheet = Sheet.Settings }
                PanelContent(state, access, actions) { sheet = it }
            }
        }
        val preview: @Composable (Modifier) -> Unit = { modifier ->
            if (access == CameraAccess.Granted && state.hardware == Hardware.Ready) {
                CameraPreview(session.camera, actions, modifier)
            } else {
                Box(modifier.background(Brand.Preview))
            }
        }
        if (wide) {
            Row(Modifier.fillMaxSize()) {
                preview(Modifier.weight(1f).fillMaxHeight())
                panel(Modifier.width(340.dp).fillMaxHeight())
            }
        } else {
            val limit = maxHeight * 0.6f
            Column(Modifier.fillMaxSize()) {
                preview(Modifier.weight(1f).fillMaxWidth())
                panel(Modifier.fillMaxWidth().heightIn(max = limit))
            }
        }
    }

    val close = { sheet = Sheet.None }
    when (sheet) {
        Sheet.None -> Unit
        Sheet.Quality -> QualitySheet(state, actions, close)
        Sheet.Adjust -> AdjustSheet(state, actions, close)
        Sheet.Settings -> SettingsSheet(state, version, actions, close)
        Sheet.Address -> AddressDialog(actions, close)
    }
    if (session.pairingCode != null) PairingDialog(session, actions)
    if (session.startRequested) StartRequestDialog(session, actions)
}

@Composable
private fun KeepScreenOn() {
    val view = LocalView.current
    DisposableEffect(view) {
        view.keepScreenOn = true
        onDispose { view.keepScreenOn = false }
    }
}

@Composable
private fun CameraPreview(camera: CameraPosition, actions: Actions, modifier: Modifier) {
    val description = stringResource(if (camera == CameraPosition.Front) R.string.preview_front else R.string.preview_back)
    AndroidView(
        factory = { context ->
            SurfaceView(context).apply {
                // Before the surface exists or changes, so it's created once, in the right size.
                addOnLayoutChangeListener { _, left, top, right, bottom, _, _, _, _ ->
                    if (right > left && bottom > top) {
                        val (width, height) = CameraMath.previewSize(right - left, bottom - top)
                        holder.setFixedSize(width, height)
                    }
                }
                holder.addCallback(object : SurfaceHolder.Callback {
                    override fun surfaceCreated(holder: SurfaceHolder) = Unit
                    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) =
                        actions.setPreview(holder.surface)
                    override fun surfaceDestroyed(holder: SurfaceHolder) = actions.clearPreview()
                })
            }
        },
        modifier = modifier.semantics { contentDescription = description },
    )
}

@Composable
internal fun computerName(session: SessionStatus) = session.computerName ?: stringResource(R.string.your_computer)

@Composable
private fun StatusRow(session: SessionStatus, openSettings: () -> Unit) {
    val name = computerName(session)
    val starting = session.sending && (session.phase == Phase.Ready || session.phase == Phase.Streaming) && session.active == null
    val (text, colour) = when {
        starting -> stringResource(R.string.state_starting, name) to Brand.Warning
        else -> when (session.phase) {
            Phase.Idle -> stringResource(R.string.state_searching) to Brand.TextSecondary
            Phase.Connecting -> stringResource(R.string.state_connecting, name) to Brand.Warning
            Phase.Pairing -> stringResource(R.string.state_pairing, name) to Brand.Warning
            Phase.Ready -> stringResource(R.string.state_ready, name) to Brand.Ready
            Phase.Streaming -> stringResource(R.string.state_streaming, name) to Brand.Error // like a recording light
            Phase.Reconnecting -> stringResource(R.string.state_reconnecting, name) to Brand.Warning
            Phase.Failed -> stringResource(R.string.state_failed) to Brand.TextSecondary
        }
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Box(Modifier.size(10.dp).background(colour, CircleShape))
        Column(Modifier.weight(1f).padding(horizontal = 10.dp).semantics(mergeDescendants = true) { liveRegion = LiveRegionMode.Polite }) {
            Text(text, style = MaterialTheme.typography.titleMedium)
            val mode = session.active
            if (mode != null) {
                Text(stringResource(R.string.active_mode, mode.height, mode.fps), color = Brand.TextSecondary)
            } else if (session.phase == Phase.Ready) {
                Text(stringResource(if (session.overCable) R.string.over_cable else R.string.over_wifi), color = Brand.TextSecondary)
            }
        }
        TextButton(openSettings) { Text(stringResource(R.string.settings)) }
    }
}

@Composable
private fun PanelContent(state: AppState, access: CameraAccess, actions: Actions, open: (Sheet) -> Unit) {
    val session = state.session
    if (state.hardware == Hardware.Unsupported) {
        Notice(stringResource(R.string.unsupported), Brand.Error)
        return
    }
    if (access != CameraAccess.Granted) {
        val blocked = access == CameraAccess.Blocked
        Notice(stringResource(if (blocked) R.string.permission_blocked else R.string.permission_needed), Brand.Warning)
        PrimaryButton(
            stringResource(if (blocked) R.string.open_settings else R.string.allow_camera),
            if (blocked) actions::openSystemSettings else actions::askForCamera,
        )
        return
    }
    session.problem?.let { ProblemNotice(it, state, actions) }

    when (session.phase) {
        Phase.Idle, Phase.Failed -> ComputerList(state, actions) { open(Sheet.Address) }
        Phase.Connecting, Phase.Pairing -> SecondaryButton(stringResource(R.string.cancel), actions::disconnect)
        Phase.Reconnecting -> if (session.sending) StopButton(actions) else SecondaryButton(stringResource(R.string.cancel), actions::disconnect)
        Phase.Ready, Phase.Streaming -> {
            if (!state.heldCorrectly) {
                val portrait = session.video.orientation == Orientation.Portrait
                Notice(stringResource(if (portrait) R.string.turn_upright else R.string.turn_sideways), Brand.TextSecondary)
            }
            if (session.reducedByHeat) Notice(stringResource(R.string.warm), Brand.Warning)
            if (session.slowNetwork) {
                Notice(stringResource(R.string.slow_network), Brand.Warning)
                if (!session.video.isAuto) {
                    SecondaryButton(stringResource(R.string.use_auto)) {
                        actions.setVideo(session.video.copy(height = 0, fps = 0))
                    }
                }
            }
            if (session.sending) StopButton(actions) else PrimaryButton(stringResource(R.string.start), actions::start)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                if (state.cameras.size > 1) CameraButton(session.camera, actions, Modifier.weight(1f))
                SecondaryButton(stringResource(R.string.quality), Modifier.weight(1f)) { open(Sheet.Quality) }
                SecondaryButton(stringResource(R.string.adjust), Modifier.weight(1f)) { open(Sheet.Adjust) }
            }
        }
    }
}

@Composable
private fun CameraButton(camera: CameraPosition, actions: Actions, modifier: Modifier) {
    val other = if (camera == CameraPosition.Back) CameraPosition.Front else CameraPosition.Back
    val description = stringResource(
        if (other == CameraPosition.Front) R.string.switch_camera_to_front else R.string.switch_camera_to_back,
    )
    SecondaryButton(stringResource(R.string.switch_camera), modifier.semantics { contentDescription = description }) {
        actions.setCamera(other)
    }
}

@Composable
private fun ProblemNotice(problem: Problem, state: AppState, actions: Actions) {
    val name = computerName(state.session)
    val text = when (problem) {
        Problem.Unreachable -> stringResource(R.string.problem_unreachable, name)
        Problem.NotPaired -> stringResource(R.string.problem_not_paired, name)
        Problem.PairingDeclined -> stringResource(R.string.problem_declined)
        Problem.PairingUnavailable -> stringResource(R.string.problem_pairing_busy, name)
        Problem.ComputerBusy -> stringResource(R.string.problem_busy, name)
        Problem.Incompatible -> stringResource(R.string.problem_incompatible, name)
        Problem.WrongComputer -> stringResource(R.string.problem_wrong_computer, name)
        Problem.DisconnectedByComputer -> stringResource(R.string.problem_disconnected, name)
        Problem.CameraUnavailable -> stringResource(R.string.problem_camera)
        Problem.CameraPermission -> stringResource(R.string.permission_needed)
        Problem.EncoderFailed -> stringResource(R.string.problem_encoder)
    }
    Notice(text, if (problem == Problem.DisconnectedByComputer) Brand.TextSecondary else Brand.Error)
    val computer = state.settings.computers.find { it.fingerprint == state.session.computer } ?: return
    when (problem) {
        Problem.NotPaired -> PrimaryButton(stringResource(R.string.pair_again)) { actions.pairAgain(computer) }
        Problem.Unreachable, Problem.ComputerBusy, Problem.WrongComputer, Problem.DisconnectedByComputer ->
            PrimaryButton(stringResource(R.string.try_again)) { actions.connect(computer) }
        else -> Unit
    }
}

@Composable
internal fun Notice(text: String, colour: Color) = Text(text, color = colour, style = MaterialTheme.typography.bodyMedium)

@Composable
internal fun PrimaryButton(text: String, onClick: () -> Unit) =
    Button(onClick, Modifier.fillMaxWidth().heightIn(min = 52.dp)) { Text(text) }

@Composable
private fun StopButton(actions: Actions) = Button(
    actions::stop, Modifier.fillMaxWidth().heightIn(min = 52.dp),
    colors = ButtonDefaults.buttonColors(containerColor = Brand.Error, contentColor = Color(0xFF2B1010)),
) { Text(stringResource(R.string.stop)) }

@Composable
internal fun SecondaryButton(text: String, modifier: Modifier, onClick: () -> Unit) =
    OutlinedButton(onClick, modifier.heightIn(min = 48.dp), contentPadding = ButtonDefaults.TextButtonContentPadding) { Text(text) }

@Composable
internal fun SecondaryButton(text: String, onClick: () -> Unit) = SecondaryButton(text, Modifier.fillMaxWidth(), onClick)
