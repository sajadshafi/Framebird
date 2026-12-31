package com.birdscode.framebird.core

import com.birdscode.framebird.core.protocol.*
import com.birdscode.framebird.core.session.*
import com.birdscode.framebird.core.transport.DeviceIdentity
import com.birdscode.framebird.core.transport.ReceiverAddress
import java.io.File
import java.security.KeyStore
import java.security.PrivateKey
import java.security.cert.X509Certificate
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/**
 * The phone's code against the desktop's real receiver: Windows' TLS, the C++ pairing and
 * session. Runs when FRAMEBIRD_RECEIVER_PROBE names framebird-receiver-probe.exe.
 */
class ReceiverInteropTest {
    @get:Rule val folder = TemporaryFolder()

    private inner class Probe(vararg options: String) {
        private val process = ProcessBuilder(System.getProperty("framebird.probe"), "--loopback", "--port", "0", "--quiet", *options)
            .redirectErrorStream(true).start().also(processes::add)
        val lines = CopyOnWriteArrayList<String>()

        init {
            thread(isDaemon = true) { process.inputStream.bufferedReader().forEachLine(lines::add) }
        }

        fun await(prefix: String): String {
            val deadline = System.nanoTime() + 10_000_000_000
            while (System.nanoTime() < deadline) {
                lines.firstOrNull { it.startsWith(prefix) }?.let { return it }
                Thread.sleep(10)
            }
            error("no \"$prefix\" in $lines")
        }

        fun say(command: String) = process.outputStream.run { write("$command\n".toByteArray()); flush() }
        val address by lazy { ReceiverAddress("127.0.0.1", await("listening").substringAfter("port=").substringBefore(' ').toInt()) }
    }

    private object NoCamera : CaptureEngine {
        override val capabilities =
            listOf(CameraCapabilities(CameraPosition.Back, listOf(ModeCapability(1280, 720, 30)), emptyList()))
        @Volatile var sink: CaptureSink? = null
        override fun start(config: CaptureConfig, sink: CaptureSink) { this.sink = sink }
        override fun stop() { sink = null }
        override fun requestKeyframe() = Unit
        override fun setControl(camera: CameraPosition, value: ControlValue) = Unit
    }

    private val processes = mutableListOf<Process>()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val saved = CopyOnWriteArrayList<PairedComputer>()

    @Before
    fun requireProbe() = assumeTrue("FRAMEBIRD_RECEIVER_PROBE is not set", System.getProperty("framebird.probe") != null)

    @After
    fun tearDown() {
        scope.cancel()
        processes.forEach { it.destroy() }
    }

    private fun identity(name: String): DeviceIdentity {
        val file = File(folder.root, "$name.p12")
        val keytool = File(System.getProperty("java.home"), "bin/keytool").path
        val made = ProcessBuilder(
            keytool, "-genkeypair", "-alias", "k", "-keyalg", "EC", "-groupname", "secp256r1", "-dname", "CN=$name",
            "-validity", "30", "-storetype", "PKCS12", "-keystore", file.path, "-storepass", "test-only",
        ).inheritIO().start()
        assertTrue(made.waitFor(30, TimeUnit.SECONDS) && made.exitValue() == 0)
        val store = KeyStore.getInstance("PKCS12").apply { file.inputStream().use { load(it, "test-only".toCharArray()) } }
        return DeviceIdentity(store.getKey("k", "test-only".toCharArray()) as PrivateKey, store.getCertificate("k") as X509Certificate)
    }

    private fun session(identity: DeviceIdentity) = SenderSession(
        scope, TlsDialer(identity), NoCamera, PhoneDescription("Zoë’s phone", "JVM", "test"), onPaired = { saved += it },
        timing = SessionTiming(maxAttempts = 2),
    )

    private fun SenderSession.await(what: String, condition: (SessionStatus) -> Boolean): SessionStatus {
        val deadline = System.nanoTime() + 10_000_000_000
        while (System.nanoTime() < deadline) {
            status.value.let { if (condition(it)) return it }
            Thread.sleep(5)
        }
        error("never $what: ${status.value}")
    }

    private fun SenderSession.pairWith(probe: Probe) {
        pair("PC", probe.address)
        val code = await("code") { it.pairingCode != null }.pairingCode
        assertTrue(probe.await("pairing code=").contains("code=$code name=Zoë’s phone"))
        confirmPairing(true)
        await("ready") { it.phase == Phase.Ready }
    }

    @Test
    fun `pair, stream, lose the link and come back`() {
        val probe = Probe()
        val session = session(identity("phone"))
        session.pairWith(probe)
        assertEquals("Receiver probe", saved.single().name)
        assertEquals(probe.await("listening").substringAfter("fingerprint="), saved.single().fingerprint.hex)

        session.startStreaming()
        session.await("streaming") { it.phase == Phase.Streaming }
        probe.await("phone_request streaming=yes")
        probe.say("stop")
        session.await("stopped") { it.phase == Phase.Ready }
        probe.say("start")
        session.await("asked") { it.startRequested }
        probe.await("remote_error code=6")

        session.disconnect()
        session.connect(saved.single())
        session.await("ready again") { it.phase == Phase.Ready }
    }

    @Test
    fun `an open receiver lets a new phone straight in`() {
        val probe = Probe("--open")
        val session = session(identity("phone"))
        session.pair("PC", probe.address)
        val status = session.await("ready") { it.phase == Phase.Ready }
        assertEquals("Receiver probe", status.computerName)
        assertEquals(probe.await("listening").substringAfter("fingerprint="), saved.single().fingerprint.hex)
        assertTrue(probe.lines.none { it.startsWith("pairing") })
    }

    @Test
    fun `strangers and refused phones stay out`() {
        val probe = Probe("--pair", "no")
        val session = session(identity("stranger"))
        session.connect(PairedComputer(com.birdscode.framebird.core.pairing.Fingerprint.parse(
            probe.await("listening").substringAfter("fingerprint=").trim())!!, "PC", probe.address))
        assertEquals(Problem.NotPaired, session.await("refused") { it.phase == Phase.Failed }.problem)
        session.pair("PC", probe.address)
        assertEquals(Problem.PairingDeclined, session.await("declined") { it.problem == Problem.PairingDeclined }.problem)
    }

    @Test
    fun `another computer at the same address is noticed`() {
        val session = session(identity("phone"))
        val other = identity("impostor").fingerprint
        session.connect(PairedComputer(other, "PC", Probe().address))
        assertEquals(Problem.WrongComputer, session.await("failed") { it.phase == Phase.Failed }.problem)
    }
}
