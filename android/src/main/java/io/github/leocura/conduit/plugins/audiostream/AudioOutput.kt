/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.util.Log
import java.io.Closeable

/**
 * Playback for one session.
 *
 * The track is never retimed. Drift is taken out by an occasional resync in [JitterBuffer] instead,
 * which is why `PERFORMANCE_MODE_LOW_LATENCY` can be kept: a low latency track is a fast track, and
 * fast tracks on this hardware refuse `setPlaybackParams` outright.
 *
 * This is deliberately not an audio callback, so the realtime rules that forbid allocation and locks
 * do not apply to the writer. They will, to whatever feeds a callback later.
 */
class AudioOutput(sampleRate: Int, private val channelCount: Int, frameMs: Int) : Closeable {
    private val track: AudioTrack

    /** Samples per channel in one packet, which is what the decoder is asked to produce. */
    val frameSize: Int = sampleRate * frameMs / 1000

    init {
        val channelMask = if (channelCount == 1) {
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
        val frameBytes = frameSize * channelCount * 2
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

        // getMinBufferSize will not go below about 80 ms here, and a blocking write left to itself
        // fills all of it - which puts the latency in the track, where nothing can adapt it, and
        // leaves the jitter buffer running at zero. Capping the *effective* size makes the blocking
        // write itself the pacer at the depth we want, with no sleep loop to drift out of step.
        val requested = frameSize * QUEUED_FRAMES
        val granted = track.setBufferSizeInFrames(requested)

        Log.i(
            LOG_TAG,
            "AudioTrack ${sampleRate}Hz ${channelCount}ch frame $frameSize samples, buffer $bufferSize bytes " +
                    "(min $minBuffer), queue capped at $granted frames of $requested asked, " +
                    "performance mode ${track.performanceMode}"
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
        writtenFrames += samples / channelCount
        return true
    }

    /**
     * Samples per channel handed to the track but not yet played.
     *
     * This is what keeps the latency in the jitter buffer instead of in here. Left alone, a blocking
     * write fills the track's whole buffer and the jitter buffer then runs at zero: reordering gets
     * no protection, the adaptive target has nothing to adapt, and the drift estimator sees a fill
     * that never means anything. Both counters are Int and wrap together, so the subtraction stays
     * correct across the wrap.
     */
    val queuedFrames: Int
        get() = writtenFrames - track.playbackHeadPosition

    private var writtenFrames = 0

    /**
     * Underrun count since the track was created. A rising count means the consumer stalled, and the
     * drift estimator must be told rather than reading the stall as a clock difference.
     */
    val underruns: Int
        get() = track.underrunCount

    /**
     * Attenuation applied by the track itself, 0.0 to 1.0.
     *
     * Muting here rather than by skipping writes keeps the blocking write pacing the playback loop:
     * stop feeding the track and the jitter buffer grows until it resyncs, so a mute would cost the
     * latency it took a resync to win back. The samples still flow, they just arrive silent.
     */
    fun setVolume(gain: Float) {
        val clamped = gain.coerceIn(0f, 1f)
        if (track.setVolume(clamped) != AudioTrack.SUCCESS) {
            Log.w(LOG_TAG, "AudioTrack refused volume $clamped")
        }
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

        /**
         * Frames the track is allowed to hold. Enough to survive a late wakeup of the playback
         * thread, and no more, because everything beyond it is latency the jitter buffer cannot see.
         */
        const val QUEUED_FRAMES = 3
    }
}
