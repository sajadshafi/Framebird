package com.birdscode.framebird.core

import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.pairing.Pairing
import com.birdscode.framebird.core.protocol.*
import com.birdscode.framebird.core.session.*
import com.birdscode.framebird.core.transport.MessageLink
import com.birdscode.framebird.core.transport.ReceiverAddress
import com.birdscode.framebird.core.transport.WrongComputerException
import com.birdscode.framebird.core.video.VideoMode
import java.io.EOFException
import java.io.IOException
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The state machine against a scripted computer and a camera that only records. */
class SenderSessionTest {
    private val phoneId = Fingerprint(ByteArray(32) { 1 })
    private val computerId = Fingerprint(ByteArray(32) { 2 })
    private val address = ReceiverAddress("computer", 1)
    private val paired = PairedComputer(computerId, "Studio", address)

    private class FakeLink : MessageLink {
        val fromPhone = LinkedBlockingQueue<Message>()
        private val toPhone = LinkedBlockingQueue<Any>()
        @Volatile var closed = false
        @Volatile var full = false
        override var queuedFrames = 0

        fun say(message: Message) = toPhone.put(message)
        fun cut() = toPhone.put(Unit)

        override fun send(message: Message) { fromPhone.put(message) }
        override fun sendFormat(format: Message.StreamFormat) { fromPhone.put(format) }
        override fun offerVideo(frame: Message.VideoFrame) = !full.also { if (!it) fromPhone.put(frame) }
        override fun discardVideo() = Unit
        override fun receive(): Message = toPhone.take() as? Message ?: throw EOFException()
        override fun setReadTimeout(millis: Int) = Unit
        override fun close(flushMillis: Long) { closed = true; cut() }

        inline fun <reified T : Message> next(): T {
            while (true) {
                val message = fromPhone.poll(3, TimeUnit.SECONDS) ?: error("no ${T::class.java.simpleName} arrived")
                if (message is T) return message
            }
        }
    }

    private class FakeCamera : CaptureEngine {
        private val modes = listOf(ModeCapability(1280, 720, 30), ModeCapability(1920, 1080, 30))
        override val capabilities = listOf(
            CameraCapabilities(CameraPosition.Back, modes, emptyList()),
            CameraCapabilities(CameraPosition.Front, modes, emptyList()),
        )
        val starts = CopyOnWriteArrayList<CaptureConfig>()
        val controls = CopyOnWriteArrayList<ControlValue>()
        @Volatile var sink: CaptureSink? = null
        @Volatile var keyframeRequests = 0
        override fun start(config: CaptureConfig, sink: CaptureSink) { starts += config; this.sink = sink }
        override fun stop() { sink = null }
        override fun requestKeyframe() { keyframeRequests++ }
        override fun setControl(camera: CameraPosition, value: ControlValue) { controls += value }
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val camera = FakeCamera()
    private val links = LinkedBlockingQueue<FakeLink>()
    private val saved = CopyOnWriteArrayList<PairedComputer>()
    @Volatile private var dialError: IOException? = null
    @Volatile private var expectedByDialer: Fingerprint? = null
    @Volatile private var now = 0L

    private val dialer = object : Dialer {
        override val phone = phoneId
        override fun dial(address: ReceiverAddress, expected: Fingerprint?): Dialed {
            expectedByDialer = expected
            dialError?.let { throw it }
            return Dialed(FakeLink().also(links::put), computerId)
        }
    }

    private val session = SenderSession(
        scope, dialer, camera, PhoneDescription("Pixel", "Pixel 8", "1"), onPaired = { saved += it },
        timing = SessionTiming(backoffMillis = listOf(20), maxAttempts = 3), clockMillis = { now },
    )

    @After
    fun tearDown() = scope.cancel()

    private fun await(what: String, condition: (SessionStatus) -> Boolean): SessionStatus {
        val deadline = System.nanoTime() + 3_000_000_000
        while (System.nanoTime() < deadline) {
            session.status.value.let { if (condition(it)) return it }
            Thread.sleep(2)
        }
        error("never $what: ${session.status.value}")
    }

    private fun link() = links.poll(3, TimeUnit.SECONDS) ?: error("the phone didn't connect")

    private fun FakeLink.accept(): FakeLink {
        assertFalse(next<Message.Attach>().pair)
        say(Message.AttachReply(AttachStatus.Accepted, "Studio", Blob.EMPTY))
        say(Message.Hello(1, "Studio", "x"))
        next<Message.HelloAck>()
        return this
    }

    private fun FakeLink.start(height: Int = 720, adaptive: Boolean = true, position: CameraPosition = CameraPosition.Back) {
        say(Message.SetVideoMode(height * 16 / 9, height, 30, Orientation.Landscape, adaptive))
        say(Message.StartStream(position, QualityPreset.Auto))
    }

    private fun ready(): FakeLink {
        session.connect(paired)
        return link().accept().also { await("ready") { it.phase == Phase.Ready } }
    }

    private fun streaming(): FakeLink = ready().also {
        session.startStreaming()
        assertEquals(true, it.next<Message.PhoneRequest>().streaming)
        it.start()
        await("streaming") { status -> status.phase == Phase.Streaming && camera.sink != null }
    }

    private fun frame(key: Boolean) = Message.VideoFrame(0, key, Blob(byteArrayOf(1)))

    @Test
    fun `the computer can't switch the camera on by itself`() {
        val link = ready()
        link.start()
        assertEquals(ErrorCode.NeedsConfirmation, link.next<Message.Error>().code)
        await("asked") { it.startRequested && it.phase == Phase.Ready }
        assertTrue(camera.starts.isEmpty())

        session.startStreaming()
        assertEquals(true, link.next<Message.PhoneRequest>().streaming)
        link.start()
        await("streaming") { it.phase == Phase.Streaming && !it.startRequested }
        assertEquals(VideoMode(1280, 720, 30), camera.starts.single().mode)
    }

    @Test
    fun `stopping on either side ends the user's consent`() {
        val link = streaming()
        link.say(Message.StopStream)
        await("stopped by computer") { it.phase == Phase.Ready }
        assertNull(camera.sink)
        link.start()
        assertEquals(ErrorCode.NeedsConfirmation, link.next<Message.Error>().code)

        session.startStreaming()
        link.start()
        await("streaming") { it.phase == Phase.Streaming }
        session.stopStreaming()
        assertNull(camera.sink) // at once, without waiting for the computer
        assertEquals(Phase.Ready, session.status.value.phase)
        link.start()
        await("asked again") { it.startRequested }
    }

    @Test
    fun `a lost link reconnects and carries on streaming`() {
        val link = streaming()
        link.cut()
        await("reconnecting") { it.phase == Phase.Reconnecting }
        assertNull(camera.sink)
        val second = link().accept()
        assertEquals(true, second.next<Message.PhoneRequest>().streaming)
        second.start()
        await("streaming again") { it.phase == Phase.Streaming && camera.sink != null }
        assertNotNull(camera.sink)
        assertTrue(link.closed)
    }

    @Test
    fun `stop while reconnecting gives up`() {
        val link = streaming()
        dialError = IOException()
        link.cut()
        await("reconnecting") { it.phase == Phase.Reconnecting }
        session.stopStreaming()
        assertEquals(Phase.Idle, session.status.value.phase)
        Thread.sleep(100)
        assertEquals(Phase.Idle, session.status.value.phase)
    }

    @Test
    fun `retries are bounded and the reason is kept`() {
        dialError = IOException()
        session.connect(paired)
        assertEquals(Problem.Unreachable, await("failed") { it.phase == Phase.Failed }.problem)
        dialError = WrongComputerException()
        session.connect(paired)
        assertEquals(Problem.WrongComputer, await("failed again") { it.problem == Problem.WrongComputer }.problem)
        assertEquals(computerId, expectedByDialer)
    }

    @Test
    fun `refusals and goodbyes aren't retried`() {
        session.connect(paired)
        link().run {
            next<Message.Attach>()
            say(Message.AttachReply(AttachStatus.NotPaired, "Studio", Blob.EMPTY))
        }
        assertEquals(Problem.NotPaired, await("refused") { it.phase == Phase.Failed }.problem)

        ready().say(Message.Bye("quit"))
        assertEquals(Problem.DisconnectedByComputer, await("left") { it.phase == Phase.Failed }.problem)
        assertNull(links.poll(100, TimeUnit.MILLISECONDS))
    }

    private fun pairUntilCode(): Pair<FakeLink, String> {
        session.pair("Studio", address)
        link().run {
            assertFalse(next<Message.Attach>().pair)
            say(Message.AttachReply(AttachStatus.NotPaired, "Studio PC", Blob.EMPTY))
        }
        val link = link()
        assertEquals(computerId, expectedByDialer) // the code has to come from the same computer
        val attach = link.next<Message.Attach>()
        assertTrue(attach.pair)
        val nonce = ByteArray(32) { 9 }
        link.say(Message.AttachReply(AttachStatus.Pairing, "Studio PC", Blob(nonce)))
        val reveal = link.next<Message.PairReveal>()
        assertEquals(attach.commitment, Blob(Pairing.commitment(reveal.nonce.bytes)))
        return link to Pairing.code(computerId, phoneId, nonce, reveal.nonce.bytes)
    }

    @Test
    fun `pairing shows the code, waits for both users and remembers the computer`() {
        val (link, code) = pairUntilCode()
        assertEquals(code, await("code") { it.pairingCode != null }.pairingCode)
        session.confirmPairing(true)
        assertTrue(link.next<Message.PairConfirm>().matches)
        assertTrue(saved.isEmpty())
        link.say(Message.AttachReply(AttachStatus.Accepted, "Studio PC", Blob.EMPTY))
        link.say(Message.Hello(1, "Studio PC", "x"))
        await("ready") { it.phase == Phase.Ready }
        assertEquals(PairedComputer(computerId, "Studio PC", address), saved.single())
    }

    @Test
    fun `a computer that skips the user's comparison is not trusted`() {
        val (link, _) = pairUntilCode()
        await("code") { it.pairingCode != null }
        link.say(Message.AttachReply(AttachStatus.Accepted, "Studio PC", Blob.EMPTY))
        assertEquals(Problem.PairingDeclined, await("refused") { it.phase == Phase.Failed }.problem)
        assertTrue(saved.isEmpty())
    }

    @Test
    fun `a computer that lets phones in needs no code and is recognised afterwards`() {
        session.pair("Studio", ReceiverAddress.CABLE)
        val link = link()
        assertFalse(link.next<Message.Attach>().pair)
        link.say(Message.AttachReply(AttachStatus.Accepted, "Studio\nPC", Blob.EMPTY))
        link.say(Message.Hello(1, "Studio PC", "x"))
        val status = await("ready") { it.phase == Phase.Ready }
        assertNull(status.pairingCode)
        assertTrue(status.overCable)
        assertEquals("StudioPC", status.computerName)
        assertEquals(PairedComputer(computerId, "StudioPC", ReceiverAddress.CABLE), saved.single())
        assertTrue(camera.starts.isEmpty())

        link.cut()
        link().accept()
        assertEquals(computerId, expectedByDialer)
    }

    @Test
    fun `saying the codes differ ends pairing`() {
        val (link, _) = pairUntilCode()
        await("code") { it.pairingCode != null }
        session.confirmPairing(false)
        assertFalse(link.next<Message.PairConfirm>().matches)
        assertEquals(Phase.Idle, session.status.value.phase)
        assertTrue(saved.isEmpty())
    }

    @Test
    fun `dropped frames wait for a keyframe`() {
        val link = streaming()
        val sink = camera.sink!!
        sink.onFormat(Message.StreamFormat(1280, 720, 30, Blob.EMPTY, Blob.EMPTY))
        now = 1000
        sink.onFrame(frame(false)) // before any keyframe
        assertEquals(1, camera.keyframeRequests)
        sink.onFrame(frame(true))
        link.next<Message.StreamFormat>()
        assertTrue(link.next<Message.VideoFrame>().keyframe)

        link.full = true
        sink.onFrame(frame(false))
        link.full = false
        now = 2000
        sink.onFrame(frame(false))
        sink.onFrame(frame(true))
        assertTrue(link.next<Message.VideoFrame>().keyframe)
        assertEquals(2, camera.keyframeRequests) // not repeated within 300 ms

        link.queuedFrames = 2
        assertFalse(sink.ready)
        session.stopStreaming()
        sink.onFrame(frame(true)) // a late frame from the encoder
        link.next<Message.PhoneRequest>()
        assertNull(link.fromPhone.poll(50, TimeUnit.MILLISECONDS))
    }

    @Test
    fun `video pauses while the computer is behind`() {
        val link = streaming()
        val sink = camera.sink!!
        now = 1_000
        sink.onFrame(frame(key = true))
        val ping = link.next<Message.Ping>()
        now += 300
        sink.onFrame(frame(key = false))
        assertTrue(sink.ready)
        now += 200
        assertFalse(sink.ready)
        link.say(Message.Pong(ping.nonce + 1, 0)) // not the awaited one
        link.say(Message.Pong(ping.nonce, ping.sentMicros))
        await("caught up") { sink.ready }
        sink.onFrame(frame(key = false))
        assertTrue(link.next<Message.Ping>().nonce != ping.nonce)
    }

    @Test
    fun `heat and the computer's choices reconfigure capture`() {
        val link = streaming()
        link.say(Message.SetVideoMode(1920, 1080, 30, Orientation.Portrait, true))
        fun lastMode() = camera.starts.last().mode
        await("1080p") { lastMode().height == 1080 }
        session.onDeviceStatus(Message.DeviceStatus(50, false, ThermalLevel.Serious))
        assertEquals(720, lastMode().height)
        assertTrue(session.status.value.reducedByHeat)
        link.say(Message.SetCamera(CameraPosition.Front))
        await("front") { it.camera == CameraPosition.Front && camera.starts.last().camera == CameraPosition.Front }
        val starts = camera.starts.size
        link.say(Message.SetCamera(CameraPosition.Front)) // nothing new
        link.say(Message.Ping(5, 6))
        assertEquals(Message.Pong(5, 6), link.next<Message.Pong>())
        assertEquals(starts, camera.starts.size)
    }

    @Test
    fun `a camera failure stops the stream and tells both sides`() {
        val link = streaming()
        camera.sink!!.onFailure(ErrorCode.CameraUnavailable)
        val status = await("stopped") { it.phase == Phase.Ready }
        assertEquals(Problem.CameraUnavailable, status.problem)
        assertEquals(false, link.next<Message.PhoneRequest>().streaming)
        assertEquals(ErrorCode.CameraUnavailable, link.next<Message.Error>().code)
    }

    @Test
    fun `choices made on the phone reach the computer`() {
        session.setVideo(VideoChoice(1080, 30))
        val link = ready()
        assertEquals(VideoChoice(1080, 30), link.next<Message.PhoneRequest>().video)
        session.setCamera(CameraPosition.Front)
        assertEquals(CameraPosition.Front, link.next<Message.PhoneRequest>().camera)
        val zoom = ControlValue(CameraControlId.Zoom, false, 200)
        session.setControl(CameraPosition.Front, zoom)
        assertEquals(zoom, link.next<Message.SetControl>().setting)
        assertEquals(zoom, camera.controls.single())
        session.disconnect()
        link.next<Message.Bye>()
        assertEquals(Phase.Idle, session.status.value.phase)
    }
}
