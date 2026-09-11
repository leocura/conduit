/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "session.h"

#include <algorithm>

#include <QRandomGenerator>

#include "codec/rtp.h"

namespace
{
/// Comfortably above any Opus frame we can produce at the profile bitrates.
constexpr qsizetype maxPayloadSize = 1500;
/// Past this, concealment is worse than the gap it hides. The buffer is rebuilt instead.
constexpr int maxConcealedFrames = 5;
/// PROTOCOL.md: on dtls-udp a receiver that stops getting RTP without a bye tears down anyway.
constexpr qint64 receiveTimeoutMs = 5000;
/// PROTOCOL.md: an offer nobody answers is abandoned, or it holds its direction for good.
constexpr qint64 offerTimeoutMs = 10000;
/// Headroom for the drift ratio running slow, which makes process() produce more than it consumed.
constexpr int resampleSlack = 64;
/// The lowest rate Opus produces anything usable at. An `update` asking for less gets this.
constexpr int minUsableBitrate = 8000;
}

Session::Direction Session::directionFromString(const QString &direction, bool *ok)
{
    if (direction == QLatin1String("to-peer")) {
        *ok = true;
        return Direction::ToPeer;
    }
    if (direction == QLatin1String("from-peer")) {
        *ok = true;
        return Direction::FromPeer;
    }
    *ok = false;
    return Direction::ToPeer;
}

QString Session::directionToString(Direction direction)
{
    return direction == Direction::ToPeer ? QStringLiteral("to-peer") : QStringLiteral("from-peer");
}

QString Session::stateToString(State state)
{
    switch (state) {
    case State::Offered:
        return QStringLiteral("offered");
    case State::Negotiated:
        return QStringLiteral("negotiated");
    case State::Closed:
        return QStringLiteral("closed");
    }
    return QStringLiteral("closed");
}

bool Session::localSends() const
{
    return offeredByUs == (direction == Direction::ToPeer);
}

std::uint32_t Session::primeFrames() const
{
    // One and a half quanta: the smallest fill that survives a late wakeup of the audio callback.
    // The jitter target is not in here - that is the JitterBuffer's, and counting it twice would
    // pay for the same delay in two places.
    return std::uint32_t(sampleRate * frameMs / 1000) * 3 / 2;
}

bool Session::startEngine(const QString &nodeName, const QString &description)
{
    engine = AudioEngine::create();
    if (!engine) {
        return false;
    }

    const AudioEngine::Format format{sampleRate, channels, frameMs};
    if (!engine->start(localSends() ? AudioEngine::Role::Capture : AudioEngine::Role::Playback, format, nodeName, description)) {
        engine.reset();
        return false;
    }

    prepareBuffers();
    return true;
}

void Session::prepareBuffers()
{
    const std::size_t frames = std::size_t(sampleRate * frameMs / 1000);
    m_pcm.assign(frames * std::size_t(channels), 0.0f);
    m_resampled.assign((frames + resampleSlack) * std::size_t(channels), 0.0f);

    if (!localSends()) {
        const AudioProfile::Profile profile = AudioProfile::forName(latencyProfile);
        m_jitter.start(sampleRate, frameMs, profile.jitterMs);
        m_drift.start(sampleRate, channels, frameMs, int(primeFrames()));
        prime();
        engine->resetStats();
    }
}

std::unique_ptr<AudioEngine> Session::releaseEngine()
{
    return std::move(engine);
}

bool Session::adoptEngine(std::unique_ptr<AudioEngine> existing, int engineSampleRate, int engineChannels, int engineFrameMs)
{
    if (!existing || !existing->isRunning() || existing->failed()) {
        return false;
    }
    // The buffers below are sized from the format, and the node cannot be reshaped while it runs.
    if (engineSampleRate != sampleRate || engineChannels != channels || engineFrameMs != frameMs) {
        return false;
    }

    engine = std::move(existing);

    // Whatever applications played into the node while nothing was carrying it away is stale by
    // definition. Draining is safe here: this thread is the ring's only consumer.
    if (RingBuffer *ring = engine->buffer()) {
        const std::uint32_t chunk = std::uint32_t(m_pcm.size() / std::size_t(channels ? channels : 1));
        while (ring->readable() > 0 && chunk > 0) {
            if (ring->read(m_pcm.data(), chunk) == 0) {
                break;
            }
        }
    }

    prepareBuffers();
    engine->resetStats();
    return true;
}

void Session::stopEngine()
{
    engine.reset();
}

bool Session::startMedia(const QHostAddress &peer, const QSslCertificate &peerCertificate, const QString &peerId)
{
    media = MediaTransport::create(transport);
    if (!media) {
        return false;
    }
    media->setPeerIdentity(peerCertificate, peerId);

    const QHostAddress local = MediaTransport::localAddressFor(peer);
    if (local.isNull()) {
        media.reset();
        return false;
    }

    if (!(offeredByUs ? media->listen(local, peer) : media->connectToPeer(local, peer, peerPort))) {
        media.reset();
        return false;
    }

    OpusCodec::Parameters parameters = OpusCodec::parametersFor(latencyProfile, sampleRate, channels, maxBitrate);
    // The negotiated frame duration wins over the profile's preference: it is what the peer agreed to
    parameters.frameMs = frameMs;
    parameters.fec = fec;
    if (!(localSends() ? m_opus.startEncoder(parameters) : m_opus.startDecoder(parameters))) {
        media.reset();
        return false;
    }
    if (localSends()) {
        const AudioProfile::Profile profile = AudioProfile::forName(latencyProfile);
        // Starting at the ceiling and coming down beats starting low and climbing: a link that can
        // carry the profile should sound right from the first second, not a minute in
        m_rate.start(profile.minBitrate, parameters.bitrate, parameters.bitrate);
        m_opusBitrate = m_rate.bitrate();
    }

    m_payload.assign(std::size_t(maxPayloadSize), 0);
    m_packet.assign(std::size_t(Rtp::headerSize + maxPayloadSize), 0);
    m_ssrc = QRandomGenerator::global()->generate();
    m_sequence = quint16(QRandomGenerator::global()->bounded(0x10000));
    m_timestamp = QRandomGenerator::global()->generate();
    m_arrival.start();
    return true;
}

void Session::prime()
{
    RingBuffer *ring = engine->buffer();
    const std::uint32_t chunk = std::uint32_t(sampleRate * frameMs / 1000);
    const std::uint32_t target = primeFrames();

    std::fill(m_pcm.begin(), m_pcm.end(), 0.0f);
    // A top-up, not a fixed write: prime() also runs after an outage, when the ring is not empty
    while (ring->readable() < target) {
        const std::uint32_t want = std::min(chunk, target - ring->readable());
        if (ring->write(m_pcm.data(), want) < want) {
            break;
        }
    }
}

void Session::pumpCapture()
{
    if (!engine || !localSends()) {
        return;
    }

    RingBuffer *ring = engine->buffer();
    const std::uint32_t frames = std::uint32_t(sampleRate * frameMs / 1000);
    const bool sending = media && media->isReady();

    while (ring->readable() >= frames) {
        ring->read(m_pcm.data(), frames);
        if (!sending) {
            // No socket yet: the samples are dropped rather than left to overflow the ring
            continue;
        }

        const int bytes = m_opus.encode(m_pcm.data(), m_payload.data(), int(maxPayloadSize));
        if (bytes <= 0) {
            continue;
        }

        Rtp::Header header;
        header.ssrc = m_ssrc;
        header.timestamp = m_timestamp;
        header.sequence = m_sequence;
        header.payloadType = Rtp::opusPayloadType;
        header.marker = m_marker;

        const qsizetype size = Rtp::pack(header, reinterpret_cast<const char *>(m_payload.data()), bytes, m_packet.data(), qsizetype(m_packet.size()));
        if (size > 0) {
            media->send(m_packet.data(), size);
            ++m_packetsSent;
        }

        ++m_sequence;
        m_timestamp += frames;
        m_marker = false;
    }
}

void Session::deliver(const QByteArray &packet)
{
    if (!engine || localSends()) {
        return;
    }

    Rtp::Header header;
    const char *payload = nullptr;
    qsizetype payloadSize = 0;
    if (!Rtp::unpack(packet.constData(), packet.size(), &header, &payload, &payloadSize)) {
        return;
    }
    if (header.payloadType != Rtp::opusPayloadType || payloadSize <= 0) {
        return;
    }

    if (!m_receiving) {
        m_receiving = true;
        m_remoteSsrc = header.ssrc;
        // The node has been running and starving since the session came up, because the media
        // handshake takes a moment. Those underruns belong to the handshake; the counters from here
        // on are the stream's.
        prime();
        engine->resetStats();
    } else if (header.ssrc != m_remoteSsrc) {
        return;
    }
    m_lastPacket.start();

    m_jitter.insert(header.sequence, header.timestamp, reinterpret_cast<const unsigned char *>(payload), int(payloadSize), m_arrival.elapsed());
    pumpPlayback();
}

void Session::pumpPlayback()
{
    if (!engine || localSends()) {
        return;
    }

    RingBuffer *ring = engine->buffer();
    const int frameSize = m_opus.frameSize();

    while (true) {
        const unsigned char *payload = nullptr;
        int size = 0;
        const unsigned char *fec = nullptr;
        int fecSize = 0;
        const JitterBuffer::Next next = m_jitter.pop(&payload, &size, &fec, &fecSize);
        if (next == JitterBuffer::Next::Nothing) {
            break;
        }

        int decoded = 0;
        if (next == JitterBuffer::Next::Packet) {
            m_consecutiveGaps = 0;
            decoded = m_opus.decode(payload, size, m_pcm.data(), frameSize);
        } else {
            // A gap this long is an outage, and concealing our way through it sounds worse than
            // admitting the buffer has to be rebuilt from whatever arrives next
            if (++m_consecutiveGaps > maxConcealedFrames) {
                m_jitter.reset();
                m_consecutiveGaps = 0;
                prime();
                break;
            }
            // Opus carries the previous frame's FEC in the next packet. Without that packet, or
            // without FEC in it, this is ordinary packet loss concealment.
            decoded = fec ? m_opus.decodeFec(fec, fecSize, m_pcm.data(), frameSize) : m_opus.decode(nullptr, 0, m_pcm.data(), frameSize);
            ++m_concealedFrames;
        }
        if (decoded <= 0) {
            continue;
        }

        if (m_muted) {
            std::fill_n(m_pcm.begin(), std::size_t(decoded) * std::size_t(channels), 0.0f);
        } else if (m_volume != 1.0f) {
            for (std::size_t i = 0; i < std::size_t(decoded) * std::size_t(channels); ++i) {
                m_pcm[i] *= m_volume;
            }
        }

        // Nothing is consuming the node - it is suspended, or the application recording from it let
        // go - and the ring has filled up. The audio thread is this ring's only reader, so the
        // surplus cannot be trimmed from here without racing it and replaying frames it has already
        // played out; what arrives is dropped instead until the reader has drained the backlog back
        // to the priming level, rather than left to delay every later frame by its size. The drift
        // estimate is left alone throughout: a stalled consumer is not a clock difference, and
        // integrating it would peg the correction at its bound.
        if (ring->writable() < std::uint32_t(decoded + resampleSlack)) {
            m_draining = true;
        }
        if (m_draining) {
            if (ring->readable() > primeFrames()) {
                ++m_overruns;
                continue;
            }
            m_draining = false;
        }
        m_drift.observe(ring->readable());

        const int resampled = m_drift.process(m_pcm.data(), decoded, m_resampled.data(), decoded + resampleSlack);
        if (resampled > 0) {
            ring->write(m_resampled.data(), std::uint32_t(resampled));
        }
    }
}

bool Session::receiveTimedOut() const
{
    if (transport != QLatin1String("dtls-udp")) {
        return false;
    }
    return m_receiving && m_lastPacket.isValid() && m_lastPacket.elapsed() > receiveTimeoutMs;
}

bool Session::offerTimedOut() const
{
    return state == State::Offered && m_offered.isValid() && m_offered.elapsed() > offerTimeoutMs;
}

bool Session::engineFailed() const
{
    return engine && engine->failed();
}

void Session::markOffered()
{
    m_offered.start();
}

void Session::setVolume(double volume)
{
    m_volume = float(qBound(0.0, volume, 1.0));
}

void Session::setMuted(bool muted)
{
    m_muted = muted;
}

void Session::setMaxBitrate(int bitrate)
{
    const AudioProfile::Profile profile = AudioProfile::forName(latencyProfile);
    maxBitrate = qBound(minUsableBitrate, bitrate, profile.maxBitrate);
    if (!localSends()) {
        return;
    }
    m_rate.setCeiling(maxBitrate);
    m_opus.setBitrate(m_rate.bitrate());
}

void Session::setLatencyProfile(const QString &profile)
{
    latencyProfile = profile;
    if (localSends()) {
        return;
    }
    m_jitter.setFloorMs(AudioProfile::forName(profile).jitterMs);
}

void Session::applyRemoteStats(quint64 received, quint64 lost)
{
    if (!localSends()) {
        return;
    }

    // A rate over the last report, not a total: an hour-old burst of loss must not keep the encoder
    // spending FEC bits or the rate control pinned at its floor for the rest of the session
    const quint64 arrived = received > m_remoteReceived ? received - m_remoteReceived : 0;
    const quint64 missing = lost > m_remoteLost ? lost - m_remoteLost : 0;
    m_remoteReceived = received;
    m_remoteLost = lost;

    const quint64 sent = arrived + missing;
    const int lossPercent = sent > 0 ? int(missing * 100 / sent) : 0;

    const int bitrate = m_rate.report(lossPercent);
    if (bitrate != m_opusBitrate) {
        m_opusBitrate = bitrate;
        m_opus.setBitrate(bitrate);
    }
    if (fec) {
        m_opus.setPacketLossPercent(lossPercent >= BitrateController::lossyPercent ? lossPercent : 0);
    }
}

int Session::bitrate() const
{
    return m_rate.bitrate();
}

Session::Stats Session::stats() const
{
    Stats stats;
    stats.packetsReceived = m_jitter.received();
    stats.packetsLost = m_jitter.lost();
    stats.packetsLate = m_jitter.late();
    stats.jitterMs = m_jitter.jitterMs();
    stats.bufferMs = m_jitter.heldMs() + (engine ? double(engine->buffer()->readable()) * 1000.0 / sampleRate : 0.0);
    stats.concealedMs = double(m_concealedFrames) * frameMs;
    stats.clockDriftPpm = m_drift.driftPpm();
    return stats;
}

QJsonObject Session::toJson() const
{
    QJsonObject object{
        {QLatin1String("sessionId"), id},
        {QLatin1String("direction"), directionToString(direction)},
        {QLatin1String("offeredByUs"), offeredByUs},
        {QLatin1String("localSends"), localSends()},
        {QLatin1String("state"), stateToString(state)},
        {QLatin1String("codec"), codec},
        {QLatin1String("sampleRate"), sampleRate},
        {QLatin1String("channels"), channels},
        {QLatin1String("frameMs"), frameMs},
        {QLatin1String("transport"), transport},
        {QLatin1String("latencyProfile"), latencyProfile},
        {QLatin1String("fec"), fec},
        {QLatin1String("maxBitrate"), maxBitrate},
        {QLatin1String("streamName"), streamName},
        {QLatin1String("peerPort"), peerPort},
        {QLatin1String("localPort"), media ? media->localPort() : 0},
        {QLatin1String("mediaReady"), media && media->isReady()},
        {QLatin1String("volume"), m_volume},
        {QLatin1String("muted"), m_muted},
    };

    if (engine) {
        object.insert(QLatin1String("xruns"), qint64(engine->xruns()));
        object.insert(QLatin1String("framesProcessed"), qint64(engine->frames()));
    }
    if (media && localSends()) {
        object.insert(QLatin1String("packetsSent"), qint64(m_packetsSent));
        object.insert(QLatin1String("bitrate"), m_rate.bitrate());
    }
    // The engine is what starts the jitter buffer, so before it exists these would be defaults
    // reported as measurements
    if (media && engine && !localSends()) {
        const Stats current = stats();
        object.insert(QLatin1String("packetsReceived"), qint64(current.packetsReceived));
        object.insert(QLatin1String("packetsLost"), qint64(current.packetsLost));
        object.insert(QLatin1String("packetsLate"), qint64(current.packetsLate));
        object.insert(QLatin1String("packetsDuplicated"), qint64(m_jitter.duplicated()));
        object.insert(QLatin1String("jitterMs"), current.jitterMs);
        object.insert(QLatin1String("bufferMs"), current.bufferMs);
        object.insert(QLatin1String("targetMs"), m_jitter.targetMs());
        object.insert(QLatin1String("concealedMs"), current.concealedMs);
        object.insert(QLatin1String("clockDriftPpm"), current.clockDriftPpm);
        object.insert(QLatin1String("overruns"), qint64(m_overruns));
    }

    return object;
}
