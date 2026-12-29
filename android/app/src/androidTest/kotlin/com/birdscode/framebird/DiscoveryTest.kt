package com.birdscode.framebird

import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.birdscode.framebird.core.discovery.ReceiverRecord
import com.birdscode.framebird.net.ReceiverBrowser
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** Android's own DNS-SD against a service this phone advertises as a computer would. */
@RunWith(AndroidJUnit4::class)
class DiscoveryTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val nsd = instrumentation.targetContext.getSystemService(NsdManager::class.java)

    // Its own type, so real computers nearby don't take part.
    private val type = "_fbtest${UUID.randomUUID().toString().take(6)}._tcp"
    private lateinit var browser: ReceiverBrowser

    private inner class Advertised(name: String, attributes: Map<String, String>) : NsdManager.RegistrationListener {
        private val registered = CountDownLatch(1)

        init {
            val info = NsdServiceInfo().apply {
                serviceName = name
                serviceType = type
                port = 47391
                attributes.forEach(::setAttribute)
            }
            nsd.registerService(info, NsdManager.PROTOCOL_DNS_SD, this)
            assertTrue("not advertised", registered.await(10, TimeUnit.SECONDS))
        }

        fun end() = nsd.unregisterService(this)
        override fun onServiceRegistered(info: NsdServiceInfo) = registered.countDown()
        override fun onRegistrationFailed(info: NsdServiceInfo, error: Int) = Unit
        override fun onServiceUnregistered(info: NsdServiceInfo) = Unit
        override fun onUnregistrationFailed(info: NsdServiceInfo, error: Int) = Unit
    }

    private fun onMain(block: () -> Unit) = instrumentation.runOnMainSync(block)

    private fun found(condition: (List<ReceiverRecord>) -> Boolean) = runBlocking {
        withTimeout(20_000) { browser.found.first(condition) }
    }

    @After
    fun tearDown() = onMain { browser.stop() }

    @Test
    fun findsAComputerAndNoticesItLeaving() {
        val id = "0123456789abcdef0123456789abcdef"
        val computer = Advertised("Studio PC", mapOf("txtvers" to "1", "pv" to "1", "id" to id, "os" to "windows"))
        val stranger = Advertised("Not Framebird", mapOf("txtvers" to "1"))
        onMain {
            browser = ReceiverBrowser(instrumentation.targetContext, {}, type)
            browser.start()
        }
        val record = found { it.isNotEmpty() }.single()
        assertEquals("Studio PC", record.name)
        assertEquals(id, record.advertisedId)
        assertEquals(47391, record.address.port)
        assertTrue(record.compatible)

        computer.end()
        found { it.isEmpty() }
        stranger.end()
    }

    @Test
    fun stoppingClearsTheListAndCanStartAgain() {
        val computer = Advertised("Laptop", mapOf("txtvers" to "1", "pv" to "2", "id" to "ab".repeat(16)))
        onMain {
            browser = ReceiverBrowser(instrumentation.targetContext, {}, type)
            browser.start()
            browser.stop() // before Android even reported the start
            browser.start()
        }
        assertEquals(false, found { it.isNotEmpty() }.single().compatible) // another protocol version
        onMain { browser.stop() }
        assertTrue(browser.found.value.isEmpty())
        computer.end()
    }
}
