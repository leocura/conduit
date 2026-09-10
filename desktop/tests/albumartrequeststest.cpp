/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include <QTest>

#include <plugins/mprisremote/albumart_requests.h>

/**
 * A4's two halves, which are one defect: repeated lookups must produce one request, and a request
 * that ends badly must end. Dedup without a terminal failure turns a request storm into a
 * placeholder stuck forever; a failure state without dedup still storms.
 */
class TestAlbumArtRequests : public QObject
{
    Q_OBJECT

private:
    static QDateTime epoch()
    {
        return QDateTime::fromSecsSinceEpoch(1000000, QTimeZone::UTC);
    }

private Q_SLOTS:
    /** Opening an mpris-heavy page repaints every delegate; the phone must be asked once. */
    void testRepeatedLookupsAcrossDelegatesRequestOnce()
    {
        AlbumArtRequests requests;
        const QString url = QStringLiteral("file:///art.jpg");
        const QDateTime now = epoch();

        QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), now), AlbumArtRequests::Decision::Request);
        for (int i = 0; i < 20; ++i) {
            QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), now), AlbumArtRequests::Decision::AlreadyFetching);
        }
        QCOMPARE(requests.lookup(url, QStringLiteral("spotify"), now), AlbumArtRequests::Decision::AlreadyFetching);
        QCOMPARE(requests.lookup(url, QStringLiteral("firefox"), now), AlbumArtRequests::Decision::AlreadyFetching);

        // One transfer, and every delegate that asked is notified by it.
        const QSet<QString> subscribers = requests.takeSubscribers(url);
        QCOMPARE(subscribers.size(), 3);
        QVERIFY(subscribers.contains(QStringLiteral("vlc")));
        QVERIFY(subscribers.contains(QStringLiteral("spotify")));
        QVERIFY(subscribers.contains(QStringLiteral("firefox")));

        QVERIFY(!requests.isInFlight(url));
    }

    void testDifferentUrlsAreIndependent()
    {
        AlbumArtRequests requests;
        const QDateTime now = epoch();

        QCOMPARE(requests.lookup(QStringLiteral("a"), QStringLiteral("vlc"), now), AlbumArtRequests::Decision::Request);
        QCOMPARE(requests.lookup(QStringLiteral("b"), QStringLiteral("vlc"), now), AlbumArtRequests::Decision::Request);
        QCOMPARE(requests.lookup(QStringLiteral("a"), QStringLiteral("vlc"), now), AlbumArtRequests::Decision::AlreadyFetching);
    }

    /** A response for something nobody asked for must not be able to write into the cache. */
    void testUnsolicitedUrlIsNotInFlight()
    {
        AlbumArtRequests requests;
        QVERIFY(!requests.isInFlight(QStringLiteral("file:///never-asked-for.jpg")));

        requests.lookup(QStringLiteral("asked"), QStringLiteral("vlc"), epoch());
        QVERIFY(requests.isInFlight(QStringLiteral("asked")));
        QVERIFY(!requests.isInFlight(QStringLiteral("file:///never-asked-for.jpg")));
    }

    /** One failure, everyone waiting told, and no retry before the backoff expires. */
    void testFailureIsTerminalAndBacksOff()
    {
        AlbumArtRequests requests;
        const QString url = QStringLiteral("file:///broken.jpg");
        const QDateTime now = epoch();

        requests.lookup(url, QStringLiteral("vlc"), now);
        requests.lookup(url, QStringLiteral("spotify"), now);

        const QSet<QString> subscribers = requests.takeSubscribers(url);
        QCOMPARE(subscribers.size(), 2);
        const QDateTime retryAfter = requests.recordFailure(url, now);
        QVERIFY(retryAfter > now);

        // Inside the backoff the URL is refused, not re-requested.
        QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), now), AlbumArtRequests::Decision::FailedRecently);
        QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), retryAfter.addSecs(-1)), AlbumArtRequests::Decision::FailedRecently);
        QVERIFY(!requests.isInFlight(url));

        // Once it expires, one retry - and only one, the rest join it.
        QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), retryAfter.addSecs(1)), AlbumArtRequests::Decision::Request);
        QCOMPARE(requests.lookup(url, QStringLiteral("spotify"), retryAfter.addSecs(1)), AlbumArtRequests::Decision::AlreadyFetching);
    }

    void testBackoffGrowsAndIsBounded()
    {
        AlbumArtRequests requests;
        const QString url = QStringLiteral("file:///broken.jpg");
        const QDateTime now = epoch();

        qint64 previous = 0;
        for (int attempt = 0; attempt < 12; ++attempt) {
            const qint64 delay = now.secsTo(requests.recordFailure(url, now));
            QVERIFY(delay >= previous);
            QVERIFY(delay <= 300);
            previous = delay;
        }
        // It stops growing rather than backing off forever.
        QCOMPARE(previous, 300);
    }

    void testSuccessClearsAnEarlierFailure()
    {
        AlbumArtRequests requests;
        const QString url = QStringLiteral("file:///art.jpg");
        const QDateTime now = epoch();

        requests.lookup(url, QStringLiteral("vlc"), now);
        requests.takeSubscribers(url);
        const QDateTime retryAfter = requests.recordFailure(url, now);
        QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), now), AlbumArtRequests::Decision::FailedRecently);

        // The retry succeeds.
        requests.lookup(url, QStringLiteral("vlc"), retryAfter.addSecs(1));
        requests.takeSubscribers(url);
        requests.clearFailure(url);

        // No backoff survives a success, so the next miss asks immediately.
        QCOMPARE(requests.lookup(url, QStringLiteral("vlc"), retryAfter.addSecs(2)), AlbumArtRequests::Decision::Request);
    }

    /** A track change makes the old URL nobody's album art; its backoff is not worth keeping. */
    void testFailureIsForgottenWhenTheUrlChanges()
    {
        AlbumArtRequests requests;
        const QDateTime now = epoch();

        requests.recordFailure(QStringLiteral("old"), now);
        requests.recordFailure(QStringLiteral("current"), now);
        QCOMPARE(requests.lookup(QStringLiteral("old"), QStringLiteral("vlc"), now), AlbumArtRequests::Decision::FailedRecently);

        // What AlbumArtCache::forgetFailure does when a player's album art url moves on.
        requests.clearFailure(QStringLiteral("old"));

        QCOMPARE(requests.lookup(QStringLiteral("old"), QStringLiteral("vlc"), now), AlbumArtRequests::Decision::Request);
        QCOMPARE(requests.lookup(QStringLiteral("current"), QStringLiteral("vlc"), now), AlbumArtRequests::Decision::FailedRecently);
    }
};

QTEST_GUILESS_MAIN(TestAlbumArtRequests)

#include "albumartrequeststest.moc"
