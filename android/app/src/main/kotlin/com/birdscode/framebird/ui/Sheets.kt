package com.birdscode.framebird.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import com.birdscode.framebird.R
import com.birdscode.framebird.app.AppState
import com.birdscode.framebird.core.protocol.CameraControlId
import com.birdscode.framebird.core.protocol.ControlRange
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.Orientation
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.roundToInt

private const val PRIVACY_URL = "https://framebird.sajadshafi.dev/privacy/"
private const val SUPPORT_URL = "https://framebird.sajadshafi.dev/support/"

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Sheet(title: String, close: () -> Unit, content: @Composable ColumnScope.() -> Unit) = ModalBottomSheet(
    onDismissRequest = close, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
) {
    Column(
        Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(start = 20.dp, end = 20.dp, bottom = 24.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(title, Modifier.weight(1f).semantics { heading() }, style = MaterialTheme.typography.titleLarge)
            TextButton(close) { Text(stringResource(R.string.done)) }
        }
        content()
    }
}

@Composable
private fun Section(title: String) =
    Text(title, Modifier.padding(top = 8.dp).semantics { heading() }, style = MaterialTheme.typography.titleSmall)

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun <T> Choices(title: String, options: List<Pair<T, String>>, selected: T, choose: (T) -> Unit) {
    Section(title)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for ((value, label) in options) {
            FilterChip(value == selected, { choose(value) }, { Text(label) }, Modifier.heightIn(min = 48.dp))
        }
    }
}

@Composable
internal fun QualitySheet(state: AppState, actions: Actions, close: () -> Unit) {
    val choice = state.session.video
    val modes = state.cameras.find { it.camera == state.session.camera }?.modes.orEmpty().sortedBy { it.height }
    val auto = 0 to stringResource(R.string.auto)
    Sheet(stringResource(R.string.quality), close) {
        Choices(
            stringResource(R.string.resolution),
            listOf(auto) + modes.map { it.height to stringResource(R.string.lines, it.height) }, choice.height,
        ) { actions.setVideo(choice.copy(height = it)) }
        val rates = listOf(24, 30).filter { rate -> modes.any { it.maxFps >= rate } }
        Choices(
            stringResource(R.string.frame_rate), listOf(auto) + rates.map { it to stringResource(R.string.fps, it) }, choice.fps,
        ) { actions.setVideo(choice.copy(fps = it)) }
        Choices(
            stringResource(R.string.orientation),
            listOf(
                Orientation.Landscape to stringResource(R.string.landscape),
                Orientation.Portrait to stringResource(R.string.portrait),
            ),
            choice.orientation,
        ) { actions.setVideo(choice.copy(orientation = it)) }
        Notice(stringResource(R.string.quality_note), Brand.TextSecondary)
    }
}

@Composable
internal fun AdjustSheet(state: AppState, actions: Actions, close: () -> Unit) {
    val camera = state.session.camera
    val ranges = state.cameras.find { it.camera == camera }?.controls.orEmpty()
    val values = state.session.controls[camera].orEmpty().associateBy { it.control }
    val manualExposure = listOf(CameraControlId.Iso, CameraControlId.ExposureTime).any { values[it]?.automatic == false }
    Sheet(stringResource(R.string.adjustments), close) {
        for (range in ranges) {
            val value = values[range.control] ?: ControlValue(range.control, range.hasAuto, range.default)
            val label = stringResource(label(range.control) ?: continue)
            val set = { automatic: Boolean, number: Int -> actions.setControl(camera, ControlValue(range.control, automatic, number)) }
            if (range.min == 0 && range.max == 1) {
                Toggle(label, value.value != 0) { set(false, if (it) 1 else 0) }
            } else {
                val overruled = range.control == CameraControlId.ExposureBias && manualExposure
                Adjustment(label, range, value, enabled = !overruled, set)
                if (overruled) Notice(stringResource(R.string.bias_off), Brand.TextSecondary)
            }
        }
        SecondaryButton(stringResource(R.string.reset_all)) {
            for (range in ranges) actions.setControl(camera, ControlValue(range.control, range.hasAuto, range.default))
        }
    }
}

private fun label(control: CameraControlId): Int? = when (control) {
    CameraControlId.Zoom -> R.string.control_zoom
    CameraControlId.Light -> R.string.control_light
    CameraControlId.ExposureBias -> R.string.control_bias
    CameraControlId.Iso -> R.string.control_iso
    CameraControlId.ExposureTime -> R.string.control_exposure
    CameraControlId.Focus -> R.string.control_focus
    CameraControlId.Mirror -> R.string.control_mirror
    CameraControlId.Flip -> R.string.control_flip
    CameraControlId.Brightness, CameraControlId.WhiteBalance, CameraControlId.Tint -> null // never offered on Android
}

@Composable
private fun text(control: CameraControlId, value: Int): String = when (control) {
    CameraControlId.Zoom -> stringResource(R.string.value_zoom, value / 100f)
    CameraControlId.ExposureBias -> stringResource(R.string.value_bias, value / 100f)
    CameraControlId.ExposureTime -> stringResource(R.string.value_shutter, (1_000_000f / value.coerceAtLeast(1)).roundToInt())
    CameraControlId.Focus -> stringResource(R.string.value_percent, value)
    else -> value.toString()
}

@Composable
private fun Adjustment(label: String, range: ControlRange, value: ControlValue, enabled: Boolean, set: (Boolean, Int) -> Unit) {
    val logarithmic = range.flags and ControlRange.LOG_SCALE != 0
    fun toSlider(number: Int) = if (logarithmic) ln(number.coerceAtLeast(1).toFloat()) else number.toFloat()
    fun fromSlider(position: Float): Int {
        val number = if (logarithmic) exp(position).roundToInt() else position.roundToInt()
        return (range.min + ((number - range.min).toFloat() / range.step).roundToInt() * range.step).coerceIn(range.min, range.max)
    }

    // While dragging, the finger decides, not the camera's delayed answer.
    var dragging by remember { mutableStateOf<Int?>(null) }
    val shown = dragging ?: value.value
    val number = text(range.control, shown)
    val description = if (value.automatic && dragging == null) stringResource(R.string.value_auto, number) else number
    Column {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(label, Modifier.weight(1f))
            Text(description, color = Brand.TextSecondary)
            if (range.hasAuto) {
                TextButton({ set(true, value.value) }, enabled = !value.automatic) { Text(stringResource(R.string.auto)) }
            }
        }
        Slider(
            toSlider(shown), {
                val next = fromSlider(it)
                if (next != dragging) {
                    dragging = next
                    set(false, next)
                }
            },
            Modifier.semantics { contentDescription = label; stateDescription = description },
            enabled = enabled, valueRange = toSlider(range.min)..toSlider(range.max),
            onValueChangeFinished = { dragging = null },
        )
    }
}

@Composable
private fun Toggle(label: String, on: Boolean, change: (Boolean) -> Unit) = Row(
    Modifier.fillMaxWidth().toggleable(on, role = Role.Switch, onValueChange = change).heightIn(min = 48.dp),
    verticalAlignment = Alignment.CenterVertically,
) {
    Text(label, Modifier.weight(1f))
    Switch(on, onCheckedChange = null)
}

@Composable
internal fun SettingsSheet(state: AppState, version: String, actions: Actions, close: () -> Unit) =
    Sheet(stringResource(R.string.settings), close) {
        Toggle(stringResource(R.string.keep_screen_on), state.settings.keepScreenOn, actions::setKeepScreenOn)

        Section(stringResource(R.string.computers))
        if (state.settings.computers.isEmpty()) Notice(stringResource(R.string.no_paired), Brand.TextSecondary)
        for (computer in state.settings.computers) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(computer.name, Modifier.weight(1f))
                if (state.session.computer == computer.fingerprint && state.session.connected) {
                    TextButton(actions::disconnect) { Text(stringResource(R.string.disconnect)) }
                }
                val description = stringResource(R.string.forget_named, computer.name)
                TextButton({ actions.forget(computer.fingerprint) }, Modifier.semantics { contentDescription = description }) {
                    Text(stringResource(R.string.forget))
                }
            }
        }

        Section(stringResource(R.string.privacy))
        Text(stringResource(R.string.privacy_body), color = Brand.TextSecondary)
        Row {
            TextButton({ actions.openLink(PRIVACY_URL) }) { Text(stringResource(R.string.privacy_policy)) }
            TextButton({ actions.openLink(SUPPORT_URL) }) { Text(stringResource(R.string.help)) }
        }

        Section(stringResource(R.string.diagnostics))
        Text(stringResource(R.string.diagnostics_body), color = Brand.TextSecondary)
        TextButton(actions::shareDiagnostics) { Text(stringResource(R.string.share_diagnostics)) }

        Text(stringResource(R.string.version, version), color = Brand.TextSecondary, style = MaterialTheme.typography.bodySmall)
    }
