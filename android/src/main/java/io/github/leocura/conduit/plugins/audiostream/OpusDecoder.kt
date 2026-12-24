/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import java.io.Closeable

/**
 * libopus, bound directly. `MediaCodec` has an Opus decoder from API 21 and is not usable here: it
 * has no way to express packet loss concealment or an FEC decode, and the receive path depends on
 * both once there is a jitter buffer in front of it.
 */
class OpusDecoder(sampleRate: Int, private val channels: Int) : Closeable {
    private var handle: Long = nativeCreate(sampleRate, channels)

    init {
        if (handle == 0L) {
            throw IllegalStateException("could not create an Opus decoder for ${sampleRate}Hz ${channels}ch")
        }
    }

    /**
     * Decodes one packet into [output], returning samples per channel, or a negative Opus error.
     * A null [input] conceals a lost packet; [fec] recovers the previous frame out of this one.
     */
    fun decode(
        input: ByteArray?,
        offset: Int,
        size: Int,
        output: ShortArray,
        frameSize: Int,
        fec: Boolean = false,
    ): Int = nativeDecode(handle, input, offset, size, output, frameSize, fec)

    override fun close() {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
    }

    companion object {
        init {
            System.loadLibrary("kdeconnect_audiostream")
        }

        @JvmStatic
        private external fun nativeCreate(sampleRate: Int, channels: Int): Long

        @JvmStatic
        private external fun nativeDestroy(handle: Long)

        @JvmStatic
        private external fun nativeDecode(
            handle: Long,
            input: ByteArray?,
            inputOffset: Int,
            inputSize: Int,
            output: ShortArray,
            frameSize: Int,
            fec: Boolean,
        ): Int
    }
}
