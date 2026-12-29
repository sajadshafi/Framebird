package com.birdscode.framebird.app

import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.wifi.WifiManager
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.ServiceCompat
import com.birdscode.framebird.R
import com.birdscode.framebird.ui.MainActivity
import kotlinx.coroutines.Job

/**
 * Lets the camera keep running while the user is in another app, with a notification that
 * says so and stops it. Lives exactly as long as the user's agreement to send video.
 */
class StreamService : Service() {
    private var watch: Job? = null
    private var finished = false
    private var awake: PowerManager.WakeLock? = null
    private var network: WifiManager.WifiLock? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            controller.stopStreaming()
            stopSelf()
            return START_NOT_STICKY
        }
        try {
            // Android 10 has no camera type; the compat call leaves it out there.
            @SuppressLint("InlinedApi") val type = ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
            ServiceCompat.startForeground(this, NOTIFICATION, notification(), type)
        } catch (_: RuntimeException) {
            // The permission went away or the app is no longer in front: Android won't let the camera run.
            controller.stopStreaming()
            stopSelf()
            return START_NOT_STICKY
        }
        hold()
        if (watch == null) {
            watch = controller.keepRunningWhile({ it.sending }) {
                finished = true
                stopSelf()
            }
        }
        return START_NOT_STICKY // after a crash the user decides again
    }

    @SuppressLint("WakelockTimeout") // released with the service, which ends when the user or computer stops
    private fun hold() {
        if (awake != null) return
        awake = getSystemService(PowerManager::class.java)
            .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "framebird:stream").apply { acquire() }
        network = getSystemService(WifiManager::class.java)
            .createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "framebird:stream").apply { acquire() }
    }

    override fun onDestroy() {
        watch?.cancel()
        awake?.release()
        network?.release()
        // Nothing may film without this notification. When the stream ended by itself there may already be a new one.
        if (!finished) controller.stopStreaming()
    }

    private fun notification(): Notification {
        val manager = getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(
            NotificationChannel(CHANNEL, getString(R.string.notification_channel), NotificationManager.IMPORTANCE_LOW),
        )
        val open = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE,
        )
        val stop = PendingIntent.getService(
            this, 1, Intent(this, StreamService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE,
        )
        return Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(getString(R.string.notification_title))
            .setContentText(getString(R.string.notification_text))
            .setContentIntent(open)
            .setOngoing(true)
            .setCategory(Notification.CATEGORY_SERVICE)
            .showAtOnce()
            .addAction(Notification.Action.Builder(null, getString(R.string.stop), stop).build())
            .build()
    }

    private fun Notification.Builder.showAtOnce() = apply {
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.S) {
            setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
        }
    }

    companion object {
        private const val ACTION_STOP = "com.birdscode.framebird.STOP"
        private const val CHANNEL = "streaming"
        private const val NOTIFICATION = 1

        fun start(context: Context) {
            context.startForegroundService(Intent(context, StreamService::class.java))
        }
    }
}
