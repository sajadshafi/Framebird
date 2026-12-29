package com.birdscode.framebird.diagnostics

import android.util.Log
import com.birdscode.framebird.BuildConfig
import java.time.LocalTime
import java.time.format.DateTimeFormatter

/**
 * The last events, in memory only. Leaves the phone only when the user shares it, so nothing
 * that identifies a person, computer or network may be added: no names, addresses,
 * fingerprints, codes or pictures.
 */
class Diagnostics {
    private val events = ArrayDeque<String>()

    fun add(event: String) {
        val line = "${LocalTime.now().format(TIME)} $event"
        synchronized(events) {
            if (events.size == LIMIT) events.removeFirst()
            events.addLast(line)
        }
        if (BuildConfig.DEBUG) Log.i("Framebird", event)
    }

    fun export(header: List<String>): String = (header + "" + synchronized(events) { events.toList() }).joinToString("\n")

    private companion object {
        const val LIMIT = 300
        val TIME: DateTimeFormatter = DateTimeFormatter.ofPattern("HH:mm:ss.SSS")
    }
}
