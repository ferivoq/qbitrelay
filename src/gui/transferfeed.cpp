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

#include "transferfeed.h"

#include <algorithm>
#include <utility>

void TransferCounts::adjust(const TransferRow &row, const int delta)
{
    using Flag = BitTorrent::TorrentAnnounceStatusFlag;
    for (int i = 0; i < TorrentFilter::_Count; ++i)
    {
        if (row.statuses[i])
            statuses[i] += delta;
    }
    if (row.announceStatus.testFlag(Flag::HasWarning))
        warnings += delta;
    if (row.announceStatus.testFlag(Flag::HasTrackerError))
        trackerErrors += delta;
    if (row.announceStatus.testFlag(Flag::HasOtherError))
        otherErrors += delta;
}

TransferFeed::TransferFeed(QObject *parent)
    : QObject {parent}
{
}

TransferTarget TransferFeed::target(const int row) const
{
    if ((row < 0) || (row >= m_rows.size()))
        return {};

    const auto &id = m_rows.at(row).id;
    return {m_binding, id, m_index.value(id).incarnation};
}

bool TransferFeed::contains(const TransferTarget &target) const
{
    const auto it = m_index.constFind(target.id);
    return (target.binding == m_binding) && (it != m_index.cend()) && (it->incarnation == target.incarnation);
}

bool TransferFeed::dispatch(const TransferAction action, const QList<TransferTarget> &targets, const QString &value)
{
    if (targets.isEmpty() || !supports(action))
        return false;

    QSet<BitTorrent::TorrentID> seen;
    for (const auto &target : targets)
    {
        if (!contains(target) || seen.contains(target.id))
            return false;
        seen.insert(target.id);
    }
    return execute(action, targets, value);
}

void TransferFeed::upsert(QList<TransferRow> rows)
{
    if (rows.isEmpty())
        return;

    QList<TransferRow> added;
    QList<int> changed;
    QHash<BitTorrent::TorrentID, int> pending;
    for (auto &row : rows)
    {
        if (!row.id.isValid())
            continue;

        if (const auto it = m_index.constFind(row.id); it != m_index.cend())
        {
            const int index = it->row;
            const auto before = std::exchange(m_rows[index], std::move(row));
            m_counts.adjust(before, -1);
            m_counts.adjust(m_rows.at(index), 1);
            emit rowUpdated(before, m_rows.at(index));
            changed.append(index);
        }
        else if (pending.contains(row.id))
        {
            added[pending.value(row.id)] = std::move(row);
        }
        else
        {
            pending.insert(row.id, added.size());
            added.append(std::move(row));
        }
    }

    std::ranges::sort(changed);
    for (auto it = changed.cbegin(); it != changed.cend(); )
    {
        const int first = *it;
        int last = *it++;
        while ((it != changed.cend()) && (*it <= (last + 1)))
            last = *it++;
        emit rowsChanged(first, last);
    }

    if (!added.isEmpty())
    {
        const int first = m_rows.size();
        emit aboutToInsert(first, first + added.size() - 1);
        if (m_rows.isEmpty())
        {
            m_rows.reserve(added.size());
            m_index.reserve(added.size());
        }
        for (const auto &row : std::as_const(added))
        {
            m_index.insert(row.id, Position {static_cast<int>(m_rows.size()), ++m_serial});
            m_counts.adjust(row, 1);
            m_rows.append(row);
        }
        emit inserted();
        emit rowsAdded(added);
    }
    emit batchFinished();
}

void TransferFeed::rekey(const BitTorrent::TorrentID &previous, TransferRow row)
{
    if (!hasRow(previous) || !row.id.isValid() || ((previous != row.id) && hasRow(row.id)))
        return;

    const int index = m_index.take(previous).row;
    m_index.insert(row.id, Position {index, ++m_serial});
    const auto before = std::exchange(m_rows[index], std::move(row));
    m_counts.adjust(before, -1);
    m_counts.adjust(m_rows.at(index), 1);
    emit rowUpdated(before, m_rows.at(index));
    emit rowsChanged(index, index);
    emit batchFinished();
}

void TransferFeed::remove(const BitTorrent::TorrentID &id)
{
    if (!hasRow(id))
        return;

    const int index = m_index.value(id).row;
    emit aboutToRemove(index, index);
    m_index.remove(id);
    const auto row = m_rows.takeAt(index);
    m_counts.adjust(row, -1);
    for (int i = index; i < m_rows.size(); ++i)
        m_index[m_rows.at(i).id].row = i;
    emit removed();
    emit rowRemoved(row);
    emit batchFinished();
}

void TransferFeed::removeBatch(const QSet<BitTorrent::TorrentID> &ids)
{
    const auto count = std::ranges::count_if(ids, [this](const auto &id) { return hasRow(id); });
    if (count == 0)
        return;
    if (count == 1)
    {
        remove(*std::ranges::find_if(ids, [this](const auto &id) { return hasRow(id); }));
        return;
    }

    // Group scattered removals at the end so the source index and sorted proxy
    // only have to process one structural change. Keep the surviving order.
    const int first = m_rows.size() - count;
    if (first > 0)
    {
        emit aboutToReorder();
        std::stable_partition(m_rows.begin(), m_rows.end(), [&ids](const TransferRow &row)
        {
            return !ids.contains(row.id);
        });
        QList<int> newPositions(m_rows.size());
        for (int i = 0; i < m_rows.size(); ++i)
        {
            auto &position = m_index[m_rows.at(i).id];
            newPositions[position.row] = i;
            position.row = i;
        }
        emit reordered(newPositions);
    }

    emit aboutToRemove(first, m_rows.size() - 1);
    const auto retired = m_rows.sliced(first);
    m_rows.resize(first);
    for (const auto &row : retired)
    {
        m_index.remove(row.id);
        m_counts.adjust(row, -1);
    }
    emit removed();
    for (const auto &row : retired)
        emit rowRemoved(row);
    emit batchFinished();
}
