/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.os.Build
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.json.JSONArray
import io.github.leocura.conduit.NetworkPacket
import io.github.leocura.conduit.helpers.DeviceHelper
import io.github.leocura.conduit.helpers.security.SslHelper
import io.github.leocura.conduit.plugins.Plugin
import io.github.leocura.conduit.plugins.PluginFactory.LoadablePlugin
import io.github.leocura.conduit.R
import java.io.IOException
import java.security.MessageDigest
import java.security.cert.Certificate
import java.util.concurrent.ConcurrentHashMap

@LoadablePlugin
class AudioStreamPlugin : Plugin() {
    /**
     * A negotiated session. [direction] is the offerer's point of view, so "to-peer" is the one we
     * play. [receiver] is null when the offer carried port 0, which is a complete negotiation with
     * nothing crossing the network.
     */
    private class Session(
        val id: String,
        val direction: String,
        val codec: String,
        val sampleRate: Int,
        val channels: Int,
        val frameMs: Int,
        val transport: String,
        val receiver: MediaReceiver?,
        val playback: AudioPlayback?,
        val startedAtMs: Long = System.currentTimeMillis(),
        val latencyProfile: String = "low",
    )

    private val sessions: ConcurrentHashMap<String, Session> = ConcurrentHashMap()

    private val _sessionStates = MutableStateFlow<List<SessionState>>(emptyList())

    /**
     * What the UI and the notification watch. Republished on every negotiation and every stats tick,
     * so a screen bound to it needs no polling of its own and no reach into the audio path.
     */
    val sessionStates: StateFlow<List<SessionState>> = _sessionStates.asStateFlow()

    private val pluginJob = SupervisorJob()
    private val pluginScope = CoroutineScope(Dispatchers.IO + pluginJob)
    private var ticker: Job? = null

    @Volatile
    private var echoedCapabilities = false

    // AudioTrack.PERFORMANCE_MODE_LOW_LATENCY is API 26, and the whole point of this plugin is the
    // latency. Declaring it here keeps version guards out of the audio path: below this the plugin
    // simply does not load.
    override val minSdk: Int = Build.VERSION_CODES.O

    override val displayName: String
        get() = context.resources.getString(R.string.pref_plugin_audiostream)

    override val description: String
        get() = context.resources.getString(R.string.pref_plugin_audiostream_desc)

    override fun onCreate(): Boolean {
        echoedCapabilities = false
        sessions.clear()
        // Before publishSessions(), which would otherwise report "nothing playing" and take down a
        // notification the host is deliberately holding up across a reconnect.
        AudioStreamSessionHost.attach(device.deviceId, device.name)
        publishSessions()
        sendCapabilities()
        return true
    }

    override fun onDestroy() {
        // Frees the direction on the peer straight away. Without it a session with no media socket
        // outlives us: the peer's teardown timer only runs on a stream that has stopped arriving.
        // On a genuine link drop this goes nowhere - the socket it would travel over is the one that
        // died - which is why the far end infers the teardown rather than waiting to be told.
        for (sessionId in sessions.keys) {
            sendBye(sessionId, "device-disconnected")
        }

        val hadLiveSessions = sessions.values.any { it.receiver != null }
        // onDestroy is not told why it ran. A device still reachable was not dropped: the plugin is
        // being unloaded because it was disabled, unpaired, or the app is going away, and none of
        // those are worth holding the screen open for.
        val linkLost = !device.isReachable

        closeAllSessions()
        AudioStreamSessionHost.detach(context, device.deviceId, device.name, hadLiveSessions, linkLost)
        pluginJob.cancel()
    }

    override fun onPacketReceived(np: NetworkPacket): Boolean {
        when (val event = np.getString("event")) {
            "capabilities" -> handleCapabilities()
            "offer" -> handleOffer(np)
            "bye" -> handleBye(np)
            // We never offer, so an answer is not ours to act on. An update carries volume and
            // bitrate, which mean nothing until something decodes.
            "answer", "update", "stats" -> Log.d(LOG_TAG, "ignoring $event, nothing sends yet")
            else -> Log.d(LOG_TAG, "ignoring unknown event $event")
        }
        return true
    }

    private fun sendCapabilities() {
        val np = NetworkPacket(PACKET_TYPE_AUDIOSTREAM)
        np["event"] = "capabilities"
        np["protocol"] = PROTOCOL_VERSION
        np["codecs"] = listOf("opus")
        // Receive only until the send path exists. Advertising "send" would let the peer offer us a
        // direction we have nothing to fill.
        np["directions"] = listOf("receive")
        np["transports"] = listOf(TRANSPORT)
        np["sampleRates"] = JSONArray().put(SAMPLE_RATE)
        np["maxChannels"] = MAX_CHANNELS
        np["role"] = DeviceHelper.deviceType.toString()
        device.sendPacket(np)
    }

    private fun handleCapabilities() {
        // Ours went out from onCreate(), which can be before the peer registered a plugin for the
        // type - and an unclaimed packet is dropped with no error and no retry. Answering once heals
        // that whichever side lost it; answering every time makes the two ends echo forever.
        if (!echoedCapabilities) {
            echoedCapabilities = true
            sendCapabilities()
        }
    }

    private fun handleOffer(np: NetworkPacket) {
        val sessionId = np.getString("sessionId")
        if (sessionId.isEmpty()) {
            Log.w(LOG_TAG, "offer without a session id")
            return
        }
        if (sessions.containsKey(sessionId)) {
            Log.d(LOG_TAG, "duplicate offer for $sessionId")
            return
        }

        val offered = np.getString("certFingerprint")
        if (normalizeFingerprint(offered) != normalizeFingerprint(formatFingerprint(device.certificate))) {
            Log.w(LOG_TAG, "offer fingerprint does not match the certificate pinned at pairing, refusing")
            refuseOffer(sessionId, "denied")
            return
        }

        val direction = np.getString("direction")
        if (direction != DIRECTION_TO_PEER && direction != DIRECTION_FROM_PEER) {
            Log.w(LOG_TAG, "offer with an unknown direction $direction")
            refuseOffer(sessionId, "denied")
            return
        }
        // "from-peer" is the offerer asking to receive, which is us sending. We do not advertise
        // "send", so this only arrives from a peer that ignored our capabilities.
        if (direction == DIRECTION_FROM_PEER) {
            Log.w(LOG_TAG, "offer asks us to send, which we do not advertise")
            refuseOffer(sessionId, "denied")
            return
        }

        val codec = np.getString("codec")
        val sampleRate = np.getInt("sampleRate")
        val channels = np.getInt("channels")
        val frameMs = np.getInt("frameMs")
        val transport = np.getString("transport")
        val peerPort = np.getInt("port")
        // Advisory: it sets the jitter target, not the wire format. An unknown one is clamped to the
        // default rather than refused, which is what the peer does with ours.
        val latencyProfile = np.getString("latencyProfile", "low")
        val fec = np.getBoolean("fec", false)

        // frameMs is a sample count in disguise and will size buffers once there is a decoder, so it
        // is checked against the closed set rather than a range, here, before anything uses it.
        if (codec != "opus" || sampleRate != SAMPLE_RATE ||
            channels < 1 || channels > MAX_CHANNELS || frameMs !in SUPPORTED_FRAME_MS
        ) {
            refuseOffer(sessionId, "unsupported-codec")
            return
        }
        if (transport != TRANSPORT) {
            refuseOffer(sessionId, "no-transport")
            return
        }
        if (sessions.values.any { it.direction == direction } || sessions.size >= MAX_SESSIONS) {
            refuseOffer(sessionId, "busy")
            return
        }

        // The audio device is opened before the answer, so a phone that cannot play is refused
        // rather than accepted and then silent.
        val playback = try {
            AudioPlayback(sampleRate, channels, frameMs, latencyProfile, fec) { reason ->
                closeSession(sessionId, reason, true)
            }
        } catch (e: Exception) {
            Log.w(LOG_TAG, "could not open the audio device", e)
            refuseOffer(sessionId, "no-audio-device")
            return
        }

        // Connected before the answer goes out, so a media socket we cannot open is refused rather
        // than promised. Port 0 means the offerer has none and there is nothing to reach out to.
        var receiver: MediaReceiver? = null
        if (peerPort != 0) {
            receiver = openMedia(peerPort, playback)
            if (receiver == null) {
                playback.close()
                refuseOffer(sessionId, "no-transport")
                return
            }
        }

        sessions[sessionId] = Session(
            id = sessionId,
            direction = direction,
            codec = codec,
            sampleRate = sampleRate,
            channels = channels,
            frameMs = frameMs,
            transport = transport,
            receiver = receiver,
            playback = playback,
            latencyProfile = latencyProfile,
        )

        val answer = NetworkPacket(PACKET_TYPE_AUDIOSTREAM)
        answer["event"] = "answer"
        answer["sessionId"] = sessionId
        answer["accepted"] = true
        // The answerer narrows and never widens, and we have nothing to narrow, so every media
        // field goes back exactly as offered. The peer tears down a session that does not.
        answer["codec"] = codec
        answer["sampleRate"] = sampleRate
        answer["channels"] = channels
        answer["frameMs"] = frameMs
        answer["transport"] = transport
        // Always 0 on tls-tcp: we are the TCP client, and a client's source port is nobody's business.
        answer["port"] = 0
        answer["certFingerprint"] = formatFingerprint(SslHelper.certificate)
        answer["reason"] = ""
        device.sendPacket(answer)

        playback.start()
        receiver?.start()
        AudioStreamSessionHost.acquireWifiLock(context, device.deviceId)
        startTicker()
        publishSessions()

        Log.i(
            LOG_TAG,
            "negotiated session $sessionId $direction $codec ${sampleRate}Hz ${channels}ch ${frameMs}ms " +
                    "over $transport, " + if (receiver != null) "media on peer port $peerPort" else "no media socket"
        )
    }

    private fun openMedia(peerPort: Int, playback: AudioPlayback): MediaReceiver? {
        val address = device.remoteAddress
        if (address == null) {
            Log.w(LOG_TAG, "the device link has no address to put a media socket next to")
            return null
        }

        val receiver = MediaReceiver(
            context = context,
            deviceId = device.deviceId,
            pinnedCertificate = device.certificate,
            onPayload = playback::offer,
            onFailure = { reason ->
                for (session in sessions.values) {
                    if (session.receiver != null) {
                        closeSession(session.id, reason, true)
                    }
                }
            },
        )
        return try {
            receiver.connect(address, peerPort)
            receiver
        } catch (e: IOException) {
            Log.w(LOG_TAG, "could not open the media socket to $address:$peerPort", e)
            null
        }
    }

    private fun handleBye(np: NetworkPacket) {
        val sessionId = np.getString("sessionId")
        val session = sessions.remove(sessionId)
        if (session == null) {
            Log.d(LOG_TAG, "bye for an unknown session $sessionId")
            return
        }
        val reason = np.getString("reason")
        session.receiver?.stop()
        session.playback?.close()
        // Before the two calls below, which release the Wi-Fi lock and take down the notification.
        AudioStreamSessionHost.noteSessionEnded(context, device.deviceId, device.name, reason)
        stopTickerIfIdle()
        publishSessions()
        Log.i(LOG_TAG, "peer ended session $sessionId reason $reason")
    }

    private fun refuseOffer(sessionId: String, reason: String) {
        Log.i(LOG_TAG, "refusing session $sessionId: $reason")

        val np = NetworkPacket(PACKET_TYPE_AUDIOSTREAM)
        np["event"] = "answer"
        np["sessionId"] = sessionId
        np["accepted"] = false
        np["reason"] = reason
        device.sendPacket(np)
    }

    private fun closeSession(sessionId: String, reason: String, tellPeer: Boolean) {
        val session = sessions.remove(sessionId) ?: return
        if (tellPeer) {
            sendBye(sessionId, reason)
        }
        session.receiver?.stop()
        session.playback?.close()
        // Before the two calls below, which release the Wi-Fi lock and take down the notification.
        AudioStreamSessionHost.noteSessionEnded(context, device.deviceId, device.name, reason)
        stopTickerIfIdle()
        publishSessions()
        Log.i(LOG_TAG, "closed session $sessionId: $reason")
    }

    private fun closeAllSessions() {
        for (session in sessions.values) {
            session.receiver?.stop()
            session.playback?.close()
        }
        sessions.clear()
        ticker?.cancel()
        ticker = null
        publishSessions()
    }

    private fun sendBye(sessionId: String, reason: String) {
        val np = NetworkPacket(PACKET_TYPE_AUDIOSTREAM_REQUEST)
        np["event"] = "bye"
        np["sessionId"] = sessionId
        np["reason"] = reason
        device.sendPacket(np)
    }

    private fun startTicker() {
        if (ticker?.isActive == true) {
            return
        }
        ticker = pluginScope.launch {
            while (isActive) {
                delay(STATS_INTERVAL_MS)
                tick()
            }
        }
    }

    private fun stopTickerIfIdle() {
        if (sessions.isEmpty()) {
            ticker?.cancel()
            ticker = null
            AudioStreamSessionHost.releaseWifiLockIfNotResuming(device.deviceId)
        }
    }

    /**
     * Reports for every receiving session. Sessions are not dropped for going quiet: on tls-tcp a
     * dead transport arrives as a socket error, and silence just means nothing is playing.
     */
    private fun tick() {
        for (session in sessions.values) {
            val receiver = session.receiver ?: continue
            val playback = session.playback ?: continue
            val stats = receiver.stats()
            // The buffer is retargeted from the same jitter estimate that goes out in the report.
            playback.adapt(stats.jitterMs)
            reportStats(session, stats, playback)
        }
        publishSessions()
    }

    private fun reportStats(session: Session, stats: MediaReceiver.Stats, playback: AudioPlayback) {
        val np = NetworkPacket(PACKET_TYPE_AUDIOSTREAM)
        np["event"] = "stats"
        np["sessionId"] = session.id
        np["packetsReceived"] = stats.packetsReceived
        np["packetsLost"] = stats.packetsLost
        // Packets the socket delivered after their slot had already played. The transport counts
        // reordering; only the buffer knows what was actually too late to use.
        np["packetsLate"] = stats.packetsLate + playback.droppedLate
        np["jitterMs"] = stats.jitterMs
        np["bufferMs"] = playback.bufferMs
        np["concealedMs"] = playback.concealedMs
        np["clockDriftPpm"] = playback.driftPpm
        device.sendPacket(np)

        Log.i(
            LOG_TAG,
            "stats ${session.id} received ${stats.packetsReceived} lost ${stats.packetsLost} " +
                    "late ${stats.packetsLate + playback.droppedLate} jitter ${"%.1f".format(stats.jitterMs)}ms " +
                    "buffer ${"%.0f".format(playback.bufferMs)}/${"%.0f".format(playback.targetMs)}ms concealed ${"%.0f".format(playback.concealedMs)}ms " +
                    "drift ${"%.1f".format(playback.driftPpm)}ppm resyncs ${playback.resyncs}"
        )
    }

    /** The peer's name, for a UI that has a plugin but no device handle. */
    val peerName: String
        get() = if (isDeviceInitialized) device.name else ""

    /**
     * Rebuilds the published snapshot from the live sessions.
     *
     * Called from every path that adds or removes one, and from the stats tick. Reading the stats
     * here rather than caching them keeps one source of truth: what the UI shows is what went out on
     * the wire in the same instant.
     */
    private fun publishSessions() {
        _sessionStates.value = sessions.values.map { session ->
            val stats = session.receiver?.stats()
            val playback = session.playback
            SessionState(
                id = session.id,
                direction = session.direction,
                codec = session.codec,
                sampleRate = session.sampleRate,
                channels = session.channels,
                frameMs = session.frameMs,
                transport = session.transport,
                latencyProfile = session.latencyProfile,
                mediaReady = session.receiver != null,
                startedAtMs = session.startedAtMs,
                packetsReceived = stats?.packetsReceived ?: 0L,
                packetsLost = stats?.packetsLost ?: 0L,
                packetsLate = (stats?.packetsLate ?: 0L) + (playback?.droppedLate ?: 0L),
                jitterMs = stats?.jitterMs ?: 0.0,
                bufferMs = playback?.bufferMs ?: 0.0,
                targetMs = playback?.targetMs ?: 0.0,
                concealedMs = playback?.concealedMs ?: 0.0,
                driftPpm = playback?.driftPpm ?: 0.0,
                resyncs = playback?.resyncs ?: 0L,
                volume = playback?.volume ?: 1f,
                muted = playback?.muted ?: false,
            )
        }.sortedBy { it.startedAtMs }
        updateNotification()
    }

    /**
     * Driven from the same place as the published state so the two cannot disagree - a notification
     * left behind by a torn-down session is a stop button that stops nothing.
     */
    private fun updateNotification() {
        if (!isDeviceInitialized) {
            return
        }
        val playing = _sessionStates.value.firstOrNull { it.mediaReady }
        if (playing == null) {
            AudioStreamSessionHost.showIdle(context, device.deviceId)
        } else {
            AudioStreamSessionHost.showPlaying(context, device.deviceId, device.name, playing)
        }
    }

    /**
     * Ends a session because the user said so, not because anything failed.
     *
     * The peer is told, so the direction is freed there too and the desktop can offer it again. It
     * will: nothing here refuses a later offer, which is what makes this a stop button and not an
     * opt-out.
     */
    fun stopSession(sessionId: String) {
        closeSession(sessionId, "user-stopped", true)
    }

    fun setMuted(sessionId: String, muted: Boolean) {
        sessions[sessionId]?.playback?.setMuted(muted)
        publishSessions()
    }

    fun setVolume(sessionId: String, volume: Float) {
        sessions[sessionId]?.playback?.setVolume(volume)
        publishSessions()
    }

    override fun getUiButtons(): List<PluginUiButton> = listOf(
        PluginUiButton(
            context.getString(R.string.audiostream_open),
            R.drawable.ic_audiostream_24dp
        ) { parentActivity: Activity ->
            val intent = Intent(parentActivity, AudioStreamActivity::class.java)
            intent.putExtra(DEVICE_ID_KEY, device.deviceId)
            parentActivity.startActivity(intent)
        }
    )

    /**
     * Strict on the way out: uppercase, colon separated, `sha256:` prefixed.
     * [SslHelper.getCertificateHash] is the same digest in a different shape, and the shape is the
     * part a stricter implementation than ours would reject.
     */
    private fun formatFingerprint(certificate: Certificate): String =
        MessageDigest.getInstance("SHA-256")
            .digest(certificate.encoded)
            .joinToString(separator = ":", prefix = "sha256:") { "%02X".format(it) }

    /** Lenient on the way in: separators and case are not part of the identity. */
    private fun normalizeFingerprint(fingerprint: String): String =
        fingerprint.trim().lowercase().removePrefix("sha256:").replace(":", "")

    // Either side may offer, so both types are sent and received. A type missing from the supported
    // list means packets are dropped before we ever see them, silently, on both sides.
    override val supportedPacketTypes: Array<String> =
        arrayOf(PACKET_TYPE_AUDIOSTREAM, PACKET_TYPE_AUDIOSTREAM_REQUEST)
    override val outgoingPacketTypes: Array<String> =
        arrayOf(PACKET_TYPE_AUDIOSTREAM, PACKET_TYPE_AUDIOSTREAM_REQUEST)

    companion object {
        private const val PACKET_TYPE_AUDIOSTREAM = "kdeconnect.audiostream"
        private const val PACKET_TYPE_AUDIOSTREAM_REQUEST = "kdeconnect.audiostream.request"

        private const val LOG_TAG = "AudioStreamPlugin"

        private const val PROTOCOL_VERSION = 1
        private const val SAMPLE_RATE = 48000
        private const val MAX_CHANNELS = 2
        private const val TRANSPORT = "tls-tcp"
        private const val MAX_SESSIONS = 2

        private const val DIRECTION_TO_PEER = "to-peer"
        private const val DIRECTION_FROM_PEER = "from-peer"

        private const val STATS_INTERVAL_MS = 2000L

        const val DEVICE_ID_KEY: String = "deviceId"

        private val SUPPORTED_FRAME_MS = intArrayOf(5, 10, 20, 40, 60)
    }
}
