/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

/**
 * RFC 3550 `update_seq`, kept apart from the socket so it can be traced against the RFC without a
 * device on the other end.
 *
 * The counts this produces are not diagnostics. PROTOCOL.md makes loss over the last report drive
 * FEC and bitrate on the desktop, so a wrap misread as a gap throttles a link that is healthy.
 */
class RtpSequenceTracker {
    enum class Result {
        /** Source has not yet proven itself sequential; nothing is counted for it. */
        PROBATION,

        /** Too far ahead to be reordering and not yet a confirmed restart. Discarded. */
        INVALID,

        /** Already delivered. Counted as a duplicate, never as a reception. */
        DUPLICATE,

        /** In order or reordered within the window. */
        ACCEPTED,
    }

    var packetsReceived = 0L
        private set

    var packetsDuplicate = 0L
        private set

    /** Reordered but still useful: arrived behind the highest sequence seen. */
    var packetsLate = 0L
        private set

    var cycles = 0L
        private set

    var maxSequence = 0
        private set

    var baseSequence = 0
        private set

    private var probation = MIN_SEQUENTIAL
    private var badSequence = BAD_SEQUENCE_NONE
    private var started = false

    /**
     * The extended sequence number of the packet [update] just accepted. Only meaningful straight
     * after an [Result.ACCEPTED] or [Result.DUPLICATE].
     */
    var lastExtendedSequence = 0L
        private set

    /** Recently delivered extended sequence numbers, so a retransmission is not a second reception. */
    private val seen = LongArray(SEEN_WINDOW) { NOT_SEEN }

    /**
     * Total the sender should have produced between the first packet counted and the highest seen.
     * Loss is this minus [packetsReceived], which is why a reordered packet must not be missing from
     * both sides of that subtraction.
     */
    fun expectedPackets(): Long = if (!started || probation > 0) 0L else cycles + maxSequence - baseSequence + 1

    /** A new SSRC is a new stream, so the whole accounting restarts rather than reporting a gap. */
    fun reset() {
        packetsReceived = 0
        packetsDuplicate = 0
        packetsLate = 0
        cycles = 0
        maxSequence = 0
        baseSequence = 0
        probation = MIN_SEQUENTIAL
        badSequence = BAD_SEQUENCE_NONE
        started = false
        lastExtendedSequence = 0
        seen.fill(NOT_SEEN)
    }

    fun update(sequence: Int): Result {
        val seq = sequence and 0xffff

        if (!started) {
            // First packet of a source only starts probation; RFC 3550 wants MIN_SEQUENTIAL in a row
            // before a source is believed, so a stray packet cannot set the base of the accounting.
            initSequence(seq)
            maxSequence = seq
            probation = MIN_SEQUENTIAL - 1
            started = true
            return Result.PROBATION
        }

        if (probation > 0) {
            if (seq == (maxSequence + 1) and 0xffff) {
                probation--
                maxSequence = seq
                if (probation == 0) {
                    initSequence(seq)
                    return accept(seq)
                }
            } else {
                probation = MIN_SEQUENTIAL - 1
                maxSequence = seq
            }
            return Result.PROBATION
        }

        val udelta = (seq - maxSequence) and 0xffff

        if (udelta < MAX_DROPOUT) {
            // In order, or a small forward gap. Below maxSequence means the 16 bit counter wrapped.
            if (seq < maxSequence) {
                cycles += SEQUENCE_MOD
            }
            maxSequence = seq
        } else if (udelta <= SEQUENCE_SPAN - MAX_MISORDER) {
            // Too far ahead to be reordering. One such packet is noise; two in a row that agree are
            // a sender that restarted, and only then is the accounting rebased on it.
            if (seq == badSequence) {
                initSequence(seq)
                maxSequence = seq
            } else {
                badSequence = (seq + 1) and 0xffff
                return Result.INVALID
            }
        } else {
            // Behind maxSequence but inside MAX_MISORDER: reordering or a duplicate. maxSequence and
            // cycles stay put, which is exactly what keeps a late packet from bumping the expected
            // count it is meant to fill in.
            packetsLate++
        }

        return accept(seq)
    }

    private fun accept(seq: Int): Result {
        // Signed against maxSequence, so a straggler from before a wrap extends into the previous
        // cycle instead of the current one.
        val delta = udeltaSigned(seq)
        val extended = cycles + maxSequence + delta
        lastExtendedSequence = extended

        val slot = (extended % SEEN_WINDOW).toInt().let { if (it < 0) it + SEEN_WINDOW else it }
        if (seen[slot] == extended) {
            packetsDuplicate++
            if (delta < 0) {
                // It was counted late on the way in, but a duplicate is not a reordered reception.
                packetsLate--
            }
            return Result.DUPLICATE
        }
        seen[slot] = extended

        packetsReceived++
        return Result.ACCEPTED
    }

    private fun udeltaSigned(seq: Int): Int {
        val udelta = (seq - maxSequence) and 0xffff
        return if (udelta > SEQUENCE_HALF) udelta - SEQUENCE_SPAN else udelta
    }

    private fun initSequence(seq: Int) {
        baseSequence = seq
        maxSequence = seq
        cycles = 0
        badSequence = BAD_SEQUENCE_NONE
        packetsReceived = 0
        packetsDuplicate = 0
        packetsLate = 0
        seen.fill(NOT_SEEN)
    }

    companion object {
        const val MAX_DROPOUT = 3000
        const val MAX_MISORDER = 100
        const val MIN_SEQUENTIAL = 2

        private const val SEQUENCE_MOD = 1L shl 16
        private const val SEQUENCE_SPAN = 1 shl 16
        private const val SEQUENCE_HALF = 1 shl 15

        /** Outside the 16 bit space, so no real sequence number can match it. */
        private const val BAD_SEQUENCE_NONE = -1

        private const val SEEN_WINDOW = 1024
        private const val NOT_SEEN = Long.MIN_VALUE
    }
}
