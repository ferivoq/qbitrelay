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

#pragma once

#include <QAbstractItemModel>

#include "desktop/details.h"
#include "desktop/uploadmetadata.h"

// Folder rows are presentation only. Priorities always use the original file order.
class RemoteFileTree final : public QAbstractItemModel
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(RemoteFileTree)

public:
    explicit RemoteFileTree(QObject *parent);

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;

    void reset(Remote::UploadMetadata metadata, bool editable);
    void updateFiles(const Remote::DetailRows &details);
    void setFilter(const QString &text);
    void prioritize(const QModelIndexList &rows, int priority, bool preserveWanted = false);
    QList<int> selectedFiles(const QModelIndexList &rows) const;
    QString relativePath(const QModelIndex &index) const;

    const Remote::UploadMetadata &metadata() const { return m_metadata; }
    const QList<int> &priorities() const { return m_priorities; }
    bool hasFileIds() const { return m_indexed; }
    int count() const { return m_nodes.first().wanted; }
    qint64 bytes() const { return m_nodes.first().wantedBytes; }

signals:
    void prioritiesChanged();

private:
    struct Node
    {
        QString name;
        QList<int> children;
        int parent = 0;
        int row = 0;
        int file = -1;
        int count = 0;
        int wanted = 0;
        int priority = -1;
        qint64 size = 0;
        qint64 wantedBytes = 0;
        double completed = 0;
        bool changed = false;
    };

    void build();
    void filterFiles();
    void aggregate(bool allChanged = false);
    void refreshRows();
    QModelIndex nodeIndex(int id, int column) const;

    Remote::UploadMetadata m_metadata;
    QList<Node> m_nodes {Node {}};
    QList<int> m_priorities;
    QList<double> m_progress;
    QList<double> m_availability;
    QStringList m_pieceRanges;
    QList<int> m_matches;
    QString m_filter;
    bool m_editable = false;
    bool m_live = false;
    bool m_indexed = false;
};
