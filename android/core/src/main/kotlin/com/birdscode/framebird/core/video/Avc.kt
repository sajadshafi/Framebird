package com.birdscode.framebird.core.video

import java.nio.ByteBuffer

/** H.264 byte-stream handling: Android's encoders emit Annex B, the protocol carries AVCC. */
object Avc {
    private const val NAL_SPS = 7
    private const val NAL_PPS = 8
    private const val NAL_AUD = 9

    class Unit(val start: Int, val end: Int)

    /** The NAL units in an Annex B buffer, without their start codes. */
    fun split(data: ByteArray): List<Unit> {
        val units = mutableListOf<Unit>()
        var start = nextStartCode(data, 0)
        while (start < data.size) {
            val begin = start + 3
            val next = nextStartCode(data, begin)
            var end = next
            // A NAL never ends in a zero byte; any here belong to the next, 4-byte start code.
            while (end > begin && data[end - 1].toInt() == 0) end--
            if (end > begin) units += Unit(begin, end)
            start = next
        }
        return units
    }

    private fun nextStartCode(data: ByteArray, from: Int): Int {
        for (i in from..data.size - 3) {
            if (data[i].toInt() == 0 && data[i + 1].toInt() == 0 && data[i + 2].toInt() == 1) return i
        }
        return data.size
    }

    /** One access unit as AVCC. Parameter sets travel in StreamFormat, so they're left out. */
    fun toAvcc(annexB: ByteArray): ByteArray {
        val units = split(annexB).filter { type(annexB, it) !in setOf(NAL_SPS, NAL_PPS, NAL_AUD) }
        val out = ByteBuffer.allocate(units.sumOf { 4 + it.end - it.start })
        for (unit in units) {
            out.putInt(unit.end - unit.start)
            out.put(annexB, unit.start, unit.end - unit.start)
        }
        return out.array()
    }

    class ParameterSets(val sps: ByteArray, val pps: ByteArray) {
        override fun equals(other: Any?) =
            other is ParameterSets && sps.contentEquals(other.sps) && pps.contentEquals(other.pps)

        override fun hashCode() = 31 * sps.contentHashCode() + pps.contentHashCode()
    }

    /** Finds SPS and PPS in codec configuration, which encoders deliver in one buffer or two. */
    fun parameterSets(vararg config: ByteArray): ParameterSets? {
        var sps: ByteArray? = null
        var pps: ByteArray? = null
        for (data in config) {
            for (unit in split(data)) {
                when (type(data, unit)) {
                    NAL_SPS -> sps = data.copyOfRange(unit.start, unit.end)
                    NAL_PPS -> pps = data.copyOfRange(unit.start, unit.end)
                }
            }
        }
        return if (sps != null && pps != null) ParameterSets(sps, pps) else null
    }

    private fun type(data: ByteArray, unit: Unit): Int = data[unit.start].toInt() and 0x1F
}
