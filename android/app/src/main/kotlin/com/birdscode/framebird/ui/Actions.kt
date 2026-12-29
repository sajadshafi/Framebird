package com.birdscode.framebird.ui

import android.view.Surface
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.VideoChoice
import com.birdscode.framebird.core.session.PairedComputer
import com.birdscode.framebird.core.transport.ReceiverAddress

enum class CameraAccess { Granted, Askable, Blocked }

/** What the screens can ask for. Tests pass a recording one. */
interface Actions {
    fun finishWelcome()
    fun askForCamera()
    fun openSystemSettings()

    fun setPreview(surface: Surface)
    fun clearPreview()

    fun connect(record: ReceiverRecord)
    fun connect(computer: PairedComputer)
    fun pair(address: ReceiverAddress)
    fun pairAgain(computer: PairedComputer)
    fun confirmPairing(matches: Boolean)
    fun disconnect()
    fun forget(fingerprint: Fingerprint)

    fun start()
    fun stop()
    fun dismissStartRequest()
    fun setCamera(camera: CameraPosition)
    fun setVideo(choice: VideoChoice)
    fun setControl(camera: CameraPosition, value: ControlValue)

    fun setKeepScreenOn(on: Boolean)
    fun shareDiagnostics()
    fun openLink(url: String)
}
