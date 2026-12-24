/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import org.junit.Assert.assertEquals
import org.junit.Test

/**
 * Hand-worked RFC 3550 traces. The counts here are what the sender's rate control reads, so each
 * case is stated as the loss it must not invent.
 */
class RtpSequenceTrackerTest {
    /** Walks a source out of probation and leaves it at [from], counted from there. */
    private fun started(from: Int): RtpSequenceTracker {
        val tracker = RtpSequenceTracker()
        assertEquals(RtpSequenceTracker.Result.PROBATION, tracker.update(from - 1))
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(from))
        return tracker
    }

    private fun lost(tracker: RtpSequenceTracker) = tracker.expectedPackets() - tracker.packetsReceived

    @Test
    fun probationNeedsTwoInARow() {
        val tracker = RtpSequenceTracker()
        assertEquals(RtpSequenceTracker.Result.PROBATION, tracker.update(100))
        // Not consecutive: probation restarts rather than believing the source.
        assertEquals(RtpSequenceTracker.Result.PROBATION, tracker.update(4000))
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(4001))
        assertEquals(1L, tracker.packetsReceived)
        assertEquals(0L, lost(tracker))
    }

    @Test
    fun inOrderRunLosesNothing() {
        val tracker = started(1000)
        for (seq in 1001..1100) {
            assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(seq))
        }
        assertEquals(101L, tracker.packetsReceived)
        assertEquals(101L, tracker.expectedPackets())
        assertEquals(0L, lost(tracker))
    }

    @Test
    fun realGapIsCountedAsLoss() {
        val tracker = started(1000)
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(1005))
        assertEquals(2L, tracker.packetsReceived)
        assertEquals(6L, tracker.expectedPackets())
        assertEquals(4L, lost(tracker))
    }

    @Test
    fun normalWrap() {
        val tracker = started(65530)
        for (seq in 65531..65535) {
            assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(seq))
        }
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(0))
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(1))
        assertEquals(65536L, tracker.cycles)
        assertEquals(8L, tracker.packetsReceived)
        assertEquals(8L, tracker.expectedPackets())
        assertEquals(0L, lost(tracker))
        assertEquals(65536L + 1, tracker.lastExtendedSequence)
    }

    /**
     * The case the old `sequence < maxSequence - REORDER_WINDOW` test got wrong: after the wrap, a
     * straggler from the cycle before is not a second wrap.
     */
    @Test
    fun latePacketFromPreviousCycleAfterWrap() {
        val tracker = started(65530)
        for (seq in 65531..65535) {
            tracker.update(seq)
        }
        tracker.update(0)
        tracker.update(1)
        val cyclesBeforeStraggler = tracker.cycles

        // 65529 was sent before any of the above and turns up now.
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(65529))

        assertEquals(cyclesBeforeStraggler, tracker.cycles)
        assertEquals(1L, tracker.packetsLate)
        // Extends into the cycle it belongs to, not the current one.
        assertEquals(65529L, tracker.lastExtendedSequence)
        // It filled a gap: expected is unchanged and one more packet arrived.
        assertEquals(8L, tracker.expectedPackets())
        assertEquals(9L, tracker.packetsReceived)
    }

    @Test
    fun duplicatesDoNotInflateReceptions() {
        val tracker = started(1000)
        tracker.update(1001)
        tracker.update(1002)
        assertEquals(3L, tracker.packetsReceived)

        assertEquals(RtpSequenceTracker.Result.DUPLICATE, tracker.update(1001))
        assertEquals(RtpSequenceTracker.Result.DUPLICATE, tracker.update(1001))
        assertEquals(RtpSequenceTracker.Result.DUPLICATE, tracker.update(1002))

        assertEquals(3L, tracker.packetsReceived)
        assertEquals(3L, tracker.packetsDuplicate)
        // A duplicate is not a reordered reception either.
        assertEquals(0L, tracker.packetsLate)
        assertEquals(3L, tracker.expectedPackets())
        assertEquals(0L, lost(tracker))
    }

    @Test
    fun burstReorderInsideTheWindow() {
        val tracker = started(1000)
        // 1001..1008 delivered back to front.
        for (seq in 1008 downTo 1001) {
            assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(seq))
        }
        assertEquals(9L, tracker.packetsReceived)
        assertEquals(9L, tracker.expectedPackets())
        assertEquals(0L, lost(tracker))
        assertEquals(7L, tracker.packetsLate)
    }

    @Test
    fun aJumpTooLargeToBeReorderingIsDiscardedUntilItRepeats() {
        val tracker = started(1000)
        val received = tracker.packetsReceived

        // One packet from nowhere is noise, not a restart.
        assertEquals(RtpSequenceTracker.Result.INVALID, tracker.update(40000))
        assertEquals(received, tracker.packetsReceived)
        assertEquals(1000, tracker.maxSequence)

        // The stream continues normally; the outlier changed nothing.
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(1001))
        assertEquals(0L, lost(tracker))
    }

    @Test
    fun senderRestartInPlaceRebasesAfterTwoAgreeingPackets() {
        val tracker = started(1000)
        assertEquals(RtpSequenceTracker.Result.INVALID, tracker.update(40000))
        // The one that follows it is the confirmation RFC 3550 waits for.
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(40001))

        assertEquals(40001, tracker.baseSequence)
        assertEquals(1L, tracker.packetsReceived)
        assertEquals(1L, tracker.expectedPackets())
        assertEquals(0L, lost(tracker))
    }

    @Test
    fun restartWithNewSsrcStartsFromNothing() {
        val tracker = started(1000)
        for (seq in 1001..1010) {
            tracker.update(seq)
        }
        assertEquals(11L, tracker.packetsReceived)

        // What MediaReceiver does when the SSRC changes.
        tracker.reset()
        assertEquals(0L, tracker.packetsReceived)
        assertEquals(0L, tracker.expectedPackets())
        assertEquals(0L, tracker.cycles)
        assertEquals(0L, tracker.packetsLate)

        assertEquals(RtpSequenceTracker.Result.PROBATION, tracker.update(9))
        // Probation is not loss: nothing is expected of a source that has not been believed yet.
        assertEquals(0L, tracker.expectedPackets())
        assertEquals(RtpSequenceTracker.Result.ACCEPTED, tracker.update(10))
        assertEquals(1L, tracker.packetsReceived)
        assertEquals(0L, lost(tracker))
    }

    /**
     * The whole point of the patch: a healthy link must never report loss, because loss is what
     * throttles the sender.
     */
    @Test
    fun aHealthyLinkAcrossManyWrapsReportsNoLoss() {
        val tracker = started(0)
        var seq = 0
        repeat(200_000) {
            seq = (seq + 1) and 0xffff
            tracker.update(seq)
        }
        assertEquals(0L, lost(tracker))
        assertEquals(200_001L, tracker.packetsReceived)
    }
}
