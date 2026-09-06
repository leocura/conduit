/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <memory>

#include <QHostAddress>
#include <QObject>
#include <QSslCertificate>
#include <QString>

/**
 * The media socket of one session: RTP in, RTP out, nothing else.
 *
 * The offerer listens and the answerer reaches out, for both transports. That is the only role rule
 * there is, and it is the same rule the control plane already states: `port` in an offer is where
 * the offerer is already listening.
 */
class MediaTransport : public QObject
{
    Q_OBJECT

public:
    /// The media port range, inside the range the shipped ufw rule already opens.
    static constexpr quint16 firstPort = 8828;
    static constexpr quint16 lastPort = 8853;

    ~MediaTransport() override;

    /// Null when @p transport is not one we implement.
    static std::unique_ptr<MediaTransport> create(const QString &transport, QObject *parent = nullptr);

    /// The peer is authenticated against exactly this certificate. Anything else is a hard failure.
    void setPeerIdentity(const QSslCertificate &certificate, const QString &deviceId);

    /// The offerer's side: bind a media port and wait for @p peer to arrive.
    virtual bool listen(const QHostAddress &local, const QHostAddress &peer) = 0;
    /// The answerer's side: reach out to the port the offer advertised.
    virtual bool connectToPeer(const QHostAddress &local, const QHostAddress &peer, quint16 peerPort) = 0;

    /// What to advertise, or 0 when the peer does not need to know where we are.
    virtual quint16 localPort() const = 0;
    virtual bool isReady() const = 0;

    /// One RTP packet, from a caller-owned buffer. Discarded while the handshake is not finished.
    virtual void send(const char *packet, qsizetype size) = 0;

    /// The address on the interface that reaches @p peer. Null when none does.
    static QHostAddress localAddressFor(const QHostAddress &peer);

Q_SIGNALS:
    void ready();
    void failed(const QString &reason);
    void packetReceived(const QByteArray &packet);

protected:
    explicit MediaTransport(QObject *parent);

    QSslCertificate m_peerCertificate;
    QString m_peerId;
};
