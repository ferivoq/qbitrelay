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

#include "remotetransferfeed.h"

#include <algorithm>
#include <limits>

#include <QTimer>
#include <QUrl>

#include "base/bittorrent/session.h"
#include "transferlistmodel.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    using State = BitTorrent::TorrentState;

    void setStatus(TransferRow &row, const QString &name)
    {
        static const QHash<QString, State> states
        {
            {u"downloading"_s, State::Downloading}, {u"uploading"_s, State::Uploading},
            {u"stalledDL"_s, State::StalledDownloading}, {u"stalledUP"_s, State::StalledUploading},
            {u"forcedDL"_s, State::ForcedDownloading}, {u"forcedUP"_s, State::ForcedUploading},
            {u"queuedDL"_s, State::QueuedDownloading}, {u"queuedUP"_s, State::QueuedUploading},
            {u"stoppedDL"_s, State::StoppedDownloading}, {u"stoppedUP"_s, State::StoppedUploading},
            {u"pausedDL"_s, State::StoppedDownloading}, {u"pausedUP"_s, State::StoppedUploading},
            {u"checkingDL"_s, State::CheckingDownloading}, {u"checkingUP"_s, State::CheckingUploading},
            {u"metaDL"_s, State::DownloadingMetadata}, {u"forcedMetaDL"_s, State::ForcedDownloadingMetadata},
            {u"checkingResumeData"_s, State::CheckingResumeData}, {u"moving"_s, State::Moving},
            {u"error"_s, State::Error}, {u"missingFiles"_s, State::MissingFiles}
        };
        const auto state = states.value(name, State::Unknown);
        row.state = state;
        using Filter = TorrentFilter;
        auto &flags = row.statuses;
        flags[Filter::All] = true;
        flags[Filter::Downloading] = (state == State::Downloading) || (state == State::DownloadingMetadata)
                || (state == State::ForcedDownloadingMetadata) || (state == State::StalledDownloading)
                || (state == State::CheckingDownloading) || (state == State::StoppedDownloading)
                || (state == State::QueuedDownloading) || (state == State::ForcedDownloading);
        flags[Filter::Seeding] = (state == State::Uploading) || (state == State::StalledUploading)
                || (state == State::CheckingUploading) || (state == State::QueuedUploading) || (state == State::ForcedUploading);
        flags[Filter::Completed] = flags[Filter::Seeding] || (state == State::StoppedUploading);
        flags[Filter::Stopped] = (state == State::StoppedDownloading) || (state == State::StoppedUploading);
        flags[Filter::Running] = !flags[Filter::Stopped] && (state != State::Unknown);
        flags[Filter::Active] = (row.downloadPayloadRate > 0) || (row.uploadPayloadRate > 0);
        flags[Filter::Inactive] = !flags[Filter::Active];
        flags[Filter::StalledUploading] = state == State::StalledUploading;
        flags[Filter::StalledDownloading] = state == State::StalledDownloading;
        flags[Filter::Stalled] = flags[Filter::StalledUploading] || flags[Filter::StalledDownloading];
        flags[Filter::Checking] = (state == State::CheckingDownloading) || (state == State::CheckingUploading)
                || (state == State::CheckingResumeData);
        flags[Filter::Moving] = state == State::Moving;
        flags[Filter::Errored] = (state == State::Error) || (state == State::MissingFiles);
        row.isFinished = flags[Filter::Completed] || (row.progress >= 1);
    }

    QString categoryName(const QString &name)
    {
        if (name.startsWith(u'/') || name.endsWith(u'/') || name.contains(u"//")
                || name.contains(QChar(1)) || (name.count(u'/') > 64))
            return {};
        return name;
    }

    int number(const std::optional<qint64> &value)
    {
        return static_cast<int>(std::clamp<qint64>(value.value_or(0), -1, std::numeric_limits<int>::max()));
    }

    QDateTime date(const std::optional<qint64> &value)
    {
        if (!value || (*value <= 0) || (*value > 253402300799LL))
            return {};
        return QDateTime::fromSecsSinceEpoch(*value);
    }

    TransferRow project(const BitTorrent::TorrentID &id, const Remote::TorrentData &data)
    {
        TransferRow row;
        using Model = TransferListModel;
        auto &missing = row.unavailableColumns;
        static_assert(Model::NB_COLUMNS <= row.unavailableColumns.size());
        missing[Model::TR_QUEUE_POSITION] = !data.priority;
        missing[Model::TR_SIZE] = !data.size;
        missing[Model::TR_TOTAL_SIZE] = !data.totalSize;
        missing[Model::TR_PROGRESS] = !data.progress;
        missing[Model::TR_SEEDS] = !data.seeds;
        missing[Model::TR_PEERS] = !data.peers;
        missing[Model::TR_DLSPEED] = !data.downloadSpeed;
        missing[Model::TR_UPSPEED] = !data.uploadSpeed;
        missing[Model::TR_ETA] = !data.eta;
        missing[Model::TR_RATIO] = !data.ratio;
        missing[Model::TR_POPULARITY] = !data.popularity;
        missing[Model::TR_ADD_DATE] = !data.addedOn;
        missing[Model::TR_SEED_DATE] = !data.completionOn;
        missing[Model::TR_TRACKER] = !data.tracker;
        missing[Model::TR_DLLIMIT] = !data.downloadLimit;
        missing[Model::TR_UPLIMIT] = !data.uploadLimit;
        missing[Model::TR_AMOUNT_DOWNLOADED] = !data.downloaded;
        missing[Model::TR_AMOUNT_UPLOADED] = !data.uploaded;
        missing[Model::TR_AMOUNT_DOWNLOADED_SESSION] = !data.downloadedSession;
        missing[Model::TR_AMOUNT_UPLOADED_SESSION] = !data.uploadedSession;
        missing[Model::TR_AMOUNT_LEFT] = !data.amountLeft;
        missing[Model::TR_TIME_ELAPSED] = !data.timeActive;
        missing[Model::TR_SAVE_PATH] = !data.savePath;
        missing[Model::TR_COMPLETED] = !data.completed;
        missing[Model::TR_RATIO_LIMIT] = !data.maxRatio;
        missing[Model::TR_SEEN_COMPLETE_DATE] = !data.seenComplete;
        missing[Model::TR_LAST_ACTIVITY] = !data.lastActivity;
        missing[Model::TR_AVAILABILITY] = !data.availability;
        missing[Model::TR_DOWNLOAD_PATH] = !data.downloadPath;
        missing[Model::TR_REANNOUNCE] = !data.reannounce;
        missing[Model::TR_PRIVATE] = !data.isPrivate;
        missing[Model::TR_CREATE_DATE] = !data.creationDate;
        row.id = id;
        row.name = data.name.value_or(QString());
        row.category = categoryName(data.category.value_or(QString()));
        if (data.tags)
        {
            for (const QString &name : *data.tags)
            {
                if (Tag tag {name}; tag.isValid())
                    row.tags.insert(tag);
            }
        }
        row.isPrivate = data.isPrivate.value_or(false);
        row.currentTracker = QUrl(data.tracker.value_or(QString())).host();
        using Flag = BitTorrent::TorrentAnnounceStatusFlag;
        row.announceStatus.setFlag(Flag::HasWarning, data.hasTrackerWarning.value_or(false));
        row.announceStatus.setFlag(Flag::HasTrackerError, data.hasTrackerError.value_or(false));
        row.announceStatus.setFlag(Flag::HasOtherError, data.hasOtherAnnounceError.value_or(false));
        row.savePathDisplay = row.savePath = data.savePath.value_or(QString());
        row.downloadPathDisplay = row.downloadPath = data.downloadPath.value_or(QString());
        row.addedTime = date(data.addedOn);
        row.completedTime = date(data.completionOn);
        row.creationDate = date(data.creationDate);
        row.lastSeenComplete = date(data.seenComplete);
        row.queuePosition = std::max(-1, number(data.priority) - 1);
        row.downloadLimit = number(data.downloadLimit);
        row.uploadLimit = number(data.uploadLimit);
        row.downloadPayloadRate = number(data.downloadSpeed);
        row.uploadPayloadRate = number(data.uploadSpeed);
        row.totalLeechersCount = number(data.incomplete);
        row.totalSeedsCount = number(data.complete);
        row.seedsCount = number(data.seeds);
        row.leechsCount = number(data.peers);
        row.progress = std::clamp(data.progress.value_or(0), 0.0, 1.0);
        row.popularity = std::clamp(data.popularity.value_or(0), -1.0, double(BitTorrent::Torrent::MAX_RATIO));
        row.realRatio = std::clamp(data.ratio.value_or(0), -1.0, double(BitTorrent::Torrent::MAX_RATIO));
        row.distributedCopies = data.availability.value_or(-1);
        row.ratioLimit = std::clamp(data.maxRatio.value_or(-1), -1.0, double(BitTorrent::Torrent::MAX_RATIO));
        row.wantedSize = data.size.value_or(0);
        row.totalSize = data.totalSize.value_or(0);
        row.completedSize = data.completed.value_or(0);
        row.remainingSize = data.amountLeft.value_or(0);
        row.totalDownload = data.downloaded.value_or(0);
        row.totalUpload = data.uploaded.value_or(0);
        row.totalPayloadDownload = data.downloadedSession.value_or(0);
        row.totalPayloadUpload = data.uploadedSession.value_or(0);
        row.activeTime = data.timeActive.value_or(0);
        row.finishedTime = data.seedingTime.value_or(0);
        row.timeSinceActivity = date(data.lastActivity).isValid()
                ? std::max<qint64>(0, QDateTime::currentSecsSinceEpoch() - *data.lastActivity) : -1;
        row.nextAnnounce = data.reannounce.value_or(-1);
        row.eta = data.eta.value_or(-1);
        if (data.infoHashV1)
            row.hashV1 = SHA1Hash::fromString(*data.infoHashV1);
        if (data.infoHashV2)
            row.hashV2 = SHA256Hash::fromString(*data.infoHashV2);
        setStatus(row, data.state.value_or(QString()));
        row.hasMetadata = data.hasMetadata.value_or((row.state != State::DownloadingMetadata)
                && (row.state != State::ForcedDownloadingMetadata));
        return row;
    }
}

namespace
{
    std::optional<Remote::Action> remoteAction(const TransferAction action)
    {
        switch (action)
        {
        case TransferAction::Start: return Remote::Action::Start;
        case TransferAction::ForceStart: return Remote::Action::ForceStart;
        case TransferAction::Stop: return Remote::Action::Stop;
        case TransferAction::QueueUp: return Remote::Action::QueueUp;
        case TransferAction::QueueDown: return Remote::Action::QueueDown;
        case TransferAction::QueueTop: return Remote::Action::QueueTop;
        case TransferAction::QueueBottom: return Remote::Action::QueueBottom;
        case TransferAction::Recheck: return Remote::Action::Recheck;
        case TransferAction::Reannounce: return Remote::Action::Reannounce;
        case TransferAction::AddTag: return Remote::Action::AddTag;
        case TransferAction::RemoveTag: return Remote::Action::RemoveTag;
        default: return {};
        }
    }
}

void RemoteTransferFeed::bind(Remote::Connection *connection, const Remote::SyncToken &token)
{
    if (m_connection && (m_connection != connection))
    {
        m_connection->invalidateReview();
        m_defaultAge.invalidate();
        emit retired();
    }
    m_connection = connection;
    m_token = token;
}

void RemoteTransferFeed::requestAddDefaults()
{
    if (!m_connection || !m_connection->controlsEnabled())
        return;
    if (m_defaultAge.isValid() && !m_defaultAge.hasExpired(60000))
    {
        emit addDefaultsReady(m_addDefaults);
        return;
    }
    const auto id = m_connection->inspect(Remote::Query::Limits);
    if (id.isNull())
        return;
    connect(m_connection, &Remote::Connection::inspected, this, [this, id](const QUuid &request, const Remote::Inspection &defaults)
    {
        if ((id != request) || !defaults.available)
            return;
        m_addDefaults = defaults;
        m_defaultAge.start();
        emit addDefaultsReady(m_addDefaults);
    }, Qt::SingleShotConnection);
}

bool RemoteTransferFeed::supports(const TransferAction action) const
{
    const auto mapped = remoteAction(action);
    return mapped && canSubmit(*mapped);
}

QMap<QString, int> RemoteTransferFeed::rates(const Remote::Action action, const QList<TransferTarget> &targets) const
{
    if (!Remote::isRateAction(action) || m_pending.rid || (targets.size() > Remote::Command::MAX_TARGETS))
        return {};
    const bool download = (action == Remote::Action::DownloadLimit);
    const auto column = download ? TransferListModel::TR_DLLIMIT : TransferListModel::TR_UPLIMIT;
    QMap<QString, int> result;
    for (const auto &target : targets)
    {
        const auto *row = findRow(target.id);
        if (!row || !contains(target) || row->unavailableColumns[column])
            return {};
        result.insert(target.id.toString(), download ? row->downloadLimit : row->uploadLimit);
    }
    return result;
}

bool RemoteTransferFeed::canSubmit(const Remote::Action action) const
{
    return m_connection && m_connection->controlsEnabled() && !m_connection->commandPending()
            && Remote::supportsCommand(action, m_connection->status().server.apiVersion, m_statistics);
}

bool RemoteTransferFeed::execute(const TransferAction action, const QList<TransferTarget> &targets, const QString &value)
{
    if (action == TransferAction::ForceStart)
    {
        // The list shortcut only enables force start. It never toggles a forced transfer off.
        if (targets.size() != 1)
            return false;
        const auto frozen = review(targets);
        if (frozen.isEmpty() || (frozen.first().review->forceStart != false))
            return false;
        Remote::Command command {Remote::Action::ForceStart, frozen, 1};
        command.reviewed = true;
        return submit(command, targets);
    }
    const auto mapped = remoteAction(action);
    return mapped && submit({*mapped, {}, 0, value}, targets);
}

QList<Remote::Target> RemoteTransferFeed::review(const QList<TransferTarget> &targets) const
{
    if (!m_connection || m_pending.rid || (targets.size() > Remote::Command::MAX_TARGETS))
        return {};

    QList<Remote::Target> result;
    for (const auto &target : targets)
    {
        const auto key = target.id.toString();
        const auto it = m_reviews.constFind(key);
        if (!contains(target) || (it == m_reviews.cend()))
            return {};
        result.append({key, m_incarnations.value(key), it.value()});
    }
    return result;
}

bool RemoteTransferFeed::submit(Remote::Command command, const QList<TransferTarget> &targets)
{
    if (!canSubmit(command.action) || m_pending.rid)
        return false;
    if (command.action == Remote::Action::SetPreferences)
        m_defaultAge.invalidate();
    if (Remote::needsReview(command.action))
        return !command.targets.isEmpty() && (command.targets == review(targets)) && m_connection->submit(m_token, command);
    if (!command.targets.isEmpty())
        return false;

    for (const auto &target : targets)
    {
        if (!contains(target))
            return false;
        const QString key = target.id.toString();
        command.targets.append({key, m_incarnations.value(key)});
        if (command.targets.size() > Remote::Command::MAX_TARGETS)
            break; // The worker rejects the entire oversized batch.
    }
    return m_connection->submit(m_token, command);
}

bool RemoteTransferFeed::unusedLabel(const QString &name, const bool tag) const
{
    // One reference is the server definition. Children and member torrents contribute more.
    return tag ? (m_reportedTags.contains(name) && (m_tags.value(name) == 1))
               : (m_reportedCategories.contains(name) && (m_categories.value(name) == 1));
}

TagSet RemoteTransferFeed::tags() const
{
    TagSet result;
    for (auto it = m_tags.cbegin(); it != m_tags.cend(); ++it)
        result.insert(Tag(it.key()));
    return result;
}

void RemoteTransferFeed::categoryRef(const QString &category, const int delta)
{
    if (category.isEmpty())
        return;

    for (const QString &name : BitTorrent::Session::expandCategory(category))
    {
        const bool added = !m_categories.contains(name);
        if ((m_categories[name] += delta) == 0)
            m_unusedCategories.insert(name);
        if (added)
            emit categoryAdded(name);
    }
}

void RemoteTransferFeed::tagRef(const Tag &tag, const int delta)
{
    if (!tag.isValid())
        return;

    const QString name = tag.toString();
    const bool added = !m_tags.contains(name);
    if ((m_tags[name] += delta) == 0)
        m_unusedTags.insert(name);
    if (added)
        emit tagAdded(tag);
}

void RemoteTransferFeed::changeRefs(const TransferRow &row, const int delta)
{
    categoryRef(row.category, delta);
    for (const Tag &tag : row.tags)
        tagRef(tag, delta);
}

void RemoteTransferFeed::updateTrackers(const QString &url, const QSet<QString> &members, QSet<QString> &changed)
{
    const auto previous = m_members.take(url);
    for (const QString &id : previous - members)
    {
        if (m_trackers[id].remove(url) && m_trackers[id].isEmpty())
            m_trackers.remove(id);
        changed.insert(id);
    }
    for (const QString &id : members - previous)
    {
        m_trackers[id].insert(url);
        changed.insert(id);
    }
    if (!members.isEmpty())
        m_members.insert(url, members);
}

void RemoteTransferFeed::apply(const Remote::MainDataUpdate &update)
{
    Q_ASSERT(!m_pending.rid);
    Q_ASSERT(!update.full || rows().isEmpty());
    m_pending = update;
    for (const auto &name : update.removedCategories)
    {
        if (m_reportedCategories.remove(name))
            categoryRef(categoryName(name), -1);
    }
    for (auto it = update.categories.cbegin(); it != update.categories.cend(); ++it)
    {
        if (!m_reportedCategories.contains(it.key()))
            categoryRef(categoryName(it.key()), 1);
        m_reportedCategories.insert(it.key(), it.value());
    }
    for (const auto &name : update.removedTags)
    {
        if (m_reportedTags.remove(name))
            tagRef(Tag(name), -1);
    }
    for (const auto &name : update.tags)
    {
        if (!m_reportedTags.contains(name))
        {
            m_reportedTags.insert(name);
            tagRef(Tag(name), 1);
        }
    }

    QSet<QString> changed;
    for (auto it = update.torrents.cbegin(); it != update.torrents.cend(); ++it)
        changed.insert(it.key());
    for (const auto &url : update.removedTrackers)
        updateTrackers(url, {}, changed);
    for (auto it = update.trackers.cbegin(); it != update.trackers.cend(); ++it)
        updateTrackers(it.key(), it.value(), changed);

    QSet<BitTorrent::TorrentID> removed;
    for (const auto &key : update.removedTorrents)
    {
        const auto id = BitTorrent::TorrentID::fromString(key);
        if (const auto *row = findRow(id))
            changeRefs(*row, -1);
        m_incarnations.remove(key);
        m_reviews.remove(key);
        removed.insert(id);
        changed.remove(key);
    }
    removeBatch(removed);
    m_changed = changed.values();
    applySlice();
}

void RemoteTransferFeed::applySlice()
{
    QList<TransferRow> batch;
    while (!m_changed.isEmpty() && (batch.size() < 512))
    {
        const auto key = m_changed.takeLast();
        const auto id = BitTorrent::TorrentID::fromString(key);
        const auto it = m_pending.torrents.constFind(key);
        const auto *old = findRow(id);
        if (!old && (it == m_pending.torrents.cend()))
            continue;
        if (it != m_pending.torrents.cend())
        {
            m_incarnations.insert(key, it->incarnation);
            if (const auto review = Remote::TorrentReview::from(*it); review && it->state && (it->state != u"moving"))
                m_reviews.insert(key, *review);
            else
                m_reviews.remove(key);
        }
        auto row = (it != m_pending.torrents.cend()) ? project(id, it.value()) : *old;
        if (!old || (row.category != old->category) || (row.tags != old->tags))
        {
            if (old)
                changeRefs(*old, -1);
            changeRefs(row, 1);
        }
        row.trackers.clear();
        for (const auto &url : m_trackers.value(key))
        {
            const auto host = QUrl(url).host();
            if (!host.isEmpty())
                row.trackers.append(BitTorrent::TrackerEntryStatus {.url = host});
        }
        batch.append(std::move(row));
    }
    if (!batch.isEmpty())
        upsert(std::move(batch));
    if (!m_changed.isEmpty())
    {
        QTimer::singleShot(0, this, &RemoteTransferFeed::applySlice);
        return;
    }

    // Children must disappear before their parents, after all membership changes.
    auto unused = m_unusedCategories.values();
    std::sort(unused.begin(), unused.end(), std::greater<QString>());
    for (const auto &name : std::as_const(unused))
    {
        if (m_categories.value(name) == 0)
        {
            m_categories.remove(name);
            emit categoryRemoved(name);
        }
    }
    for (const auto &name : std::as_const(m_unusedTags))
    {
        if (m_tags.value(name) == 0)
        {
            m_tags.remove(name);
            emit tagRemoved(Tag(name));
        }
    }
    m_unusedTags.clear();
    m_unusedCategories.clear();
    m_statistics = m_pending.serverState;
    m_pending = {};
    emit applied();
}
