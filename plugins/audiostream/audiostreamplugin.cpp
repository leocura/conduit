/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "audiostreamplugin.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSslCertificate>
#include <QUuid>
#include <QVariantList>

#include <KPluginFactory>

#include <core/device.h>
#include <core/kdeconnectconfig.h>

#include "plugin_audiostream_debug.h"

K_PLUGIN_CLASS_WITH_JSON(AudioStreamPlugin, "kdeconnect_audiostream.json")

namespace
{
constexpr int protocolVersion = 1;
constexpr int sampleRate = 48000;
constexpr int maxChannels = 2;

QStringList supportedCodecs()
{
    return {QStringLiteral("opus"), QStringLiteral("pcm_s16le")};
}

QStringList supportedTransports()
{
    return {QStringLiteral("dtls-udp"), QStringLiteral("tls-tcp")};
}

int frameMsFor(const QString &latencyProfile)
{
    return latencyProfile == QLatin1String("low") ? 10 : 20;
}

int maxBitrateFor(const QString &latencyProfile)
{
    return latencyProfile == QLatin1String("balanced") ? 192000 : 160000;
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

void AudioStreamPlugin::connected()
{
    sendCapabilities();
}

void AudioStreamPlugin::sendCapabilities()
{
    NetworkPacket np(PACKET_TYPE_AUDIOSTREAM);
    np.set<QString>(QStringLiteral("event"), QStringLiteral("capabilities"));
    np.set<int>(QStringLiteral("protocol"), protocolVersion);
    np.set<QStringList>(QStringLiteral("codecs"), supportedCodecs());
    np.set<QStringList>(QStringLiteral("directions"), {QStringLiteral("send"), QStringLiteral("receive")});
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
    } else if (event == QLatin1String("bye")) {
        handleBye(np);
    } else {
        // Including "stats", which has nothing to drive until there is a media plane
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

    if (!supportedCodecs().contains(session.codec) || session.sampleRate != sampleRate || session.channels < 1 || session.channels > maxChannels
        || session.frameMs < 1) {
        refuseOffer(sessionId, QStringLiteral("unsupported-codec"));
        return;
    }
    if (!supportedTransports().contains(session.transport)) {
        refuseOffer(sessionId, QStringLiteral("no-transport"));
        return;
    }
    if (hasSessionSending(session.localSends())) {
        refuseOffer(sessionId, QStringLiteral("busy"));
        return;
    }

    session.state = Session::State::Negotiated;
    m_sessions.insert(sessionId, session);

    NetworkPacket answer(PACKET_TYPE_AUDIOSTREAM);
    answer.set<QString>(QStringLiteral("event"), QStringLiteral("answer"));
    answer.set<QString>(QStringLiteral("sessionId"), sessionId);
    answer.set<bool>(QStringLiteral("accepted"), true);
    answer.set<QString>(QStringLiteral("codec"), session.codec);
    answer.set<int>(QStringLiteral("sampleRate"), session.sampleRate);
    answer.set<int>(QStringLiteral("channels"), session.channels);
    answer.set<int>(QStringLiteral("frameMs"), session.frameMs);
    answer.set<QString>(QStringLiteral("transport"), session.transport);
    answer.set<int>(QStringLiteral("port"), 0);
    answer.set<QString>(QStringLiteral("certFingerprint"), formatFingerprint(KdeConnectConfig::instance().certificate()));
    answer.set<QString>(QStringLiteral("reason"), QString());
    sendPacket(answer);

    Q_EMIT sessionsChanged();

    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "accepted session" << sessionId << QJsonDocument(session.toJson()).toJson(QJsonDocument::Compact);
    closeSession(sessionId, QStringLiteral("transport-failed"), true);
}

void AudioStreamPlugin::handleAnswer(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end() || !it->offeredByUs || it->state != Session::State::Offered) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "answer for an unknown or already negotiated session" << sessionId;
        return;
    }

    if (!np.get<bool>(QStringLiteral("accepted"))) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "session" << sessionId << "refused:" << np.get<QString>(QStringLiteral("reason"));
        closeSession(sessionId, QStringLiteral("error"), false);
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
    if (np.get<QString>(QStringLiteral("codec")) != it->codec || np.get<int>(QStringLiteral("sampleRate")) != it->sampleRate
        || np.get<int>(QStringLiteral("channels")) != it->channels || np.get<int>(QStringLiteral("frameMs")) != it->frameMs
        || np.get<QString>(QStringLiteral("transport")) != it->transport) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "answer does not match the offer, tearing down" << sessionId;
        closeSession(sessionId, QStringLiteral("error"), true);
        return;
    }

    it->peerPort = quint16(np.get<int>(QStringLiteral("port")));
    it->state = Session::State::Negotiated;
    Q_EMIT sessionsChanged();

    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "negotiated session" << sessionId << QJsonDocument(it->toJson()).toJson(QJsonDocument::Compact);
    closeSession(sessionId, QStringLiteral("transport-failed"), true);
}

void AudioStreamPlugin::handleUpdate(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "update for an unknown session" << sessionId;
        return;
    }

    if (np.has(QStringLiteral("maxBitrate"))) {
        it->maxBitrate = np.get<int>(QStringLiteral("maxBitrate"));
    }
    if (np.has(QStringLiteral("latencyProfile"))) {
        it->latencyProfile = np.get<QString>(QStringLiteral("latencyProfile"));
    }
    Q_EMIT sessionsChanged();
}

void AudioStreamPlugin::handleBye(const NetworkPacket &np)
{
    const QString sessionId = np.get<QString>(QStringLiteral("sessionId"));
    if (!m_sessions.contains(sessionId)) {
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "bye for an unknown session" << sessionId;
        return;
    }

    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "peer ended session" << sessionId << "reason" << np.get<QString>(QStringLiteral("reason"));
    closeSession(sessionId, QString(), false);
}

QString AudioStreamPlugin::start(const QString &direction)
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
    const QString needed = session.localSends() ? QStringLiteral("receive") : QStringLiteral("send");
    if (!m_peer.directions.contains(needed)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: the peer cannot" << needed;
        return QString();
    }
    if (hasSessionSending(session.localSends())) {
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
    session.latencyProfile = QStringLiteral("low");
    session.frameMs = frameMsFor(session.latencyProfile);
    session.maxBitrate = maxBitrateFor(session.latencyProfile);
    session.fec = true;
    if (session.channels < 1) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "start: the peer accepts no channels";
        return QString();
    }

    NetworkPacket offer(PACKET_TYPE_AUDIOSTREAM_REQUEST);
    offer.set<QString>(QStringLiteral("event"), QStringLiteral("offer"));
    offer.set<QString>(QStringLiteral("sessionId"), session.id);
    offer.set<QString>(QStringLiteral("direction"), Session::directionToString(session.direction));
    offer.set<QString>(QStringLiteral("codec"), session.codec);
    offer.set<int>(QStringLiteral("sampleRate"), session.sampleRate);
    offer.set<int>(QStringLiteral("channels"), session.channels);
    offer.set<int>(QStringLiteral("frameMs"), session.frameMs);
    offer.set<QString>(QStringLiteral("transport"), session.transport);
    // We are not listening anywhere yet, and the peer is told so rather than left to time out
    offer.set<int>(QStringLiteral("port"), 0);
    offer.set<QString>(QStringLiteral("certFingerprint"), formatFingerprint(KdeConnectConfig::instance().certificate()));
    offer.set<QString>(QStringLiteral("latencyProfile"), session.latencyProfile);
    offer.set<bool>(QStringLiteral("fec"), session.fec);
    offer.set<int>(QStringLiteral("maxBitrate"), session.maxBitrate);

    m_sessions.insert(session.id, session);
    sendPacket(offer);
    Q_EMIT sessionsChanged();

    return session.id;
}

void AudioStreamPlugin::stop(const QString &sessionId)
{
    if (!m_sessions.contains(sessionId)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "stop: no session" << sessionId;
        return;
    }
    closeSession(sessionId, QStringLiteral("user-stopped"), true);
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

void AudioStreamPlugin::closeSession(const QString &sessionId, const QString &reason, bool tellPeer)
{
    if (tellPeer) {
        NetworkPacket np(PACKET_TYPE_AUDIOSTREAM_REQUEST);
        np.set<QString>(QStringLiteral("event"), QStringLiteral("bye"));
        np.set<QString>(QStringLiteral("sessionId"), sessionId);
        np.set<QString>(QStringLiteral("reason"), reason);
        sendPacket(np);
    }

    m_sessions.remove(sessionId);
    Q_EMIT sessionsChanged();
}

bool AudioStreamPlugin::hasSessionSending(bool localSends) const
{
    for (const Session &session : m_sessions) {
        if (session.localSends() == localSends) {
            return true;
        }
    }
    return false;
}

QByteArray AudioStreamPlugin::sessions() const
{
    QJsonArray array;
    for (const Session &session : m_sessions) {
        array += session.toJson();
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QString AudioStreamPlugin::dbusPath() const
{
    return QLatin1String("/modules/kdeconnect/devices/%1/audiostream").arg(device()->id());
}

#include "audiostreamplugin.moc"
#include "moc_audiostreamplugin.cpp"
