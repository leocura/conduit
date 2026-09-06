/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <QDtls>
#include <QTimer>
#include <QUdpSocket>

#include "transport/mediatransport.h"

/**
 * DTLS over UDP, the transport this plugin is built around.
 *
 * There is no DTLS cookie exchange: we know the peer's address from the device link before the
 * first datagram, so datagrams from anywhere else are dropped before OpenSSL sees them. A cookie
 * defends against a spoofed source address flooding us, which this filter already does, and it
 * would cost a QDtlsClientVerifier round trip on every session start.
 */
class DtlsTransport : public MediaTransport
{
    Q_OBJECT

public:
    explicit DtlsTransport(QObject *parent = nullptr);
    ~DtlsTransport() override;

    bool listen(const QHostAddress &local, const QHostAddress &peer) override;
    bool connectToPeer(const QHostAddress &local, const QHostAddress &peer, quint16 peerPort) override;

    quint16 localPort() const override;
    bool isReady() const override;
    void send(const char *packet, qsizetype size) override;

private:
    bool bindLocal(const QHostAddress &local);
    bool startDtls(QSslSocket::SslMode mode);
    void readDatagrams();
    void handleDatagram(const QByteArray &datagram, const QHostAddress &sender, quint16 senderPort);
    void continueHandshake(const QByteArray &datagram);
    void fail(const QString &reason);

    QUdpSocket *m_socket = nullptr;
    QDtls *m_dtls = nullptr;
    QTimer m_deadline;
    QHostAddress m_peerAddress;
    quint16 m_peerPort = 0;
    bool m_ready = false;
    bool m_failed = false;
};
