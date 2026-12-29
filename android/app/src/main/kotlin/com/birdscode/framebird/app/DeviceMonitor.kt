package com.birdscode.framebird.app

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.PowerManager
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.protocol.ThermalLevel

/** Reads battery and temperature. */
class DeviceMonitor(private val context: Context) {
    private val power = context.getSystemService(PowerManager::class.java)

    fun read(): Message.DeviceStatus {
        val battery = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        val level = battery?.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) ?: -1
        val scale = battery?.getIntExtra(BatteryManager.EXTRA_SCALE, 0) ?: 0
        val percent = if (level >= 0 && scale > 0) level * 100 / scale else UNKNOWN
        val charging = (battery?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) ?: 0) != 0
        return Message.DeviceStatus(percent, charging, thermal(power.currentThermalStatus))
    }

    companion object {
        private const val UNKNOWN = 255

        fun thermal(status: Int): ThermalLevel = when {
            status >= PowerManager.THERMAL_STATUS_CRITICAL -> ThermalLevel.Critical
            status >= PowerManager.THERMAL_STATUS_SEVERE -> ThermalLevel.Serious
            status >= PowerManager.THERMAL_STATUS_MODERATE -> ThermalLevel.Fair
            else -> ThermalLevel.Nominal
        }
    }
}
