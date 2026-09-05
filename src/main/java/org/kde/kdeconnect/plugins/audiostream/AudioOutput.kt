/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package org.kde.kdeconnect.plugins.audiostream

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioTrack
import android.util.Log
import java.io.Closeable

/**
 * Playback for one session. A fixed buffer and a blocking write, which is all milestone 3 asks for:
 * the write itself paces the network thread, and there is no adaptation to get wrong yet.
 *
 * This is deliberately not an audio callback, so the realtime rules that forbid allocation and locks
 * do not apply to the writer. They will, to whatever feeds a callback later.
 */
class AudioOutput(sampleRate: Int, channels: Int, frameMs: Int) : Closeable {
    private val track: AudioTrack

    /** Samples per channel in one packet, which is what the decoder is asked to produce. */
    val frameSize: Int = sampleRate * frameMs / 1000

    init {
        val channelMask = if (channels == 1) {
            AudioFormat.CHANNEL_OUT_MONO
        } else {
            AudioFormat.CHANNEL_OUT_STEREO
        }

        val format = AudioFormat.Builder()
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
            .setSampleRate(sampleRate)
            .setChannelMask(channelMask)
            .build()

        val minBuffer = AudioTrack.getMinBufferSize(sampleRate, channelMask, AudioFormat.ENCODING_PCM_16BIT)
        val frameBytes = frameSize * channels * 2
        val bufferSize = maxOf(minBuffer, frameBytes * BUFFERED_FRAMES)

        track = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()
            )
            .setAudioFormat(format)
            .setBufferSizeInBytes(bufferSize)
            .setTransferMode(AudioTrack.MODE_STREAM)
            .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
            .build()

        Log.i(
            LOG_TAG,
            "AudioTrack ${sampleRate}Hz ${channels}ch frame $frameSize samples, buffer $bufferSize bytes " +
                    "(min $minBuffer), performance mode ${track.performanceMode}"
        )
        track.play()
    }

    /** Blocking, which is what paces the caller. Returns false once the track cannot be written to. */
    fun write(pcm: ShortArray, samples: Int): Boolean {
        val written = track.write(pcm, 0, samples, AudioTrack.WRITE_BLOCKING)
        if (written < 0) {
            Log.w(LOG_TAG, "AudioTrack write failed: $written")
            return false
        }
        return true
    }

    override fun close() {
        runCatching { track.pause() }
        runCatching { track.flush() }
        runCatching { track.stop() }
        track.release()
    }

    companion object {
        private const val LOG_TAG = "AudioStreamPlugin"

        /**
         * Deliberately small and fixed. It holds what the mixer needs to survive a late wakeup and
         * nothing more; absorbing network jitter is the jitter buffer's job and is not this.
         */
        private const val BUFFERED_FRAMES = 4
    }
}
