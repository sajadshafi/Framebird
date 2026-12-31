package com.birdscode.framebird.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.birdscode.framebird.R
import com.birdscode.framebird.app.AppState
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.session.SessionStatus

@Composable
internal fun ComputerList(state: AppState, actions: Actions, enterAddress: () -> Unit) {
    Text(stringResource(R.string.choose_computer), Modifier.semantics { heading() }, style = MaterialTheme.typography.titleSmall)
    val known = state.settings.computers
    for (record in state.found) {
        val paired = known.any { it.fingerprint.advertisedId == record.advertisedId }
        val detail = when {
            !record.compatible -> R.string.needs_update
            record.address.overCable -> R.string.usb_cable
            paired -> R.string.paired
            else -> R.string.tap_to_connect
        }
        val name = known.takeIf { record.address.overCable }?.find { it.fingerprint.advertisedId == record.advertisedId }?.name
        ComputerRow(name ?: record.name, stringResource(detail), record.compatible) { actions.connect(record) }
    }
    // Paired ones that weren't found can still be tried at their last address.
    for (computer in known.filter { c -> state.found.none { it.advertisedId == c.fingerprint.advertisedId } }) {
        ComputerRow(computer.name, stringResource(R.string.paired), true) { actions.connect(computer) }
    }
    if (state.found.isEmpty()) {
        LinearProgressIndicator(Modifier.fillMaxWidth())
        Notice(stringResource(R.string.no_computers), Brand.TextSecondary)
    }
    TextButton(enterAddress) { Text(stringResource(R.string.enter_address)) }
}

@Composable
private fun ComputerRow(name: String, detail: String, enabled: Boolean, onClick: () -> Unit) = Surface(
    Modifier.fillMaxWidth().clickable(enabled, role = Role.Button, onClick = onClick),
    shape = RoundedCornerShape(12.dp), color = Brand.Raised,
) {
    Row(Modifier.heightIn(min = 56.dp).padding(horizontal = 16.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(name, Modifier.weight(1f))
        Text(detail, color = Brand.TextSecondary, style = MaterialTheme.typography.bodySmall)
    }
}

@Composable
internal fun AddressDialog(actions: Actions, close: () -> Unit) {
    var text by rememberSaveable { mutableStateOf("") }
    var invalid by rememberSaveable { mutableStateOf(false) }
    val submit = {
        val address = ReceiverRecord.parseAddress(text)
        if (address == null) {
            invalid = true
        } else {
            close()
            actions.pair(address)
        }
    }
    AlertDialog(
        onDismissRequest = close,
        title = { Text(stringResource(R.string.enter_address)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(stringResource(R.string.address_help))
                OutlinedTextField(
                    text, { text = it; invalid = false }, Modifier.fillMaxWidth(), singleLine = true, isError = invalid,
                    label = { Text(stringResource(R.string.address_label)) },
                    supportingText = if (invalid) ({ Text(stringResource(R.string.address_invalid)) }) else null,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Go, autoCorrectEnabled = false),
                    keyboardActions = KeyboardActions(onGo = { submit() }),
                )
            }
        },
        confirmButton = { TextButton(submit) { Text(stringResource(R.string.connect)) } },
        dismissButton = { TextButton(close) { Text(stringResource(R.string.cancel)) } },
    )
}

@Composable
internal fun PairingDialog(session: SessionStatus, actions: Actions) {
    val code = session.pairingCode ?: return
    AlertDialog(
        onDismissRequest = {}, // needs an answer; "They're different" is the way out
        title = { Text(stringResource(R.string.pair_title)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                Text(
                    "${code.take(3)} ${code.drop(3)}",
                    // Read digit by digit.
                    Modifier.semantics { contentDescription = code.toList().joinToString(" ") },
                    style = MaterialTheme.typography.displayMedium, fontFamily = FontFamily.Monospace,
                )
                Text(
                    if (session.pairingConfirmed) stringResource(R.string.pair_waiting)
                    else stringResource(R.string.pair_body, computerName(session)),
                )
            }
        },
        confirmButton = {
            if (!session.pairingConfirmed) {
                TextButton({ actions.confirmPairing(true) }) { Text(stringResource(R.string.pair_match)) }
            }
        },
        dismissButton = {
            if (session.pairingConfirmed) {
                TextButton(actions::disconnect) { Text(stringResource(R.string.cancel)) }
            } else {
                TextButton({ actions.confirmPairing(false) }) { Text(stringResource(R.string.pair_differ)) }
            }
        },
    )
}

@Composable
internal fun StartRequestDialog(session: SessionStatus, actions: Actions) = AlertDialog(
    onDismissRequest = actions::dismissStartRequest,
    title = { Text(stringResource(R.string.request_title)) },
    text = { Text(stringResource(R.string.request_body, computerName(session))) },
    confirmButton = { TextButton(actions::start) { Text(stringResource(R.string.start)) } },
    dismissButton = { TextButton(actions::dismissStartRequest) { Text(stringResource(R.string.not_now)) } },
)
