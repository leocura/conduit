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
/// Past this, concealment is worse than the gap it hides. The buffer is refilled instead.
constexpr int maxConcealedFrames = 5;
/// PROTOCOL.md: a receiver that stops getting RTP without a bye tears down anyway.
constexpr qint64 receiveTimeoutMs = 5000;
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

bool Session::startEngine(const QString &nodeName, const QString &description)
{
    engine = AudioEngine::create();
    if (!engine) {
        return false;
    }

    const AudioProfile::Profile profile = AudioProfile::forName(latencyProfile);
    AudioEngine::Format format{sampleRate, channels, frameMs, 0};
    if (!localSends()) {
        format.jitterMs = profile.jitterMs;
    }

    if (!engine->start(localSends() ? AudioEngine::Role::Capture : AudioEngine::Role::Playback, format, nodeName, description)) {
        engine.reset();
        return false;
    }

    m_pcm.assign(std::size_t(sampleRate * frameMs / 1000) * std::size_t(channels), 0.0f);
    if (!localSends()) {
        prime();
        engine->resetStats();
    }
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

    m_payload.assign(std::size_t(maxPayloadSize), 0);
    m_packet.assign(std::size_t(Rtp::headerSize + maxPayloadSize), 0);
    m_ssrc = QRandomGenerator::global()->generate();
    m_sequence = quint16(QRandomGenerator::global()->bounded(0x10000));
    m_timestamp = QRandomGenerator::global()->generate();
    return true;
}

void Session::prime()
{
    const AudioProfile::Profile profile = AudioProfile::forName(latencyProfile);
    const std::uint32_t chunk = std::uint32_t(sampleRate * frameMs / 1000);
    const std::uint32_t target = std::uint32_t(sampleRate * profile.jitterMs / 1000);

    std::fill(m_pcm.begin(), m_pcm.end(), 0.0f);
    for (std::uint32_t written = 0; written < target; written += chunk) {
        engine->buffer()->write(m_pcm.data(), chunk);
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
        m_expected = header.sequence;
    } else if (header.ssrc != m_remoteSsrc) {
        return;
    }
    m_lastPacket.start();
    ++m_packetsReceived;

    // Reordering is not repaired here; Phase 4 is where a real jitter buffer reinserts within a window
    const qint16 gap = qint16(header.sequence - m_expected);
    if (gap < 0) {
        ++m_packetsLate;
        return;
    }

    RingBuffer *ring = engine->buffer();
    const int frameSize = m_opus.frameSize();
    // A gap long enough to drain the buffer costs us the whole jitter target, so rebuild it
    if (ring->readable() == 0) {
        prime();
    }

    for (int concealed = 0; concealed < std::min(int(gap), maxConcealedFrames); ++concealed) {
        if (m_opus.decode(nullptr, 0, m_pcm.data(), frameSize) == frameSize) {
            ring->write(m_pcm.data(), std::uint32_t(frameSize));
        }
    }
    m_packetsLost += quint64(gap);

    const int decoded = m_opus.decode(reinterpret_cast<const unsigned char *>(payload), int(payloadSize), m_pcm.data(), frameSize);
    if (decoded > 0) {
        ring->write(m_pcm.data(), std::uint32_t(decoded));
    }
    m_expected = quint16(header.sequence + 1);
}

bool Session::receiveTimedOut() const
{
    return m_receiving && m_lastPacket.isValid() && m_lastPacket.elapsed() > receiveTimeoutMs;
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
    };

    if (engine) {
        object.insert(QLatin1String("xruns"), qint64(engine->xruns()));
        object.insert(QLatin1String("framesProcessed"), qint64(engine->frames()));
    }
    if (media) {
        object.insert(QLatin1String("packetsSent"), qint64(m_packetsSent));
        object.insert(QLatin1String("packetsReceived"), qint64(m_packetsReceived));
        object.insert(QLatin1String("packetsLost"), qint64(m_packetsLost));
        object.insert(QLatin1String("packetsLate"), qint64(m_packetsLate));
    }

    return object;
}
