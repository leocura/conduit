/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <memory>
#include <vector>

#include <QHash>
#include <QList>
#include <QObject>
#include <QPair>
#include <QStringList>
#include <QTimer>

#include <core/kdeconnectplugin.h>

#include "session.h"
#include "sessionintent.h"

#define PACKET_TYPE_AUDIOSTREAM QStringLiteral("kdeconnect.audiostream")
#define PACKET_TYPE_AUDIOSTREAM_REQUEST QStringLiteral("kdeconnect.audiostream.request")

struct PeerCapabilities {
    bool valid = false;
    int protocol = 0;
    QStringList codecs;
    QStringList directions;
    QStringList transports;
    QList<int> sampleRates;
    int maxChannels = 0;
    QString role;
};

class AudioStreamPlugin : public KdeConnectPlugin
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.leocura.conduit.device.audiostream")
    Q_PROPERTY(QByteArray sessions READ sessions NOTIFY sessionsChanged)

public:
    AudioStreamPlugin(QObject *parent, const QVariantList &args);
    ~AudioStreamPlugin() override;

    void connected() override;
    void receivePacket(const NetworkPacket &np) override;
    QString dbusPath() const override;

    QByteArray sessions() const;

    /// @p direction is "to-peer" or "from-peer", from our point of view. Returns the session id,
    /// or an empty string if no offer could be made.
    Q_SCRIPTABLE QString start(const QString &direction);
    Q_SCRIPTABLE void stop(const QString &sessionId);

    /// Per-stream gain, 0.0 to 1.0. Applied by whichever end plays the audio, per PROTOCOL.md.
    Q_SCRIPTABLE void setVolume(const QString &sessionId, double volume);
    Q_SCRIPTABLE void setMuted(const QString &sessionId, bool muted);

Q_SIGNALS:
    Q_SCRIPTABLE void sessionsChanged();

private:
    void sendCapabilities();
    void handleCapabilities(const NetworkPacket &np);
    void handleOffer(const NetworkPacket &np);
    void handleAnswer(const NetworkPacket &np);
    void handleUpdate(const NetworkPacket &np);
    void handleStats(const NetworkPacket &np);
    void handleBye(const NetworkPacket &np);

    /// What closeSession() should do to the standing intent for the session's direction.
    enum class IntentAction {
        /// Decide from the reason: terminal clears it, anything else spends one attempt.
        Judge,
        /// An immediate re-offer is already under way; the budget is not the right tool for it.
        Keep,
        /// The user asked for this. No reason is terminal enough to need reading.
        Clear,
    };

    /**
     * An audio node kept alive between a recoverable teardown and the session that resumes it.
     *
     * At most two, one per direction. The format travels with it because a node cannot be reshaped
     * while it runs, so a re-offer that negotiated anything different has to start a fresh one.
     */
    struct ParkedEngine {
        QString direction;
        std::unique_ptr<AudioEngine> engine;
        int sampleRate = 0;
        int channels = 0;
        int frameMs = 0;
    };

    void parkEngine(Session *session);
    /// Hands a parked node to @p session if one fits. False means start a new one.
    bool adoptParkedEngine(Session *session);
    void discardParkedEngine(const QString &direction);

    void loadIntents();
    void saveIntent(const QString &direction);
    /// Offers for every direction wanted but not currently running. Safe to call repeatedly.
    void honourIntents();
    void scheduleRetry(const QString &direction, int delayMs);

    /// @p forcedTransport pins the transport for the tls-tcp re-offer; empty picks the first common one.
    QString startSession(const QString &direction, const QString &forcedTransport, bool retriedTcp);

    void refuseOffer(const QString &sessionId, const QString &reason);
    void closeSession(const QString &sessionId, const QString &reason, bool tellPeer, IntentAction action = IntentAction::Judge);
    bool hasSessionSending(bool localSends) const;

    /// Settings owned by kdeconnect_audiostream_config.qml.
    QString configuredProfile() const;
    bool receivingAllowed() const;
    /// @p reason is the teardown reason when @p started is false; empty when nobody said.
    void notifySession(const Session *session, bool started, const QString &reason = QString());

    bool startEngine(Session *session);
    bool setupMedia(Session *session);
    void updatePump();
    void pump();
    void reportStats();

    QHash<QString, Session *> m_sessions;
    PeerCapabilities m_peer;
    /// Outlives this plugin through the plugin config; see sessionintent.h for why it has to.
    SessionIntents m_intents;
    std::vector<ParkedEngine> m_parkedEngines;
    /// One answer per connection to the peer's `capabilities`, so the exchange cannot ping-pong.
    bool m_echoedCapabilities = false;

    QTimer m_pump;
    QTimer m_stats;
};
