/*
 * SPDX-FileCopyrightText: 2013 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "uploadjob.h"

#include <KLocalizedString>

#include "core_debug.h"
#include "kdeconnectconfig.h"
#include "lanlinkprovider.h"
#include <daemon.h>

UploadJob::UploadJob(const NetworkPacket &networkPacket)
    : KJob()
    , m_networkPacket(networkPacket)
    , m_input(networkPacket.payload())
    , m_socket(nullptr)
{
}

void UploadJob::setSocket(QSslSocket *socket)
{
    m_socket = socket;
    m_socket->setParent(this);
}

void UploadJob::start()
{
    if (!m_networkPacket.hasPayload()) {
        // No actual payload to send (e.g. an empty file): nothing to do, even though m_input may
        // be a valid-but-empty QIODevice (SharePlugin::shareUrl() always attaches one). Complete
        // asynchronously (like a real transfer would) instead of synchronously, so we don't
        // re-enter the composite job's result handling while it may still be in the middle of
        // having subjobs added to it.
        QMetaObject::invokeMethod(this, "finishWithoutTransfer", Qt::QueuedConnection);
        return;
    }

    if (!m_input->open(QIODevice::ReadOnly)) {
        failLater(InputOpenFailed, i18n("Could not read the file to send"));
        return;
    }

    if (!m_socket) {
        failLater(NoSocket, i18n("No connection to send the file over"));
        return;
    }

    connect(m_input.data(), &QIODevice::aboutToClose, this, &UploadJob::aboutToClose);

    bytesUploaded = 0;
    setProcessedAmount(Bytes, bytesUploaded);

    connect(m_socket, &QSslSocket::encryptedBytesWritten, this, &UploadJob::encryptedBytesWritten);

    uploadNextPacket();
}

/**
 * Releases what the job owns and completes it on the next turn of the event loop. Callers connect to
 * result() after start() returns, so a synchronous emitResult() from start() is a completion nobody
 * hears - the same "job never finishes" the caller sees, one layer up.
 */
void UploadJob::failLater(int code, const QString &text)
{
    qCWarning(KDECONNECT_CORE) << "upload failed:" << text;

    setError(code);
    setErrorText(text);

    if (m_input) {
        m_input->close();
    }
    if (m_socket) {
        disconnect(m_socket, &QSslSocket::encryptedBytesWritten, this, &UploadJob::encryptedBytesWritten);
        m_socket->disconnectFromHost();
    }

    QMetaObject::invokeMethod(this, "emitDeferredResult", Qt::QueuedConnection);
}

void UploadJob::emitDeferredResult()
{
    if (m_finished) {
        return;
    }
    m_finished = true;
    emitResult();
}

void UploadJob::uploadNextPacket()
{
    qint64 bytesAvailable = m_input->bytesAvailable();

    if (bytesAvailable > 0) {
        qint64 bytesToSend = qMin(m_input->bytesAvailable(), (qint64)4096);
        bytesUploading = m_socket->write(m_input->read(bytesToSend));

        if (bytesUploading < 0) {
            // A write that failed mid-transfer used to close the input and reach aboutToClose(),
            // which reported success. The bytes never left, so this is an error like any other.
            disconnect(m_input.data(), &QIODevice::aboutToClose, this, &UploadJob::aboutToClose);
            failLater(WriteFailed, i18n("Failed to send the file"));
            return;
        }
    }

    if (bytesAvailable <= 0) {
        m_input->close();
        disconnect(m_socket, &QSslSocket::encryptedBytesWritten, this, &UploadJob::encryptedBytesWritten);
    }
}

void UploadJob::encryptedBytesWritten(qint64 /*bytes*/)
{
    if (m_socket->encryptedBytesToWrite() == 0) {
        bytesUploaded += bytesUploading;
        setProcessedAmount(Bytes, bytesUploaded);

        uploadNextPacket();
    }
}

void UploadJob::aboutToClose()
{
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_socket->disconnectFromHost();
    emitResult();
}

void UploadJob::finishWithoutTransfer()
{
    emitDeferredResult();
}

bool UploadJob::stop()
{
    if (m_input) {
        m_input->close();
    }

    return true;
}

const NetworkPacket UploadJob::getNetworkPacket()
{
    return m_networkPacket;
}

#include "moc_uploadjob.cpp"
