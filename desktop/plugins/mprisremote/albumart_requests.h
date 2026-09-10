/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>

/**
 * Who is waiting for which album art, and which URLs are not worth asking for again yet.
 *
 * Kept apart from AlbumArtCache because the two defects it answers are decisions, not I/O: whether
 * this lookup should put a request on the wire, and whether a response was asked for at all. That
 * makes them testable without a daemon, a device or a plugin.
 *
 * Dedup and terminal failure have to live together. Dedup alone turns a request storm into one
 * placeholder stuck on FETCHING forever; a failure state alone still storms.
 */
class AlbumArtRequests
{
public:
    /** What a lookup should do about a URL. */
    enum class Decision {
        /** Nothing is in flight and no backoff is pending: ask the phone. */
        Request,
        /** Someone else already asked. The caller has been added as a subscriber. */
        AlreadyFetching,
        /** It failed recently and its backoff has not expired. */
        FailedRecently,
    };

    Decision lookup(const QString &remoteUrl, const QString &player, const QDateTime &now)
    {
        auto inFlight = m_inFlight.find(remoteUrl);
        if (inFlight != m_inFlight.end()) {
            inFlight->insert(player);
            return Decision::AlreadyFetching;
        }

        auto failure = m_failures.constFind(remoteUrl);
        if (failure != m_failures.constEnd() && now < failure->retryAfter) {
            return Decision::FailedRecently;
        }

        m_inFlight.insert(remoteUrl, QSet<QString>{player});
        return Decision::Request;
    }

    /** A response for a URL nobody asked for is not a response, it is noise. */
    bool isInFlight(const QString &remoteUrl) const
    {
        return m_inFlight.contains(remoteUrl);
    }

    /**
     * Ends the request and hands back everyone to notify. Completion and error both fan out to all
     * of them, or a delegate that joined late waits forever on someone else's transfer.
     */
    QSet<QString> takeSubscribers(const QString &remoteUrl)
    {
        return m_inFlight.take(remoteUrl);
    }

    /** Returns when the URL may be asked for again. */
    QDateTime recordFailure(const QString &remoteUrl, const QDateTime &now)
    {
        auto &failure = m_failures[remoteUrl];
        failure.attempts = qMin(failure.attempts + 1, MAX_BACKOFF_STEPS);
        const qint64 delay = qMin(BASE_BACKOFF_SECONDS << (failure.attempts - 1), MAX_BACKOFF_SECONDS);
        failure.retryAfter = now.addSecs(delay);
        return failure.retryAfter;
    }

    QDateTime retryAfter(const QString &remoteUrl) const
    {
        return m_failures.value(remoteUrl).retryAfter;
    }

    void clearFailure(const QString &remoteUrl)
    {
        m_failures.remove(remoteUrl);
    }

private:
    struct Failure {
        int attempts = 0;
        QDateTime retryAfter;
    };

    static constexpr qint64 BASE_BACKOFF_SECONDS = 5;
    static constexpr qint64 MAX_BACKOFF_SECONDS = 300;
    static constexpr int MAX_BACKOFF_STEPS = 8;

    QHash<QString, QSet<QString>> m_inFlight;
    QHash<QString, Failure> m_failures;
};
