/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <QHash>
#include <QLatin1String>
#include <QString>
#include <QStringList>

/**
 * The standing wish for a stream in one direction, which is **not** the same thing as a session.
 *
 * A session is tied to a plugin instance, which is tied to the control link, which a phone on Wi-Fi
 * drops. The intent has to outlive all three or the stream never comes back; that is the whole of
 * Phase B in one sentence.
 *
 * Intent is recorded per direction, at most one each, matching PROTOCOL.md's two sessions per pair.
 * Nothing here knows what audio is, deliberately: the second consumer of this layer is what will say
 * whether the seam was drawn in the right place, and audio vocabulary here would prejudge that.
 */
class SessionIntents
{
public:
    /// Who wanted it. An automatic intent is recreated on every connect; a user one is not.
    enum class Origin {
        User,
        AutoStart,
    };

    /// What to do after an attempt to realise an intent failed.
    enum class Recovery {
        /// Try again once backoffMs() has passed.
        RetryAfter,
        /// The intent has been cleared: either the budget ran out or the peer said not to come back.
        GiveUp,
    };

    void set(const QString &direction, Origin origin, const QString &epoch)
    {
        Intent &intent = m_intents[direction];
        intent.origin = origin;
        intent.epoch = epoch;
        intent.attempts = 0;
    }

    void clear(const QString &direction)
    {
        m_intents.remove(direction);
    }

    bool isActive(const QString &direction) const
    {
        return m_intents.contains(direction);
    }

    Origin origin(const QString &direction) const
    {
        return m_intents.value(direction).origin;
    }

    QStringList activeDirections() const
    {
        QStringList directions = m_intents.keys();
        // Stable, so a caller that offers in a loop does it in the same order every time.
        directions.sort();
        return directions;
    }

    /**
     * Restores one direction from what was written to plugin config, dropping anything a previous
     * daemon recorded.
     *
     * The epoch is what separates the two cases that look identical from inside a plugin that is
     * being constructed: a link that dropped and came back, where the wish is still live, and a
     * daemon that restarted, where resuming somebody's audio unasked would be a surprise. Only
     * `autoStart` is allowed to mean "always", and it is a setting, not an intent.
     */
    void restore(const QString &direction, const QString &serialized, const QString &currentEpoch)
    {
        const qsizetype separator = serialized.indexOf(QLatin1Char(':'));
        if (separator <= 0) {
            return;
        }
        if (QStringView{serialized}.mid(separator + 1) != currentEpoch) {
            return;
        }
        const QStringView origin = QStringView{serialized}.left(separator);
        set(direction, origin == QLatin1String("user") ? Origin::User : Origin::AutoStart, currentEpoch);
    }

    /// The inverse of restore(). Empty when there is no intent, which is what clears the setting.
    QString serialized(const QString &direction) const
    {
        auto it = m_intents.constFind(direction);
        if (it == m_intents.constEnd()) {
            return QString();
        }
        return (it->origin == Origin::User ? QStringLiteral("user:") : QStringLiteral("auto:")) + it->epoch;
    }

    /// A stream that actually reached the wire earns a fresh budget.
    void noteStreaming(const QString &direction)
    {
        auto it = m_intents.find(direction);
        if (it != m_intents.end()) {
            it->attempts = 0;
        }
    }

    /**
     * Records that an attempt failed and says what happens next. A terminal reason clears the intent
     * however much budget was left: the peer has said not to come back, and spending four more
     * offers arguing with it is not recovery.
     */
    Recovery noteFailure(const QString &direction, const QString &reason)
    {
        auto it = m_intents.find(direction);
        if (it == m_intents.end()) {
            return Recovery::GiveUp;
        }
        if (reasonIsTerminal(reason)) {
            m_intents.remove(direction);
            return Recovery::GiveUp;
        }
        it->attempts++;
        if (it->attempts > MAX_ATTEMPTS) {
            m_intents.remove(direction);
            return Recovery::GiveUp;
        }
        return Recovery::RetryAfter;
    }

    /// Only meaningful straight after a RetryAfter.
    int backoffMs(const QString &direction) const
    {
        const int attempts = m_intents.value(direction).attempts;
        if (attempts < 1 || attempts > MAX_ATTEMPTS) {
            return BACKOFF_MS[MAX_ATTEMPTS - 1];
        }
        return BACKOFF_MS[attempts - 1];
    }

    /**
     * Reasons that mean "do not come back", from `bye` and from a refused `answer` alike.
     *
     * Everything else - a broken transport, an error, a peer whose plugin went away - is the link
     * being a link. Note what is **not** here: `device-disconnected` is recoverable, and in practice
     * barely arrives at all, because the packet announcing it travels over the link that just died.
     */
    static bool reasonIsTerminal(const QString &reason)
    {
        return reason == QLatin1String("user-stopped") || reason == QLatin1String("no-audio-device") || reason == QLatin1String("denied")
            || reason == QLatin1String("unsupported-codec");
    }

private:
    struct Intent {
        Origin origin = Origin::User;
        QString epoch;
        int attempts = 0;
    };

    /// Four tries inside about eighteen seconds: long enough to ride out a roaming Wi-Fi handover,
    /// short enough that a user watching the notification sees it resolve one way or the other.
    static constexpr int MAX_ATTEMPTS = 4;
    static constexpr int BACKOFF_MS[MAX_ATTEMPTS] = {1000, 2000, 5000, 10000};

    QHash<QString, Intent> m_intents;
};
