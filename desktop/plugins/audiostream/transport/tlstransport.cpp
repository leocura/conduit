/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "transport/tlstransport.h"

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include <QSslConfiguration>
#include <QSslServer>

#include <core/kdeconnectconfig.h>

#include "codec/rtp.h"
#include "plugin_audiostream_debug.h"

namespace
{
/// One RTP packet plus its length prefix, with room for an Opus frame far larger than we send.
constexpr qsizetype maxFrameSize = Rtp::frameHeaderSize + Rtp::headerSize + 1500;
}

TlsTransport::TlsTransport(QObject *parent)
    : MediaTransport(parent)
    , m_outgoing(maxFrameSize)
{
}

TlsTransport::~TlsTransport() = default;

QSslConfiguration TlsTransport::configuration() const
{
    QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
    configuration.setLocalCertificate(KdeConnectConfig::instance().certificate());
    configuration.setPrivateKey(KdeConnectConfig::instance().privateKey());
    configuration.setCaCertificates({m_peerCertificate});
    configuration.setPeerVerifyMode(QSslSocket::VerifyPeer);
    return configuration;
}

bool TlsTransport::listen(const QHostAddress &local, const QHostAddress &peer)
{
    if (m_peerCertificate.isNull()) {
        return false;
    }

    m_peerAddress = peer;
    m_server = new QSslServer(this);
    m_server->setSslConfiguration(configuration());

    bool bound = false;
    for (quint16 port = firstPort; port <= lastPort && !bound; ++port) {
        bound = m_server->listen(local, port);
    }
    if (!bound) {
        qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "no free media port in" << firstPort << "-" << lastPort;
        delete m_server;
        m_server = nullptr;
        return false;
    }

    connect(m_server, &QTcpServer::pendingConnectionAvailable, this, [this] {
        while (QTcpSocket *pending = m_server->nextPendingConnection()) {
            QSslSocket *socket = qobject_cast<QSslSocket *>(pending);
            if (m_socket || !socket || !socket->peerAddress().isEqual(m_peerAddress, QHostAddress::TolerantConversion)) {
                pending->abort();
                pending->deleteLater();
                continue;
            }
            adopt(socket);
            encrypted();
        }
    });
    return true;
}

bool TlsTransport::connectToPeer(const QHostAddress &local, const QHostAddress &peer, quint16 peerPort)
{
    Q_UNUSED(local); // TCP picks our source port and the peer never needs to know it
    if (m_peerCertificate.isNull() || peerPort == 0) {
        return false;
    }

    m_peerAddress = peer;
    QSslSocket *socket = new QSslSocket(this);
    socket->setSslConfiguration(configuration());
    adopt(socket);
    connect(socket, &QSslSocket::encrypted, this, &TlsTransport::encrypted);
    socket->connectToHostEncrypted(peer.toString(), peerPort, m_peerId);
    return true;
}

void TlsTransport::adopt(QSslSocket *socket)
{
    m_socket = socket;
    socket->setParent(this);
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(socket, &QSslSocket::readyRead, this, &TlsTransport::readIncoming);
    connect(socket, &QSslSocket::disconnected, this, [this] {
        fail(QStringLiteral("media connection closed"));
    });
    connect(socket, &QSslSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError) {
        fail(socket->errorString());
    });
}

void TlsTransport::encrypted()
{
    if (m_socket->peerCertificate() != m_peerCertificate) {
        fail(QStringLiteral("peer certificate is not the one pinned at pairing"));
        m_socket->abort();
        return;
    }

    // This is what collects a peer that vanishes without closing, and it is the only thing that
    // does: PROTOCOL.md exempts tls-tcp from the RTP silence timeout, because a sender with nothing
    // playing into its sink is quiet rather than dead. The system default first probe is over two
    // hours away, so the interval is the control socket's, for the same reason it has one.
    m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, QVariant(1));
#ifdef TCP_KEEPIDLE
    const int fd = int(m_socket->socketDescriptor());
    if (fd >= 0) {
        int idle = 30;
        int intvl = 10;
        int cnt = 3;
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
    }
#endif

    m_ready = true;
    qCDebug(KDECONNECT_PLUGIN_AUDIOSTREAM) << "tls media connection established with" << m_socket->peerAddress() << m_socket->peerPort();
    Q_EMIT ready();
}

quint16 TlsTransport::localPort() const
{
    return m_server ? m_server->serverPort() : 0;
}

bool TlsTransport::isReady() const
{
    return m_ready;
}

void TlsTransport::send(const char *packet, qsizetype size)
{
    if (!m_ready) {
        return;
    }

    const qsizetype framed = Rtp::frame(packet, size, m_outgoing.data(), qsizetype(m_outgoing.size()));
    if (framed > 0) {
        m_socket->write(m_outgoing.data(), framed);
    }
}

void TlsTransport::readIncoming()
{
    m_incoming += m_socket->readAll();

    qsizetype consumed = 0;
    while (consumed < m_incoming.size()) {
        const char *packet = nullptr;
        qsizetype packetSize = 0;
        const qsizetype taken = Rtp::deframe(m_incoming.constData() + consumed, m_incoming.size() - consumed, &packet, &packetSize);
        if (taken == 0) {
            break;
        }
        consumed += taken;
        Q_EMIT packetReceived(QByteArray(packet, packetSize));
    }
    m_incoming.remove(0, consumed);
}

void TlsTransport::fail(const QString &reason)
{
    if (m_failed) {
        return;
    }
    m_failed = true;
    m_ready = false;
    qCWarning(KDECONNECT_PLUGIN_AUDIOSTREAM) << "tls media transport failed:" << reason;
    Q_EMIT failed(reason);
}

#include "moc_tlstransport.cpp"
