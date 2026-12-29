package com.birdscode.framebird

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.birdscode.framebird.net.PhoneIdentity
import java.security.Signature
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** Android's key store. Pairing depends on it always giving the same key. */
@RunWith(AndroidJUnit4::class)
class PhoneIdentityTest {
    @Test
    fun theKeyStaysTheSameAndCannotBeRead() {
        val identity = PhoneIdentity.load()
        assertEquals(identity.fingerprint, PhoneIdentity.load().fingerprint)
        assertNull(identity.key.encoded)
        assertEquals("EC", identity.certificate.publicKey.algorithm)
        identity.certificate.checkValidity()
    }

    @Test
    fun signsWhatTlsNeeds() {
        val identity = PhoneIdentity.load()
        val message = "handshake".toByteArray()
        for (digest in listOf("SHA256", "SHA384", "SHA512")) {
            val signature = Signature.getInstance("${digest}withECDSA").run {
                initSign(identity.key)
                update(message)
                sign()
            }
            assertTrue(
                Signature.getInstance("${digest}withECDSA").run {
                    initVerify(identity.certificate.publicKey)
                    update(message)
                    verify(signature)
                },
            )
        }
    }
}
