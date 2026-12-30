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

#include "remotefiletree.h"

#include <utility>

#include <QApplication>
#include <QBitArray>
#include <QStyle>

#include "base/utils/misc.h"

RemoteFileTree::RemoteFileTree(QObject *parent)
    : QAbstractItemModel(parent)
{
}

QModelIndex RemoteFileTree::nodeIndex(const int id, const int column) const
{
    return id ? createIndex(m_nodes.at(id).row, column, static_cast<quintptr>(id)) : QModelIndex();
}

QModelIndex RemoteFileTree::index(const int row, const int column, const QModelIndex &parent) const
{
    if (!hasIndex(row, column, parent))
        return {};
    if (!m_filter.isEmpty())
        return createIndex(row, column, static_cast<quintptr>(m_matches.at(row)));
    return nodeIndex(m_nodes.at(parent.internalId()).children.at(row), column);
}

QModelIndex RemoteFileTree::parent(const QModelIndex &index) const
{
    if (!index.isValid() || !m_filter.isEmpty())
        return {};
    return nodeIndex(m_nodes.at(index.internalId()).parent, 0);
}

int RemoteFileTree::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0)
        return 0;
    if (!m_filter.isEmpty())
        return parent.isValid() ? 0 : m_matches.size();
    return m_nodes.at(parent.internalId()).children.size();
}

int RemoteFileTree::columnCount(const QModelIndex &) const
{
    return m_live ? 6 : (m_editable ? 3 : 2);
}

QVariant RemoteFileTree::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole))
        return {};
    if (!section)
        return tr("Name");
    if (section == 1)
        return tr("Size");
    if (m_live && (section == 4))
        return tr("Availability");
    if (m_live && (section == 5))
        return tr("Piece range");
    return (m_live && (section == 2)) ? tr("Progress") : tr("Priority");
}

Qt::ItemFlags RemoteFileTree::flags(const QModelIndex &index) const
{
    auto result = QAbstractItemModel::flags(index);
    if (m_editable && (index.column() == 0))
        result |= Qt::ItemIsUserCheckable;
    return result;
}

QVariant RemoteFileTree::data(const QModelIndex &index, const int role) const
{
    if (!index.isValid())
        return {};
    const auto &node = m_nodes.at(index.internalId());
    const bool folder = (node.file < 0);
    if (!index.column())
    {
        if (m_editable && (role == Qt::CheckStateRole))
            return !node.wanted ? Qt::Unchecked : ((node.wanted == node.count) ? Qt::Checked : Qt::PartiallyChecked);
        if (role == Qt::DecorationRole)
            return QApplication::style()->standardIcon(folder ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
        if ((role == Qt::ToolTipRole) && !folder)
            return QStringLiteral("<qt>%1</qt>").arg(m_metadata.files.at(node.file).path.toHtmlEscaped());
    }
    if (role != Qt::DisplayRole)
        return {};
    if (!index.column())
        return !m_filter.isEmpty() ? m_metadata.files.at(node.file).path : node.name;
    if (index.column() == 1)
        return Utils::Misc::friendlyUnit(node.size);
    if (m_live && (index.column() == 2))
    {
        const double progress = folder ? (node.size ? (node.completed / node.size) : -1) : m_progress.at(node.file);
        return (progress < 0) ? tr("Unavailable") : tr("%1%").arg(progress * 100, 0, 'f', 1);
    }
    if (m_live && (index.column() >= 4))
    {
        if (folder)
            return {};
        if (index.column() == 5)
            return m_pieceRanges.at(node.file).isEmpty() ? tr("Unavailable") : m_pieceRanges.at(node.file);
        const double available = m_availability.at(node.file);
        return ((available < 0) || (available > 1)) ? tr("Unavailable") : tr("%1%").arg(available * 100, 0, 'f', 1);
    }
    if (m_priorities.isEmpty())
        return tr("Server default");
    if (folder && (node.priority == -2))
        return tr("Mixed (%1 of %2)").arg(node.wanted).arg(node.count);
    switch (node.priority)
    {
    case 0: return tr("Skip");
    case 1: return tr("Normal");
    case 6: return tr("High");
    case 7: return tr("Maximum");
    default: return tr("Unknown");
    }
}

bool RemoteFileTree::setData(const QModelIndex &index, const QVariant &value, const int role)
{
    if (!m_editable || !index.isValid() || (index.column() != 0) || (role != Qt::CheckStateRole))
        return false;
    const bool wanted = (value.toInt() == Qt::Checked);
    prioritize({index}, wanted ? 1 : 0, wanted);
    return true;
}

void RemoteFileTree::build()
{
    m_matches.clear();
    m_nodes = {Node {}};
    QHash<QPair<int, QString>, int> folders;
    const auto append = [this](const int parent, const QString &name)
    {
        const int id = m_nodes.size();
        Node node;
        node.name = name;
        node.parent = parent;
        node.row = m_nodes.at(parent).children.size();
        m_nodes[parent].children.append(id);
        m_nodes.append(std::move(node));
        return id;
    };
    for (int i = 0; i < m_metadata.files.size(); ++i)
    {
        const auto &file = m_metadata.files.at(i);
        // Keep excessive nesting as a literal suffix. Never resolve a server path on the client.
        QStringView remaining(file.path);
        int parent = 0;
        for (int depth = 0; depth < 32; ++depth)
        {
            const auto slash = remaining.indexOf(u'/');
            if ((slash <= 0) || (slash == (remaining.size() - 1)))
                break;
            const auto key = qMakePair(parent, remaining.left(slash).toString());
            int id = folders.value(key);
            if (!id)
            {
                if (folders.size() >= 50000)
                    break;
                id = append(parent, key.second);
                folders.insert(key, id);
            }
            parent = id;
            remaining = remaining.sliced(slash + 1);
        }
        const int id = append(parent, remaining.toString());
        m_nodes[id].file = i;
        m_nodes[id].size = file.size;
    }
}

void RemoteFileTree::aggregate(const bool allChanged)
{
    // Parents precede children, so one reverse pass handles even interleaved file paths.
    for (auto &node : m_nodes)
    {
        node.changed = allChanged;
        if (node.file < 0)
        {
            node.completed = 0;
            node.count = node.wanted = 0;
            node.size = node.wantedBytes = 0;
        }
    }
    for (int i = m_nodes.size() - 1; i > 0; --i)
    {
        auto &node = m_nodes[i];
        if (node.file >= 0)
        {
            const int priority = m_priorities.value(node.file, 1);
            const double completed = m_progress.value(node.file) * node.size;
            node.changed |= (priority != node.priority) || (completed != node.completed) || !node.size;
            node.count = 1;
            node.priority = priority;
            node.wanted = (node.priority > 0);
            node.wantedBytes = node.wanted ? node.size : 0;
            node.completed = completed;
        }
        auto &parent = m_nodes[node.parent];
        parent.changed |= node.changed;
        if (!parent.count)
            parent.priority = node.priority;
        else if (parent.priority != node.priority)
            parent.priority = -2;
        parent.size += node.size;
        parent.count += node.count;
        parent.wanted += node.wanted;
        parent.wantedBytes += node.wantedBytes;
        parent.completed = ((node.completed < 0) || (parent.completed < 0)) ? -1 : (parent.completed + node.completed);
    }
}

void RemoteFileTree::refreshRows()
{
    if (!m_filter.isEmpty())
    {
        if (rowCount())
            emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
        return;
    }
    for (const auto &node : std::as_const(m_nodes))
    {
        if (node.changed && !node.children.isEmpty())
            emit dataChanged(nodeIndex(node.children.first(), 0), nodeIndex(node.children.last(), columnCount() - 1));
    }
}

void RemoteFileTree::reset(Remote::UploadMetadata metadata, const bool editable)
{
    beginResetModel();
    m_metadata = std::move(metadata);
    m_editable = editable;
    m_live = m_indexed = false;
    m_filter.clear();
    m_priorities.clear();
    m_progress.clear();
    m_availability.clear();
    m_pieceRanges.clear();
    build();
    aggregate();
    endResetModel();
}

void RemoteFileTree::updateFiles(const Remote::DetailRows &details)
{
    bool rebuild = !m_live || (m_metadata.files.size() != details.rows.size());
    QList<int> priorities;
    QList<double> progress;
    QList<double> availability;
    QStringList pieceRanges;
    for (int i = 0; i < details.rows.size(); ++i)
    {
        const auto &row = details.rows.at(i);
        rebuild = rebuild || (m_metadata.files.at(i).path != row.at(0).toString())
                || (m_metadata.files.at(i).size != row.at(1).toLongLong());
        progress.append(row.at(2).isValid() ? row.at(2).toDouble() : -1);
        priorities.append(row.at(3).isValid() ? row.at(3).toInt() : -1);
        availability.append(row.value(4).isValid() ? row.at(4).toDouble() : -1);
        pieceRanges.append(row.value(5).toString());
    }
    m_indexed = !details.fileIds.isEmpty() && (details.fileIds.size() == details.rows.size());
    const bool detailsChanged = (availability != m_availability) || (pieceRanges != m_pieceRanges);
    if (!rebuild && !detailsChanged && (priorities == m_priorities) && (progress == m_progress))
        return;
    if (rebuild)
    {
        beginResetModel();
        m_live = true;
        m_editable = false;
        m_metadata = {};
        for (const auto &row : details.rows)
            m_metadata.files.append({row.at(0).toString(), row.at(1).toLongLong()});
        build();
        filterFiles();
    }
    m_priorities = std::move(priorities);
    m_progress = std::move(progress);
    aggregate();
    if (!rebuild && detailsChanged)
    {
        // Availability and piece ranges only appear on leaves. In a large tree a
        // single changed file must not invalidate every expanded folder.
        for (const auto &node : std::as_const(m_nodes))
        {
            if ((node.file >= 0) && ((availability.at(node.file) != m_availability.at(node.file))
                    || (pieceRanges.at(node.file) != m_pieceRanges.at(node.file))))
                m_nodes[node.parent].changed = true;
        }
    }
    m_availability = std::move(availability);
    m_pieceRanges = std::move(pieceRanges);
    if (rebuild)
        endResetModel();
    else
        refreshRows();
}

void RemoteFileTree::setFilter(const QString &text)
{
    if (m_filter == text)
        return;
    beginResetModel();
    m_filter = text;
    filterFiles();
    endResetModel();
}

void RemoteFileTree::filterFiles()
{
    m_matches.clear();
    if (!m_filter.isEmpty())
    {
        for (int i = 1; i < m_nodes.size(); ++i)
        {
            const int file = m_nodes.at(i).file;
            if ((file >= 0) && m_metadata.files.at(file).path.contains(m_filter, Qt::CaseInsensitive))
                m_matches.append(i);
        }
    }
}

QString RemoteFileTree::relativePath(const QModelIndex &index) const
{
    if (!index.isValid() || (index.model() != this))
        return {};
    const auto &node = m_nodes.at(index.internalId());
    if (node.file >= 0)
        return m_metadata.files.at(node.file).path;

    QStringList parts {node.name};
    for (int id = node.parent; id; id = m_nodes.at(id).parent)
        parts.prepend(m_nodes.at(id).name);
    return parts.join(u'/');
}

QList<int> RemoteFileTree::selectedFiles(const QModelIndexList &rows) const
{
    if (rows.isEmpty())
        return {};
    QBitArray selected(m_nodes.size());
    for (const auto &row : rows)
    {
        if (row.isValid() && (row.model() == this))
            selected.setBit(row.internalId());
    }
    // Skip overlapping parent and child selections, preserving API order.
    QList<int> result;
    for (int i = 1; i < m_nodes.size(); ++i)
    {
        const auto &node = m_nodes.at(i);
        if (selected.testBit(node.parent))
            selected.setBit(i);
        if ((node.file >= 0) && selected.testBit(i))
            result.append(node.file);
    }
    return result;
}

void RemoteFileTree::prioritize(const QModelIndexList &rows, const int priority, const bool preserveWanted)
{
    if (!m_editable || !rowCount())
        return;
    const bool firstEdit = m_priorities.isEmpty();
    if (firstEdit)
        m_priorities.fill(1, m_metadata.files.size());
    const auto apply = [this, priority, preserveWanted](const int file)
    {
        if (!preserveWanted || !m_priorities.at(file))
            m_priorities[file] = priority;
    };
    if (!rows.isEmpty())
    {
        for (const int file : selectedFiles(rows))
            apply(file);
    }
    else if (!m_filter.isEmpty())
    {
        for (const int id : std::as_const(m_matches))
            apply(m_nodes.at(id).file);
    }
    else
    {
        for (int file = 0; file < m_priorities.size(); ++file)
            apply(file);
    }
    aggregate(firstEdit);
    refreshRows();
    emit prioritiesChanged();
}
