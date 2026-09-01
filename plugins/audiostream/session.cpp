/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "session.h"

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

QJsonObject Session::toJson() const
{
    return QJsonObject{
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
    };
}
