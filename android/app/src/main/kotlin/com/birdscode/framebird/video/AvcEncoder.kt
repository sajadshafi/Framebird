package com.birdscode.framebird.video

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecInfo.CodecCapabilities
import android.media.MediaCodecInfo.CodecProfileLevel
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.view.Surface
import com.birdscode.framebird.core.protocol.Blob
import com.birdscode.framebird.core.protocol.Message
import com.birdscode.framebird.core.video.Avc

/** The H.264 encoder this phone would use, and what it can do. */
class EncoderChoice private constructor(private val info: MediaCodecInfo) {
    val name: String get() = info.name
    val isHardware: Boolean get() = info.isHardwareAccelerated
    private val capabilities = info.getCapabilitiesForType(MIME)

    fun supports(width: Int, height: Int, fps: Int): Boolean = capabilities.videoCapabilities?.run {
        areSizeAndRateSupported(width, height, fps.toDouble()) && areSizeAndRateSupported(height, width, fps.toDouble())
    } ?: false

    val supportsHighProfile get() = capabilities.profileLevels.any { it.profile == CodecProfileLevel.AVCProfileHigh }
    val supportsConstantBitrate
        get() = capabilities.encoderCapabilities
            ?.isBitrateModeSupported(MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR) ?: false

    companion object {
        const val MIME = MediaFormat.MIMETYPE_VIDEO_AVC

        /** Hardware first. Null if the phone has no encoder that takes a surface. */
        fun find(): EncoderChoice? = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos
            .filter { it.isEncoder && !it.isAlias && MIME in it.supportedTypes }
            .filter { CodecCapabilities.COLOR_FormatSurface in it.getCapabilitiesForType(MIME).colorFormats }
            .maxByOrNull { if (it.isHardwareAccelerated) 1 else 0 }
            ?.let(::EncoderChoice)
    }
}

/**
 * Encodes what is drawn on [surface] to H.264 for the desktop: no reordering, a keyframe
 * every two seconds and on request. Callbacks run on the encoder's own thread, and stop
 * once [release] returns. Throws from the constructor if the phone refuses the format.
 */
class AvcEncoder(
    choice: EncoderChoice,
    private val width: Int,
    private val height: Int,
    private val fps: Int,
    bitrate: Int,
    private val onFormat: (Message.StreamFormat) -> Unit,
    private val onFrame: (Message.VideoFrame) -> Unit,
    private val onError: (Exception) -> Unit,
) {
    private val thread = HandlerThread("framebird-encoder").apply { start() }
    private val handler = Handler(thread.looper)
    private val codec: MediaCodec
    val surface: Surface
    private val lock = Any()
    private var released = false
    private var announced: Avc.ParameterSets? = null

    init {
        var created: MediaCodec? = null
        try {
            created = MediaCodec.createByCodecName(choice.name)
            created.setCallback(Callback(), handler)
            created.configure(format(choice, bitrate), null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            surface = created.createInputSurface()
            codec = created
            codec.start()
        } catch (error: Exception) {
            created?.release()
            thread.quitSafely()
            throw error
        }
    }

    private fun format(choice: EncoderChoice, bitrate: Int) =
        MediaFormat.createVideoFormat(EncoderChoice.MIME, width, height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
            setInteger(MediaFormat.KEY_FRAME_RATE, fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, KEYFRAME_SECONDS)
            setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0)
            setInteger(MediaFormat.KEY_LATENCY, 1)
            setInteger(MediaFormat.KEY_PRIORITY, 0)
            setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
            setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
            setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
            if (choice.supportsHighProfile) setInteger(MediaFormat.KEY_PROFILE, CodecProfileLevel.AVCProfileHigh)
            if (choice.supportsConstantBitrate) {
                setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR)
            }
        }

    fun requestKeyframe() = synchronized(lock) {
        if (!released) {
            runCatching { codec.setParameters(Bundle().apply { putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0) }) }
        }
    }

    fun release() {
        synchronized(lock) {
            if (released) return
            released = true
            runCatching { codec.stop() }
            codec.release()
            surface.release()
        }
        thread.quitSafely()
    }

    private inner class Callback : MediaCodec.Callback() {
        override fun onInputBufferAvailable(codec: MediaCodec, index: Int) = Unit // input comes from the surface

        override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) = deliver {
            val config = listOfNotNull(format.getByteBuffer("csd-0"), format.getByteBuffer("csd-1"))
                .map { ByteArray(it.remaining()).also(it.duplicate()::get) }
            announce(Avc.parameterSets(*config.toTypedArray()))
        }

        override fun onOutputBufferAvailable(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) = deliver {
            val data = ByteArray(info.size)
            codec.getOutputBuffer(index)?.run {
                position(info.offset)
                get(data)
            }
            codec.releaseOutputBuffer(index, false)
            if (data.isEmpty()) return@deliver
            // Some encoders repeat, or only ever send, the parameter sets in the stream itself.
            val units = Avc.split(data)
            announce(Avc.parameterSets(data, units))
            if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) return@deliver
            val picture = Avc.toAvcc(data, units)
            if (picture.isEmpty() || announced == null) return@deliver
            val keyframe = info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0
            onFrame(Message.VideoFrame(info.presentationTimeUs, keyframe, Blob(picture)))
        }

        private fun announce(sets: Avc.ParameterSets?) {
            if (sets == null || sets == announced) return
            announced = sets
            onFormat(Message.StreamFormat(width, height, fps, Blob(sets.sps), Blob(sets.pps)))
        }

        override fun onError(codec: MediaCodec, error: MediaCodec.CodecException) {
            if (synchronized(lock) { !released }) this@AvcEncoder.onError(error)
        }

        private fun deliver(block: () -> Unit) {
            val failure = synchronized(lock) {
                if (released) return
                try {
                    block()
                    null
                } catch (error: IllegalStateException) { // the codec died
                    error
                }
            }
            failure?.let(this@AvcEncoder.onError)
        }
    }

    private companion object {
        const val KEYFRAME_SECONDS = 2
    }
}
