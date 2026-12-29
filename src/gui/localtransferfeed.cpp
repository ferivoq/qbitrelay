/*
 * qBitRelay desktop transfer feed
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

#include "localtransferfeed.h"

#include <utility>

#include "base/bittorrent/session.h"

namespace
{
    TransferRow project(const BitTorrent::Torrent *torrent)
    {
        TransferRow row;
        static_cast<TorrentFilter::Values &>(row) = TorrentFilter::values(torrent);
        row.name = torrent->name();
        row.error = torrent->error();
        row.currentTracker = torrent->currentTracker();
        const Path savePath = torrent->savePath();
        const Path downloadPath = torrent->downloadPath();
        row.savePath = savePath.data();
        row.savePathDisplay = savePath.toString();
        row.downloadPath = downloadPath.data();
        row.downloadPathDisplay = downloadPath.toString();
        row.addedTime = torrent->addedTime();
        row.creationDate = torrent->creationDate();
        row.completedTime = torrent->completedTime();
        row.lastSeenComplete = torrent->lastSeenComplete();
        row.queuePosition = torrent->queuePosition();
        row.downloadLimit = torrent->downloadLimit();
        row.uploadLimit = torrent->uploadLimit();
        row.downloadPayloadRate = torrent->downloadPayloadRate();
        row.uploadPayloadRate = torrent->uploadPayloadRate();
        row.totalLeechersCount = torrent->totalLeechersCount();
        row.totalSeedsCount = torrent->totalSeedsCount();
        row.seedsCount = torrent->seedsCount();
        row.leechsCount = torrent->leechsCount();
        row.progress = torrent->progress();
        row.popularity = torrent->popularity();
        row.realRatio = torrent->realRatio();
        row.distributedCopies = torrent->distributedCopies();
        row.ratioLimit = torrent->effectiveShareLimits().ratioLimit;
        row.wantedSize = torrent->wantedSize();
        row.totalSize = torrent->totalSize();
        row.completedSize = torrent->completedSize();
        row.remainingSize = torrent->remainingSize();
        row.totalDownload = torrent->totalDownload();
        row.totalUpload = torrent->totalUpload();
        row.totalPayloadDownload = torrent->totalPayloadDownload();
        row.totalPayloadUpload = torrent->totalPayloadUpload();
        row.activeTime = torrent->activeTime();
        row.finishedTime = torrent->finishedTime();
        row.timeSinceActivity = torrent->timeSinceActivity();
        row.nextAnnounce = torrent->nextAnnounce();
        row.eta = torrent->eta();
        row.hasMetadata = torrent->hasMetadata();
        row.isFinished = torrent->isFinished();
        row.state = torrent->state();
        row.hashV1 = torrent->infoHash().v1();
        row.hashV2 = torrent->infoHash().v2();
        return row;
    }
}

LocalTransferFeed::LocalTransferFeed(BitTorrent::Session &session, QObject *parent)
    : TransferFeed {parent}
    , m_session {session}
{
    using namespace BitTorrent;
    connect(&session, &Session::categoryAdded, this, &TransferFeed::categoryAdded);
    connect(&session, &Session::categoryRemoved, this, &TransferFeed::categoryRemoved);
    connect(&session, &Session::subcategoriesSupportChanged, this, &TransferFeed::subcategoriesSupportChanged);
    connect(&session, &Session::tagAdded, this, &TransferFeed::tagAdded);
    connect(&session, &Session::tagRemoved, this, &TransferFeed::tagRemoved);
    connect(&session, &Session::torrentsLoaded, this, &LocalTransferFeed::load);
    connect(&session, &Session::torrentsUpdated, this, [this](const QList<Torrent *> &torrents)
    {
        QList<TransferRow> updates;
        updates.reserve(torrents.size());
        for (const Torrent *torrent : torrents)
        {
            if (hasRow(torrent->id()))
                updates.append(project(torrent));
        }
        upsert(std::move(updates));
    });
    connect(&session, &Session::torrentAboutToBeRemoved, this, [this](const Torrent *torrent)
    {
        remove(torrent->id());
    });
    connect(&session, &Session::torrentInfoHashChanged, this, [this](const Torrent *torrent, const InfoHash &previous)
    {
        rekey(previous.toTorrentID(), project(torrent));
    });
    connect(&session, &Session::torrentFinished, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentMetadataReceived, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentStarted, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentStopped, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentFinishedChecking, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::trackerEntryStatusesUpdated, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::trackersAdded, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::trackersRemoved, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::trackersReset, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentCategoryChanged, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentTagAdded, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentTagRemoved, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentSavePathChanged, this, &LocalTransferFeed::refresh);
    connect(&session, &Session::torrentSavingModeChanged, this, &LocalTransferFeed::refresh);

    load(session.torrents());
}

void LocalTransferFeed::load(const QList<BitTorrent::Torrent *> &torrents)
{
    QList<TransferRow> rows;
    rows.reserve(torrents.size());
    for (const auto *torrent : torrents)
        rows.append(project(torrent));
    upsert(std::move(rows));
}

void LocalTransferFeed::refresh(BitTorrent::Torrent *torrent)
{
    if (hasRow(torrent->id()))
        upsert({project(torrent)});
}

QStringList LocalTransferFeed::categories() const
{
    return m_session.categories();
}

TagSet LocalTransferFeed::tags() const
{
    return m_session.tags();
}

BitTorrent::Torrent *LocalTransferFeed::resolve(const TransferTarget &target) const
{
    return contains(target) ? m_session.getTorrent(target.id) : nullptr;
}

bool LocalTransferFeed::supports(const TransferAction action) const
{
    switch (action)
    {
    case TransferAction::QueueUp:
    case TransferAction::QueueDown:
    case TransferAction::QueueTop:
    case TransferAction::QueueBottom:
        return m_session.isQueueingSystemEnabled();
    default:
        return true;
    }
}

bool LocalTransferFeed::execute(const TransferAction action, const QList<TransferTarget> &targets, const QString &value)
{
    using namespace BitTorrent;
    QList<TorrentID> ids;
    ids.reserve(targets.size());
    for (const auto &target : targets)
    {
        if (!resolve(target))
            return false;
        ids.append(target.id);
    }

    switch (action)
    {
    case TransferAction::QueueUp: m_session.increaseTorrentsQueuePos(ids); return true;
    case TransferAction::QueueDown: m_session.decreaseTorrentsQueuePos(ids); return true;
    case TransferAction::QueueTop: m_session.topTorrentsQueuePos(ids); return true;
    case TransferAction::QueueBottom: m_session.bottomTorrentsQueuePos(ids); return true;
    default: break;
    }

    for (const auto &target : targets)
    {
        Torrent *torrent = resolve(target);
        if (!torrent)
            return false;

        switch (action)
        {
        case TransferAction::Start: torrent->start(); break;
        case TransferAction::ForceStart: torrent->start(TorrentOperatingMode::Forced); break;
        case TransferAction::Stop: torrent->stop(); break;
        case TransferAction::Recheck: torrent->forceRecheck(); break;
        case TransferAction::Reannounce:
            torrent->forceReannounce();
            torrent->forceDHTAnnounce();
            break;
        case TransferAction::Rename:
            torrent->setName(value);
            refresh(torrent);
            break;
        case TransferAction::SetCategory: torrent->setCategory(value); break;
        case TransferAction::AddTag: torrent->addTag(Tag {value}); break;
        case TransferAction::RemoveTag: torrent->removeTag(Tag {value}); break;
        case TransferAction::ClearTags: torrent->clearTags(); break;
        case TransferAction::Remove:
        case TransferAction::RemoveWithContent:
            if (!m_session.removeTorrent(target.id, (action == TransferAction::Remove)
                    ? TorrentRemoveOption::KeepContent : TorrentRemoveOption::RemoveContent))
                return false;
            break;
        default: return false;
        }
    }
    return true;
}
