/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.content.Context
import io.mockk.every
import io.mockk.mockk
import io.mockk.mockkObject
import io.mockk.unmockkAll
import io.mockk.verify
import org.junit.After
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/**
 * The resume window's transitions, which are where the continuity lives.
 *
 * The Wi-Fi lock is not exercised here - it needs a real WifiManager - so these drive the paths that
 * decide what the user sees. The timed expiry is not driven either: it is a 45 second delay, and a
 * test that waits it out is a test nobody runs.
 */
class AudioStreamSessionHostTest {
    private val context: Context = mockk(relaxed = true)
    private val deviceId = "device-under-test"
    private val peerName = "Desktop"

    @Before
    fun setup() {
        mockkObject(AudioStreamNotification)
        every { AudioStreamNotification.show(any(), any(), any(), any()) } returns Unit
        every { AudioStreamNotification.showResuming(any(), any(), any()) } returns Unit
        every { AudioStreamNotification.showEnded(any(), any(), any(), any()) } returns Unit
        every { AudioStreamNotification.hide(any(), any()) } returns Unit
    }

    @After
    fun tearDown() {
        // The host is a process singleton, so a test that leaves a window open poisons the next one.
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = false, linkLost = false)
        unmockkAll()
    }

    /**
     * The case the whole thing exists for, and the one the first version got wrong.
     *
     * A phone with its Wi-Fi switched off loses the media socket at once, while the control link
     * goes on believing the device is reachable for another minute. This is the signal, and it
     * arrives long before the plugin is torn down.
     */
    @Test
    fun aMediaFailureOpensTheResumeWindowWithoutWaitingForTheLink() {
        AudioStreamSessionHost.attach(deviceId, peerName)

        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "transport-failed")

        assertTrue(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 1) { AudioStreamNotification.showResuming(context, deviceId, peerName) }
        verify(exactly = 0) { AudioStreamNotification.hide(any(), any()) }
    }

    /**
     * The ordering regression, stated as the invariant that defeats it.
     *
     * `isResuming` has to be true the moment the teardown is reported, because the plugin's very
     * next moves are `stopTickerIfIdle()` - which releases the Wi-Fi lock unless it is - and
     * `publishSessions()` - which takes the notification down unless it is. On a real device both
     * ran first and the radio parked into the gap it was meant to cover.
     */
    @Test
    fun theWindowIsOpenBeforeThePluginGivesAnythingUp() {
        AudioStreamSessionHost.attach(deviceId, peerName)

        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "transport-failed")
        assertTrue(AudioStreamSessionHost.isResuming(deviceId))

        // Exactly what the plugin does next, in order.
        AudioStreamSessionHost.releaseWifiLockIfNotResuming(deviceId)
        AudioStreamSessionHost.showIdle(context, deviceId)

        assertTrue(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 0) { AudioStreamNotification.hide(any(), any()) }
    }

    /** One interruption, not two: the link noticing later must not restart the clock. */
    @Test
    fun aLaterLinkDropDoesNotReopenAnOpenWindow() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "transport-failed")

        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = true, linkLost = true)

        assertTrue(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 1) { AudioStreamNotification.showResuming(context, deviceId, peerName) }
    }

    /** The backstop: a link that went before anything was carried over it. */
    @Test
    fun aDroppedLinkWithAudioHoldsTheNotificationUp() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = true, linkLost = true)

        assertTrue(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 1) { AudioStreamNotification.showResuming(context, deviceId, peerName) }
        verify(exactly = 0) { AudioStreamNotification.hide(any(), any()) }
    }

    /** Disabled in settings, unpaired, app going away. Nothing to hold open. */
    @Test
    fun adeliberateUnloadClearsTheScreen() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = true, linkLost = false)

        assertFalse(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 1) { AudioStreamNotification.hide(context, deviceId) }
        verify(exactly = 0) { AudioStreamNotification.showResuming(any(), any(), any()) }
    }

    @Test
    fun anIdlePluginGoingAwayHoldsNothingOpen() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = false, linkLost = true)

        assertFalse(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 0) { AudioStreamNotification.showResuming(any(), any(), any()) }
    }

    /** The resume actually happening, which the user should never be told about. */
    @Test
    fun theLinkComingBackClosesTheWindowSilently() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = true, linkLost = true)
        assertTrue(AudioStreamSessionHost.isResuming(deviceId))

        AudioStreamSessionHost.attach(deviceId, peerName)

        assertFalse(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 0) { AudioStreamNotification.hide(any(), any()) }
        verify(exactly = 0) { AudioStreamNotification.showEnded(any(), any(), any(), any()) }
    }

    /**
     * The race the host exists to arbitrate: a plugin being torn down publishes "nothing playing" at
     * the same moment the window is holding the notification up.
     */
    @Test
    fun anIdleReportDoesNotClearAResumeWindow() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = true, linkLost = true)

        AudioStreamSessionHost.showIdle(context, deviceId)

        assertTrue(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 0) { AudioStreamNotification.hide(any(), any()) }
    }

    @Test
    fun anIdleReportWithNoWindowOpenClearsTheScreen() {
        AudioStreamSessionHost.attach(deviceId, peerName)

        AudioStreamSessionHost.showIdle(context, deviceId)

        verify(exactly = 1) { AudioStreamNotification.hide(context, deviceId) }
    }

    /** A terminal reason arriving over a live link ends it now; nothing is going to resume. */
    @Test
    fun aTerminalReasonIsPutInFrontOfTheUser() {
        AudioStreamSessionHost.attach(deviceId, peerName)

        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "no-audio-device")

        assertFalse(AudioStreamSessionHost.isResuming(deviceId))
        verify(exactly = 1) { AudioStreamNotification.showEnded(context, deviceId, peerName, "no-audio-device") }
    }

    /** They pressed the button. They know. */
    @Test
    fun stoppingItYourselfIsNotAnAnnouncement() {
        AudioStreamSessionHost.attach(deviceId, peerName)

        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "user-stopped")

        verify(exactly = 0) { AudioStreamNotification.showEnded(any(), any(), any(), any()) }
    }

    /** The desktop is inside its retry budget, so the user is told to wait, not that it failed. */
    @Test
    fun aRecoverableReasonDoesNotAnnounceAFailure() {
        AudioStreamSessionHost.attach(deviceId, peerName)

        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "transport-failed")

        verify(exactly = 0) { AudioStreamNotification.showEnded(any(), any(), any(), any()) }
        verify(exactly = 1) { AudioStreamNotification.showResuming(any(), any(), any()) }
    }

    /** A terminal reason closes a window an earlier media failure had opened. */
    @Test
    fun aTerminalReasonClosesAnOpenWindow() {
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "transport-failed")
        assertTrue(AudioStreamSessionHost.isResuming(deviceId))

        AudioStreamSessionHost.noteSessionEnded(context, deviceId, peerName, "user-stopped")

        assertFalse(AudioStreamSessionHost.isResuming(deviceId))
    }

    /** Two phones-worth of session can never be the same session. */
    @Test
    fun devicesDoNotShareAResumeWindow() {
        val other = "another-device"
        AudioStreamSessionHost.attach(deviceId, peerName)
        AudioStreamSessionHost.attach(other, "Other")

        AudioStreamSessionHost.detach(context, deviceId, peerName, hadLiveSessions = true, linkLost = true)

        assertTrue(AudioStreamSessionHost.isResuming(deviceId))
        assertFalse(AudioStreamSessionHost.isResuming(other))

        AudioStreamSessionHost.detach(context, other, "Other", hadLiveSessions = false, linkLost = false)
    }
}
