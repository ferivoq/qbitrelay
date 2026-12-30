/*
 * qBitRelay remote synchronization
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * In addition, as a special exception, the copyright holders give permission to
 * link this program with the OpenSSL project's "OpenSSL" library (or with
 * modified versions of it that use the same license as the "OpenSSL" library),
 * and distribute the linked executables. You must obey the GNU General Public
 * License in all respects for all of the code used other than "OpenSSL".  If you
 * modify file(s), you may extend this exception to your version of the file(s),
 * but you are not obligated to do so. If you do not wish to do so, delete this
 * exception statement from your version.
 */

#pragma once

#include <optional>
#include <variant>

#include <QByteArray>
#include <QHash>
#include <QMetaType>
#include <QSet>
#include <QString>

namespace Remote
{
    // An empty optional means absent unless the wire key is in nullFields.
    // Paths belong to the server. Never resolve them against the local filesystem.
    using DownloadPath = std::variant<bool, QString>;

    struct TorrentData
    {
        quint64 incarnation = 0;
        std::optional<QString> name;
        std::optional<QString> state;
        std::optional<QString> infoHashV1;
        std::optional<QString> infoHashV2;
        std::optional<QString> category;
        std::optional<QSet<QString>> tags;
        std::optional<QString> tracker;
        std::optional<QString> savePath;
        std::optional<QString> downloadPath;
        std::optional<QString> contentPath;
        std::optional<qint64> size;
        std::optional<qint64> totalSize;
        std::optional<qint64> completed;
        std::optional<qint64> amountLeft;
        std::optional<qint64> downloaded;
        std::optional<qint64> uploaded;
        std::optional<qint64> downloadedSession;
        std::optional<qint64> uploadedSession;
        std::optional<qint64> downloadSpeed;
        std::optional<qint64> uploadSpeed;
        std::optional<qint64> downloadLimit;
        std::optional<qint64> uploadLimit;
        std::optional<qint64> priority;
        std::optional<qint64> seeds;
        std::optional<qint64> peers;
        std::optional<qint64> complete;
        std::optional<qint64> incomplete;
        std::optional<qint64> addedOn;
        std::optional<qint64> completionOn;
        std::optional<qint64> creationDate;
        std::optional<qint64> seenComplete;
        std::optional<qint64> lastActivity;
        std::optional<qint64> timeActive;
        std::optional<qint64> seedingTime;
        std::optional<qint64> reannounce;
        std::optional<qint64> eta;
        std::optional<double> progress;
        std::optional<double> availability;
        std::optional<double> popularity;
        std::optional<double> ratio;
        std::optional<double> ratioLimit;
        std::optional<double> maxRatio;
        std::optional<bool> hasMetadata;
        std::optional<bool> isPrivate;
        std::optional<bool> forceStart;
        std::optional<bool> sequential;
        std::optional<bool> firstLast;
        std::optional<bool> automatic;
        std::optional<bool> hasTrackerWarning;
        std::optional<bool> hasTrackerError;
        std::optional<bool> hasOtherAnnounceError;
        QSet<QString> nullFields;

        friend bool operator==(const TorrentData &, const TorrentData &) = default;
    };

    struct CategoryData
    {
        std::optional<QString> savePath;
        std::optional<DownloadPath> downloadPath;
        std::optional<double> ratioLimit;
        std::optional<qint64> seedingTimeLimit;
        std::optional<qint64> inactiveSeedingTimeLimit;
        std::optional<QString> shareLimitAction;
        std::optional<QString> shareLimitsMode;
        QSet<QString> nullFields;

        friend bool operator==(const CategoryData &, const CategoryData &) = default;
    };

    struct ServerState
    {
        std::optional<QString> connectionStatus;
        std::optional<QString> globalRatio;
        std::optional<QString> lastExternalAddressV4;
        std::optional<QString> lastExternalAddressV6;
        std::optional<QString> readCacheHits;
        std::optional<QString> readCacheOverload;
        std::optional<QString> writeCacheOverload;
        std::optional<qint64> refreshInterval;
        std::optional<qint64> downloadSpeed;
        std::optional<qint64> uploadSpeed;
        std::optional<qint64> downloaded;
        std::optional<qint64> uploaded;
        std::optional<qint64> downloadLimit;
        std::optional<qint64> uploadLimit;
        std::optional<qint64> allTimeDownload;
        std::optional<qint64> allTimeUpload;
        std::optional<qint64> freeSpace;
        std::optional<qint64> dhtNodes;
        std::optional<qint64> peers;
        std::optional<qint64> wasted;
        std::optional<qint64> totalBuffersSize;
        std::optional<qint64> totalQueuedSize;
        std::optional<qint64> queuedJobs;
        std::optional<qint64> averageTimeQueue;
        std::optional<qint64> requestLatency;
        std::optional<qint64> queuedAnnounces;
        std::optional<bool> queueing;
        std::optional<bool> alternativeSpeedLimits;
        std::optional<bool> paused;
        QSet<QString> nullFields;

        friend bool operator==(const ServerState &, const ServerState &) = default;
    };

    struct MainDataSnapshot
    {
        int rid = 0;
        QHash<QString, TorrentData> torrents;
        QHash<QString, CategoryData> categories;
        QSet<QString> tags;
        QHash<QString, QSet<QString>> trackers;
        ServerState serverState;
    };

    // Each supplied entry and the server state already include unchanged fields.
    // A full update replaces all collections, including omitted ones.
    struct MainDataUpdate : MainDataSnapshot
    {
        bool full = false;
        QSet<QString> removedTorrents;
        QSet<QString> removedCategories;
        QSet<QString> removedTags;
        QSet<QString> removedTrackers;
    };

    // Worker-owned. Exactly one validated update may await acknowledgement.
    class MainData
    {
    public:
        static constexpr int MAX_BYTES = 128 * 1024 * 1024;

        const MainDataSnapshot &snapshot() const { return m_snapshot; }
        const std::optional<MainDataUpdate> &pending() const { return m_pending; }
        bool stage(const QByteArray &body, bool requireFull = false);
        void commit();
        void discard();

    private:
        MainDataSnapshot m_snapshot;
        std::optional<MainDataUpdate> m_pending;
        quint64 m_revision = 0;
        qsizetype m_memberships = 0;
        qsizetype m_pendingMemberships = 0;
        qint64 m_textUnits = 0;
        qint64 m_pendingTextUnits = 0;
    };
}

Q_DECLARE_METATYPE(Remote::MainDataUpdate)
