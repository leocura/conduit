/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include <QBuffer>
#include <QFile>
#include <QSignalSpy>
#include <QSslSocket>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTest>

#include <backends/lan/uploadjob.h>
#include <networkpacket.h>

/**
 * Every terminal error must reach the caller exactly once. Both halves of that matter: a job that
 * never completes leaves a transfer running forever, and a job that completes twice is the other
 * way to break the same contract.
 */
class TestUploadJob : public QObject
{
    Q_OBJECT
public:
    TestUploadJob()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

private:
    /** A payload whose device cannot be opened, standing in for a file pulled out from under us. */
    static NetworkPacket unreadablePacket(QSharedPointer<QIODevice> &input)
    {
        input = QSharedPointer<QIODevice>(new QFile(QStringLiteral("/nonexistent-directory-for-uploadjobtest/payload")));
        NetworkPacket np(QStringLiteral("kdeconnect.share.request"));
        np.setPayload(input, 128);
        return np;
    }

    static NetworkPacket readablePacket(QSharedPointer<QIODevice> &input)
    {
        auto *buffer = new QBuffer();
        buffer->setData(QByteArray(8192, 'x'));
        input = QSharedPointer<QIODevice>(buffer);
        NetworkPacket np(QStringLiteral("kdeconnect.share.request"));
        np.setPayload(input, buffer->data().size());
        return np;
    }

    /**
     * Asserts one completion and no second one. The wait after the first is what would catch a
     * queued emitResult() landing on top of a synchronous one.
     */
    static void verifySingleCompletion(QSignalSpy &result, QSignalSpy &finished)
    {
        QVERIFY(result.count() == 1 || result.wait(2000));
        QCOMPARE(result.count(), 1);
        QCOMPARE(finished.count(), 1);

        QVERIFY(!result.wait(250));
        QCOMPARE(result.count(), 1);
        QCOMPARE(finished.count(), 1);
    }

private Q_SLOTS:
    void testUnreadableInput()
    {
        QSharedPointer<QIODevice> input;
        auto np = unreadablePacket(input);

        auto *job = new UploadJob(np);
        job->setAutoDelete(false);
        // A socket is present, so the only thing that can fail is opening the payload.
        job->setSocket(new QSslSocket());

        QSignalSpy result(job, &KJob::result);
        QSignalSpy finished(job, &KJob::finished);
        job->start();

        verifySingleCompletion(result, finished);
        QCOMPARE(job->error(), static_cast<int>(UploadJob::InputOpenFailed));
        QVERIFY(!job->errorText().isEmpty());
        QVERIFY(!input->isOpen());

        delete job;
    }

    void testMissingSocket()
    {
        QSharedPointer<QIODevice> input;
        auto np = readablePacket(input);

        auto *job = new UploadJob(np);
        job->setAutoDelete(false);
        // setSocket() deliberately never called.

        QSignalSpy result(job, &KJob::result);
        QSignalSpy finished(job, &KJob::finished);
        job->start();

        verifySingleCompletion(result, finished);
        QCOMPARE(job->error(), static_cast<int>(UploadJob::NoSocket));
        QVERIFY(!job->errorText().isEmpty());
        // The payload was opened before the socket was checked; it must not be left open.
        QVERIFY(!input->isOpen());

        delete job;
    }

    /**
     * The branch that used to report success. The socket is never connected, so the first write
     * fails and none of the bytes left the machine.
     */
    void testWriteFailureMidTransfer()
    {
        QSharedPointer<QIODevice> input;
        auto np = readablePacket(input);

        auto *job = new UploadJob(np);
        job->setAutoDelete(false);
        job->setSocket(new QSslSocket());

        QSignalSpy result(job, &KJob::result);
        QSignalSpy finished(job, &KJob::finished);
        job->start();

        verifySingleCompletion(result, finished);
        QCOMPARE(job->error(), static_cast<int>(UploadJob::WriteFailed));
        QVERIFY(!job->errorText().isEmpty());
        QVERIFY(!input->isOpen());

        delete job;
    }

    /** The three failures have to be distinguishable, or a caller cannot tell them apart. */
    void testErrorCodesAreDistinct()
    {
        QVERIFY(static_cast<int>(UploadJob::InputOpenFailed) > static_cast<int>(KJob::UserDefinedError));
        QVERIFY(UploadJob::NoSocket != UploadJob::InputOpenFailed);
        QVERIFY(UploadJob::WriteFailed != UploadJob::NoSocket);
        QVERIFY(UploadJob::WriteFailed != UploadJob::InputOpenFailed);
    }

    /** An empty payload is not an error, and it still has to complete asynchronously, exactly once. */
    void testEmptyPayloadStillCompletesOnce()
    {
        auto *buffer = new QBuffer();
        auto input = QSharedPointer<QIODevice>(buffer);
        NetworkPacket np(QStringLiteral("kdeconnect.share.request"));
        np.setPayload(input, 0);

        auto *job = new UploadJob(np);
        job->setAutoDelete(false);

        QSignalSpy result(job, &KJob::result);
        QSignalSpy finished(job, &KJob::finished);
        job->start();
        // Nothing may have completed yet: callers connect to result() after start() returns.
        QCOMPARE(result.count(), 0);

        verifySingleCompletion(result, finished);
        QCOMPARE(job->error(), 0);

        delete job;
    }
};

QTEST_GUILESS_MAIN(TestUploadJob)

#include "uploadjobtest.moc"
