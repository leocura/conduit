
#include "albumart_cache.h"

#include <QDir>
#include <QReadLocker>
#include <QStandardPaths>

#include "filetransferjob.h"
#include "kjob.h"
#include "mprisremoteplugin.h"
#include "plugin_mprisremote_debug.h"

// TODO: Not sure where to put such utils
constexpr std::size_t operator""_MB(unsigned long long v)
{
    return 1024u * 1024u * v;
}

static constexpr qsizetype CACHE_SIZE = 5_MB;

AlbumArtCache::AlbumArtCache()
{
    m_cachedFiles.setMaxCost(CACHE_SIZE);
    m_cacheDir = QDir{QStandardPaths::writableLocation(QStandardPaths::CacheLocation).append(QStringLiteral("/kdeconnect/albumart"))};
    if (!m_cacheDir.exists()) {
        m_cacheDir.mkpath(QStringLiteral("."));
    } else {
        // clear the directory
        // TODO: Better thing to do would be to re-populate the m_cachedFiles
        qDebug() << "Clearing existing entries" << m_cacheDir.entryList(QDir::Files).size();
        for (auto &file : m_cacheDir.entryList(QDir::Files)) {
            m_cacheDir.remove(file);
        }
    }
}

AlbumArtCache::~AlbumArtCache() = default;

AlbumArtCache *AlbumArtCache::instance()
{
    static auto *s_albumArtCache = new AlbumArtCache();

    return s_albumArtCache;
}

AlbumArtCache::IndexItem AlbumArtCache::getAlbumArt(const QString &remoteUrl, MprisRemotePlugin *plugin, const QString &player)
{
    if (remoteUrl.isEmpty()) {
        // Can't fetch an empty remoteUrl. Do we want to add a separate status for this?
        return IndexItem{IndexItem::FAILED};
    }
    // A write lock throughout: deciding whether to ask is itself a mutation of the in-flight set,
    // and two delegates repainting at once are exactly the case this has to get right.
    QWriteLocker locker{&instance()->m_cacheLock};

    IndexItem *item = instance()->m_cachedFiles.object(remoteUrl);
    if (item != nullptr && item->fetchStatus == IndexItem::SUCCESS) {
        qCDebug(KDECONNECT_PLUGIN_MPRISREMOTE) << "album art already present" << remoteUrl << "at" << item->file->localPath;
        if (!item->file->localPath.isLocalFile()) {
            qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "No file for cached art!" << item->file->localPath;
            return IndexItem{IndexItem::FAILED};
        }
        return *item;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    switch (instance()->m_requests.lookup(remoteUrl, player, now)) {
    case AlbumArtRequests::Decision::AlreadyFetching:
        // Someone else already put this URL on the wire and will fan the answer out to us.
        return IndexItem{IndexItem::FETCHING};
    case AlbumArtRequests::Decision::FailedRecently:
        return IndexItem{IndexItem::FAILED, instance()->m_requests.retryAfter(remoteUrl)};
    case AlbumArtRequests::Decision::Request:
        break;
    }

    // Exactly one request per URL. Outside the lock would be tidier, but requestAlbumArt only
    // queues a packet and the in-flight entry must already be visible when the answer arrives.
    plugin->requestAlbumArt(player, remoteUrl);
    return IndexItem{IndexItem::FETCHING};
}

void AlbumArtCache::forgetFailure(const QString &remoteUrl)
{
    if (remoteUrl.isEmpty()) {
        return;
    }
    QWriteLocker locker{&instance()->m_cacheLock};
    instance()->m_requests.clearFailure(remoteUrl);
}

void AlbumArtCache::finishRequest(const QString &remoteUrl, const QSharedPointer<LocalFile> &file)
{
    QSet<QString> subscribers;
    {
        QWriteLocker locker{&m_cacheLock};
        subscribers = m_requests.takeSubscribers(remoteUrl);
        m_requests.clearFailure(remoteUrl);
    }
    for (const QString &subscriber : std::as_const(subscribers)) {
        Q_EMIT albumArtFetched(subscriber, remoteUrl, file);
    }
}

void AlbumArtCache::failRequest(const QString &remoteUrl, const QUrl &localUrl)
{
    // The transfer may have created a partial file before it died. Nothing will ever claim it.
    if (localUrl.isLocalFile()) {
        QFile::remove(localUrl.toLocalFile());
    }

    QSet<QString> subscribers;
    {
        QWriteLocker locker{&m_cacheLock};
        subscribers = m_requests.takeSubscribers(remoteUrl);
        const QDateTime retryAfter = m_requests.recordFailure(remoteUrl, QDateTime::currentDateTimeUtc());
        // A terminal entry, so a view replaces its loading placeholder instead of holding it.
        m_cachedFiles.insert(remoteUrl, new IndexItem{IndexItem::FAILED, retryAfter}, 1);
    }
    for (const QString &subscriber : std::as_const(subscribers)) {
        Q_EMIT albumArtFailed(subscriber, remoteUrl);
    }
}

void AlbumArtCache::handleAlbumArt(const NetworkPacket &np)
{
    auto remoteUrl = np.get<QString>(QStringLiteral("albumArtUrl"));
    if (remoteUrl.isEmpty()) {
        qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "No url with art";
        return;
    }
    {
        // Before anything else, and in particular before any path that records a failure: a
        // response for a URL we never asked for is noise, and letting it reach failRequest would
        // hand a peer the power to put an arbitrary URL into backoff.
        QReadLocker locker{&m_cacheLock};
        if (!m_requests.isInFlight(remoteUrl)) {
            qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "album art for a url we are not fetching:" << remoteUrl;
            return;
        }
    }

    // These end the request as surely as a failed transfer does. Returning without saying so is
    // what leaves an entry FETCHING for the life of the process.
    if (!np.hasPayload()) {
        qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "Empty album art!" << remoteUrl;
        failRequest(remoteUrl, QUrl{});
        return;
    }
    if (np.payloadSize() > CACHE_SIZE) {
        qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "Art is too big!" << remoteUrl;
        failRequest(remoteUrl, QUrl{});
        return;
    }

    {
        QReadLocker locker{&m_cacheLock};
        auto *entry = m_cachedFiles.object(remoteUrl);
        if (entry != nullptr && entry->fetchStatus == IndexItem::SUCCESS) {
            qCDebug(KDECONNECT_PLUGIN_MPRISREMOTE) << "Cache hit" << entry->file->localPath.fileName() << "for" << remoteUrl;
            const auto file = entry->file;
            locker.unlock();
            finishRequest(remoteUrl, file);
            return;
        }
    }

    // FIXME: better local file path
    auto filename = QStringLiteral("%1.jpg").arg(qHash(remoteUrl));
    auto localUrl = QUrl::fromLocalFile(m_cacheDir.filePath(filename));
    auto *job = np.createPayloadTransferJob(localUrl);
    connect(job, &FileTransferJob::result, this, [this, job, remoteUrl, localUrl]() {
        if (job->error()) {
            qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "art transfer error" << remoteUrl << "to" << localUrl << job->errorString();
            failRequest(remoteUrl, localUrl);
            return;
        }
        if (!QFile{localUrl.toLocalFile()}.exists()) {
            qCWarning(KDECONNECT_PLUGIN_MPRISREMOTE) << "File doesn't exist" << localUrl;
            failRequest(remoteUrl, localUrl);
            return;
        }

        auto fileSize = static_cast<qsizetype>(job->totalAmount(KJob::Unit::Bytes));
        qCDebug(KDECONNECT_PLUGIN_MPRISREMOTE) << "Finished art transfer! from" << remoteUrl << "to" << localUrl << "size" << fileSize;
        auto *indexItem = new IndexItem{localUrl};
        auto localPath = indexItem->file;
        {
            QWriteLocker locker{&m_cacheLock};
            m_cachedFiles.insert(remoteUrl, indexItem, fileSize);
        }
        finishRequest(remoteUrl, localPath);
    });
    job->start();
}
