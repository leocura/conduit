/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <memory>
#include <vector>

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QSslCertificate>
#include <QString>

#include "codec/opuscodec.h"
#include "engine/audioengine.h"
#include "transport/mediatransport.h"

/**
 * One negotiated stream. The wire fields are kept verbatim so that what we log and expose on D-Bus
 * is what was actually agreed, not what we would have preferred.
 *
 * A session owns the whole media path for one direction: the audio node, the codec and the socket.
 * The plugin above it only ever speaks the control plane.
 */
class Session
{
public:
    /// As it travels on the wire: relative to whoever sent the offer.
    enum class Direction {
        ToPeer,
        FromPeer,
    };

    enum class State {
        Offered,
        Negotiated,
        Closed,
    };

    static Direction directionFromString(const QString &direction, bool *ok);
    static QString directionToString(Direction direction);
    static QString stateToString(State state);

    /// True when the audio flows out of this machine.
    bool localSends() const;

    /// A virtual sink when we send, a virtual source when we receive.
    bool startEngine(const QString &nodeName, const QString &description);
    void stopEngine();

    /// Socket and codec. The offerer listens, the answerer reaches out to @p peerPort.
    bool startMedia(const QHostAddress &peer, const QSslCertificate &peerCertificate, const QString &peerId);

    /// Drains the capture ring, encodes whole frames and puts them on the wire.
    void pumpCapture();
    /// One RTP packet off the wire, into the playback ring.
    void deliver(const QByteArray &packet);

    /// True once media was flowing and then stopped for longer than the protocol's 5 seconds.
    bool receiveTimedOut() const;

    QJsonObject toJson() const;

    QString id;
    Direction direction = Direction::ToPeer;
    bool offeredByUs = false;
    State state = State::Offered;
    /// Set once we have re-offered over tls-tcp, so we only ever do it once.
    bool retriedTcp = false;

    QString codec;
    int sampleRate = 0;
    int channels = 0;
    int frameMs = 0;
    QString transport;
    QString latencyProfile;
    bool fec = false;
    int maxBitrate = 0;
    QString streamName;
    /// Where the peer listens for media. Zero when it has no media socket.
    quint16 peerPort = 0;

    std::unique_ptr<AudioEngine> engine;
    std::unique_ptr<MediaTransport> media;

private:
    void prime();

    OpusCodec m_opus;

    quint32 m_ssrc = 0;
    quint16 m_sequence = 0;
    quint32 m_timestamp = 0;
    bool m_marker = true;

    bool m_receiving = false;
    quint32 m_remoteSsrc = 0;
    quint16 m_expected = 0;
    QElapsedTimer m_lastPacket;

    quint64 m_packetsSent = 0;
    quint64 m_packetsReceived = 0;
    quint64 m_packetsLost = 0;
    quint64 m_packetsLate = 0;

    /// Preallocated at session start; the media path never grows a buffer while it runs.
    std::vector<float> m_pcm;
    std::vector<unsigned char> m_payload;
    std::vector<char> m_packet;
};
