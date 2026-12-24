/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The reason vocabulary, from the phone's side.
 *
 * These assertions are deliberately literal rather than derived. The same set is decided again in
 * `desktop/plugins/audiostream/sessionintent.h`, and the two halves disagreeing is the failure that
 * has no symptom on either end alone: the phone clears the screen while the desktop is still
 * re-offering, or holds it open for a stream nobody is going to send.
 */
class ResumePolicyTest {

    @Test
    fun terminalReasonsAreExactlyTheAgreedSet() {
        val terminal = listOf("user-stopped", "no-audio-device", "denied", "unsupported-codec")
        for (reason in terminal) {
            assertTrue(reason, ResumePolicy.isTerminal(reason))
            assertFalse(reason, ResumePolicy.isRecoverable(reason))
        }
    }

    @Test
    fun linkShapedReasonsAreRecoverable() {
        val recoverable = listOf("transport-failed", "error", "busy", "no-transport")
        for (reason in recoverable) {
            assertTrue(reason, ResumePolicy.isRecoverable(reason))
            assertFalse(reason, ResumePolicy.isTerminal(reason))
        }
    }

    /**
     * The one that is easy to get backwards. It names the path the resume window exists to survive,
     * and it barely arrives anyway: the packet carrying it travels over the link that is going away.
     */
    @Test
    fun deviceDisconnectedIsRecoverable() {
        assertTrue(ResumePolicy.isRecoverable("device-disconnected"))
        assertFalse(ResumePolicy.isTerminal("device-disconnected"))
    }

    /** An inferred teardown has no reason at all, and inferred teardowns are the recoverable ones. */
    @Test
    fun anAbsentReasonIsRecoverable() {
        assertTrue(ResumePolicy.isRecoverable(null))
        assertFalse(ResumePolicy.isTerminal(null))
    }

    @Test
    fun anUnknownReasonIsRecoverable() {
        assertTrue(ResumePolicy.isRecoverable("something-a-newer-peer-invented"))
    }

    /**
     * The window has to outlast the desktop's retry budget - four attempts across about eighteen
     * seconds - plus the time the control link takes to notice and reconnect. Expiring first takes
     * the notification away while the other end is still trying.
     */
    @Test
    fun theGraceWindowOutlastsTheDesktopRetryBudget() {
        val desktopBudgetMs = 1000L + 2000L + 5000L + 10000L
        assertTrue(ResumePolicy.GRACE_MS > desktopBudgetMs)
        // And is not so long that a phone holds its radio awake all afternoon for a dead desktop.
        assertTrue(ResumePolicy.GRACE_MS <= 120_000L)
        assertEquals(45_000L, ResumePolicy.GRACE_MS)
    }
}
