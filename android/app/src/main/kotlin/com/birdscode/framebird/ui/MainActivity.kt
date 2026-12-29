package com.birdscode.framebird.ui

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.view.Surface
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.birdscode.framebird.BuildConfig
import com.birdscode.framebird.R
import com.birdscode.framebird.app.AppController
import com.birdscode.framebird.app.controller
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.CameraPosition
import com.birdscode.framebird.core.protocol.ControlValue
import com.birdscode.framebird.core.protocol.VideoChoice
import com.birdscode.framebird.core.session.PairedComputer
import com.birdscode.framebird.core.transport.ReceiverAddress

class MainActivity : ComponentActivity(), Actions {
    private val app: AppController get() = controller
    private var access by mutableStateOf(CameraAccess.Askable)

    private val cameraRequest = registerForActivityResult(RequestPermission()) { granted ->
        access = when {
            granted -> CameraAccess.Granted
            shouldShowRequestPermissionRationale(Manifest.permission.CAMERA) -> CameraAccess.Askable
            else -> CameraAccess.Blocked // Android won't show the question again
        }
        app.onPermissionChanged()
        app.setWelcomed()
    }

    // Sending works either way; without it only the notification is missing.
    private val notificationRequest = registerForActivityResult(RequestPermission()) { app.startStreaming() }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val dark = SystemBarStyle.dark(getColor(R.color.background))
        enableEdgeToEdge(dark, dark)
        setContent {
            val state by app.state.collectAsStateWithLifecycle()
            FramebirdTheme { AppScreen(state, access, "${BuildConfig.VERSION_NAME} (${BuildConfig.VERSION_CODE})", this) }
        }
    }

    override fun onStart() {
        super.onStart()
        if (hasCamera()) access = CameraAccess.Granted else if (access == CameraAccess.Granted) access = CameraAccess.Askable
        app.onPermissionChanged()
        app.setDisplayRotation(rotation())
        app.onVisible()
    }

    override fun onStop() {
        super.onStop()
        app.onHidden()
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        app.setDisplayRotation(rotation())
    }

    private fun hasCamera() = checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED

    @Suppress("DEPRECATION")
    private fun rotation() = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) display.rotation else windowManager.defaultDisplay.rotation

    override fun finishWelcome() = app.setWelcomed()
    override fun askForCamera() = cameraRequest.launch(Manifest.permission.CAMERA)
    override fun openSystemSettings() =
        open(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null)))

    override fun setPreview(surface: Surface) {
        app.setDisplayRotation(rotation())
        app.setPreview(surface)
    }

    override fun clearPreview() = app.clearPreview()
    override fun connect(record: ReceiverRecord) = app.connect(record)
    override fun connect(computer: PairedComputer) = app.connect(computer)
    override fun pair(address: ReceiverAddress) = app.pair(address)
    override fun pairAgain(computer: PairedComputer) = app.pairAgain(computer)
    override fun confirmPairing(matches: Boolean) = app.confirmPairing(matches)
    override fun disconnect() = app.disconnect()
    override fun forget(fingerprint: Fingerprint) = app.forget(fingerprint)

    override fun start() {
        if (!hasCamera()) return askForCamera()
        val ask = Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        if (ask) notificationRequest.launch(Manifest.permission.POST_NOTIFICATIONS) else app.startStreaming()
    }

    override fun stop() = app.stopStreaming()
    override fun dismissStartRequest() = app.dismissStartRequest()
    override fun setCamera(camera: CameraPosition) = app.setCamera(camera)
    override fun setVideo(choice: VideoChoice) = app.setVideo(choice)
    override fun setControl(camera: CameraPosition, value: ControlValue) = app.setControl(camera, value)
    override fun setKeepScreenOn(on: Boolean) = app.setKeepScreenOn(on)

    override fun shareDiagnostics() {
        val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, app.diagnostics())
        open(Intent.createChooser(send, getString(R.string.share_diagnostics)))
    }

    override fun openLink(url: String) = open(Intent(Intent.ACTION_VIEW, url.toUri()))

    private fun open(intent: Intent) {
        try {
            startActivity(intent)
        } catch (_: ActivityNotFoundException) {
            // No browser or share target on this phone; there's nothing to open it with.
        }
    }
}
