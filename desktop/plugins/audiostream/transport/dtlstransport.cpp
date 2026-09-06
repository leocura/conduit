/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "transport/dtlstransport.h"

#include <QNetworkDatagram>
#include <QSslCipher>
#include <QSslConfiguration>

#include <core/kdeconnectconfig.h>

#include "plugin_audiostream_debug.h"

namespace
{
/// A handshake that has not finished by now is not going to.
constexpr int handshakeDeadlineMs = 15000;
/// Below the smallest Ethernet or Wi-Fi MTU we could plausibly be on, minus IP and UDP headers.
constexpr quint16 mtuHint = 1200;
}

DtlsTransport::DtlsTransport(QObject *parent)
    : MediaTransport(parent)
{
    m_deadline.setSingleShot(true);
    m_deadline.setInterval(handshakeDeadlineMs);
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        fail(QStringLiteral("dtls handshake timed out"));
    });
}

DtlsTransport::~DtlsTransport()
{
    if (m_dtls && m_socket && m_dtls->isConnectionEncrypted()) {
        m_dtls->shutdown(m_socket);
    }
}

bool DtlsTransport::bindLocal(const QHostAddress &local)
{
    m_socket = new QUdpSocket(this);
    for (quint16 port = firstPort; port <= lastPort; ++port) {
        if (m_socket->bind(local, port)) {
            connect(m_socket, &QUdpSocket::readyRead, this, &DtlsTransport::readDatagrams);
            return true;
        }
    }

    qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "no free media port in" << firstPort << "-" << lastPort;
    delete m_socket;
    m_socket = nullptr;
    return false;
}

bool DtlsTransport::startDtls(QSslSocket::SslMode mode)
{
    QSslConfiguration configuration = QSslConfiguration::defaultDtlsConfiguration();
    configuration.setLocalCertificate(KdeConnectConfig::instance().certificate());
    configuration.setPrivateKey(KdeConnectConfig::instance().privateKey());
    configuration.setCaCertificates({m_peerCertificate});
    configuration.setPeerVerifyMode(QSslSocket::VerifyPeer);
    // We filter datagrams by source address instead, and a cookie exchange would only add a round
    // trip to every session start
    configuration.setDtlsCookieVerificationEnabled(false);

    m_dtls = new QDtls(mode, this);
    m_dtls->setDtlsConfiguration(configuration);
    m_dtls->setMtuHint(mtuHint);
    connect(m_dtls, &QDtls::handshakeTimeout, this, [this] {
        m_dtls->handleTimeout(m_socket);
    });

    m_deadline.start();
    return true;
}

bool DtlsTransport::listen(const QHostAddress &local, const QHostAddress &peer)
{
    if (m_peerCertificate.isNull()) {
        return false;
    }
    if (!bindLocal(local)) {
        return false;
    }

    m_peerAddress = peer;
    // The answerer's source port is whatever it bound; we learn it from its first datagram
    return startDtls(QSslSocket::SslServerMode);
}

bool DtlsTransport::connectToPeer(const QHostAddress &local, const QHostAddress &peer, quint16 peerPort)
{
    if (m_peerCertificate.isNull() || peerPort == 0) {
        return false;
    }
    if (!bindLocal(local)) {
        return false;
    }

    m_peerAddress = peer;
    m_peerPort = peerPort;
    if (!startDtls(QSslSocket::SslClientMode)) {
        return false;
    }

    m_dtls->setPeer(peer, peerPort, m_peerId);
    if (!m_dtls->doHandshake(m_socket)) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "could not start the dtls handshake:" << m_dtls->dtlsErrorString();
        return false;
    }
    return true;
}

quint16 DtlsTransport::localPort() const
{
    return m_socket ? m_socket->localPort() : 0;
}

bool DtlsTransport::isReady() const
{
    return m_ready;
}

void DtlsTransport::send(const char *packet, qsizetype size)
{
    if (!m_ready) {
        return;
    }
    m_dtls->writeDatagramEncrypted(m_socket, QByteArray::fromRawData(packet, size));
}

void DtlsTransport::readDatagrams()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_socket->receiveDatagram();
        handleDatagram(datagram.data(), datagram.senderAddress(), quint16(datagram.senderPort()));
    }
}

void DtlsTransport::handleDatagram(const QByteArray &datagram, const QHostAddress &sender, quint16 senderPort)
{
    // The session is already on its way down and QDtls has been aborted; feeding it more would only
    // walk it back into doHandshake() on a dead context
    if (m_failed) {
        return;
    }
    if (!sender.isEqual(m_peerAddress, QHostAddress::TolerantConversion)) {
        return;
    }
    if (m_peerPort != 0 && senderPort != m_peerPort) {
        return;
    }

    if (m_dtls->handshakeState() != QDtls::HandshakeComplete) {
        if (m_peerPort == 0) {
            m_peerPort = senderPort;
            m_dtls->setPeer(m_peerAddress, m_peerPort, m_peerId);
        }
        continueHandshake(datagram);
        return;
    }

    const QByteArray plain = m_dtls->decryptDatagram(m_socket, datagram);
    if (plain.isEmpty()) {
        return;
    }
    Q_EMIT packetReceived(plain);
}

void DtlsTransport::continueHandshake(const QByteArray &datagram)
{
    if (m_dtls->doHandshake(m_socket, datagram)) {
        if (m_dtls->handshakeState() != QDtls::HandshakeComplete) {
            return;
        }
        if (m_dtls->dtlsConfiguration().peerCertificate() != m_peerCertificate) {
            m_dtls->abortHandshake(m_socket);
            fail(QStringLiteral("peer certificate is not the one pinned at pairing"));
            return;
        }

        m_deadline.stop();
        m_ready = true;
        qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "dtls established with" << m_peerAddress << m_peerPort << m_dtls->sessionCipher().name();
        Q_EMIT ready();
        return;
    }

    // Verification failure lands here too, and is never resumed: the certificate was pinned when
    // the user paired, so a mismatch is an attack or a reinstall, not a prompt
    fail(m_dtls->dtlsErrorString());
}

void DtlsTransport::fail(const QString &reason)
{
    if (m_failed) {
        return;
    }
    m_failed = true;
    m_deadline.stop();
    m_ready = false;
    qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "dtls transport failed:" << reason;
    Q_EMIT failed(reason);
}

#include "moc_dtlstransport.cpp"
