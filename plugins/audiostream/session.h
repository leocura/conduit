/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <memory>

#include <QJsonObject>
#include <QString>

#include "engine/audioengine.h"

/**
 * One negotiated stream. The wire fields are kept verbatim so that what we log and expose on D-Bus
 * is what was actually agreed, not what we would have preferred.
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

    QJsonObject toJson() const;

    QString id;
    Direction direction = Direction::ToPeer;
    bool offeredByUs = false;
    State state = State::Offered;

    QString codec;
    int sampleRate = 0;
    int channels = 0;
    int frameMs = 0;
    QString transport;
    QString latencyProfile;
    bool fec = false;
    int maxBitrate = 0;
    QString streamName;
    /// Where the peer listens for media. Zero until a transport exists.
    quint16 peerPort = 0;

    std::unique_ptr<AudioEngine> engine;
};
