/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package org.kde.kdeconnect.plugins.audiostream

import android.content.Context
import android.util.Log
import org.kde.kdeconnect.helpers.ThreadHelper
import org.kde.kdeconnect.helpers.security.SslHelper
import java.io.DataInputStream
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.security.cert.Certificate
import javax.net.ssl.SSLSocket

/**
 * The receiving half of the media plane over `tls-tcp`. The offerer listens and the answerer reaches
 * out, so this only ever connects; it never binds a port.
 *
 * Nothing here decodes. It deframes RFC 4571, unpacks RTP and counts, which is what makes the
 * desktop's rate control close its loop through us before any codec exists.
 */
class MediaReceiver(
    private val context: Context,
    private val deviceId: String,
    private val pinnedCertificate: Certificate,
    private val onPayload: (Long, ByteArray, Int, Int) -> Unit,
    private val onFailure: (String) -> Unit,
) {
    /** Session totals, never deltas. The sender turns consecutive reports into a rate itself. */
    data class Stats(
        val packetsReceived: Long,
        val packetsLost: Long,
        val packetsLate: Long,
        val jitterMs: Double,
    )

    private var socket: SSLSocket? = null

    @Volatile
    private var running = false

    // Touched only by the read thread except where marked; readers take a consistent-enough
    // snapshot, since a report that is one packet stale changes nothing on the sender.
    @Volatile
    private var packetsReceived = 0L

    @Volatile
    private var packetsLate = 0L

    @Volatile
    private var jitter = 0.0

    private var baseSequence = -1
    private var maxSequence = 0
    private var cycles = 0L
    private var ssrc = -1L
    private var lastRtpTimestamp = 0L
    private var lastArrivalRtpUnits = 0L

    @Volatile
    private var expectedPackets = 0L

    private val startedAt = System.nanoTime()

    /**
     * Connects and completes the TLS handshake, or throws. Called before the answer goes out so a
     * media socket we cannot open is refused rather than promised.
     */
    @Throws(IOException::class)
    fun connect(address: InetAddress, port: Int) {
        val plain = Socket()
        try {
            plain.connect(InetSocketAddress(address, port), CONNECT_TIMEOUT_MS)
            val ssl = SslHelper.convertToSslSocket(context, plain, deviceId, true, true)
            ssl.startHandshake()

            // The pinned certificate is already the only trusted entry, so this is the second of the
            // two checks PROTOCOL.md asks for: the certificate the handshake ended at, byte for byte.
            val presented = ssl.session.peerCertificates.firstOrNull()
            if (presented == null || presented != pinnedCertificate) {
                ssl.close()
                throw IOException("media peer certificate is not the one pinned at pairing")
            }

            // convertToSslSocket leaves a 10 second read timeout, which is longer than the 5 second
            // silence that must tear a session down. A short one turns the read loop into its own
            // idle check without a second thread.
            ssl.soTimeout = READ_TIMEOUT_MS
            // The backstop for a peer that vanishes without closing. Without it a half-open socket
            // reads nothing forever, and with no RTP timeout there is nothing else watching.
            ssl.keepAlive = true
            socket = ssl
        } catch (e: IOException) {
            runCatching { plain.close() }
            throw e
        }
    }

    fun start() {
        val ssl = socket ?: return
        running = true
        ThreadHelper.execute { readLoop(ssl) }
    }

    fun stop() {
        running = false
        runCatching { socket?.close() }
        socket = null
    }

    fun stats(): Stats = Stats(
        packetsReceived = packetsReceived,
        // Expected minus received, so reordering does not read as loss once the packet turns up.
        packetsLost = (expectedPackets - packetsReceived).coerceAtLeast(0L),
        packetsLate = packetsLate,
        jitterMs = jitter / RTP_UNITS_PER_MS,
    )

    /*
     * There is deliberately no RTP silence timeout here. PROTOCOL.md's five second rule exists to
     * notice a transport that has died without saying so, which is a real hazard on dtls-udp where
     * a datagram socket carries no connection state. TCP carries it: a socket that breaks surfaces
     * as an IOException in the read loop below, immediately, and the peer sees the close just as
     * fast.
     *
     * Applying the rule here anyway was actively harmful. The desktop only produces RTP while
     * something is playing into its sink - see the `ring->readable()` loop in session.cpp - so a
     * user pausing their music stops the stream, and the timer then tore the session down about
     * five seconds later. The audio device disappeared from their sound settings for no reason they
     * could see. A dtls-udp receiver will need the timeout; this one must not have it.
     */

    private fun readLoop(ssl: SSLSocket) {
        val stream = DataInputStream(ssl.inputStream.buffered())
        val frame = ByteArray(MAX_FRAME_SIZE)

        try {
            while (running) {
                val length = try {
                    stream.readUnsignedShort()
                } catch (e: SocketTimeoutException) {
                    continue
                }
                if (length > MAX_FRAME_SIZE) {
                    throw IOException("media frame of $length bytes is beyond anything this protocol sends")
                }
                stream.readFully(frame, 0, length)
                handleFrame(frame, length)
            }
        } catch (e: IOException) {
            if (running) {
                Log.w(LOG_TAG, "media socket failed", e)
                running = false
                onFailure("transport-failed")
            }
        }
    }

    private fun handleFrame(frame: ByteArray, length: Int) {
        val packet = RtpPacket.unpack(frame, 0, length) ?: return
        if (packet.payloadType != RtpPacket.OPUS_PAYLOAD_TYPE) {
            return
        }

        // A new SSRC is a new stream, not a gap in this one, so the accounting restarts rather than
        // reporting the whole sequence space as lost.
        if (ssrc != packet.ssrc) {
            ssrc = packet.ssrc
            baseSequence = -1
        }

        val arrival = (System.nanoTime() - startedAt) * RTP_CLOCK_HZ / 1_000_000_000L
        if (baseSequence < 0) {
            baseSequence = packet.sequence
            maxSequence = packet.sequence
            cycles = 0
        } else {
            if (packet.sequence < maxSequence - REORDER_WINDOW) {
                cycles += 1 shl 16
                maxSequence = packet.sequence
            } else if (packet.sequence > maxSequence) {
                maxSequence = packet.sequence
            } else if (packet.sequence < maxSequence) {
                packetsLate++
            }

            // RFC 3550 interarrival jitter, in RTP units, smoothed by 1/16 as the RFC specifies
            val transit = arrival - packet.timestamp
            val lastTransit = lastArrivalRtpUnits - lastRtpTimestamp
            val d = kotlin.math.abs(transit - lastTransit)
            jitter += (d - jitter) / 16.0
        }

        lastRtpTimestamp = packet.timestamp
        lastArrivalRtpUnits = arrival
        expectedPackets = cycles + maxSequence - baseSequence + 1
        packetsReceived++

        // Extended past 16 bits, so the jitter buffer can order packets across a wrap without
        // repeating the cycle bookkeeping that already happens here.
        onPayload(cycles + packet.sequence, frame, packet.payloadOffset, packet.payloadSize)
    }

    companion object {
        private const val LOG_TAG = "AudioStreamPlugin"

        private const val CONNECT_TIMEOUT_MS = 3000
        private const val READ_TIMEOUT_MS = 500

        private const val RTP_CLOCK_HZ = 48000L
        private const val RTP_UNITS_PER_MS = 48.0

        /** The length prefix is 16 bit, so nothing larger can be framed in the first place. */
        private const val MAX_FRAME_SIZE = 0xffff

        /** Below this, a sequence number that went backwards is reordering rather than a wrap. */
        private const val REORDER_WINDOW = 1000
    }
}
