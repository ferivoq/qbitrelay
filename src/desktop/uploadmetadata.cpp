/*
 * qBitRelay remote torrent metadata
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

#include "uploadmetadata.h"

#include <libtorrent/add_torrent_params.hpp>
#ifdef QBT_USES_LIBTORRENT2
#include <libtorrent/load_torrent.hpp>
#endif
#include <libtorrent/torrent_info.hpp>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Remote;

bool Remote::supportsFileSelection(const QVersionNumber &api)
{
    return (api == QVersionNumber(2, 15, 1)) || (api == QVersionNumber(2, 16, 2));
}

UploadMetadata Remote::readUpload(const QString &path, QByteArray *contents)
{
    constexpr int maxBytes = 16 * 1024 * 1024;
    const QFileInfo fileInfo(path);
    QFile file(path);
    if (!fileInfo.isAbsolute() || !fileInfo.isFile() || (fileInfo.suffix().compare(u"torrent", Qt::CaseInsensitive) != 0)
            || (fileInfo.size() <= 0) || (fileInfo.size() > maxBytes) || !file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = file.read(maxBytes + 1);
    if ((data.size() != fileInfo.size()) || (file.error() != QFileDevice::NoError))
        return {};

    UploadMetadata metadata;
#ifdef QBT_USES_LIBTORRENT2
    lt::add_torrent_params parsed;
    try
    {
        parsed = lt::load_torrent_buffer(lt::span<const char>(data.constData(), data.size()));
    }
    catch (const lt::system_error &)
    {
        return {};
    }
    if (!parsed.ti)
        return {};
    const auto &info = *parsed.ti;
    const auto hashes = info.info_hashes();
    if (hashes.has_v1())
        metadata.v1 = QString::fromLatin1(QByteArray(hashes.v1.data(), 20).toHex());
    if (hashes.has_v2())
        metadata.v2 = QString::fromLatin1(QByteArray(hashes.v2.data(), 32).toHex());
#else
    lt::error_code error;
    const lt::torrent_info info(data.constData(), static_cast<int>(data.size()), error);
    if (error || info.info_hash().is_all_zeros())
        return {};
    metadata.v1 = QString::fromLatin1(QByteArray(info.info_hash().data(), 20).toHex());
#endif
    if (metadata.id().isEmpty())
        return {};
    metadata.isPrivate = info.priv();
    metadata.fingerprint = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    // Match TorrentInfo::nativeIndexes(). Padding is absent from both Web API file arrays.
#if LIBTORRENT_VERSION_NUM >= 20100
    const auto &files = info.layout();
#else
    const auto &files = info.orig_files();
#endif
    metadata.name = QString::fromStdString(files.name());
    for (const auto index : files.file_range())
    {
        if (files.pad_file_at(index))
            continue;
        if (metadata.files.size() == UploadMetadata::MAX_SELECTION)
        {
            // Ordinary uploads still work for torrents beyond the interactive limit.
            metadata.files.clear();
            break;
        }
        const QString name = QDir::fromNativeSeparators(QString::fromStdString(files.file_path(index)));
        metadata.files.append({name, files.file_size(index)});
    }
    if (contents)
        *contents = data;
    return metadata;
}

QString UploadMetadata::id() const
{
    return v2.isEmpty() ? v1 : v2.left(40);
}

QStringList UploadMetadata::ids() const
{
    if (!v1.isEmpty() && !v2.isEmpty())
        return {id(), v1};
    return {id()};
}

bool UploadMetadata::matches(const QByteArray &body) const
{
    const QJsonArray rows = QJsonDocument::fromJson(body).array();
    if ((rows.size() != 1) || files.isEmpty())
        return false;
    const auto row = rows.first().toObject();
    const auto info = row.value(u"info").toObject();
    const auto list = info.value(u"files").toArray();
    if ((row.value(u"hash") != id()) || (row.value(u"infohash_v1") != v1) || (row.value(u"infohash_v2") != v2)
            || (info.value(u"private") != isPrivate) || (list.size() != files.size()))
        return false;
    for (qsizetype i = 0; i < files.size(); ++i)
    {
        const auto entry = list.at(i).toObject();
        if ((entry.value(u"path") != files.at(i).path) || (entry.value(u"length").toInteger(-1) != files.at(i).size))
            return false;
    }
    return true;
}

bool UploadMetadata::prioritiesMatch(const QByteArray &body, const QList<int> &priorities) const
{
    const auto list = QJsonDocument::fromJson(body).array();
    if (files.isEmpty() || (list.size() != files.size()) || (priorities.size() != files.size()))
        return false;
    // The chosen content layout can change names. Indices and lengths must remain stable.
    for (qsizetype i = 0; i < files.size(); ++i)
    {
        const auto entry = list.at(i).toObject();
        if ((entry.value(u"index").toInteger(-1) != i) || (entry.value(u"size").toInteger(-1) != files.at(i).size)
                || (entry.value(u"priority").toInt(-1) != priorities.at(i)))
            return false;
    }
    return true;
}
