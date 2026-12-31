package com.birdscode.framebird.core.transport

import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.protocol.Wire
import java.io.IOException
import java.net.InetSocketAddress
import java.net.Socket
import java.security.Principal
import java.security.PrivateKey
import java.security.cert.CertificateException
import java.security.cert.X509Certificate
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLEngine
import javax.net.ssl.SSLSocket
import javax.net.ssl.X509ExtendedKeyManager
import javax.net.ssl.X509TrustManager

data class ReceiverAddress(val host: String, val port: Int) {
    /** Through the USB cable: a port on the phone itself that leads to the computer. */
    val overCable: Boolean get() = host == CABLE.host

    companion object {
        val CABLE = ReceiverAddress("127.0.0.1", Wire.RECEIVER_PORT)
    }
}

/** This phone's self-signed certificate and its key. */
class DeviceIdentity(val key: PrivateKey, val certificate: X509Certificate) {
    val fingerprint: Fingerprint = Fingerprint.of(certificate)
}

/** The computer answering isn't the one this phone paired with. */
class WrongComputerException : IOException("the computer's identity changed")

/** An encrypted connection to a computer whose identity is [computer]. */
class SecureConnection(private val tls: SSLSocket, private val tcp: Socket, val computer: Fingerprint) {
    val input get() = tls.inputStream!!
    val output get() = tls.outputStream!!

    fun setReadTimeout(millis: Int) {
        tls.soTimeout = millis
    }

    /** Safe from any thread; unblocks reads and writes. The TCP socket goes first, as closing TLS can block. */
    fun close() {
        runCatching { tcp.close() }
        runCatching { tls.close() }
    }
}

/**
 * Opens TLS connections to receivers. There is no certificate authority on a home network:
 * a known computer must present exactly the certificate it had the first time. An unknown one
 * is accepted because the user chose it, and recognised by its certificate from then on.
 */
class TlsConnector(private val identity: DeviceIdentity) {

    /** Blocking. [expected] is null for a computer this phone doesn't know yet. */
    fun connect(address: ReceiverAddress, expected: Fingerprint?): SecureConnection {
        val tcp = Socket()
        try {
            tcp.tcpNoDelay = true
            // A small send buffer keeps a slow network from hiding seconds of video behind it.
            tcp.sendBufferSize = SEND_BUFFER
            tcp.connect(InetSocketAddress(address.host, address.port), CONNECT_TIMEOUT_MS)
            tcp.soTimeout = HANDSHAKE_TIMEOUT_MS

            val trust = PinnedTrust(expected)
            val context = SSLContext.getInstance("TLS")
            context.init(arrayOf(FixedKeyManager(identity)), arrayOf(trust), null)
            val tls = context.socketFactory.createSocket(tcp, address.host, address.port, true) as SSLSocket
            tls.useClientMode = true
            tls.enabledProtocols = tls.supportedProtocols.filter { it == "TLSv1.2" || it == "TLSv1.3" }.toTypedArray()
            try {
                tls.startHandshake()
            } catch (error: IOException) {
                throw if (trust.mismatch) WrongComputerException() else error
            }
            val certificate = tls.session.peerCertificates.first() as X509Certificate
            val computer = Fingerprint.of(certificate)
            if (expected != null && computer != expected) throw WrongComputerException()
            return SecureConnection(tls, tcp, computer)
        } catch (error: Throwable) {
            runCatching { tcp.close() }
            throw error
        }
    }

    private class PinnedTrust(private val expected: Fingerprint?) : X509TrustManager {
        var mismatch = false
            private set

        override fun checkServerTrusted(chain: Array<out X509Certificate>, authType: String) {
            val certificate = chain.firstOrNull() ?: throw CertificateException("no certificate")
            if (expected != null && Fingerprint.of(certificate) != expected) {
                mismatch = true
                throw CertificateException("not the paired computer")
            }
        }

        override fun checkClientTrusted(chain: Array<out X509Certificate>, authType: String): Unit =
            throw CertificateException("this phone accepts no connections")

        override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
    }

    private class FixedKeyManager(private val identity: DeviceIdentity) : X509ExtendedKeyManager() {
        override fun chooseClientAlias(types: Array<out String>?, issuers: Array<out Principal>?, socket: Socket?) = ALIAS
        override fun chooseEngineClientAlias(types: Array<out String>?, issuers: Array<out Principal>?, engine: SSLEngine?) = ALIAS
        override fun getClientAliases(type: String?, issuers: Array<out Principal>?) = arrayOf(ALIAS)
        override fun getCertificateChain(alias: String?) = arrayOf(identity.certificate)
        override fun getPrivateKey(alias: String?) = identity.key
        override fun chooseServerAlias(type: String?, issuers: Array<out Principal>?, socket: Socket?): String? = null
        override fun getServerAliases(type: String?, issuers: Array<out Principal>?): Array<String>? = null
    }

    private companion object {
        const val ALIAS = "framebird"
        const val CONNECT_TIMEOUT_MS = 4000
        const val HANDSHAKE_TIMEOUT_MS = 6000
        const val SEND_BUFFER = 128 * 1024
    }
}
