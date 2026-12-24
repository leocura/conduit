/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import kotlin.math.ceil
import kotlin.math.max
import kotlin.math.min

/**
 * Holds **encoded** packets, indexed by sequence number, and hands them to the decoder in order.
 *
 * Buffering decoded PCM instead would make reordering impossible: an Opus decoder carries state
 * between frames, so a packet that arrives late can only be reinserted before it is decoded. Slots
 * are preallocated at session start and nothing here allocates while it runs.
 *
 * The network thread calls [insert] and the playback thread calls [take]; both synchronize on this
 * object. That is a lock, but not one the realtime rules forbid - the playback thread is an ordinary
 * thread paced by a blocking `AudioTrack` write, not an audio callback with a deadline. If playback
 * ever moves to an AAudio callback, this handoff has to become lock-free.
 */
class JitterBuffer(private val frameMs: Int, latencyProfile: String, private val fecEnabled: Boolean) {
    enum class Outcome {
        /** A real packet, in order. */
        PACKET,

        /** The packet is missing but the next one carries an FEC copy of it. */
        FEC,

        /** Missing with no way to recover it; the decoder is asked to conceal. */
        CONCEAL,

        /** Nothing to play. Either priming, or the sender has stopped. */
        STARVED,
    }

    /** Filled in by [take] so that pulling a packet allocates nothing. */
    class Take {
        var outcome: Outcome = Outcome.STARVED
        var data: ByteArray? = null
        var size: Int = 0
    }

    private val payloads = Array(CAPACITY) { ByteArray(MAX_PAYLOAD) }
    private val sizes = IntArray(CAPACITY)
    private val slotSeq = LongArray(CAPACITY) { -1L }

    private var nextSeq = -1L
    private var count = 0
    private var primed = false

    /** Frames the buffer tries to hold. Grows the moment jitter asks, shrinks a frame at a time. */
    private var targetFrames = max(1, ceil(profileTargetMs(latencyProfile).toDouble() / frameMs).toInt())
    private val maxFrames = min(CAPACITY - 1, ceil(MAX_TARGET_MS.toDouble() / frameMs).toInt())
    private var calmSince = 0L

    @Volatile
    var concealedFrames: Long = 0L
        private set

    @Volatile
    var droppedLate: Long = 0L
        private set

    /** Current depth in milliseconds, which is what the drift estimator watches. */
    @get:Synchronized
    val depthMs: Double
        get() = count.toDouble() * frameMs

    @get:Synchronized
    val targetMs: Double
        get() = targetFrames.toDouble() * frameMs

    @Synchronized
    fun insert(sequence: Long, source: ByteArray, offset: Int, size: Int) {
        if (size > MAX_PAYLOAD) {
            return
        }
        if (nextSeq < 0) {
            nextSeq = sequence
        }

        val delta = sequence - nextSeq
        if (delta < 0) {
            // Already played past it. Counted, not concealed: the gap was covered at the time.
            droppedLate++
            return
        }
        if (delta >= CAPACITY) {
            // The sender jumped further than we can hold, so there is nothing useful to keep.
            reset(sequence)
        }

        val slot = (sequence % CAPACITY).toInt()
        if (slotSeq[slot] == sequence) {
            return
        }
        System.arraycopy(source, offset, payloads[slot], 0, size)
        sizes[slot] = size
        slotSeq[slot] = sequence
        count++

        if (!primed && count >= targetFrames) {
            primed = true
        }
    }

    @Synchronized
    fun take(into: Take) {
        into.data = null
        into.size = 0

        if (nextSeq < 0 || count == 0 || !primed) {
            // Refusing to start until primed is what stops the buffer living at zero and concealing
            // every other frame. An underrun un-primes it so it refills rather than limping.
            if (count == 0) {
                primed = false
            }
            into.outcome = Outcome.STARVED
            return
        }

        val slot = (nextSeq % CAPACITY).toInt()
        if (slotSeq[slot] == nextSeq) {
            into.outcome = Outcome.PACKET
            into.data = payloads[slot]
            into.size = sizes[slot]
            slotSeq[slot] = -1L
            count--
            nextSeq++
            return
        }

        // Missing. Recover it from the next packet's FEC copy if there is one, which is the whole
        // reason this client carries libopus instead of using MediaCodec.
        val nextSlot = ((nextSeq + 1) % CAPACITY).toInt()
        if (fecEnabled && slotSeq[nextSlot] == nextSeq + 1) {
            into.outcome = Outcome.FEC
            into.data = payloads[nextSlot]
            into.size = sizes[nextSlot]
            concealedFrames++
            nextSeq++
            return
        }

        into.outcome = Outcome.CONCEAL
        concealedFrames++
        nextSeq++
    }

    /**
     * Grows the target immediately when the jitter estimate asks and gives a frame back only after
     * five calm seconds. Symmetric adaptation spends its life oscillating.
     */
    @Synchronized
    fun adapt(jitterMs: Double, nowMs: Long) {
        val wanted = max(1, ceil(jitterMs * JITTER_HEADROOM / frameMs).toInt()).coerceAtMost(maxFrames)
        if (wanted > targetFrames) {
            targetFrames = wanted
            calmSince = nowMs
            return
        }
        if (wanted < targetFrames) {
            if (calmSince == 0L) {
                calmSince = nowMs
            } else if (nowMs - calmSince >= SHRINK_INTERVAL_MS) {
                targetFrames--
                calmSince = nowMs
            }
        } else {
            calmSince = nowMs
        }
    }

    /**
     * Drops whatever the buffer holds beyond its target, in one step, and reports how many frames
     * went. This is how drift is taken out: the clocks differ by tens of ppm, the buffer creeps, and
     * once the creep passes [maxDriftMs] the excess is discarded rather than resampled away.
     *
     * The alternative was retiming the track continuously, which sounded bad enough to reject on
     * listening - and which also costs the low latency path, because a fast track will not retime.
     * At the measured drift this fires on the order of once every hour and a half.
     */
    /**
     * How far the buffer is holding beyond its target. Drift shows up here as a slow creep; a
     * network burst shows up as a spike that drains again on its own, so the caller must see this
     * stay high before acting on it.
     */
    @get:Synchronized
    val excessMs: Double
        get() = ((count - targetFrames) * frameMs).toDouble()

    @Synchronized
    fun resync(): Int {
        var dropped = 0
        while (count > targetFrames) {
            val slot = (nextSeq % CAPACITY).toInt()
            if (slotSeq[slot] == nextSeq) {
                slotSeq[slot] = -1L
                count--
                dropped++
            }
            nextSeq++
        }
        return dropped
    }

    private fun reset(sequence: Long) {
        slotSeq.fill(-1L)
        count = 0
        primed = false
        nextSeq = sequence
    }

    companion object {
        /** Enough for 2.5 s at 10 ms frames, and a power of two so the index is a mask in spirit. */
        private const val CAPACITY = 256
        private const val MAX_PAYLOAD = 1500

        private const val MAX_TARGET_MS = 400
        private const val SHRINK_INTERVAL_MS = 5000L

        /** RFC 3550 jitter is a mean deviation, so a target of one of them would be under water. */
        private const val JITTER_HEADROOM = 3.0

        fun profileTargetMs(latencyProfile: String): Int = when (latencyProfile) {
            "balanced" -> 60
            "stable" -> 200
            else -> 20
        }
    }
}
