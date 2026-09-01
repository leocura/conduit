/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <vector>

#include <QSslSocket>

#include "transport/mediatransport.h"

class QSslServer;

/**
 * TLS over TCP, for peers that cannot do DTLS. Same RTP packets, length prefixed per RFC 4571.
 *
 * This is a fallback and is expected to sound worse: one lost segment stalls every packet behind it
 * until the retransmission arrives, which is exactly the head-of-line blocking the media plane
 * exists to avoid.
 */
class TlsTransport : public MediaTransport
{
    Q_OBJECT

public:
    explicit TlsTransport(QObject *parent = nullptr);
    ~TlsTransport() override;

    bool listen(const QHostAddress &local, const QHostAddress &peer) override;
    bool connectToPeer(const QHostAddress &local, const QHostAddress &peer, quint16 peerPort) override;

    quint16 localPort() const override;
    bool isReady() const override;
    void send(const char *packet, qsizetype size) override;

private:
    QSslConfiguration configuration() const;
    void adopt(QSslSocket *socket);
    void encrypted();
    void readIncoming();
    void fail(const QString &reason);

    QSslServer *m_server = nullptr;
    QSslSocket *m_socket = nullptr;
    QHostAddress m_peerAddress;
    QByteArray m_incoming;
    std::vector<char> m_outgoing;
    bool m_ready = false;
    bool m_failed = false;
};
