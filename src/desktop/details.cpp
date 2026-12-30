/*
 * qBitRelay remote desktop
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

#include "details.h"

#include <limits>
#include <utility>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr int MAX_ROWS = 100000;

    QVariant cell(const QJsonValue &value)
    {
        if (value.isDouble())
            return value.toVariant();
        if (value.isString())
            return value.toString().left(8192);
        return {};
    }

    QVariant source(const QJsonObject &object)
    {
        const QString url = object.value(u"url").toString();
        if ((url == u"** [DHT] **") || (url == u"** [PeX] **") || (url == u"** [LSD] **"))
            return url;

        const QString host = QUrl(url).host();
        return host.isEmpty() ? QVariant {} : QVariant {host};
    }
}

const QList<GeneralField> &Remote::generalFields()
{
    using Format = GeneralField::Format;
    static const QList<GeneralField> fields {
        {u"save_path", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Server save path"), Format::Path},
        {u"dl_speed", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Download speed"), Format::Speed},
        {u"up_speed", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Upload speed"), Format::Speed},
        {u"total_size", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Total size"), Format::Size},
        {u"progress", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Progress"), Format::Progress},
        {u"eta", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Remaining time"), Format::Eta},
        {u"total_downloaded", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Downloaded"), Format::Size},
        {u"total_uploaded", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Uploaded"), Format::Size},
        {u"share_ratio", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Share ratio"), Format::Ratio},
        {u"download_path", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Incomplete path"), Format::Path},
        {u"dl_limit", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Download limit"), Format::Limit},
        {u"up_limit", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Upload limit"), Format::Limit},
        {u"time_elapsed", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Active time"), Format::Duration},
        {u"seeding_time", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Seeding time"), Format::Duration},
        {u"total_wasted", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Wasted"), Format::Size},
        {u"total_downloaded_session", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Downloaded this session"), Format::Size},
        {u"total_uploaded_session", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Uploaded this session"), Format::Size},
        {u"private", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Private torrent"), Format::Private},
        {u"nb_connections", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Connections"), Format::Count},
        {u"seeds", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Connected seeds"), Format::Count},
        {u"peers", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Connected peers"), Format::Count},
        {u"pieces_have", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Completed pieces"), Format::Count},
        {u"pieces_num", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Total pieces"), Format::Count},
        {u"piece_size", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Piece size"), Format::Size},
        {u"addition_date", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Added"), Format::Date},
        {u"completion_date", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Completed"), Format::Date},
        {u"last_seen", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Last seen complete"), Format::Date},
        {u"creation_date", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Created"), Format::Date},
        {u"infohash_v1", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Info hash v1"), Format::Hash},
        {u"infohash_v2", QT_TRANSLATE_NOOP("RemoteDetailsModel", "Info hash v2"), Format::Hash}
    };
    return fields;
}

QString DetailReader::resource(const Detail tab, const QString &hash) const
{
    switch (tab)
    {
    case Detail::General: return u"api/v2/torrents/properties?hash="_s + hash;
    case Detail::Files: return u"api/v2/torrents/files?hash="_s + hash;
    case Detail::Trackers: return u"api/v2/torrents/trackers?hash="_s + hash;
    case Detail::Peers: return u"api/v2/sync/torrentPeers?hash=%1&rid=%2"_s.arg(hash).arg(m_rid);
    case Detail::WebSeeds: return u"api/v2/torrents/webseeds?hash="_s + hash;
    case Detail::Pieces: return u"api/v2/torrents/pieceStates?hash="_s + hash;
    }
    Q_UNREACHABLE();
}

bool DetailReader::mergePeers(const QJsonObject &object)
{
    const int rid = object.value(u"rid").toInt();
    const auto full = object.value(u"full_update");
    const auto peers = object.value(u"peers");
    const auto removed = object.value(u"peers_removed");
    if ((rid <= 0) || (!full.isUndefined() && !full.isBool()) || (!m_rid && !full.toBool())
            || (!peers.isUndefined() && !peers.isObject()) || (!removed.isUndefined() && !removed.isArray()))
        return false;

    if (full.toBool())
        m_peers.clear();
    for (const auto &key : removed.toArray())
    {
        if (!key.isString())
            return false;
        m_peers.remove(key.toString());
    }

    constexpr QStringView fields[] = {u"ip", u"port", u"client", u"progress", u"dl_speed", u"up_speed"};
    const QJsonObject updates = peers.toObject();
    for (auto it = updates.begin(); it != updates.end(); ++it)
    {
        if (!it.value().isObject() || (it.key().size() > 512))
            return false;

        auto &row = m_peers[it.key()];
        if (m_peers.size() > 10000)
            return false;
        row.resize(std::size(fields));
        const auto peer = it.value().toObject();
        for (size_t i = 0; i < std::size(fields); ++i)
        {
            const auto value = peer.value(fields[i]);
            if (value.isString() && (value.toString().size() > 256))
                return false;
            if (!value.isUndefined())
                row[i] = cell(value);
        }
    }
    m_rid = rid;
    return true;
}

DetailRows DetailReader::parse(const Detail tab, const QByteArray &body)
{
    m_files.clear();
    const auto document = QJsonDocument::fromJson(body);
    DetailRows result;
    if (tab == Detail::Peers)
    {
        if (!mergePeers(document.object()))
        {
            *this = {};
            return {};
        }
        return {m_peers.values(), true};
    }
    if (tab == Detail::General)
    {
        const auto properties = document.object();
        using Format = GeneralField::Format;
        for (const auto &field : generalFields())
        {
            auto raw = properties.value(field.key);
            QVariant value;
            if (field.format == Format::Private)
            {
                if (raw.isUndefined())
                    raw = properties.value(u"is_private");
                if (raw.isBool())
                    value = raw.toBool();
            }
            else if ((field.format == Format::Path) || (field.format == Format::Hash))
            {
                if (raw.isString())
                    value = cell(raw);
            }
            else if (raw.isDouble())
                value = cell(raw);
            result.rows.append(QVariantList {value});
            result.available |= value.isValid();
        }
        return result;
    }

    if (!document.isArray())
        return {};
    const auto entries = document.array();
    if (tab == Detail::Trackers)
    {
        m_trackers = TrackerList::parse(entries);
        result.trackerRevision = m_trackers.revision;
    }
    QList<UploadFile> files;
    qint64 totalSize = 0;
    for (qsizetype i = 0; i < entries.size(); ++i)
    {
        if (result.rows.size() >= MAX_ROWS)
            return {};
        if (tab == Detail::Pieces)
        {
            const int state = entries[i].toInt(-1);
            if ((state < 0) || (state > 2))
                return {};
            const qlonglong first = i;
            while (((i + 1) < entries.size()) && (entries[i + 1].toInt(-1) == state))
                ++i;
            result.rows.append(QVariantList {first, static_cast<qlonglong>(i), state});
            continue;
        }

        const auto entry = entries[i].toObject();
        if (entry.isEmpty())
            return {};
        if (tab == Detail::Files)
        {
            const auto name = entry.value(u"name").toString();
            const auto size = entry.value(u"size").toInteger(-1);
            if (name.isEmpty() || (name.size() > 8192) || (size < 0) || (size > (std::numeric_limits<qint64>::max() - totalSize)))
                return {};
            totalSize += size;
            const auto progress = entry.value(u"progress").toDouble(-1);
            const int index = entry.value(u"index").toInt(-1);
            // Stock files returns an unfiltered, index-ordered array. Keep other shapes view-only.
            if ((index == i) && (result.fileIds.size() == i) && (entry.value(u"priority").toInt(-1) >= 0))
            {
                result.fileIds.append(index);
                if (entries.size() <= UploadMetadata::MAX_SELECTION)
                    files.append({name, size});
            }
            const auto pieces = entry.value(u"piece_range").toArray();
            const int first = (pieces.size() == 2) ? pieces.at(0).toInt(-1) : -1;
            const int last = (pieces.size() == 2) ? pieces.at(1).toInt(-1) : -1;
            const auto availability = entry.value(u"availability").toDouble(-1);
            result.rows.append(QVariantList {name, size, ((progress >= 0) && (progress <= 1)) ? progress : -1,
                    entry.value(u"priority").toInt(-1), availability,
                    ((first >= 0) && (last >= first)) ? u"%1–%2"_s.arg(first).arg(last) : QString()});
        }
        else if (tab == Detail::Trackers)
            result.rows.append(QVariantList {source(entry), cell(entry.value(u"status")),
                    cell(entry.value(u"num_peers")), cell(entry.value(u"num_seeds")), cell(entry.value(u"num_leeches")), cell(entry.value(u"tier"))});
        else
            result.rows.append(QVariantList {source(entry)});
    }
    if (result.fileIds.size() != result.rows.size())
        result.fileIds.clear();
    else
        m_files = std::move(files);
    result.available = true;
    return result;
}
