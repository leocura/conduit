/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

/**
 * An immutable snapshot of one session, for anything outside the audio path to read.
 *
 * The plugin's own [AudioStreamPlugin.Session] holds live objects on threads the UI must not touch.
 * This is what crosses that line: rebuilt on every stats tick, safe to hold, safe to compare.
 */
data class SessionState(
    val id: String,
    val direction: String,
    val codec: String,
    val sampleRate: Int,
    val channels: Int,
    val frameMs: Int,
    val transport: String,
    val latencyProfile: String,
    /** False for a session negotiated with `port: 0`, which is complete but carries nothing. */
    val mediaReady: Boolean,
    val startedAtMs: Long,
    val packetsReceived: Long,
    val packetsLost: Long,
    val packetsLate: Long,
    val jitterMs: Double,
    val bufferMs: Double,
    val targetMs: Double,
    val concealedMs: Double,
    val driftPpm: Double,
    val resyncs: Long,
    val volume: Float,
    val muted: Boolean,
) {
    /** Of everything that should have arrived, the share that did not. */
    val lossRatio: Double
        get() {
            val expected = packetsReceived + packetsLost
            return if (expected > 0) packetsLost.toDouble() / expected else 0.0
        }

    /**
     * How the link is doing, in terms of what a listener would actually notice.
     *
     * The thresholds come from the loss sweep in `docs/MEASUREMENTS.md`: nothing is heard as a
     * dropout up to 15% loss, and the bitrate starts backing off around 5%. So loss alone is a poor
     * alarm - it is the resync that is audible, because it steps the buffer and skips what was in
     * it. A stream losing 4% silently is [Quality.GOOD] and saying otherwise trains the user to
     * ignore this.
     */
    val quality: Quality
        get() = when {
            !mediaReady -> Quality.IDLE
            packetsReceived == 0L -> Quality.CONNECTING
            lossRatio > 0.15 -> Quality.POOR
            lossRatio > 0.05 -> Quality.FAIR
            else -> Quality.GOOD
        }

    enum class Quality { IDLE, CONNECTING, GOOD, FAIR, POOR }
}
