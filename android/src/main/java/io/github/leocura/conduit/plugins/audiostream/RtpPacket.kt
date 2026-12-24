/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

/**
 * One RTP packet, RFC 3550. We never send extensions, CSRCs or padding, but a sender that does is
 * still a valid sender, so they are skipped rather than refused. A header that does not add up is
 * dropped and never repaired.
 */
data class RtpPacket(
    val marker: Boolean,
    val payloadType: Int,
    val sequence: Int,
    val timestamp: Long,
    val ssrc: Long,
    val payloadOffset: Int,
    val payloadSize: Int,
) {
    companion object {
        const val HEADER_SIZE = 12
        const val OPUS_PAYLOAD_TYPE = 96

        private const val VERSION = 2

        private fun readBe16(bytes: ByteArray, at: Int): Int =
            (bytes[at].toInt() and 0xff shl 8) or (bytes[at + 1].toInt() and 0xff)

        private fun readBe32(bytes: ByteArray, at: Int): Long =
            (readBe16(bytes, at).toLong() shl 16) or readBe16(bytes, at + 2).toLong()

        /** Null when the header does not add up. */
        fun unpack(bytes: ByteArray, offset: Int, size: Int): RtpPacket? {
            if (size < HEADER_SIZE) {
                return null
            }
            if ((bytes[offset].toInt() and 0xff) ushr 6 != VERSION) {
                return null
            }

            val padded = bytes[offset].toInt() and 0x20 != 0
            val extended = bytes[offset].toInt() and 0x10 != 0
            val contributors = bytes[offset].toInt() and 0x0f

            var start = HEADER_SIZE + contributors * 4
            if (start > size) {
                return null
            }
            if (extended) {
                if (start + 4 > size) {
                    return null
                }
                start += 4 + readBe16(bytes, offset + start + 2) * 4
                if (start > size) {
                    return null
                }
            }

            var end = size
            if (padded) {
                val padding = bytes[offset + size - 1].toInt() and 0xff
                if (padding == 0 || padding > end - start) {
                    return null
                }
                end -= padding
            }

            return RtpPacket(
                marker = bytes[offset + 1].toInt() and 0x80 != 0,
                payloadType = bytes[offset + 1].toInt() and 0x7f,
                sequence = readBe16(bytes, offset + 2),
                timestamp = readBe32(bytes, offset + 4),
                ssrc = readBe32(bytes, offset + 8),
                payloadOffset = offset + start,
                payloadSize = end - start,
            )
        }
    }
}
