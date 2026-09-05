/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package org.kde.kdeconnect.plugins.audiostream

import android.util.Log
import java.io.Closeable

/**
 * Decode straight to the speaker, one packet at a time, no buffering and no adaptation. Packets
 * that arrive out of order are played out of order and a lost one leaves a gap, both of which the
 * jitter buffer fixes later. This is milestone 3, and it is allowed to sound rough.
 */
class AudioPlayback(sampleRate: Int, private val channels: Int, frameMs: Int) : Closeable {
    private val decoder = OpusDecoder(sampleRate, channels)
    private val output = AudioOutput(sampleRate, channels, frameMs)

    // Sized for the largest frame Opus can produce rather than the negotiated one, because the
    // decoder is told how much room it has and being wrong about that is a buffer overrun.
    private val pcm = ShortArray(MAX_FRAME_SAMPLES * channels)

    fun play(packet: ByteArray, offset: Int, size: Int): Boolean {
        val samples = decoder.decode(packet, offset, size, pcm, MAX_FRAME_SAMPLES)
        if (samples < 0) {
            Log.w(LOG_TAG, "opus_decode failed: $samples")
            return true
        }
        return output.write(pcm, samples * channels)
    }

    override fun close() {
        output.close()
        decoder.close()
    }

    companion object {
        private const val LOG_TAG = "AudioStreamPlugin"

        /** 120 ms at 48 kHz, the longest frame Opus encodes. */
        private const val MAX_FRAME_SAMPLES = 5760
    }
}
