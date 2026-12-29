package com.birdscode.framebird.net

import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import com.birdscode.framebird.core.pairing.Fingerprint
import com.birdscode.framebird.core.session.Dialed
import com.birdscode.framebird.core.session.Dialer
import com.birdscode.framebird.core.session.TlsDialer
import com.birdscode.framebird.core.transport.DeviceIdentity
import com.birdscode.framebird.core.transport.ReceiverAddress
import java.math.BigInteger
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.PrivateKey
import java.security.cert.X509Certificate
import java.security.spec.ECGenParameterSpec
import java.util.Date
import javax.security.auth.x500.X500Principal

/** This phone's key and certificate. The key is made in, and never leaves, Android's key store. */
object PhoneIdentity {
    private const val STORE = "AndroidKeyStore"
    private const val ALIAS = "framebird-identity"
    private const val DAY = 24L * 3600 * 1000
    private const val VALID_DAYS = 50L * 365 // recognised by fingerprint, so expiry would only break pairings

    fun load(): DeviceIdentity {
        val store = KeyStore.getInstance(STORE).apply { load(null) }
        if (!store.containsAlias(ALIAS)) create()
        return DeviceIdentity(store.getKey(ALIAS, null) as PrivateKey, store.getCertificate(ALIAS) as X509Certificate)
    }

    private fun create() {
        val now = System.currentTimeMillis()
        val spec = KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_SIGN)
            .setAlgorithmParameterSpec(ECGenParameterSpec("secp256r1"))
            // TLS hashes the handshake itself and asks for a raw signature.
            .setDigests(
                KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256, KeyProperties.DIGEST_SHA384, KeyProperties.DIGEST_SHA512,
            )
            .setCertificateSubject(X500Principal("CN=Framebird phone"))
            .setCertificateSerialNumber(BigInteger.ONE)
            .setCertificateNotBefore(Date(now - DAY))
            .setCertificateNotAfter(Date(now + VALID_DAYS * DAY))
            .build()
        KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, STORE).run {
            initialize(spec)
            generateKeyPair()
        }
    }
}

/** Loads the identity when it's first needed, which is off the main thread. */
class KeystoreDialer : Dialer {
    private val dialer by lazy { TlsDialer(PhoneIdentity.load()) }
    override val phone: Fingerprint get() = dialer.phone
    override fun dial(address: ReceiverAddress, expected: Fingerprint?): Dialed = dialer.dial(address, expected)
}
