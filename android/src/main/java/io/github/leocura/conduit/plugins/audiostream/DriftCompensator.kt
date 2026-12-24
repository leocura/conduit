/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream


/**
 * Sender and receiver clocks differ by tens of ppm. At 50 ppm the buffer moves 180 ms in an hour,
 * which is why a naive client sounds perfect for ten minutes and stutters forever after.
 *
 * This only *measures* the difference, from the trend of a long average of buffer fill, because the
 * trend is the clock difference itself. Nothing here corrects anything: continuous retiming through
 * AudioTrack was audible on this hardware, and it also forfeits the low latency path, so the drift
 * is taken out instead by JitterBuffer.resync dropping the accumulated excess in one step. What is
 * measured here is reported as `clockDriftPpm` and is what decides when that fires.
 */
class DriftCompensator {
    private val depths = DoubleArray(WINDOW)
    private val seconds = DoubleArray(WINDOW)
    private var filled = 0
    private var head = 0
    private var lastSampleNs = 0L

    /**
     * The measured clock difference, positive when the sender's clock runs fast relative to ours.
     * This is what `stats` carries, and what decides when a resync is due.
     */
    @Volatile
    var driftPpm: Double = 0.0
        private set

    fun sample(depthMs: Double, nowNs: Long) {
        if (lastSampleNs != 0L && nowNs - lastSampleNs < SAMPLE_INTERVAL_NS) {
            return
        }
        lastSampleNs = nowNs

        depths[head] = depthMs
        seconds[head] = nowNs / 1_000_000_000.0
        head = (head + 1) % WINDOW
        if (filled < WINDOW) {
            filled++
        }
        if (filled < MIN_SAMPLES) {
            return
        }

        // Least squares slope of depth against time, in ms of buffer per second. A buffer gaining
        // one millisecond every second is a rate difference of 1000 ppm.
        var sumT = 0.0
        var sumD = 0.0
        for (i in 0 until filled) {
            sumT += seconds[i]
            sumD += depths[i]
        }
        val meanT = sumT / filled
        val meanD = sumD / filled
        var num = 0.0
        var den = 0.0
        for (i in 0 until filled) {
            val dt = seconds[i] - meanT
            num += dt * (depths[i] - meanD)
            den += dt * dt
        }
        if (den <= 0.0) {
            return
        }

        driftPpm = ((num / den) * 1000.0).coerceIn(-BOUND_PPM, BOUND_PPM)
    }

    /**
     * Whenever the consumer stalls the fill stops meaning what this thinks it means, and a stall
     * reads as a clock difference. The desktop's first live run did exactly that: +200 ppm with a
     * 92 ms buffer and nothing wrong with either clock.
     */
    fun stalled() {
        // Only the history goes; the last measurement stands until real samples replace it. A
        // momentarily empty buffer is not a stall - the buffer runs a couple of frames deep and
        // touches zero routinely - so this must fire on an AudioTrack underrun and nothing else, or
        // the window is wiped before it ever reaches MIN_SAMPLES and the reading stays at 0 forever.
        filled = 0
        head = 0
        lastSampleNs = 0L
    }

    companion object {
        /** 30 s at one sample every 100 ms. */
        private const val WINDOW = 300
        private const val MIN_SAMPLES = 50
        private const val SAMPLE_INTERVAL_NS = 100_000_000L

        /** Nothing acts on a number past this, so a wilder reading is noise and not information. */
        private const val BOUND_PPM = 200.0
    }
}
