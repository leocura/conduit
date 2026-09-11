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

#include "codec/bitratecontroller.h"
#include "codec/driftcompensator.h"
#include "codec/jitterbuffer.h"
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

    /// What the receiver reports back over the control plane, per PROTOCOL.md's `stats`.
    struct Stats {
        quint64 packetsReceived = 0;
        quint64 packetsLost = 0;
        quint64 packetsLate = 0;
        double jitterMs = 0.0;
        double bufferMs = 0.0;
        double concealedMs = 0.0;
        double clockDriftPpm = 0.0;
    };

    static Direction directionFromString(const QString &direction, bool *ok);
    static QString directionToString(Direction direction);
    static QString stateToString(State state);

    /// True when the audio flows out of this machine.
    bool localSends() const;

    /// A virtual sink when we send, a virtual source when we receive.
    bool startEngine(const QString &nodeName, const QString &description);
    void stopEngine();

    /**
     * Hands the running audio node over so it can outlive this session.
     *
     * The node is what applications are attached to. Destroying it on a teardown the intent expects
     * to recover from takes the user's output device away, PipeWire rescues every stream onto some
     * other sink, and when the stream comes back nothing moves them home - so the audio returns to
     * a device nobody is listening to. See the plugin's engine parking.
     */
    std::unique_ptr<AudioEngine> releaseEngine();

    /// Takes a node a previous session left running. False when the format does not match, in which
    /// case the caller must start a fresh one.
    bool adoptEngine(std::unique_ptr<AudioEngine> existing, int engineSampleRate, int engineChannels, int engineFrameMs);

    /// Socket and codec. The offerer listens, the answerer reaches out to @p peerPort.
    bool startMedia(const QHostAddress &peer, const QSslCertificate &peerCertificate, const QString &peerId);

    /// Drains the capture ring, encodes whole frames and puts them on the wire.
    void pumpCapture();
    /// Empties whatever the jitter buffer is ready to release into the playback ring.
    void pumpPlayback();
    /// One RTP packet off the wire, into the jitter buffer.
    void deliver(const QByteArray &packet);

    /// True once media was flowing and then stopped for longer than the protocol's 5 seconds.
    /// Only ever true on dtls-udp: TCP reports a broken transport as a socket error, and a sender
    /// with nothing playing into its sink is quiet rather than dead.
    bool receiveTimedOut() const;
    /// Starts the clock that offerTimedOut() reads. Called when the offer goes on the wire.
    void markOffered();
    /// True when the offer we sent has gone unanswered long enough to give the direction back.
    bool offerTimedOut() const;
    /// True when the audio node went away under us and the session has nowhere to put samples.
    bool engineFailed() const;

    /// Per-stream gain the receiver applies before playback, from `update`.
    void setVolume(double volume);
    void setMuted(bool muted);

    /// `update`'s ceiling: the rate control follows it down, and never climbs above it again.
    void setMaxBitrate(int bitrate);
    /// `update`'s latency profile. The receiver retargets its jitter buffer; the frame duration
    /// was negotiated and does not move, because it is the wire format.
    void setLatencyProfile(const QString &profile);

    /// One `stats` report from the receiver. Drives how much FEC the encoder spends bits on and
    /// where the rate control sits; the totals are turned into a rate over the last report here so
    /// that an hour-old burst of loss cannot keep either of them pinned.
    void applyRemoteStats(quint64 received, quint64 lost);
    int bitrate() const;

    Stats stats() const;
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
    /// Sizes the scratch buffers and restarts the jitter/drift machinery for the current format.
    void prepareBuffers();
    /// Decoded frames the ring is primed with, and what the drift compensator holds it at.
    std::uint32_t primeFrames() const;

    OpusCodec m_opus;
    JitterBuffer m_jitter;
    DriftCompensator m_drift;
    BitrateController m_rate;

    /// Started when the offer goes out, so an answer that never comes does not hold the direction.
    QElapsedTimer m_offered;
    quint64 m_remoteReceived = 0;
    quint64 m_remoteLost = 0;
    /// What the encoder was last told, so a report that changes nothing does not reconfigure it.
    int m_opusBitrate = 0;

    quint32 m_ssrc = 0;
    quint16 m_sequence = 0;
    quint32 m_timestamp = 0;
    bool m_marker = true;

    bool m_receiving = false;
    quint32 m_remoteSsrc = 0;
    QElapsedTimer m_lastPacket;
    QElapsedTimer m_arrival;

    float m_volume = 1.0f;
    bool m_muted = false;

    quint64 m_packetsSent = 0;
    quint64 m_concealedFrames = 0;
    quint64 m_overruns = 0;
    int m_consecutiveGaps = 0;
    /// Set when the playback ring overflows, held until the audio thread has drained it back down.
    bool m_draining = false;

    /// Preallocated at session start; the media path never grows a buffer while it runs.
    std::vector<float> m_pcm;
    std::vector<float> m_resampled;
    std::vector<unsigned char> m_payload;
    std::vector<char> m_packet;
};
