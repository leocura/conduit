/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "audiostreamplugin.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSslCertificate>
#include <QUuid>
#include <QVariantList>

#include <KLocalizedString>
#include <KNotification>
#include <KPluginFactory>

#include <core/device.h>
#include <core/kdeconnectconfig.h>

#include "codec/opuscodec.h"
#include "plugin_audiostream_debug.h"

K_PLUGIN_CLASS_WITH_JSON(AudioStreamPlugin, "kdeconnect_audiostream.json")

namespace
{
constexpr int protocolVersion = 1;
constexpr int sampleRate = 48000;
constexpr int maxChannels = 2;
/// Only used while no session sends; a sending session pumps at its own frame duration.
constexpr int idlePumpMs = 20;
/// PROTOCOL.md: the receiver reports roughly every two seconds.
constexpr int statsIntervalMs = 2000;
/// One per direction and no more. Each session owns an audio node and a socket, and a peer that can
/// ask for them without bound can ask for all of them.
constexpr int maxSessions = 2;

QStringList supportedCodecs()
{
    return {QStringLiteral("opus")};
}

QStringList supportedProfiles()
{
    return {QStringLiteral("low"), QStringLiteral("balanced"), QStringLiteral("stable")};
}

QStringList supportedTransports()
{
    return {QStringLiteral("dtls-udp"), QStringLiteral("tls-tcp")};
}

QString formatFingerprint(const QSslCertificate &certificate)
{
    const QByteArray digest = certificate.digest(QCryptographicHash::Sha256);
    QStringList bytes;
    bytes.reserve(digest.size());
    for (const char byte : digest) {
        bytes += QStringLiteral("%1").arg(uchar(byte), 2, 16, QLatin1Char('0')).toUpper();
    }
    return QStringLiteral("sha256:") + bytes.join(QLatin1Char(':'));
}

/**
 * One value per daemon process, shared by every device's plugin.
 *
 * It is what tells the two cases apart that are otherwise identical from inside a plugin being
 * constructed: a control link that dropped and came back, where a recorded intent is still live, and
 * a daemon that restarted, where honouring one would start somebody's audio unasked.
 */
/// Plugin config is plain INI, so one key per direction keeps it readable by hand.
QString intentKey(const QString &direction)
{
    return QStringLiteral("intent.") + direction;
}

QString daemonEpoch()
{
    static const QString epoch = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return epoch;
}

/// Lenient on the way in, strict on the way out: separators and case are not part of the identity.
QString normalizeFingerprint(const QString &fingerprint)
{
    QString normalized = fingerprint.trimmed().toLower();
    if (normalized.startsWith(QLatin1String("sha256:"))) {
        normalized.remove(0, 7);
    }
    normalized.remove(QLatin1Char(':'));
    return normalized;
}
}

AudioStreamPlugin::~AudioStreamPlugin()
{
    qDeleteAll(m_sessions);
    m_parkedEngines.clear();
}

void AudioStreamPlugin::parkEngine(Session *session)
{
    if (!session->engine) {
        return;
    }
    const QString direction = Session::directionToString(session->direction);
    discardParkedEngine(direction);
    m_parkedEngines.push_back(ParkedEngine{direction, session->releaseEngine(), session->sampleRate, session->channels, session->frameMs});
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "parked the audio node for" << direction << "so applications stay attached to it";
}

bool AudioStreamPlugin::adoptParkedEngine(Session *session)
{
    const QString direction = Session::directionToString(session->direction);
    for (auto it = m_parkedEngines.begin(); it != m_parkedEngines.end(); ++it) {
        if (it->direction != direction) {
            continue;
        }
        const bool adopted = session->adoptEngine(std::move(it->engine), it->sampleRate, it->channels, it->frameMs);
        m_parkedEngines.erase(it);
        if (adopted) {
            qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "resumed into the parked audio node for" << direction;
        }
        return adopted;
    }
    return false;
}

void AudioStreamPlugin::discardParkedEngine(const QString &direction)
{
    std::erase_if(m_parkedEngines, [&direction](const ParkedEngine &parked) {
        return parked.direction == direction;
    });
}

AudioStreamPlugin::AudioStreamPlugin(QObject *parent, const QVariantList &args)
    : KdeConnectPlugin(parent, args)
{
    m_pump.setTimerType(Qt::PreciseTimer);
    m_pump.setInterval(idlePumpMs);
    connect(&m_pump, &QTimer::timeout, this, &AudioStreamPlugin::pump);

    m_stats.setInterval(statsIntervalMs);
    connect(&m_stats, &QTimer::timeout, this, &AudioStreamPlugin::reportStats);
}

void AudioStreamPlugin::connected()
{
    loadIntents();

    // autoStart is a setting, not an intent: it means "always", so it is reasserted on every connect
    // rather than being remembered. A user intent that survived a drop is left exactly as it was.
    if (config()->getBool(QStringLiteral("autoStart"), false)) {
        const QString direction = config()->getString(QStringLiteral("defaultDirection"), QStringLiteral("to-peer"));
        if (!m_intents.isActive(direction)) {
            m_intents.set(direction, SessionIntents::Origin::AutoStart, daemonEpoch());
            saveIntent(direction);
        }
    }

    m_echoedCapabilities = false;
    sendCapabilities();
}

void AudioStreamPlugin::loadIntents()
{
    const QStringList directions{QStringLiteral("to-peer"), QStringLiteral("from-peer")};
    for (const QString &direction : directions) {
        m_intents.restore(direction, config()->getString(intentKey(direction), QString()), daemonEpoch());
    }
}

void AudioStreamPlugin::saveIntent(const QString &direction)
{
    config()->set(intentKey(direction), m_intents.serialized(direction));
}

void AudioStreamPlugin::honourIntents()
{
    if (!m_peer.valid) {
        return;
    }
    const QStringList directions = m_intents.activeDirections();
    for (const QString &direction : directions) {
        bool ok = false;
        const Session::Direction wanted = Session::directionFromString(direction, &ok);
        if (!ok) {
            continue;
        }
        bool running = false;
        for (const Session *session : std::as_const(m_sessions)) {
            if (session->direction == wanted) {
                running = true;
                break;
            }
        }
        if (!running) {
            startSession(direction, QString(), false);
        }
    }
}

void AudioStreamPlugin::scheduleRetry(const QString &direction, int delayMs)
{
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "retrying" << direction << "in" << delayMs << "ms";
    // `this` as context is not decoration: the plugin dies with the control link, and a retry that
    // outlived it would offer over a device that is gone.
    QTimer::singleShot(delayMs, this, [this, direction] {
        if (m_intents.isActive(direction)) {
            honourIntents();
        }
    });
}

QString AudioStreamPlugin::configuredProfile() const
{
    const QString profile = config()->getString(QStringLiteral("latencyProfile"), QStringLiteral("low"));
    return supportedProfiles().contains(profile) ? profile : QStringLiteral("low");
}

bool AudioStreamPlugin::receivingAllowed() const
{
    return config()->getBool(QStringLiteral("allowReceive"), true);
}

void AudioStreamPlugin::sendCapabilities()
{
    QStringList directions{QStringLiteral("send")};
    // Not advertising "receive" is how the setting stops the virtual source existing at all: the
    // peer then never offers us audio, so there is nothing to refuse later
    if (receivingAllowed()) {
        directions += QStringLiteral("receive");
    }

    NetworkPacket np(PACKET_TYPE_AUDIOSTREAM);
    np.set<QString>(QStringLiteral("event"), QStringLiteral("capabilities"));
    np.set<int>(QStringLiteral("protocol"), protocolVersion);
    np.set<QStringList>(QStringLiteral("codecs"), supportedCodecs());
    np.set<QStringList>(QStringLiteral("directions"), directions);
    np.set<QStringList>(QStringLiteral("transports"), supportedTransports());
    np.set<QVariantList>(QStringLiteral("sampleRates"), {sampleRate});
    np.set<int>(QStringLiteral("maxChannels"), maxChannels);
    np.set<QString>(QStringLiteral("role"), QStringLiteral("desktop"));
    sendPacket(np);
}

void AudioStreamPlugin::receivePacket(const NetworkPacket &np)
{
    const QString event = np.get<QString>(QStringLiteral("event"));

    if (event == QLatin1String("capabilities")) {
        handleCapabilities(np);
    } else if (event == QLatin1String("offer")) {
        handleOffer(np);
    } else if (event == QLatin1String("answer")) {
        handleAnswer(np);
    } else if (event == QLatin1String("update")) {
        handleUpdate(np);
    } else if (event == QLatin1String("stats")) {
        handleStats(np);
    } else if (event == QLatin1String("bye")) {
        handleBye(np);
    } else {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "ignoring event" << event;
    }
}

void AudioStreamPlugin::handleCapabilities(const NetworkPacket &np)
{
    m_peer.protocol = np.get<int>(QStringLiteral("protocol"));
    m_peer.codecs = np.get<QStringList>(QStringLiteral("codecs"));
    m_peer.directions = np.get<QStringList>(QStringLiteral("directions"));
    m_peer.transports = np.get<QStringList>(QStringLiteral("transports"));
    m_peer.maxChannels = np.get<int>(QStringLiteral("maxChannels"));
    m_peer.role = np.get<QString>(QStringLiteral("role"));

    m_peer.sampleRates.clear();
    const QVariantList rates = np.get<QVariantList>(QStringLiteral("sampleRates"));
    for (const QVariant &rate : rates) {
        m_peer.sampleRates += rate.toInt();
    }

    m_peer.valid = m_peer.protocol > 0 && !m_peer.codecs.isEmpty() && !m_peer.directions.isEmpty();
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "peer capabilities: protocol" << m_peer.protocol << "role" << m_peer.role << "codecs" << m_peer.codecs
                                           << "directions" << m_peer.directions << "transports" << m_peer.transports << "rates" << m_peer.sampleRates
                                           << "channels" << m_peer.maxChannels;

    // Our own capabilities went out from connected(), which can be before the peer's plugin is
    // registered for the packet type - and then Device drops it with no error and no retry, so the
    // feature is simply absent on one side. Answering once heals that whichever side lost it.
    if (!m_echoedCapabilities) {
        m_echoedCapabilities = true;
        sendCapabilities();
    }

    // This is the whole recovery path. The link coming back rebuilds the plugin, connected() reloads
    // the intent, and the peer's capabilities are the first moment an offer can legally be made. No
    // timer watches for the link: the link already has its own reconnect, and a second one layered
    // over it would only double-count.
    honourIntents();
}

void AudioStreamPlugin::handleOffer(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    if (sessionId.isEmpty()) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "offer without a session id";
        return;
    }
    if (m_sessions.contains(sessionId)) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "duplicate offer for" << sessionId;
        return;
    }

    const QString offered = np.get<QString>(QStringLiteral("certFingerprint"));
    if (normalizeFingerprint(offered) != normalizeFingerprint(formatFingerprint(device()->certificate()))) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "offer fingerprint does not match the paired certificate, refusing";
        refuseOffer(sessionId, QStringLiteral("denied"));
        return;
    }

    bool ok = false;
    Session session;
    session.id = sessionId;
    session.direction = Session::directionFromString(np.get<QString>(QStringLiteral("direction")), &ok);
    if (!ok) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "offer with an unknown direction";
        refuseOffer(sessionId, QStringLiteral("denied"));
        return;
    }

    session.codec = np.get<QString>(QStringLiteral("codec"));
    session.sampleRate = np.get<int>(QStringLiteral("sampleRate"));
    session.channels = np.get<int>(QStringLiteral("channels"));
    session.frameMs = np.get<int>(QStringLiteral("frameMs"));
    session.transport = np.get<QString>(QStringLiteral("transport"));
    session.latencyProfile = np.get<QString>(QStringLiteral("latencyProfile"), QStringLiteral("low"));
    session.fec = np.get<bool>(QStringLiteral("fec"));
    session.maxBitrate = np.get<int>(QStringLiteral("maxBitrate"));
    session.streamName = np.get<QString>(QStringLiteral("streamName"));
    session.peerPort = quint16(np.get<int>(QStringLiteral("port")));

    // Every one of these comes off the wire and is about to size a buffer or configure a codec. A
    // frame duration Opus cannot encode is the one that matters: unchecked it reaches
    // startEngine() as a sample count and asks for an allocation the size of whatever the peer sent.
    if (!supportedCodecs().contains(session.codec) || session.sampleRate != sampleRate || session.channels < 1 || session.channels > maxChannels
        || !AudioProfile::isSupportedFrameMs(session.frameMs)) {
        refuseOffer(sessionId, QStringLiteral("unsupported-codec"));
        return;
    }
    if (!supportedTransports().contains(session.transport)) {
        refuseOffer(sessionId, QStringLiteral("no-transport"));
        return;
    }
    if (!supportedProfiles().contains(session.latencyProfile)) {
        session.latencyProfile = QStringLiteral("low");
    }
    session.maxBitrate = qBound(0, session.maxBitrate, AudioProfile::forName(session.latencyProfile).maxBitrate);
    if (!session.localSends() && !receivingAllowed()) {
        refuseOffer(sessionId, QStringLiteral("denied"));
        return;
    }
    if (hasSessionSending(session.localSends()) || m_sessions.size() >= maxSessions) {
        refuseOffer(sessionId, QStringLiteral("busy"));
        return;
    }

    session.state = Session::State::Negotiated;
    Session *accepted = new Session(std::move(session));
    m_sessions.insert(sessionId, accepted);

    if (!startEngine(accepted)) {
        delete m_sessions.take(sessionId);
        refuseOffer(sessionId, QStringLiteral("no-audio-device"));
        return;
    }
    // Port 0 means the offerer has no media socket, so there is nothing to reach out to
    if (accepted->peerPort != 0 && !setupMedia(accepted)) {
        delete m_sessions.take(sessionId);
        refuseOffer(sessionId, QStringLiteral("no-transport"));
        return;
    }
    updatePump();

    NetworkPacket answer(PACKET_TYPE_AUDIOSTREAM);
    answer.set<QString>(QStringLiteral("event"), QStringLiteral("answer"));
    answer.set<QString>(QStringLiteral("sessionId"), sessionId);
    answer.set<bool>(QStringLiteral("accepted"), true);
    answer.set<QString>(QStringLiteral("codec"), accepted->codec);
    answer.set<int>(QStringLiteral("sampleRate"), accepted->sampleRate);
    answer.set<int>(QStringLiteral("channels"), accepted->channels);
    answer.set<int>(QStringLiteral("frameMs"), accepted->frameMs);
    answer.set<QString>(QStringLiteral("transport"), accepted->transport);
    answer.set<int>(QStringLiteral("port"), accepted->media ? accepted->media->localPort() : 0);
    answer.set<QString>(QStringLiteral("certFingerprint"), formatFingerprint(KdeConnectConfig::instance().certificate()));
    answer.set<QString>(QStringLiteral("reason"), QString());
    sendPacket(answer);

    notifySession(accepted, true);
    Q_EMIT sessionsChanged();

    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "accepted session" << sessionId << QJsonDocument(accepted->toJson()).toJson(QJsonDocument::Compact);
}

void AudioStreamPlugin::handleAnswer(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end() || !it.value()->offeredByUs || it.value()->state != Session::State::Offered) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "answer for an unknown or already negotiated session" << sessionId;
        return;
    }
    Session *session = it.value();

    if (!np.get<bool>(QStringLiteral("accepted"))) {
        const QString reason = np.get<QString>(QStringLiteral("reason"));
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "session" << sessionId << "refused:" << reason;

        const bool retry = reason == QLatin1String("no-transport") && session->transport == QLatin1String("dtls-udp") && !session->retriedTcp;
        const QString direction = Session::directionToString(session->direction);
        closeSession(sessionId, reason, false, retry ? IntentAction::Keep : IntentAction::Judge);
        if (retry) {
            startSession(direction, QStringLiteral("tls-tcp"), true);
        }
        return;
    }

    const QString answered = np.get<QString>(QStringLiteral("certFingerprint"));
    if (normalizeFingerprint(answered) != normalizeFingerprint(formatFingerprint(device()->certificate()))) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "answer fingerprint does not match the paired certificate, tearing down";
        closeSession(sessionId, QStringLiteral("error"), true);
        return;
    }

    // The answerer narrows, it never widens. We offer one concrete value per field, so anything
    // other than what we offered is the peer widening.
    if (np.get<QString>(QStringLiteral("codec")) != session->codec || np.get<int>(QStringLiteral("sampleRate")) != session->sampleRate
        || np.get<int>(QStringLiteral("channels")) != session->channels || np.get<int>(QStringLiteral("frameMs")) != session->frameMs
        || np.get<QString>(QStringLiteral("transport")) != session->transport) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "answer does not match the offer, tearing down" << sessionId;
        closeSession(sessionId, QStringLiteral("error"), true);
        return;
    }

    session->peerPort = quint16(np.get<int>(QStringLiteral("port")));
    session->state = Session::State::Negotiated;
    if (!startEngine(session)) {
        closeSession(sessionId, QStringLiteral("no-audio-device"), true);
        return;
    }
    updatePump();
    notifySession(session, true);

    // It got all the way to a stream, so whatever went wrong before does not count against the next
    // failure. Without this a link that flaps four times over an evening gives up on the fifth.
    m_intents.noteStreaming(Session::directionToString(session->direction));
    saveIntent(Session::directionToString(session->direction));

    Q_EMIT sessionsChanged();

    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "negotiated session" << sessionId << QJsonDocument(session->toJson()).toJson(QJsonDocument::Compact);
}

void AudioStreamPlugin::handleUpdate(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "update for an unknown session" << sessionId;
        return;
    }

    if (np.has(QStringLiteral("latencyProfile"))) {
        const QString profile = np.get<QString>(QStringLiteral("latencyProfile"));
        if (supportedProfiles().contains(profile)) {
            it.value()->setLatencyProfile(profile);
        }
    }
    if (np.has(QStringLiteral("maxBitrate"))) {
        it.value()->setMaxBitrate(np.get<int>(QStringLiteral("maxBitrate")));
    }
    if (np.has(QStringLiteral("volume"))) {
        it.value()->setVolume(np.get<double>(QStringLiteral("volume")));
    }
    if (np.has(QStringLiteral("muted"))) {
        it.value()->setMuted(np.get<bool>(QStringLiteral("muted")));
    }
    Q_EMIT sessionsChanged();
}

void AudioStreamPlugin::handleStats(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end() || !it.value()->localSends()) {
        return;
    }

    const qint64 received = np.get<qint64>(QStringLiteral("packetsReceived"));
    const qint64 lost = np.get<qint64>(QStringLiteral("packetsLost"));
    if (received < 0 || lost < 0) {
        return;
    }
    it.value()->applyRemoteStats(quint64(received), quint64(lost));

    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "stats for" << sessionId << "received" << received << "lost" << lost << "jitter"
                                           << np.get<double>(QStringLiteral("jitterMs")) << "ms buffer" << np.get<double>(QStringLiteral("bufferMs"))
                                           << "ms drift" << np.get<double>(QStringLiteral("clockDriftPpm")) << "ppm bitrate" << it.value()->bitrate();
    Q_EMIT sessionsChanged();
}

void AudioStreamPlugin::handleBye(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    if (!m_sessions.contains(sessionId)) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "bye for an unknown session" << sessionId;
        return;
    }

    const QString reason = np.get<QString>(QStringLiteral("reason"));
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "peer ended session" << sessionId << "reason" << reason;
    // The reason is not echoed back - the peer already knows - but it is what decides whether the
    // wish survives, so it must reach closeSession() rather than being logged and dropped.
    closeSession(sessionId, reason, false);
}

QString AudioStreamPlugin::start(const QString &direction)
{
    bool ok = false;
    Session::directionFromString(direction, &ok);
    if (!ok) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: direction must be to-peer or from-peer, got" << direction;
        return QString();
    }

    // Recorded before the offer goes out, and on purpose. If this attempt fails there has to be
    // something left that says the user still wants it, or the failure is also the end of the wish.
    m_intents.set(direction, SessionIntents::Origin::User, daemonEpoch());
    saveIntent(direction);

    return startSession(direction, QString(), false);
}

QString AudioStreamPlugin::startSession(const QString &direction, const QString &forcedTransport, bool retriedTcp)
{
    bool ok = false;
    Session session;
    session.direction = Session::directionFromString(direction, &ok);
    if (!ok) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: direction must be to-peer or from-peer, got" << direction;
        return QString();
    }
    if (!m_peer.valid) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: the peer has not advertised audiostream capabilities";
        return QString();
    }

    session.offeredByUs = true;
    session.retriedTcp = retriedTcp;
    const QString needed = session.localSends() ? QStringLiteral("receive") : QStringLiteral("send");
    if (!m_peer.directions.contains(needed)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: the peer cannot" << needed;
        return QString();
    }
    if (hasSessionSending(session.localSends()) || m_sessions.size() >= maxSessions) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: a session already exists in that direction";
        return QString();
    }

    for (const QString &codec : supportedCodecs()) {
        if (m_peer.codecs.contains(codec)) {
            session.codec = codec;
            break;
        }
    }
    for (const QString &transport : supportedTransports()) {
        if (!forcedTransport.isEmpty() && transport != forcedTransport) {
            continue;
        }
        if (m_peer.transports.contains(transport)) {
            session.transport = transport;
            break;
        }
    }
    if (session.codec.isEmpty() || session.transport.isEmpty() || !m_peer.sampleRates.contains(sampleRate)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: no common codec, transport or sample rate";
        return QString();
    }

    session.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    session.sampleRate = sampleRate;
    session.channels = qMin(maxChannels, m_peer.maxChannels);
    session.latencyProfile = configuredProfile();
    const AudioProfile::Profile profile = AudioProfile::forName(session.latencyProfile);
    session.frameMs = profile.frameMs;
    session.maxBitrate = profile.maxBitrate;
    session.fec = true;
    if (session.channels < 1) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: the peer accepts no channels";
        return QString();
    }

    const QString sessionId = session.id;
    Session *offered = new Session(std::move(session));
    m_sessions.insert(sessionId, offered);

    // We listen before the offer goes out, so the peer never has to guess whether we are up yet
    if (!setupMedia(offered)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: no media socket, offering without one";
    }

    NetworkPacket offer(PACKET_TYPE_AUDIOSTREAM_REQUEST);
    offer.set<QString>(QStringLiteral("event"), QStringLiteral("offer"));
    offer.set<QString>(QStringLiteral("sessionId"), sessionId);
    offer.set<QString>(QStringLiteral("direction"), Session::directionToString(offered->direction));
    offer.set<QString>(QStringLiteral("codec"), offered->codec);
    offer.set<int>(QStringLiteral("sampleRate"), offered->sampleRate);
    offer.set<int>(QStringLiteral("channels"), offered->channels);
    offer.set<int>(QStringLiteral("frameMs"), offered->frameMs);
    offer.set<QString>(QStringLiteral("transport"), offered->transport);
    offer.set<int>(QStringLiteral("port"), offered->media ? offered->media->localPort() : 0);
    offer.set<QString>(QStringLiteral("certFingerprint"), formatFingerprint(KdeConnectConfig::instance().certificate()));
    offer.set<QString>(QStringLiteral("latencyProfile"), offered->latencyProfile);
    offer.set<bool>(QStringLiteral("fec"), offered->fec);
    offer.set<int>(QStringLiteral("maxBitrate"), offered->maxBitrate);

    sendPacket(offer);
    offered->markOffered();
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "offered session" << sessionId << Session::directionToString(offered->direction) << offered->transport << "port"
                                           << (offered->media ? offered->media->localPort() : 0);
    // The pump is also what notices an offer nobody answers, so it runs from here and not only from
    // the point a session grows an engine
    updatePump();
    Q_EMIT sessionsChanged();

    return sessionId;
}

void AudioStreamPlugin::stop(const QString &sessionId)
{
    if (!m_sessions.contains(sessionId)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "stop: no session" << sessionId;
        return;
    }
    // Stop means stop. Without this the intent outlives the session and the next reconnect starts
    // the stream again, which is the bug autoStart-as-a-trigger had all along.
    closeSession(sessionId, QStringLiteral("user-stopped"), true, IntentAction::Clear);
}

void AudioStreamPlugin::setVolume(const QString &sessionId, double volume)
{
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "setVolume: no session" << sessionId;
        return;
    }

    it.value()->setVolume(volume);
    // PROTOCOL.md puts the gain at the receiver, so when we are the sender it is the peer's to apply
    if (it.value()->localSends()) {
        NetworkPacket np(PACKET_TYPE_AUDIOSTREAM_REQUEST);
        np.set<QString>(QStringLiteral("event"), QStringLiteral("update"));
        np.set<QString>(QStringLiteral("sessionId"), sessionId);
        np.set<double>(QStringLiteral("volume"), qBound(0.0, volume, 1.0));
        sendPacket(np);
    }
    Q_EMIT sessionsChanged();
}

void AudioStreamPlugin::setMuted(const QString &sessionId, bool muted)
{
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "setMuted: no session" << sessionId;
        return;
    }

    it.value()->setMuted(muted);
    if (it.value()->localSends()) {
        NetworkPacket np(PACKET_TYPE_AUDIOSTREAM_REQUEST);
        np.set<QString>(QStringLiteral("event"), QStringLiteral("update"));
        np.set<QString>(QStringLiteral("sessionId"), sessionId);
        np.set<bool>(QStringLiteral("muted"), muted);
        sendPacket(np);
    }
    Q_EMIT sessionsChanged();
}

/**
 * Plain language, not the wire word. `transport-failed` is what the protocol calls it and means
 * nothing to whoever is looking at the notification.
 */
static QString endedBecause(const QString &reason)
{
    if (reason == QLatin1String("transport-failed") || reason == QLatin1String("device-disconnected")) {
        return i18n("The connection was lost.");
    }
    if (reason == QLatin1String("no-audio-device")) {
        return i18n("The other device could not play the audio.");
    }
    if (reason == QLatin1String("denied") || reason == QLatin1String("unsupported-codec")) {
        return i18n("The two devices could not agree on a format.");
    }
    return i18n("The stream ended unexpectedly.");
}

void AudioStreamPlugin::notifySession(const Session *session, bool started, const QString &reason)
{
    const QString name = device()->name();
    QString text;
    if (session->localSends()) {
        text = started ? i18n("Playing audio on %1", name) : i18n("Stopped playing audio on %1", name);
    } else {
        text = started ? i18n("Receiving audio from %1", name) : i18n("Stopped receiving audio from %1", name);
    }

    // A stream that ends on its own leaves the user working out why from the silence. The one they
    // ended themselves needs no explanation, and giving one reads as a failure.
    if (!started && !reason.isEmpty() && reason != QLatin1String("user-stopped")) {
        text += QLatin1Char(' ') + endedBecause(reason);
    }

    KNotification *notification = new KNotification(QStringLiteral("audioStream"), KNotification::CloseOnTimeout, this);
    notification->setComponentName(QStringLiteral("conduit"));
    notification->setIconName(QStringLiteral("audio-speakers-symbolic"));
    notification->setTitle(name);
    notification->setText(text);
    notification->sendEvent();
}

void AudioStreamPlugin::refuseOffer(const QString &sessionId, const QString &reason)
{
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "refusing session" << sessionId << reason;

    NetworkPacket np(PACKET_TYPE_AUDIOSTREAM);
    np.set<QString>(QStringLiteral("event"), QStringLiteral("answer"));
    np.set<QString>(QStringLiteral("sessionId"), sessionId);
    np.set<bool>(QStringLiteral("accepted"), false);
    np.set<QString>(QStringLiteral("reason"), reason);
    sendPacket(np);
}

void AudioStreamPlugin::closeSession(const QString &sessionId, const QString &reason, bool tellPeer, IntentAction action)
{
    if (tellPeer) {
        NetworkPacket np(PACKET_TYPE_AUDIOSTREAM_REQUEST);
        np.set<QString>(QStringLiteral("event"), QStringLiteral("bye"));
        np.set<QString>(QStringLiteral("sessionId"), sessionId);
        np.set<QString>(QStringLiteral("reason"), reason);
        sendPacket(np);
    }

    // Read before the session is destroyed: the direction is the key the intent is filed under.
    const QString direction = m_sessions.contains(sessionId) ? Session::directionToString(m_sessions.value(sessionId)->direction) : QString();

    Session *session = m_sessions.take(sessionId);

    // Whether this teardown is expected to be recovered from decides two things at once: whether the
    // user is told the stream stopped, and whether their output device survives.
    const bool wanted = !direction.isEmpty() && m_intents.isActive(direction);
    const bool recoverable = wanted && action == IntentAction::Judge && !SessionIntents::reasonIsTerminal(reason);

    if (session && recoverable) {
        parkEngine(session);
    }

    // An offer that was refused never became a stream, so it is not something to tell the user
    // about - and neither is an interruption we are about to recover from.
    if (session && session->state == Session::State::Negotiated && !recoverable) {
        notifySession(session, false, reason);
    }
    delete session;
    updatePump();

    if (wanted) {
        switch (action) {
        case IntentAction::Keep:
            break;
        case IntentAction::Clear:
            m_intents.clear(direction);
            saveIntent(direction);
            discardParkedEngine(direction);
            break;
        case IntentAction::Judge:
            if (m_intents.noteFailure(direction, reason) == SessionIntents::Recovery::RetryAfter) {
                const int delay = m_intents.backoffMs(direction);
                saveIntent(direction);
                scheduleRetry(direction, delay);
            } else {
                qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "giving up on" << direction << "after" << reason;
                saveIntent(direction);
                // Nothing is coming back to adopt it, and holding an output device open that
                // nothing will ever carry away is worse than taking it away.
                discardParkedEngine(direction);
            }
            break;
        }
    } else if (!direction.isEmpty()) {
        discardParkedEngine(direction);
    }

    Q_EMIT sessionsChanged();
}

bool AudioStreamPlugin::hasSessionSending(bool localSends) const
{
    for (const Session *session : std::as_const(m_sessions)) {
        if (session->localSends() == localSends) {
            return true;
        }
    }
    return false;
}

bool AudioStreamPlugin::startEngine(Session *session)
{
    // Before creating anything: an application that was playing into the old node is still attached
    // to it, and a new node would be a different device they are not pointed at.
    if (adoptParkedEngine(session)) {
        return true;
    }

    const QString nodeName = QStringLiteral("conduit_%1_%2").arg(device()->id(), session->localSends() ? QStringLiteral("sink") : QStringLiteral("mic"));
    const QString description =
        session->localSends() ? QStringLiteral("Conduit: %1").arg(device()->name()) : QStringLiteral("Conduit: %1 (mic)").arg(device()->name());

    if (!session->startEngine(nodeName, description)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "could not create the audio node for session" << session->id;
        return false;
    }
    return true;
}

bool AudioStreamPlugin::setupMedia(Session *session)
{
    const QHostAddress peer = device()->getLocalIpAddress();
    if (peer.isNull()) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "the device link has no address to put a media socket next to";
        return false;
    }
    if (!session->startMedia(peer, device()->certificate(), device()->id())) {
        return false;
    }

    const QString sessionId = session->id;
    MediaTransport *media = session->media.get();

    connect(media, &MediaTransport::packetReceived, this, [this, sessionId](const QByteArray &packet) {
        auto it = m_sessions.find(sessionId);
        if (it != m_sessions.end()) {
            it.value()->deliver(packet);
        }
    });
    connect(media, &MediaTransport::ready, this, [this] {
        Q_EMIT sessionsChanged();
    });
    // Queued, because the transport is destroyed with the session and this runs from its own signal
    connect(
        media,
        &MediaTransport::failed,
        this,
        [this, sessionId] {
            if (m_sessions.contains(sessionId)) {
                closeSession(sessionId, QStringLiteral("transport-failed"), true);
            }
        },
        Qt::QueuedConnection);

    return true;
}

void AudioStreamPlugin::updatePump()
{
    if (m_sessions.isEmpty()) {
        m_pump.stop();
        m_stats.stop();
        return;
    }

    int interval = 0;
    bool receiving = false;
    for (const Session *session : std::as_const(m_sessions)) {
        if (!session->engine) {
            continue;
        }
        interval = interval == 0 ? session->frameMs : qMin(interval, session->frameMs);
        receiving = receiving || !session->localSends();
    }
    m_pump.setInterval(interval > 0 ? interval : idlePumpMs);
    m_pump.start();

    if (receiving) {
        m_stats.start();
    } else {
        m_stats.stop();
    }
}

void AudioStreamPlugin::pump()
{
    QList<QPair<QString, QString>> doomed;
    for (Session *session : std::as_const(m_sessions)) {
        session->pumpCapture();
        // A backstop only: a receiving session drains as the packets arrive, and reaches this only
        // when they have stopped arriving
        session->pumpPlayback();

        if (session->receiveTimedOut()) {
            doomed += {session->id, QStringLiteral("transport-failed")};
        } else if (session->engineFailed()) {
            doomed += {session->id, QStringLiteral("no-audio-device")};
        } else if (session->offerTimedOut()) {
            doomed += {session->id, QStringLiteral("error")};
        }
    }

    for (const auto &[sessionId, reason] : std::as_const(doomed)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "tearing down" << sessionId << reason;
        closeSession(sessionId, reason, true);
    }
}

void AudioStreamPlugin::reportStats()
{
    for (const Session *session : std::as_const(m_sessions)) {
        if (session->localSends() || !session->media || !session->engine) {
            continue;
        }

        const Session::Stats stats = session->stats();
        NetworkPacket np(PACKET_TYPE_AUDIOSTREAM);
        np.set<QString>(QStringLiteral("event"), QStringLiteral("stats"));
        np.set<QString>(QStringLiteral("sessionId"), session->id);
        np.set<qint64>(QStringLiteral("packetsReceived"), qint64(stats.packetsReceived));
        np.set<qint64>(QStringLiteral("packetsLost"), qint64(stats.packetsLost));
        np.set<qint64>(QStringLiteral("packetsLate"), qint64(stats.packetsLate));
        np.set<double>(QStringLiteral("jitterMs"), stats.jitterMs);
        np.set<double>(QStringLiteral("bufferMs"), stats.bufferMs);
        np.set<double>(QStringLiteral("concealedMs"), stats.concealedMs);
        np.set<double>(QStringLiteral("clockDriftPpm"), stats.clockDriftPpm);
        sendPacket(np);

        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "report" << session->id << "received" << stats.packetsReceived << "lost" << stats.packetsLost << "late"
                                               << stats.packetsLate << "jitter" << stats.jitterMs << "buffer" << stats.bufferMs << "concealed"
                                               << stats.concealedMs << "drift" << stats.clockDriftPpm << "xruns" << session->engine->xruns();
    }

    Q_EMIT sessionsChanged();
}

QByteArray AudioStreamPlugin::sessions() const
{
    QJsonArray array;
    for (const Session *session : std::as_const(m_sessions)) {
        array += session->toJson();
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QString AudioStreamPlugin::dbusPath() const
{
    return QLatin1String("/modules/conduit/devices/%1/audiostream").arg(device()->id());
}

#include "audiostreamplugin.moc"
#include "moc_audiostreamplugin.cpp"
