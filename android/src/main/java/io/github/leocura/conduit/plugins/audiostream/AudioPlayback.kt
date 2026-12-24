/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.util.Log
import io.github.leocura.conduit.helpers.ThreadHelper
import java.io.Closeable

/**
 * Owns the receive path from the jitter buffer to the speaker.
 *
 * The network thread only [offer]s encoded packets. A playback thread pulls them in sequence order,
 * decodes, conceals or recovers, and writes to the track - and the blocking write is what paces it,
 * so nothing here needs a timer.
 */
class AudioPlayback(
    sampleRate: Int,
    private val channels: Int,
    private val frameMs: Int,
    latencyProfile: String,
    fecEnabled: Boolean,
    private val onFailure: (String) -> Unit,
) : Closeable {
    private val decoder = OpusDecoder(sampleRate, channels)
    private val output = AudioOutput(sampleRate, channels, frameMs)
    private val buffer = JitterBuffer(frameMs, latencyProfile, fecEnabled)
    private val drift = DriftCompensator()

    private val pcm = ShortArray(MAX_FRAME_SAMPLES * channels)
    private val take = JitterBuffer.Take()
    private val frameSamples = sampleRate * frameMs / 1000
    private val sampleRateHz = sampleRate

    @Volatile
    private var running = false

    private var lastUnderruns = 0
    private var lastResyncCheckNs = 0L
    private var overSince = 0

    @Volatile
    var resyncs: Long = 0L
        private set

    val bufferMs: Double
        get() = buffer.depthMs

    /** Exposed because a target that has ratcheted up is invisible otherwise, and it gates resync. */
    val targetMs: Double
        get() = buffer.targetMs

    val concealedMs: Double
        get() = buffer.concealedFrames.toDouble() * frameMs

    /** The clock difference, which is what `stats` carries. Not the correction being applied. */
    val driftPpm: Double
        get() = drift.driftPpm

    val droppedLate: Long
        get() = buffer.droppedLate

    /** Volume the user asked for, kept across a mute so unmuting restores it. */
    @Volatile
    var volume: Float = 1f
        private set

    @Volatile
    var muted: Boolean = false
        private set

    fun setVolume(gain: Float) {
        volume = gain.coerceIn(0f, 1f)
        applyGain()
    }

    fun setMuted(mute: Boolean) {
        muted = mute
        applyGain()
    }

    private fun applyGain() {
        output.setVolume(if (muted) 0f else volume)
    }

    fun offer(sequence: Long, data: ByteArray, offset: Int, size: Int) {
        buffer.insert(sequence, data, offset, size)
    }

    fun start() {
        running = true
        ThreadHelper.execute { playbackLoop() }
    }

    override fun close() {
        running = false
        output.close()
        decoder.close()
    }

    private fun playbackLoop() {
        Log.i(LOG_TAG, "playback started, ${frameMs}ms frames, target ${buffer.targetMs}ms")
        while (running) {
            buffer.take(take)

            val samples = when (take.outcome) {
                JitterBuffer.Outcome.PACKET ->
                    decoder.decode(take.data, 0, take.size, pcm, MAX_FRAME_SAMPLES, false)

                // The FEC copy of the missing frame rides in the *next* packet, which stays in the
                // buffer to be decoded normally on the following pass.
                JitterBuffer.Outcome.FEC ->
                    decoder.decode(take.data, 0, take.size, pcm, frameSamples, true)

                // No data at all: the decoder invents a frame from its own state.
                JitterBuffer.Outcome.CONCEAL ->
                    decoder.decode(null, 0, 0, pcm, frameSamples, false)

                // Momentarily empty is not a stall. The buffer runs a couple of frames deep by
                // design, so it touches zero routinely between arrivals; treating that as a stall
                // wiped the drift window before it ever reached the minimum sample count and left
                // the correction pinned at 0 ppm forever. A real consumer stall is an AudioTrack
                // underrun, which updateDrift watches for.
                JitterBuffer.Outcome.STARVED -> {
                    Thread.sleep(frameMs.toLong() / 2 + 1)
                    continue
                }
            }

            if (samples < 0) {
                Log.w(LOG_TAG, "opus_decode failed: $samples")
                continue
            }
            if (!output.write(pcm, samples * channels)) {
                running = false
                onFailure("no-audio-device")
                return
            }

            updateDrift()
        }
    }

    private fun updateDrift() {
        val now = System.nanoTime()

        // A track that underran was not draining at the rate the fill implies, so the estimator is
        // told to forget rather than read the stall as a clock difference. Only the *measurement*
        // is skipped: an early return here also skipped the resync below, which disabled the buffer's
        // only safety valve on exactly the device that needed it. Seen at 310 ms of buffer against a
        // 20 ms target, sustained, with resyncs still reading 0.
        val underruns = output.underruns
        if (underruns != lastUnderruns) {
            lastUnderruns = underruns
            drift.stalled()
        } else {
            // Total audio held, jitter buffer plus what the track has not played yet.
            //
            // The jitter buffer alone is useless as a drift signal: it is quantised to whole frames,
            // so at a 20 ms target it only ever reads 10, 20 or 30 ms, and fitting a trend to a
            // three-valued signal produced spurious slopes of 200 ppm - the bound - from noise
            // alone. The track's queue is counted in samples, so the sum is continuous.
            val queuedMs = output.queuedFrames * 1000.0 / sampleRateHz
            drift.sample(buffer.depthMs + queuedMs, now)
        }

        // Drift is taken out in one step once it has accumulated past the tolerance, not resampled
        // away continuously: retiming was audible, and it forfeits the low latency track.
        //
        // The excess has to *stay* over the tolerance to count. A burst does not drain on its own -
        // consumption equals arrival in steady state, so a clump of packets raises the depth and it
        // stays raised, and a resync is the only thing that ever brings the latency back down. What
        // the confirmations buy is not waiting for it to drain but refusing to act on a spike that
        // the 2 s stats window has not even resolved yet: acting on the instantaneous depth fired a
        // resync after four minutes on a link measuring 20 ppm, where drift alone predicts one every
        // ninety, and every unnecessary one is an audible skip.
        if (now - lastResyncCheckNs >= RESYNC_INTERVAL_NS) {
            lastResyncCheckNs = now
            if (buffer.excessMs >= MAX_DRIFT_MS) {
                overSince++
            } else {
                overSince = 0
            }
            if (overSince >= RESYNC_CONFIRMATIONS) {
                overSince = 0
                val dropped = buffer.resync()
                if (dropped > 0) {
                    resyncs++
                    // The fill just stepped, and a step is not a slope. Left in the window it reads
                    // as hundreds of ppm of clock difference for the next thirty seconds, which is
                    // how clockDriftPpm came to sit pinned at the bound after every resync.
                    drift.stalled()
                    Log.i(LOG_TAG, "resync: dropped $dropped frames of accumulated drift")
                }
            }
        }
    }

    /** Retargets the buffer from the measured jitter. Called from the stats tick. */
    fun adapt(jitterMs: Double) {
        buffer.adapt(jitterMs, System.currentTimeMillis())
    }

    companion object {
        private const val LOG_TAG = "AudioStreamPlugin"

        /** 120 ms at 48 kHz, the longest frame Opus encodes. */
        private const val MAX_FRAME_SAMPLES = 5760

        private const val RESYNC_INTERVAL_NS = 1_000_000_000L

        /**
         * How far the buffer may creep from its target before the excess is dropped. At the ~23 ppm
         * measured between this desktop and this phone that is one skip roughly every 90 minutes.
         */
        private const val MAX_DRIFT_MS = 120

        /**
         * Consecutive one-second checks the excess must survive before it is treated as drift rather
         * than as a burst that will drain on its own.
         */
        private const val RESYNC_CONFIRMATIONS = 10
    }
}
