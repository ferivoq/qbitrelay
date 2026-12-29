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

#pragma once

#include <array>
#include <bitset>

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QUuid>

#include "base/bittorrent/torrent.h"
#include "base/torrentfilter.h"

struct TransferRow : TorrentFilter::Values
{
    std::bitset<64> unavailableColumns;
    QString name;
    QString error;
    QString currentTracker;
    QString savePath;
    QString savePathDisplay;
    QString downloadPath;
    QString downloadPathDisplay;
    QDateTime addedTime;
    QDateTime creationDate;
    QDateTime completedTime;
    QDateTime lastSeenComplete;
    int queuePosition = 0;
    int downloadLimit = 0;
    int uploadLimit = 0;
    int downloadPayloadRate = 0;
    int uploadPayloadRate = 0;
    int totalLeechersCount = 0;
    int totalSeedsCount = 0;
    int seedsCount = 0;
    int leechsCount = 0;
    qreal progress = 0;
    qreal popularity = 0;
    qreal realRatio = 0;
    qreal distributedCopies = 0;
    qreal ratioLimit = 0;
    qlonglong wantedSize = 0;
    qlonglong totalSize = 0;
    qlonglong completedSize = 0;
    qlonglong remainingSize = 0;
    qlonglong totalDownload = 0;
    qlonglong totalUpload = 0;
    qlonglong totalPayloadDownload = 0;
    qlonglong totalPayloadUpload = 0;
    qlonglong activeTime = 0;
    qlonglong finishedTime = 0;
    qlonglong timeSinceActivity = 0;
    qlonglong nextAnnounce = 0;
    qlonglong eta = 0;
    bool hasMetadata = false;
    bool isFinished = false;
    BitTorrent::TorrentState state = BitTorrent::TorrentState::Unknown;
    SHA1Hash hashV1;
    SHA256Hash hashV2;
};

struct TransferCounts
{
    std::array<int, TorrentFilter::_Count> statuses {};
    int warnings = 0;
    int trackerErrors = 0;
    int otherErrors = 0;

    void adjust(const TransferRow &row, int delta);
};

struct TransferTarget
{
    QUuid binding;
    BitTorrent::TorrentID id;
    quint64 incarnation = 0;

    friend bool operator==(const TransferTarget &, const TransferTarget &) = default;
};

enum class TransferAction
{
    Start, ForceStart, Stop, Recheck, Reannounce,
    QueueUp, QueueDown, QueueTop, QueueBottom,
    Rename, SetCategory, AddTag, RemoveTag, ClearTags,
    Remove, RemoveWithContent
};

// One binding for the lifetime of a feed. All observers run on the owning thread.
class TransferFeed : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TransferFeed)

public:
    explicit TransferFeed(QObject *parent = nullptr);

    const QList<TransferRow> &rows() const { return m_rows; }
    const TransferCounts &counts() const { return m_counts; }
    TransferTarget target(int row) const;
    bool contains(const TransferTarget &target) const;
    virtual QStringList categories() const = 0;
    virtual TagSet tags() const = 0;
    virtual bool supports(TransferAction action) const = 0;
    bool dispatch(TransferAction action, const QList<TransferTarget> &targets, const QString &value = {});

signals:
    void aboutToInsert(int first, int last);
    void inserted();
    void aboutToReorder();
    void reordered(const QList<int> &newPositions);
    void aboutToRemove(int first, int last);
    void removed();
    void rowsChanged(int first, int last);

    void rowsAdded(const QList<TransferRow> &rows);
    void rowRemoved(const TransferRow &row);
    void rowUpdated(const TransferRow &before, const TransferRow &after);
    void batchFinished();
    void categoryAdded(const QString &name);
    void categoryRemoved(const QString &name);
    void subcategoriesSupportChanged();
    void tagAdded(const Tag &tag);
    void tagRemoved(const Tag &tag);

protected:
    const TransferRow *findRow(const BitTorrent::TorrentID &id) const
    {
        const auto it = m_index.constFind(id);
        return (it != m_index.cend()) ? &m_rows.at(it->row) : nullptr;
    }
    bool hasRow(const BitTorrent::TorrentID &id) const { return m_index.contains(id); }
    void upsert(QList<TransferRow> rows);
    void rekey(const BitTorrent::TorrentID &previous, TransferRow row);
    void remove(const BitTorrent::TorrentID &id);
    void removeBatch(const QSet<BitTorrent::TorrentID> &ids);

private:
    virtual bool execute(TransferAction action, const QList<TransferTarget> &targets, const QString &value) = 0;

    struct Position
    {
        int row;
        quint64 incarnation;
    };

    const QUuid m_binding = QUuid::createUuid();
    quint64 m_serial = 0;
    TransferCounts m_counts;
    QList<TransferRow> m_rows;
    QHash<BitTorrent::TorrentID, Position> m_index;
};
