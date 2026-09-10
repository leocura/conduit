/**
 * SPDX-FileCopyrightText: 2023 Krut Patel <kroot.patel@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#ifndef ALBUMARTCACHE_H
#define ALBUMARTCACHE_H

#include "albumart_requests.h"
#include "networkpacket.h"
#include <QCache>
#include <QDateTime>
#include <QDir>
#include <QObject>
#include <QReadWriteLock>
#include <QSharedPointer>
#include <optional>

class MprisRemotePlugin;

/**
 * Wrapper that automatically deletes the file from disk when destroyed.
 */
class LocalFile
{
public:
    QUrl localPath;
    explicit LocalFile(QUrl localPath)
        : localPath(std::move(localPath))
    {
    }

    ~LocalFile()
    {
        // delete the file from disk
        // TODO: Log warning if this failed
        QFile::remove(localPath.toLocalFile());
    }
};

class AlbumArtCache : public QObject
{
    Q_OBJECT

    AlbumArtCache();

    ~AlbumArtCache() override;

public:
    struct IndexItem {
        enum Status {
            FETCHING,
            SUCCESS,
            FAILED,
        };
        Status fetchStatus;
        QSharedPointer<LocalFile> file;
        /** Only set on FAILED: when this URL may be asked for again. */
        QDateTime retryAfter;

        explicit IndexItem(QUrl localPath)
            : fetchStatus(Status::SUCCESS)
            , file(new LocalFile{std::move(localPath)})
        {
        }
        explicit IndexItem(Status fetchStatus, QDateTime retryAfter = {})
            : fetchStatus(fetchStatus)
            , file(nullptr)
            , retryAfter(std::move(retryAfter))
        {
            // Need localPath in this case
            Q_ASSERT(fetchStatus != Status::SUCCESS);
        }
    };

    static AlbumArtCache *instance();

    /**
     * @brief Get the Album Art object. Called from mpris media player to be sent to dbus.
     *
     * @return IndexItem Current status of the art file.
     */
    static IndexItem getAlbumArt(const QString &remoteUrl, MprisRemotePlugin *plugin, const QString &player);

    /**
     * @brief Callback for when plugin receives a packet with album art.
     * Can't use slot since NetworkPacket isn't a registered type.
     */
    void handleAlbumArt(const NetworkPacket &np);

    /**
     * Drops any recorded failure for a URL that is no longer anyone's album art. A track change
     * must not inherit the backoff of the track before it.
     */
    static void forgetFailure(const QString &remoteUrl);

    // called by handleAlbumArt when the album art is fetched and stored to disk
Q_SIGNALS:

    void albumArtFetched(const QString &player, const QString &remoteUrl, QSharedPointer<LocalFile> localPath);

    /**
     * Terminal. Without it a consumer that branches on FETCHING waits forever, which is what the
     * dedup would otherwise turn a request storm into.
     */
    void albumArtFailed(const QString &player, const QString &remoteUrl);

private:
    /** Ends the in-flight request and tells every subscriber, whichever way it ended. */
    void finishRequest(const QString &remoteUrl, const QSharedPointer<LocalFile> &file);
    void failRequest(const QString &remoteUrl, const QUrl &localUrl);

    using Index = QCache<QString, IndexItem>;
    QDir m_cacheDir;
    Index m_cachedFiles;
    AlbumArtRequests m_requests;
    QReadWriteLock m_cacheLock;
};

#endif // ALBUMARTCACHE_H
