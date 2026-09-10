/*
 * SPDX-FileCopyrightText: 2013 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#ifndef UPLOADJOB_H
#define UPLOADJOB_H

#include <KJob>

#include "server.h"
#include <QElapsedTimer>
#include <QIODevice>
#include <QSslSocket>
#include <QVariantMap>
#include <networkpacket.h>

class KDECONNECTCORE_EXPORT UploadJob : public KJob
{
    Q_OBJECT
public:
    /**
     * Terminal errors a caller can tell apart. KJob::UserDefinedError is where a job's own codes
     * start; anything below it belongs to KJob.
     */
    enum UploadError {
        InputOpenFailed = KJob::UserDefinedError + 1,
        NoSocket,
        WriteFailed,
    };

    explicit UploadJob(const NetworkPacket &networkPacket);

    void setSocket(QSslSocket *socket);
    void start() override;
    bool stop();
    const NetworkPacket getNetworkPacket();

private:
    void failLater(int code, const QString &text);

private:
    const NetworkPacket m_networkPacket;
    QSharedPointer<QIODevice> m_input;
    QSslSocket *m_socket;
    qint64 bytesUploading;
    qint64 bytesUploaded;

    const static quint16 MIN_PORT = 8828;
    const static quint16 MAX_PORT = 8853;

    bool m_finished = false;

private Q_SLOTS:
    void emitDeferredResult();
    void uploadNextPacket();
    void encryptedBytesWritten(qint64 bytes);
    void aboutToClose();
    void finishWithoutTransfer();
};

#endif // UPLOADJOB_H
