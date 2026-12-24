/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.helpers

import android.content.Context
import android.preference.PreferenceManager
import io.mockk.every
import io.mockk.mockk
import io.mockk.mockkStatic
import io.mockk.unmockkAll
import org.bouncycastle.asn1.x500.X500NameBuilder
import org.bouncycastle.asn1.x500.style.BCStyle
import org.bouncycastle.cert.jcajce.JcaX509v3CertificateBuilder
import org.bouncycastle.operator.jcajce.JcaContentSignerBuilder
import org.junit.After
import org.junit.Assert.assertNotSame
import org.junit.Assert.assertThrows
import org.junit.Assert.assertSame
import org.junit.Before
import org.junit.Test
import io.github.leocura.conduit.MockSharedPreference
import io.github.leocura.conduit.helpers.security.SslHelper
import java.math.BigInteger
import java.security.KeyPairGenerator
import java.security.SecureRandom
import java.time.LocalDate
import java.time.ZoneId
import java.util.Base64
import java.util.Date
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import javax.net.ssl.SSLContext

/**
 * A1. The context was rebuilt for every payload sent; these pin the cache that stopped that, and
 * above all the one way it can do harm - handing a paired device the context that trusts anything.
 */
class SslContextCacheTest {
    private val context: Context = mockk()
    private val deviceId = "testDevice"
    private val otherDeviceId = "otherDevice"

    @Before
    fun setup() {
        val keyPair = KeyPairGenerator.getInstance("RSA").apply { initialize(2048) }.generateKeyPair()

        val name = X500NameBuilder(BCStyle.INSTANCE).addRDN(BCStyle.CN, "test").build()
        val today = LocalDate.now()
        val builder = JcaX509v3CertificateBuilder(
            name,
            BigInteger.ONE,
            Date.from(today.minusYears(1).atStartOfDay(ZoneId.systemDefault()).toInstant()),
            Date.from(today.plusYears(1).atStartOfDay(ZoneId.systemDefault()).toInstant()),
            name,
            keyPair.public,
        )
        val signed = builder.build(JcaContentSignerBuilder("SHA256withRSA").build(keyPair.private))
        SslHelper.certificate = SslHelper.parseCertificate(signed.encoded)

        mockkStatic(android.util.Base64::class)
        every { android.util.Base64.decode(any<String>(), any()) } answers {
            Base64.getMimeDecoder().decode(firstArg<String>())
        }

        // Drive the real RsaHelper rather than mocking it, so the cached context is built from the
        // same key material production would hand it.
        val defaultPreferences = MockSharedPreference()
        defaultPreferences.edit()
            .putString("privateKey", Base64.getMimeEncoder().encodeToString(keyPair.private.encoded))
            .putString("keyAlgorithm", "RSA")
            .apply()
        mockkStatic(PreferenceManager::class)
        every { PreferenceManager.getDefaultSharedPreferences(any()) } returns defaultPreferences

        // Both device ids read the peer certificate out of their own preferences.
        val peerCertificate = Base64.getMimeEncoder().encodeToString(signed.encoded)
        for (id in listOf(deviceId, otherDeviceId)) {
            val preferences = MockSharedPreference()
            preferences.edit().putString("certificate", peerCertificate).apply()
            every { context.getSharedPreferences(id, Context.MODE_PRIVATE) } returns preferences
        }

        SslHelper.invalidateSslContexts()
    }

    @After
    fun tearDown() {
        SslHelper.invalidateSslContexts()
        unmockkAll()
    }

    private fun contextFor(id: String, trusted: Boolean): SSLContext = SslHelper.getSslContextForDevice(context, id, trusted)

    @Test
    fun sameKeyReturnsTheSameInstance() {
        val first = contextFor(deviceId, true)
        repeat(20) {
            assertSame(first, contextFor(deviceId, true))
        }
    }

    /**
     * The one that matters. A cache keyed on device id alone would return the `trustAllCerts`
     * context to a device that has since been paired, removing pinning with nothing to show for it.
     */
    @Test
    fun trustStateIsPartOfTheKey() {
        val untrusted = contextFor(deviceId, false)
        val trusted = contextFor(deviceId, true)
        assertNotSame(untrusted, trusted)
        assertSame(untrusted, contextFor(deviceId, false))
        assertSame(trusted, contextFor(deviceId, true))
    }

    @Test
    fun devicesDoNotShareAContext() {
        assertNotSame(contextFor(deviceId, true), contextFor(otherDeviceId, true))
    }

    @Test
    fun pairingEvictsThatDeviceOnly() {
        val stale = contextFor(deviceId, false)
        val untouched = contextFor(otherDeviceId, false)

        SslHelper.invalidateSslContexts(deviceId)

        assertNotSame(stale, contextFor(deviceId, false))
        assertSame(untouched, contextFor(otherDeviceId, false))
    }

    /**
     * The dangerous direction, driven through the real pairing site: a context built while the
     * device was untrusted must not survive into the paired state.
     */
    @Test
    fun pairingThroughTrustedDevicesEvicts() {
        every { context.getSharedPreferences("trusted_devices", Context.MODE_PRIVATE) } returns MockSharedPreference()

        val beforePairing = contextFor(deviceId, false)
        TrustedDevices.addTrustedDevice(context, deviceId)
        assertNotSame(beforePairing, contextFor(deviceId, false))
    }

    /** Unpairing clears the device's stored certificate, so the trusted context must not outlive it. */
    @Test
    fun unpairingThroughTrustedDevicesEvicts() {
        every { context.getSharedPreferences("trusted_devices", Context.MODE_PRIVATE) } returns MockSharedPreference()

        contextFor(deviceId, true)
        TrustedDevices.removeTrustedDevice(context, deviceId)

        // A cache that survived would hand back a context pinned to a certificate that is gone.
        assertThrows(Exception::class.java) { contextFor(deviceId, true) }
    }

    @Test
    fun regeneratingOurCertificateEvictsEverything() {
        val one = contextFor(deviceId, true)
        val two = contextFor(otherDeviceId, false)

        SslHelper.invalidateSslContexts()

        assertNotSame(one, contextFor(deviceId, true))
        assertNotSame(two, contextFor(otherDeviceId, false))
    }

    /** Under a companion surface the payloads are frequent and concurrent; one construction, not eight. */
    @Test
    fun concurrentCallersShareOneConstruction() {
        val threads = 8
        val pool = Executors.newFixedThreadPool(threads)
        try {
            val results = pool.invokeAll(List(threads) { Callable { contextFor(deviceId, true) } }, 30, TimeUnit.SECONDS)
                .map { it.get() }
            val first = results.first()
            results.forEach { assertSame(first, it) }
        } finally {
            pool.shutdownNow()
        }
    }

    companion object {
        init {
            // Deterministic and cheap; the keystore work is what is being measured, not entropy.
            SecureRandom.getInstance("SHA1PRNG")
        }
    }
}
