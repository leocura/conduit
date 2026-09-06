/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "mediatransport.h"

#include <QNetworkInterface>

#include "transport/dtlstransport.h"
#include "transport/tlstransport.h"

MediaTransport::MediaTransport(QObject *parent)
    : QObject(parent)
{
}

MediaTransport::~MediaTransport() = default;

std::unique_ptr<MediaTransport> MediaTransport::create(const QString &transport, QObject *parent)
{
    if (transport == QLatin1String("dtls-udp")) {
        return std::make_unique<DtlsTransport>(parent);
    }
    if (transport == QLatin1String("tls-tcp")) {
        return std::make_unique<TlsTransport>(parent);
    }
    return nullptr;
}

void MediaTransport::setPeerIdentity(const QSslCertificate &certificate, const QString &deviceId)
{
    m_peerCertificate = certificate;
    m_peerId = deviceId;
}

QHostAddress MediaTransport::localAddressFor(const QHostAddress &peer)
{
    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &interface : interfaces) {
        const QList<QNetworkAddressEntry> entries = interface.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            if (entry.ip().protocol() == peer.protocol() && peer.isInSubnet(entry.ip(), entry.prefixLength())) {
                return entry.ip();
            }
        }
    }
    return QHostAddress::Null;
}

#include "moc_mediatransport.cpp"
