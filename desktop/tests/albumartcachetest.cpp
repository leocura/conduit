/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

#include "testdevice.h"

#include <plugins/mprisremote/albumart_cache.h>
#include <plugins/mprisremote/mprisremoteplugin.h>

/**
 * A4 through the cache itself, counting the packets that actually reach the device. The decisions
 * are covered in albumartrequeststest; this is the wiring around them - that a repaint storm turns
 * into one request, and that a request which ends badly ends.
 */
class TestAlbumArtCache : public QObject
{
    Q_OBJECT
public:
    TestAlbumArtCache()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

private:
    // No TestDaemon here on purpose. Bringing one up loads every plugin against a loopback link,
    // and VirtualMonitorPlugin::connected() dereferences a QScreen that a guiless test does not
    // have. Nothing in this test needs a daemon: a Device is all the plugin is given.
    TestDevice *m_device = nullptr;
    MprisRemotePlugin *m_plugin = nullptr;

    /** Every test gets its own URL: AlbumArtCache is a process-wide singleton. */
    static QString uniqueUrl(const char *name)
    {
        return QStringLiteral("file:///art/%1.jpg").arg(QLatin1String(name));
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_device = new TestDevice(nullptr, QStringLiteral("albumarttestdevice"));
        m_plugin = new MprisRemotePlugin(this,
                                         {QVariant::fromValue<Device *>(m_device),
                                          QStringLiteral("kdeconnect_mprisremote"),
                                          QStringList{PACKET_TYPE_MPRIS_REQUEST},
                                          QString()});
    }

    void cleanupTestCase()
    {
        delete m_plugin;
        delete m_device;
    }

    /**
     * The done-when for A4: repainting an mpris-heavy page costs one network request per unique
     * album art URL, however many delegates ask.
     */
    void testRepeatedLookupsCostOneRequest()
    {
        const QString url = uniqueUrl("dedup");
        const int before = m_device->getSentPackets();

        auto first = AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("player0"));
        QCOMPARE(first.fetchStatus, AlbumArtCache::IndexItem::FETCHING);

        for (int i = 1; i < 25; ++i) {
            auto item = AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("player%1").arg(i));
            QCOMPARE(item.fetchStatus, AlbumArtCache::IndexItem::FETCHING);
        }

        QCOMPARE(m_device->getSentPackets() - before, 1);
        QCOMPARE(m_device->getLastPacket()->type(), PACKET_TYPE_MPRIS_REQUEST);
        QCOMPARE(m_device->getLastPacket()->get<QString>(QStringLiteral("albumArtUrl")), url);
    }

    void testDistinctUrlsEachCostOneRequest()
    {
        const int before = m_device->getSentPackets();

        for (int i = 0; i < 4; ++i) {
            const QString url = uniqueUrl("distinct") + QString::number(i);
            AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc"));
            AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("spotify"));
        }

        QCOMPARE(m_device->getSentPackets() - before, 4);
    }

    /**
     * The half that cannot be left out. Without a terminal state the dedup above just converts a
     * request storm into one placeholder stuck on FETCHING for the life of the process.
     */
    void testFailedTransferIsTerminalAndNotifiesEveryWaiter()
    {
        const QString url = uniqueUrl("failure");

        AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc"));
        AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("spotify"));
        AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("firefox"));

        QSignalSpy failed(AlbumArtCache::instance(), &AlbumArtCache::albumArtFailed);

        // The phone answers that it is transferring the art, but attaches nothing.
        NetworkPacket np(PACKET_TYPE_MPRIS, {{QStringLiteral("albumArtUrl"), url}, {QStringLiteral("transferringAlbumArt"), true}});
        AlbumArtCache::instance()->handleAlbumArt(np);

        // Every delegate that asked is told, not just the one that happened to trigger the fetch.
        QCOMPARE(failed.count(), 3);
        QSet<QString> notified;
        for (const auto &call : failed) {
            QCOMPARE(call.at(1).toString(), url);
            notified.insert(call.at(0).toString());
        }
        QCOMPARE(notified, QSet<QString>({QStringLiteral("vlc"), QStringLiteral("spotify"), QStringLiteral("firefox")}));

        // Terminal, and inside its backoff, so a repaint does not put the URL back on the wire.
        const int afterFailure = m_device->getSentPackets();
        auto item = AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc"));
        QCOMPARE(item.fetchStatus, AlbumArtCache::IndexItem::FAILED);
        QVERIFY(item.retryAfter.isValid());
        QVERIFY(item.retryAfter > QDateTime::currentDateTimeUtc());
        QCOMPARE(m_device->getSentPackets(), afterFailure);
    }

    /** A response for a URL nobody asked for must not be able to write into the cache. */
    void testUnsolicitedResponseIsIgnored()
    {
        const QString url = uniqueUrl("unsolicited");

        QSignalSpy fetched(AlbumArtCache::instance(), &AlbumArtCache::albumArtFetched);
        QSignalSpy failed(AlbumArtCache::instance(), &AlbumArtCache::albumArtFailed);

        NetworkPacket np(PACKET_TYPE_MPRIS, {{QStringLiteral("albumArtUrl"), url}, {QStringLiteral("transferringAlbumArt"), true}});
        AlbumArtCache::instance()->handleAlbumArt(np);

        QCOMPARE(fetched.count(), 0);
        QCOMPARE(failed.count(), 0);

        // And it left no trace: the URL is still worth asking for.
        const int before = m_device->getSentPackets();
        auto item = AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc"));
        QCOMPARE(item.fetchStatus, AlbumArtCache::IndexItem::FETCHING);
        QCOMPARE(m_device->getSentPackets() - before, 1);
    }

    /** A track change must not inherit the previous URL's backoff. */
    void testForgetFailureAllowsAnImmediateRetry()
    {
        const QString url = uniqueUrl("forget");

        AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc"));
        NetworkPacket np(PACKET_TYPE_MPRIS, {{QStringLiteral("albumArtUrl"), url}, {QStringLiteral("transferringAlbumArt"), true}});
        AlbumArtCache::instance()->handleAlbumArt(np);
        QCOMPARE(AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc")).fetchStatus, AlbumArtCache::IndexItem::FAILED);

        AlbumArtCache::forgetFailure(url);

        const int before = m_device->getSentPackets();
        QCOMPARE(AlbumArtCache::getAlbumArt(url, m_plugin, QStringLiteral("vlc")).fetchStatus, AlbumArtCache::IndexItem::FETCHING);
        QCOMPARE(m_device->getSentPackets() - before, 1);
    }
};

QTEST_GUILESS_MAIN(TestAlbumArtCache)

#include "albumartcachetest.moc"
