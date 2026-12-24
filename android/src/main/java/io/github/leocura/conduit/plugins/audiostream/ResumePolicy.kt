/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

/**
 * Which teardowns are worth holding the screen and the radio open for.
 *
 * **This must agree with the desktop's `sessionintent.h`.** The desktop decides from the same set
 * whether to re-offer after the link returns; if the two ends disagree, one waits for a stream the
 * other has already given up on, or gives up while the other is still trying. The set is duplicated
 * rather than sent on the wire because it is a property of the reason vocabulary in
 * `docs/PROTOCOL.md`, which both ends already implement independently.
 */
internal object ResumePolicy {

    /**
     * How long the phone keeps the notification and the Wi-Fi lock after the link goes, waiting for
     * the desktop to re-offer.
     *
     * Sized against the desktop's retry budget, which is four attempts across about eighteen
     * seconds, plus the time the control link itself takes to notice and reconnect. Expiring first
     * would take the notification away while the other end is still trying, which is the failure
     * this window exists to prevent.
     */
    const val GRACE_MS: Long = 45_000L

    /**
     * Reasons that mean the stream is not coming back on its own.
     *
     * `device-disconnected` is deliberately absent: it names the path this whole mechanism exists to
     * survive. It also barely arrives, since the packet carrying it travels over the link that is
     * going away.
     */
    private val TERMINAL = setOf("user-stopped", "no-audio-device", "denied", "unsupported-codec")

    fun isTerminal(reason: String?): Boolean = reason != null && reason in TERMINAL

    /** A teardown worth waiting out rather than clearing away. */
    fun isRecoverable(reason: String?): Boolean = !isTerminal(reason)
}
