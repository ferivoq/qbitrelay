/*
 * qBitRelay remote commands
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

#include "commands.h"

#include <algorithm>
#include <utility>

#include <libtorrent/add_torrent_params.hpp>
#ifdef QBT_USES_LIBTORRENT2
#include <libtorrent/info_hash.hpp>
#endif
#include <libtorrent/magnet_uri.hpp>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include "trackers.h"

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    QString resource(const Action action)
    {
        switch (action)
        {
        case Action::Rename: return u"torrents/rename"_s;
        case Action::RenameFile: return u"torrents/renameFile"_s;
        case Action::RenameFolder: return u"torrents/renameFolder"_s;
        case Action::CreateCategory: return u"torrents/createCategory"_s;
        case Action::EditCategory: return u"torrents/editCategory"_s;
        case Action::DeleteCategory: return u"torrents/removeCategories"_s;
        case Action::CreateTag: return u"torrents/createTags"_s;
        case Action::DeleteTag: return u"torrents/deleteTags"_s;
        case Action::AddTracker: return u"torrents/addTrackers"_s;
        case Action::EditTracker: return u"torrents/editTracker"_s;
        case Action::RemoveTracker: return u"torrents/removeTrackers"_s;
        case Action::Remove:
        case Action::DeleteFiles: return u"torrents/delete"_s;
        case Action::Move: return u"torrents/setLocation"_s;
        case Action::SetCategory: return u"torrents/setCategory"_s;
        case Action::SetAutomatic: return u"torrents/setAutoManagement"_s;
        case Action::SetPreferences: return u"app/setPreferences"_s;
        case Action::ForceStart: return u"torrents/setForceStart"_s;
        case Action::Sequential: return u"torrents/toggleSequentialDownload"_s;
        case Action::FirstLast: return u"torrents/toggleFirstLastPiecePrio"_s;
        case Action::Start: return u"torrents/start"_s;
        case Action::Stop: return u"torrents/stop"_s;
        case Action::QueueUp: return u"torrents/increasePrio"_s;
        case Action::QueueDown: return u"torrents/decreasePrio"_s;
        case Action::QueueTop: return u"torrents/topPrio"_s;
        case Action::QueueBottom: return u"torrents/bottomPrio"_s;
        case Action::Recheck: return u"torrents/recheck"_s;
        case Action::Reannounce: return u"torrents/reannounce"_s;
        case Action::DownloadLimit: return u"torrents/setDownloadLimit"_s;
        case Action::UploadLimit: return u"torrents/setUploadLimit"_s;
        case Action::AddTag: return u"torrents/addTags"_s;
        case Action::RemoveTag: return u"torrents/removeTags"_s;
        case Action::FilePriority: return u"torrents/filePrio"_s;
        case Action::AddMagnet:
        case Action::UploadTorrent: return u"torrents/add"_s;
        case Action::PauseSession: return u"transfer/pauseSession"_s;
        case Action::ResumeSession: return u"transfer/resumeSession"_s;
        }
        return {};
    }

    bool validRelativePath(const QString &path)
    {
        if (path.isEmpty() || (path.size() > 4096) || (path.count(u'/') > 64))
            return false;
        for (const auto &part : path.split(u'/'))
        {
            if (!validContentName(part))
                return false;
        }
        return true;
    }

    bool prepareContentRename(const Command &command, Submission &request)
    {
        const auto &before = command.fileLayout;
        const auto &source = command.serverPath;
        if ((command.targets.size() != 1) || before.isEmpty() || (before.size() > UploadMetadata::MAX_SELECTION)
                || !validRelativePath(source) || !validContentName(command.text))
            return false;

        // Only a new leaf is editable. Never use desktop path semantics for a server path.
        const QString destination = source.left(source.lastIndexOf(u'/') + 1) + command.text;
        const bool folder = command.action == Action::RenameFolder;
        const auto folded = [](const QString &path) { return path.normalized(QString::NormalizationForm_C).toCaseFolded(); };
        const auto oldKey = folded(source);
        const auto newKey = folded(destination);
        const QString oldPrefix = oldKey + u'/';
        const QString newPrefix = newKey + u'/';
        const QString prefix = source + u'/';
        bool matched = false;
        QSet<QString> seen;
        for (const auto &file : before)
        {
            if (!validRelativePath(file.path) || (file.size < 0))
                return false;
            const auto key = folded(file.path);
            if (seen.contains(key) || (key == newKey) || key.startsWith(newPrefix))
                return false;
            seen.insert(key);

            const bool affected = folder ? file.path.startsWith(prefix) : (file.path == source);
            if (!affected)
            {
                // Refuse ambiguous case variants or a file and directory sharing a name.
                if ((key == oldKey) || key.startsWith(oldPrefix))
                    return false;
                request.expectedFiles.append(file);
                continue;
            }

            matched = true;
            const QString changed = destination + file.path.sliced(source.size());
            if (changed.size() > 4096)
                return false;
            request.expectedFiles.append({changed, file.size});
        }
        if (!matched)
            return false;

        request.body = "hash=" + command.targets.first().id.toLatin1() + "&oldPath=" + QUrl::toPercentEncoding(source)
                + "&newPath=" + QUrl::toPercentEncoding(destination);
        return true;
    }

    QStringView optionKey(const Action action)
    {
        switch (action)
        {
        case Action::ForceStart: return u"force_start";
        case Action::Sequential: return u"seq_dl";
        case Action::FirstLast: return u"f_l_piece_prio";
        default: return {};
        }
    }

    bool singleLine(const QString &text)
    {
        return !text.contains(u'\n') && !text.contains(u'\r') && !text.contains(QChar::Null);
    }

    QStringList magnetIds(const QString &magnet)
    {
        lt::error_code error;
        const auto parsed = lt::parse_magnet_uri(magnet.toStdString(), error);
        if (error)
            return {};
#ifdef QBT_USES_LIBTORRENT2
        const auto hashes = parsed.info_hashes;
        if (!hashes.has_v1() && !hashes.has_v2())
            return {};

        QStringList ids;
        if (hashes.has_v2())
            ids.append(QString::fromLatin1(QByteArray(hashes.v2.data(), 20).toHex()));
        if (hashes.has_v1())
            ids.append(QString::fromLatin1(QByteArray(hashes.v1.data(), 20).toHex()));
        return ids;
#else
        const auto hash = parsed.info_hash;
        if (error || hash.is_all_zeros())
            return {};
        return {QString::fromLatin1(QByteArray(hash.data(), 20).toHex())};
#endif
    }

    Outcome prepareAdd(const Command &command, const MainDataSnapshot &snapshot, Submission &request)
    {
        if (!command.targets.isEmpty() || (!command.serverPath.isEmpty() && !ServerPath {command.serverPath}.valid())
                || command.text.isEmpty() || !singleLine(command.text))
            return Outcome::Invalid;

        const AddOptions &options = command.add;
        if (!singleLine(options.name) || (options.name.size() > 255) || (options.tags.size() > 100)
                || (options.automatic && !command.serverPath.isEmpty())
                || !singleLine(options.category)
                || (!options.layout.isEmpty() && (options.layout != u"Original") && (options.layout != u"Subfolder")
                        && (options.layout != u"NoSubfolder")))
            return Outcome::Invalid;
        for (const QString &tag : options.tags)
        {
            if (tag.isEmpty() || (tag.size() > 255) || (tag.trimmed() != tag) || tag.contains(u',') || !singleLine(tag))
                return Outcome::Invalid;
        }

        QByteArray data;
        QStringList ids;
        const bool selective = !options.priorities.isEmpty();
        if (command.action == Action::UploadTorrent)
        {
            auto metadata = readUpload(command.text, &data);
            if (metadata.id().isEmpty() || (!options.fingerprint.isEmpty() && (metadata.fingerprint != options.fingerprint)))
                return Outcome::Invalid;
            ids = metadata.ids();
            if (selective)
            {
                if (!command.stopped || (metadata.id() != options.previewId) || options.fingerprint.isEmpty()
                        || (options.priorities.size() != metadata.files.size()))
                    return Outcome::Invalid;
                request.metadata = std::move(metadata);
            }
        }
        else
        {
            if (selective || !command.text.startsWith(u"magnet:?") || (command.text.size() > 32768))
                return Outcome::Invalid;
            ids = magnetIds(command.text);
        }
        if (ids.isEmpty() || (!options.previewId.isEmpty() && !ids.contains(options.previewId)))
            return Outcome::Invalid;
        const auto target = checkAddTarget(options, ids, snapshot);
        if (target != Outcome::Sending)
            return target;
        request.addedId = ids.first();

        QList<QPair<QByteArray, QString>> fields {{"stopped", command.stopped ? u"true"_s : u"false"_s}};
        if (options.automatic)
            fields.append({"autoTMM", u"true"_s});
        else if (!command.serverPath.isEmpty())
        {
            fields.append({"autoTMM", u"false"_s});
            fields.append({"savepath", command.serverPath});
        }
        if (!options.category.isEmpty())
            fields.append({"category", options.category});
        if (!options.tags.isEmpty())
            fields.append({"tags", options.tags.join(u',')});
        if (!options.name.isEmpty())
            fields.append({"rename", options.name});
        if (!options.layout.isEmpty())
            fields.append({"contentLayout", options.layout});
        if (options.sequential)
            fields.append({"sequentialDownload", u"true"_s});
        if (options.firstLast)
            fields.append({"firstLastPiecePrio", u"true"_s});
        if (options.top)
            fields.append({"addToTopOfQueue", *options.top ? u"true"_s : u"false"_s});

        if (selective)
        {
            QByteArray priorities;
            bool wanted = false;
            for (const int priority : options.priorities)
            {
                if ((priority != 0) && (priority != 1) && (priority != 6) && (priority != 7))
                    return Outcome::Invalid;
                wanted |= (priority != 0);
                if (!priorities.isEmpty())
                    priorities += "%2C";
                priorities += QByteArray::number(priority);
            }
            if (!wanted)
                return Outcome::Invalid;

            // Stock rejects filePriorities on multipart adds. Cache only the metadata first.
            request.resource = u"torrents/parseMetadata"_s;
            const auto &metadata = request.metadata;
            request.cachedAdd = "urls=" + (metadata.v2.isEmpty() ? metadata.v1 : metadata.v2).toLatin1();
            for (const auto &[field, value] : std::as_const(fields))
                request.cachedAdd += '&' + field + '=' + QUrl::toPercentEncoding(value);
            request.cachedAdd += "&filePriorities=" + priorities;
            fields.clear();
        }

        if (data.isEmpty())
        {
            request.body = "urls=" + QUrl::toPercentEncoding(command.text);
            for (const auto &[field, value] : std::as_const(fields))
                request.body += '&' + field + '=' + QUrl::toPercentEncoding(value);
        }
        else
        {
            const QByteArray boundary = QUuid::createUuid().toByteArray(QUuid::Id128);
            request.contentType = "multipart/form-data; boundary=" + boundary;
            const QByteArray part = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"";
            for (const auto &[field, value] : std::as_const(fields))
                request.body += part + field + "\"\r\n\r\n" + value.toUtf8() + "\r\n";
            request.body += part + "torrents\"; filename=\"upload.torrent\"\r\nContent-Type: application/x-bittorrent\r\n\r\n";
            request.body += data;
            request.body += "\r\n--" + boundary + "--\r\n";
        }
        return Outcome::Sending;
    }
}

Outcome Remote::checkAddTarget(const AddOptions &options, const QStringList &ids, const MainDataSnapshot &snapshot)
{
    if (ids.isEmpty() || (options.top && !snapshot.serverState.queueing.value_or(false))
            || (!options.category.isEmpty() && !snapshot.categories.contains(options.category)))
        return Outcome::Invalid;
    for (const auto &id : ids)
    {
        if (snapshot.torrents.contains(id))
            return Outcome::Duplicate;
        for (const auto &row : snapshot.torrents)
        {
            if ((row.infoHashV1 == id) || (row.infoHashV2 && row.infoHashV2->startsWith(id)))
                return Outcome::Duplicate;
        }
    }
    return Outcome::Sending;
}

Features Remote::enabledFeatures(const QStringView disabled)
{
    Features enabled = Feature::Sessions | Feature::Details | Feature::Controls | Feature::Adds
            | Feature::Management | Feature::Preferences | Feature::Browsing;
    for (const auto option : disabled.split(u',', Qt::SkipEmptyParts))
    {
        const auto name = option.trimmed();
        if (name == u"all")
            return {};
        if (name == u"details")
            enabled.setFlag(Feature::Details, false);
        else if (name == u"controls")
            enabled &= Feature::Sessions | Feature::Details;
        else if (name == u"adds")
            enabled.setFlag(Feature::Adds, false);
        else if (name == u"management")
            enabled.setFlag(Feature::Management, false);
        else if (name == u"preferences")
            enabled.setFlag(Feature::Preferences, false);
        else if (name == u"browsing")
            enabled.setFlag(Feature::Browsing, false);
        else
            return {}; // Fail closed on a misspelled override.
    }
    return enabled;
}

bool Remote::isEnabled(const Feature feature)
{
    static const Features enabled = enabledFeatures(qEnvironmentVariable("QBITRELAY_DISABLE_REMOTE"));
    return enabled.testFlag(feature);
}

bool Remote::isContentRename(const Action action)
{
    return (action == Action::RenameFile) || (action == Action::RenameFolder);
}

bool Remote::validContentName(const QString &name)
{
    // Use a portable subset even when the desktop and server use different filesystems.
    if (!validName(name) || !name.isValidUtf16() || (name.toUtf8().size() > 255) || name.endsWith(u'.')
            || std::ranges::any_of(name, [](const QChar ch) { return QStringView(u"\\/:*?\"<>|").contains(ch); }))
        return false;
    const auto stem = name.section(u'.', 0, 0).trimmed().toUpper();
    if ((stem == u"CON") || (stem == u"PRN") || (stem == u"AUX") || (stem == u"NUL"))
        return false;
    return !((stem.size() == 4) && (stem.startsWith(u"COM") || stem.startsWith(u"LPT")) && stem.back().isDigit());
}

bool Remote::isTrackerAction(const Action action)
{
    return (action == Action::AddTracker) || (action == Action::EditTracker) || (action == Action::RemoveTracker);
}

bool Remote::isRateAction(const Action action)
{
    return (action == Action::DownloadLimit) || (action == Action::UploadLimit);
}

bool Remote::needsReview(const Action action)
{
    return (action == Action::Rename) || (action == Action::Remove) || (action == Action::DeleteFiles) || (action == Action::Move)
            || (action == Action::SetCategory) || (action == Action::SetAutomatic) || isTransferOption(action)
            || isContentRename(action);
}

bool Remote::isTransferOption(const Action action)
{
    return !optionKey(action).isEmpty();
}

std::optional<bool> Remote::transferOption(const Action action, const TorrentReview &review)
{
    switch (action)
    {
    case Action::ForceStart: return review.forceStart;
    case Action::Sequential: return review.sequential;
    case Action::FirstLast: return review.firstLast;
    default: return {};
    }
}

bool Remote::matchesReview(const Command &command, const QByteArray &body)
{
    if (command.action == Action::SetPreferences)
    {
        const auto result = inspectResponse(Query::Limits, body);
        return result.available && command.limits.matches(result.limits);
    }

    if (isLabelAction(command.action))
        return matchesLabel(command, body);
    const auto rows = QJsonDocument::fromJson(body).array();
    if (rows.isEmpty() || (rows.size() != command.targets.size()))
        return false;
    if (isRateAction(command.action))
    {
        const auto key = (command.action == Action::DownloadLimit) ? u"dl_limit"_s : u"up_limit"_s;
        auto rates = command.previousRates;
        for (const auto &value : rows)
        {
            const auto row = value.toObject();
            const auto id = row.value(u"hash").toString();
            if (!rates.contains(id) || (row.value(key).toInt(-2) != rates.take(id)))
                return false;
        }
        return rates.isEmpty();
    }
    QHash<QString, TorrentReview> expected;
    for (const auto &target : command.targets)
    {
        if (!target.review)
            return false;
        expected.insert(target.id, *target.review);
    }
    for (const auto &value : rows)
    {
        const auto row = value.toObject();
        const auto id = row.value(u"hash").toString();
        if (!expected.contains(id))
            return false;
        const auto review = expected.take(id);
        if (isTransferOption(command.action))
        {
            const auto before = transferOption(command.action, review);
            const auto actual = row.value(optionKey(command.action));
            if (!before || !actual.isBool() || (actual.toBool() != *before))
                return false;
        }
        if ((row.value(u"name") != review.name) || (row.value(u"added_on").toInteger(-1) != review.addedOn)
                || (row.value(u"save_path") != review.save.text) || (row.value(u"download_path") != review.download.text)
                || (row.value(u"content_path") != review.content.text) || (row.value(u"category") != review.category)
                || (row.value(u"auto_tmm") != review.automatic) || !row.value(u"state").isString() || (row.value(u"state").toString() == u"moving"))
            return false;
    }
    return expected.isEmpty();
}

bool Remote::supportsControls(const QVersionNumber &api)
{
    return isEnabled(Feature::Controls) && ((api == QVersionNumber(2, 11, 2)) || (api == QVersionNumber(2, 11, 4))
            || (api == QVersionNumber(2, 15, 1)) || (api == QVersionNumber(2, 16, 2)));
}

bool Remote::supportsCommand(const Action action, const QVersionNumber &api, const ServerState &state)
{
    if (!supportsControls(api))
        return false;
    if (isTrackerAction(action) || isContentRename(action))
        return isEnabled(Feature::Details) && isEnabled(Feature::Management);
    if (needsReview(action) || isLabelAction(action))
        return isEnabled(Feature::Management);

    switch (action)
    {
    case Action::AddMagnet:
    case Action::UploadTorrent:
        return isEnabled(Feature::Adds);
    case Action::FilePriority:
        return isEnabled(Feature::Details);
    case Action::SetPreferences:
        return isEnabled(Feature::Preferences);
    case Action::PauseSession:
    case Action::ResumeSession:
        return (api == QVersionNumber(2, 16, 2)) && (state.paused == (action == Action::ResumeSession));
    case Action::QueueUp:
    case Action::QueueDown:
    case Action::QueueTop:
    case Action::QueueBottom:
        return state.queueing.value_or(false);
    default:
        return !resource(action).isEmpty();
    }
}

Outcome Remote::prepare(const Command &command, const MainDataSnapshot &snapshot, const QSet<int> &fileIds, Submission &request)
{
    const auto action = command.action;
    request.resource = resource(action);
    if (request.resource.isEmpty())
        return Outcome::Invalid;
    if (isLabelAction(action))
        return prepareLabel(command, snapshot, request);
    if ((action == Action::AddMagnet) || (action == Action::UploadTorrent))
        return prepareAdd(command, snapshot, request);
    if ((action == Action::PauseSession) || (action == Action::ResumeSession))
        return command.targets.isEmpty() ? Outcome::Sending : Outcome::Invalid;

    if (action == Action::SetPreferences)
    {
        request.preflight = u"app/preferences"_s;
        request.body = command.limits.form();
        return (command.targets.isEmpty() && !request.body.isEmpty()) ? Outcome::Sending : Outcome::Invalid;
    }

    if (needsReview(action) && (!command.reviewed || (command.confirmedDeletion != (action == Action::DeleteFiles))))
        return Outcome::Invalid;
    if (command.targets.isEmpty() || (command.targets.size() > Command::MAX_TARGETS))
        return Outcome::Invalid;
    QStringList ids;
    for (const auto &target : command.targets)
    {
        // MainData accepts only canonical 40-character API keys.
        const auto it = snapshot.torrents.constFind(target.id);
        if ((target.id.size() != 40) || (it == snapshot.torrents.cend())
                || !target.incarnation || (it->incarnation != target.incarnation) || ids.contains(target.id))
            return Outcome::Invalid;
        if (needsReview(action) && (!target.review || (target.review != TorrentReview::from(*it))
                || (it->state == u"moving") || ((action == Action::DeleteFiles) && target.review->content.parent().isEmpty())))
            return Outcome::Invalid;
        if (isRateAction(action))
        {
            const auto rate = (action == Action::DownloadLimit) ? it->downloadLimit : it->uploadLimit;
            if (!rate || (*rate < -1) || (command.previousRates.value(target.id, -2) != *rate))
                return Outcome::Invalid;
        }
        ids.append(target.id);
        request.positions.insert(target.id, it->priority.value_or(-1));
    }

    request.body = "hashes=" + QUrl::toPercentEncoding(ids.join(u'|'));
    if (needsReview(action) || isRateAction(action))
        request.preflight = u"torrents/info?" + QString::fromLatin1(request.body);
    switch (action)
    {
    case Action::ForceStart:
    case Action::Sequential:
    case Action::FirstLast:
    {
        // Stock exposes toggles for download order. Every included target
        // must have a known, opposite value, both here and at preflight.
        if ((command.value != 0) && (command.value != 1))
            return Outcome::Invalid;
        for (const auto &target : command.targets)
        {
            const auto before = transferOption(action, *target.review);
            if (!before || (*before == static_cast<bool>(command.value)))
                return Outcome::Invalid;
        }
        if (action == Action::ForceStart)
            request.body += command.value ? "&value=true" : "&value=false";
        break;
    }
    case Action::RenameFile:
    case Action::RenameFolder:
        return prepareContentRename(command, request) ? Outcome::Sending : Outcome::Invalid;
    case Action::Rename:
        if ((ids.size() != 1) || !validName(command.text) || (command.text == command.targets.first().review->name))
            return Outcome::Invalid;
        request.body = "hash=" + ids.first().toLatin1() + "&name=" + QUrl::toPercentEncoding(command.text);
        break;
    case Action::Remove:
        request.body += "&deleteFiles=false";
        break;
    case Action::DeleteFiles:
        request.body += "&deleteFiles=true";
        break;
    case Action::Move:
        if (!ServerPath {command.serverPath}.valid())
            return Outcome::Invalid;
        request.body += "&location=" + QUrl::toPercentEncoding(command.serverPath);
        break;
    case Action::SetCategory:
        if (!singleLine(command.text) || (!command.text.isEmpty() && !snapshot.categories.contains(command.text)))
            return Outcome::Invalid;
        request.body += "&category=" + QUrl::toPercentEncoding(command.text);
        break;
    case Action::SetAutomatic:
        if ((command.value != 0) && (command.value != 1))
            return Outcome::Invalid;
        request.body += command.value ? "&enable=true" : "&enable=false";
        break;
    case Action::DownloadLimit:
    case Action::UploadLimit:
        if ((command.value < 0) || (command.previousRates.size() != ids.size()))
            return Outcome::Invalid;
        request.body += "&limit=" + QByteArray::number(command.value);
        break;
    case Action::AddTracker:
    case Action::EditTracker:
    case Action::RemoveTracker:
        if ((ids.size() != 1) || command.trackerRevision.isEmpty()
                || ((action == Action::RemoveTracker) ? !command.text.isEmpty() : !validTracker(command.text)))
            return Outcome::Invalid;
        request.preflight = u"torrents/trackers?hash="_s + ids.first();
        request.body.clear(); // Resolve the original URL only on a matching fresh read.
        break;
    case Action::AddTag:
    case Action::RemoveTag:
        // An empty removeTags argument means clear ALL tags on stock servers.
        if (command.text.isEmpty() || (command.text.size() > 256) || command.text.contains(u',')
                || !singleLine(command.text) || (command.text.trimmed() != command.text))
            return Outcome::Invalid;
        request.body += "&tags=" + QUrl::toPercentEncoding(command.text);
        break;
    case Action::FilePriority:
    {
        if ((ids.size() != 1) || command.files.isEmpty() || (command.files.size() > Command::MAX_TARGETS)
                || ((command.value != 0) && (command.value != 1) && (command.value != 6) && (command.value != 7)))
            return Outcome::Invalid;
        QStringList indexes;
        for (const int index : command.files)
        {
            if ((index < 0) || !fileIds.contains(index) || indexes.contains(QString::number(index)))
                return Outcome::Invalid;
            indexes.append(QString::number(index));
        }
        request.body = "hash=" + ids.first().toLatin1() + "&id=" + QUrl::toPercentEncoding(indexes.join(u'|'))
                + "&priority=" + QByteArray::number(command.value);
        break;
    }
    default:
        break;
    }
    return Outcome::Sending;
}

Outcome Remote::interpretReply(const int status, const QByteArray &body, const QString &addedId, const QVersionNumber &api)
{
    if ((status >= 400) && (status < 500) && (status != 408))
        return Outcome::Rejected;
    if ((status != 200) && (status != 204) && (status != 202))
        return Outcome::Unknown;
    if (body.trimmed() == "Fails.")
        return Outcome::Rejected;
    if (addedId.isEmpty())
        return ((status != 202) && body.isEmpty()) ? Outcome::Accepted : Outcome::Unknown;
    if (api < QVersionNumber(2, 14))
        return ((status == 200) && (body.trimmed() == "Ok.")) ? Outcome::Pending : Outcome::Unknown;

    const auto result = QJsonDocument::fromJson(body).object();
    const int success = result.value(u"success_count").toInt(-1);
    const int pending = result.value(u"pending_count").toInt(-1);
    const int failure = result.value(u"failure_count").toInt(-1);
    const auto ids = result.value(u"added_torrent_ids");
    if (!ids.isArray() || (success < 0) || (pending < 0) || (failure < 0)
            || ((static_cast<qint64>(success) + pending + failure) != 1) || (ids.toArray().size() != success))
        return Outcome::Unknown;
    if (failure)
        return Outcome::Rejected;
    if (success && (ids.toArray().first().toString() != addedId))
        return Outcome::Unknown;
    return Outcome::Pending;
}

QStringList Remote::unconfirmedTargets(const Command &command, const Submission &request, const MainDataSnapshot &snapshot)
{
    QStringList remaining;
    for (const auto &target : command.targets)
    {
        const auto it = snapshot.torrents.constFind(target.id);
        if (((command.action == Action::Remove) || (command.action == Action::DeleteFiles)) && (it == snapshot.torrents.cend()))
            continue;
        bool confirmed = false;
        if ((it != snapshot.torrents.cend()) && (it->incarnation == target.incarnation))
        {
            const auto &row = it.value();
            const auto position = request.positions.value(target.id);
            switch (command.action)
            {
            case Action::ForceStart:
            case Action::Sequential:
            case Action::FirstLast:
                if (const auto current = TorrentReview::from(row); current && target.review && (current->addedOn == target.review->addedOn))
                    confirmed = (transferOption(command.action, *current) == static_cast<bool>(command.value));
                break;
            case Action::Rename:
                confirmed = (row.name == command.text);
                break;
            case Action::Move:
                confirmed = (row.automatic == false) && row.savePath && (row.state != u"moving")
                        && (ServerPath {*row.savePath}.comparable() == ServerPath {command.serverPath}.comparable());
                break;
            case Action::SetCategory:
                confirmed = (row.category == command.text);
                break;
            case Action::SetAutomatic:
                confirmed = (row.automatic == static_cast<bool>(command.value));
                break;
            case Action::Start:
            case Action::Stop:
                if (row.state)
                {
                    const auto &state = *row.state;
                    confirmed = (command.action == Action::Stop)
                            ? ((state == u"stoppedDL") || (state == u"stoppedUP"))
                            : ((state == u"downloading") || (state == u"uploading") || (state == u"metaDL")
                                || (state == u"stalledDL") || (state == u"stalledUP") || (state == u"forcedMetaDL")
                                || (state == u"forcedDL") || (state == u"forcedUP") || (state == u"queuedDL") || (state == u"queuedUP"));
                }
                break;
            case Action::DownloadLimit:
            case Action::UploadLimit:
            {
                const auto limit = (command.action == Action::DownloadLimit) ? row.downloadLimit : row.uploadLimit;
                confirmed = limit && ((*limit == command.value) || (!command.value && (*limit == -1)));
                break;
            }
            case Action::AddTag:
            case Action::RemoveTag:
                confirmed = row.tags && (row.tags->contains(command.text) == (command.action == Action::AddTag));
                break;
            case Action::QueueUp:
            case Action::QueueTop:
                confirmed = row.priority && (*row.priority > 0) && (*row.priority < position);
                break;
            case Action::QueueDown:
            case Action::QueueBottom:
                confirmed = (position > 0) && row.priority && (*row.priority > position);
                break;
            default:
                break;
            }
        }
        if (!confirmed)
            remaining.append(target.id);
    }
    return remaining;
}
