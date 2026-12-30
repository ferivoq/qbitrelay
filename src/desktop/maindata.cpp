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

#include "maindata.h"

#include <algorithm>
#include <type_traits>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr qsizetype MAX_ENTRIES = 100000;
    constexpr qsizetype MAX_MEMBERSHIPS = 1000000;
    constexpr qsizetype MAX_TEXT = 8192;
    constexpr qint64 MAX_RETAINED_TEXT = 64 * 1024 * 1024; // UTF-16 code units across collections

    bool validDigest(const QStringView text, const qsizetype length)
    {
        return (text.size() == length) && std::ranges::all_of(text, [](const QChar ch)
        {
            return ((ch >= u'0') && (ch <= u'9')) || ((ch >= u'a') && (ch <= u'f'));
        });
    }

    bool validKey(const QString &key)
    {
        return !key.isEmpty() && (key.size() <= MAX_TEXT) && !key.contains(QChar::Null);
    }

    bool validID(const QString &id)
    {
        return validDigest(id, 40);
    }

    bool validTag(const QString &tag)
    {
        return validKey(tag) && !tag.contains(u',') && (tag == tag.trimmed());
    }

    struct Fields
    {
        const QJsonObject &object;
        QSet<QString> &nullFields;

        template <typename T>
        bool read(const QStringView key, std::optional<T> &field) const
        {
            const QJsonValue value = object.value(key);
            if (value.isUndefined())
                return true;
            if (value.isNull())
            {
                field.reset();
                nullFields.insert(key.toString());
                return true;
            }

            if (!nullFields.isEmpty())
                nullFields.remove(key.toString());

            if constexpr (std::is_same_v<T, qint64>)
            {
                // QJsonValue preserves integer tokens beyond double precision.
                // Distinguish a real zero from toInteger()'s fallback for invalid input.
                const auto number = value.toInteger();
                if ((number == 0) && (value.toInteger(1) != 0))
                    return false;
                field = number;
            }
            else if constexpr (std::is_same_v<T, double>)
            {
                if (!value.isDouble())
                    return false;
                field = value.toDouble();
            }
            else if constexpr (std::is_same_v<T, bool>)
            {
                if (!value.isBool())
                    return false;
                field = value.toBool();
            }
            else
            {
                if constexpr (std::is_same_v<T, DownloadPath>)
                {
                    if (value.isBool())
                    {
                        field = value.toBool();
                        return true;
                    }
                }
                const auto text = value.toString();
                if (!value.isString() || (text.size() > MAX_TEXT))
                    return false;
                if constexpr (std::is_same_v<T, QSet<QString>>)
                {
                    field.emplace();
                    const auto tags = QStringView(text).split(u',', Qt::SkipEmptyParts);
                    for (const QStringView tag : tags)
                    {
                        const auto name = tag.trimmed().toString();
                        if (!validTag(name))
                            return false;
                        field->insert(name);
                    }
                }
                else
                    field = text;
            }
            return true;
        }
    };

    bool merge(const QJsonObject &object, TorrentData &data)
    {
        const Fields fields {object, data.nullFields};
        return fields.read(u"name", data.name)
                && fields.read(u"state", data.state)
                && fields.read(u"infohash_v1", data.infoHashV1)
                && fields.read(u"infohash_v2", data.infoHashV2)
                && fields.read(u"category", data.category)
                && fields.read(u"tags", data.tags)
                && fields.read(u"tracker", data.tracker)
                && fields.read(u"save_path", data.savePath)
                && fields.read(u"download_path", data.downloadPath)
                && fields.read(u"content_path", data.contentPath)
                && fields.read(u"size", data.size)
                && fields.read(u"total_size", data.totalSize)
                && fields.read(u"completed", data.completed)
                && fields.read(u"amount_left", data.amountLeft)
                && fields.read(u"downloaded", data.downloaded)
                && fields.read(u"uploaded", data.uploaded)
                && fields.read(u"downloaded_session", data.downloadedSession)
                && fields.read(u"uploaded_session", data.uploadedSession)
                && fields.read(u"dlspeed", data.downloadSpeed)
                && fields.read(u"upspeed", data.uploadSpeed)
                && fields.read(u"dl_limit", data.downloadLimit)
                && fields.read(u"up_limit", data.uploadLimit)
                && fields.read(u"priority", data.priority)
                && fields.read(u"num_seeds", data.seeds)
                && fields.read(u"num_leechs", data.peers)
                && fields.read(u"num_complete", data.complete)
                && fields.read(u"num_incomplete", data.incomplete)
                && fields.read(u"added_on", data.addedOn)
                && fields.read(u"completion_on", data.completionOn)
                && fields.read(u"creation_date", data.creationDate)
                && fields.read(u"seen_complete", data.seenComplete)
                && fields.read(u"last_activity", data.lastActivity)
                && fields.read(u"time_active", data.timeActive)
                && fields.read(u"seeding_time", data.seedingTime)
                && fields.read(u"reannounce", data.reannounce)
                && fields.read(u"eta", data.eta)
                && fields.read(u"progress", data.progress)
                && fields.read(u"availability", data.availability)
                && fields.read(u"popularity", data.popularity)
                && fields.read(u"ratio", data.ratio)
                && fields.read(u"ratio_limit", data.ratioLimit)
                && fields.read(u"max_ratio", data.maxRatio)
                && fields.read(u"has_metadata", data.hasMetadata)
                && fields.read(u"private", data.isPrivate)
                && fields.read(u"force_start", data.forceStart)
                && fields.read(u"seq_dl", data.sequential)
                && fields.read(u"f_l_piece_prio", data.firstLast)
                && fields.read(u"auto_tmm", data.automatic)
                && fields.read(u"has_tracker_warning", data.hasTrackerWarning)
                && fields.read(u"has_tracker_error", data.hasTrackerError)
                && fields.read(u"has_other_announce_error", data.hasOtherAnnounceError)
                && data.name && !data.name->isEmpty() && data.state && !data.state->isEmpty()
                && (!data.progress || ((*data.progress >= 0) && (*data.progress <= 1)))
                && (!data.infoHashV1 || data.infoHashV1->isEmpty() || validDigest(*data.infoHashV1, 40))
                && (!data.infoHashV2 || data.infoHashV2->isEmpty() || validDigest(*data.infoHashV2, 64));
    }

    bool merge(const QJsonObject &object, CategoryData &data)
    {
        const Fields fields {object, data.nullFields};
        return fields.read(u"savePath", data.savePath)
                && fields.read(u"download_path", data.downloadPath)
                && fields.read(u"ratio_limit", data.ratioLimit)
                && fields.read(u"seeding_time_limit", data.seedingTimeLimit)
                && fields.read(u"inactive_seeding_time_limit", data.inactiveSeedingTimeLimit)
                && fields.read(u"share_limit_action", data.shareLimitAction)
                && fields.read(u"share_limits_mode", data.shareLimitsMode);
    }

    bool merge(const QJsonObject &object, ServerState &data)
    {
        const Fields fields {object, data.nullFields};
        return fields.read(u"connection_status", data.connectionStatus)
                && fields.read(u"global_ratio", data.globalRatio)
                && fields.read(u"last_external_address_v4", data.lastExternalAddressV4)
                && fields.read(u"last_external_address_v6", data.lastExternalAddressV6)
                && fields.read(u"read_cache_hits", data.readCacheHits)
                && fields.read(u"read_cache_overload", data.readCacheOverload)
                && fields.read(u"write_cache_overload", data.writeCacheOverload)
                && fields.read(u"refresh_interval", data.refreshInterval)
                && fields.read(u"dl_info_speed", data.downloadSpeed)
                && fields.read(u"up_info_speed", data.uploadSpeed)
                && fields.read(u"dl_info_data", data.downloaded)
                && fields.read(u"up_info_data", data.uploaded)
                && fields.read(u"dl_rate_limit", data.downloadLimit)
                && fields.read(u"up_rate_limit", data.uploadLimit)
                && fields.read(u"alltime_dl", data.allTimeDownload)
                && fields.read(u"alltime_ul", data.allTimeUpload)
                && fields.read(u"free_space_on_disk", data.freeSpace)
                && fields.read(u"dht_nodes", data.dhtNodes)
                && fields.read(u"total_peer_connections", data.peers)
                && fields.read(u"total_wasted_session", data.wasted)
                && fields.read(u"total_buffers_size", data.totalBuffersSize)
                && fields.read(u"total_queued_size", data.totalQueuedSize)
                && fields.read(u"queued_io_jobs", data.queuedJobs)
                && fields.read(u"average_time_queue", data.averageTimeQueue)
                && fields.read(u"request_latency", data.requestLatency)
                && fields.read(u"queued_tracker_announces", data.queuedAnnounces)
                && fields.read(u"queueing", data.queueing)
                && fields.read(u"use_alt_speed_limits", data.alternativeSpeedLimits)
                && fields.read(u"session_state", data.paused);
    }

    bool readSet(const QJsonValue &value, QSet<QString> &result, bool (*valid)(const QString &))
    {
        if (value.isUndefined())
            return true;
        if (!value.isArray() || (value.toArray().size() > MAX_ENTRIES))
            return false;

        const auto array = value.toArray();
        result.reserve(array.size());
        for (const auto &item : array)
        {
            const QString key = item.toString();
            if (!valid(key) || result.contains(key))
                return false;
            result.insert(key);
        }
        return true;
    }

    qsizetype textUnits(const std::optional<QString> &field)
    {
        return field ? field->size() : 0;
    }

    qsizetype textUnits(const TorrentData &row)
    {
        qsizetype tags = 0;
        if (row.tags)
        {
            for (const auto &tag : *row.tags)
                tags += tag.size() + 1;
        }
        return textUnits(row.name) + textUnits(row.state) + textUnits(row.infoHashV1) + textUnits(row.infoHashV2)
                + textUnits(row.category) + tags + textUnits(row.tracker) + textUnits(row.savePath)
                + textUnits(row.downloadPath) + textUnits(row.contentPath);
    }

    qsizetype textUnits(const CategoryData &category)
    {
        const auto *path = category.downloadPath ? std::get_if<QString>(&*category.downloadPath) : nullptr;
        return textUnits(category.savePath) + textUnits(category.shareLimitAction) + textUnits(category.shareLimitsMode)
                + (path ? path->size() : 0);
    }

    qsizetype textUnits(const QSet<QString> &members)
    {
        return 40 * members.size();
    }

    // A series of small patches can grow the retained data beyond a single
    // response limit. Account for replacements and removals without a full scan.
    template <typename T>
    bool validChanges(const QHash<QString, T> &before, const QHash<QString, T> &added
            , const QSet<QString> &removed, qint64 &units)
    {
        qsizetype count = before.size();
        for (const QString &key : removed)
        {
            if (added.contains(key))
                return false;
            if (const auto it = before.constFind(key); it != before.cend())
            {
                --count;
                units -= key.size() + textUnits(it.value());
            }
        }
        for (auto it = added.cbegin(); it != added.cend(); ++it)
        {
            units += textUnits(it.value());
            if (const auto old = before.constFind(it.key()); old != before.cend())
                units -= textUnits(old.value());
            else
            {
                ++count;
                units += it.key().size();
            }
        }
        return count <= MAX_ENTRIES;
    }

    template <typename T>
    void apply(QHash<QString, T> &dest, const QHash<QString, T> &changed, const QSet<QString> &removed)
    {
        for (const QString &key : removed)
            dest.remove(key);
        for (auto it = changed.cbegin(); it != changed.cend(); ++it)
            dest.insert(it.key(), it.value());
    }
}

bool MainData::stage(const QByteArray &body, const bool requireFull)
{
    if (m_pending || (body.size() > MAX_BYTES))
        return false;

    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const QJsonValue full = root.value(u"full_update");
    MainDataUpdate update;
    update.rid = root.value(u"rid").toInt();
    update.full = full.toBool();
    if ((update.rid <= 0) || (!full.isUndefined() && !full.isBool())
            || ((requireFull || !m_snapshot.rid) && !update.full))
        return false;

    const MainDataSnapshot empty;
    const auto &before = update.full ? empty : m_snapshot;
    for (const auto key : {u"torrents", u"categories", u"trackers", u"server_state"})
    {
        const auto value = root.value(QStringView(key));
        if (!value.isUndefined() && (!value.isObject() || (value.toObject().size() > MAX_ENTRIES)))
            return false;
    }

    if (!readSet(root.value(u"torrents_removed"), update.removedTorrents, validID)
            || !readSet(root.value(u"categories_removed"), update.removedCategories, validKey)
            || !readSet(root.value(u"tags_removed"), update.removedTags, validTag)
            || !readSet(root.value(u"trackers_removed"), update.removedTrackers, validKey)
            || !readSet(root.value(u"tags"), update.tags, validTag)
            || update.tags.intersects(update.removedTags))
        return false;

    qint64 units = update.full ? 0 : m_textUnits;
    qsizetype tagCount = before.tags.size();
    for (const QString &tag : std::as_const(update.removedTags))
    {
        if (before.tags.contains(tag))
        {
            --tagCount;
            units -= tag.size();
        }
    }
    for (const QString &tag : std::as_const(update.tags))
    {
        if (!before.tags.contains(tag))
        {
            ++tagCount;
            units += tag.size();
        }
    }
    if (tagCount > MAX_ENTRIES)
        return false;

    update.serverState = before.serverState;
    if (!merge(root.value(u"server_state").toObject(), update.serverState))
        return false;

    const auto categories = root.value(u"categories").toObject();
    for (auto it = categories.constBegin(); it != categories.constEnd(); ++it)
    {
        const QString key = it.key();
        const auto object = it.value().toObject();
        auto category = before.categories.value(key);
        if (!validKey(key) || !it.value().isObject()
                || (object.contains(u"name") && (object.value(u"name").toString() != key))
                || !merge(object, category))
            return false;
        update.categories.insert(key, std::move(category));
    }
    if (!validChanges(before.categories, update.categories, update.removedCategories, units))
        return false;

    const auto torrents = root.value(u"torrents").toObject();
    update.torrents.reserve(torrents.size());
    for (auto it = torrents.constBegin(); it != torrents.constEnd(); ++it)
    {
        const QString key = it.key();
        const auto object = it.value().toObject();
        const auto previous = before.torrents.constFind(key);
        auto torrent = (previous == before.torrents.cend()) ? TorrentData {} : previous.value();
        if (!validID(key) || !it.value().isObject() || update.removedTorrents.contains(key)
                || (object.contains(u"hash") && (object.value(u"hash").toString() != key))
                || !merge(object, torrent))
            return false;
        // A server can repeat values or send fields this client does not display.
        // Advance the cursor without rebuilding identical rows in the GUI.
        if ((previous != before.torrents.cend()) && (torrent == previous.value()))
            continue;
        if (!torrent.incarnation)
            torrent.incarnation = m_revision + 1;
        update.torrents.insert(key, std::move(torrent));
    }
    if (!validChanges(before.torrents, update.torrents, update.removedTorrents, units))
        return false;

    // A tracker entry replaces its entire membership. A torrent-only removal
    // must also retire any memberships still present in the previous snapshot.
    qsizetype memberships = update.full ? 0 : m_memberships;
    const auto trackers = root.value(u"trackers").toObject();
    for (const QString &key : std::as_const(update.removedTrackers))
    {
        if (trackers.contains(key))
            return false;
        memberships -= before.trackers.value(key).size();
    }
    for (auto it = trackers.constBegin(); it != trackers.constEnd(); ++it)
    {
        const QString key = it.key();
        QSet<QString> ids;
        if (!validKey(key) || !readSet(it.value(), ids, validID))
            return false;
        for (const QString &id : std::as_const(ids))
        {
            if (update.removedTorrents.contains(id) || (!update.torrents.contains(id) && !before.torrents.contains(id)))
                return false;
        }
        memberships += ids.size() - before.trackers.value(key).size();
        update.trackers.insert(key, std::move(ids));
    }
    if (!update.removedTorrents.isEmpty())
    {
        for (auto it = before.trackers.cbegin(); it != before.trackers.cend(); ++it)
        {
            if (update.trackers.contains(it.key()) || update.removedTrackers.contains(it.key())
                    || !it.value().intersects(update.removedTorrents))
                continue;
            auto remaining = it.value();
            remaining.removeIf([&update](const QString &id) { return update.removedTorrents.contains(id); });
            memberships -= it.value().size() - remaining.size();
            update.trackers.insert(it.key(), std::move(remaining));
        }
    }
    if ((memberships > MAX_MEMBERSHIPS) || !validChanges(before.trackers, update.trackers, update.removedTrackers, units)
            || (units > MAX_RETAINED_TEXT))
        return false;

    Q_ASSERT((memberships >= 0) && (units >= 0));
    m_pendingTextUnits = units;
    m_pendingMemberships = memberships;
    m_pending = std::move(update);
    return true;
}

void MainData::commit()
{
    if (!m_pending)
        return;

    auto &update = *m_pending;
    if (update.full)
        m_snapshot = std::move(update);
    else
    {
        apply(m_snapshot.torrents, update.torrents, update.removedTorrents);
        apply(m_snapshot.categories, update.categories, update.removedCategories);
        apply(m_snapshot.trackers, update.trackers, update.removedTrackers);
        m_snapshot.tags.subtract(update.removedTags);
        m_snapshot.tags.unite(update.tags);
        m_snapshot.serverState = std::move(update.serverState);
        m_snapshot.rid = update.rid;
    }
    ++m_revision;
    m_textUnits = m_pendingTextUnits;
    m_memberships = m_pendingMemberships;
    discard();
}

void MainData::discard()
{
    m_pending.reset();
}
