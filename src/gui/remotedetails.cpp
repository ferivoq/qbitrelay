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

#include "remotedetails.h"

#include <QAbstractProxyModel>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QTabBar>
#include <QTableView>
#include <QVBoxLayout>

#include "base/utils/misc.h"
#include "desktop/connection.h"
#include "remotetransferfeed.h"
#include "transferlistwidget.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Detail;

class RemoteDetailsModel final : public QAbstractTableModel
{
    Q_OBJECT

public:
    using QAbstractTableModel::QAbstractTableModel;

    const QList<int> &fileIds() const { return m_fileIds; }

    void replace(const Detail tab, const Remote::DetailRows &data)
    {
        m_fileIds = data.fileIds;
        // Preserve the viewport while a large files or peers tab refreshes.
        if ((tab == m_tab) && !data.rows.isEmpty() && (m_rows.size() == data.rows.size()))
        {
            m_rows = data.rows;
            emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::DisplayRole});
            return;
        }

        beginResetModel();
        m_tab = tab;
        m_rows = data.rows;
        switch (tab)
        {
        case Detail::General:
            m_headers = {tr("Property"), tr("Value")};
            break;
        case Detail::Files:
            m_headers = {tr("Server file"), tr("Size"), tr("Progress"), tr("Priority")};
            break;
        case Detail::Trackers:
            m_headers = {tr("Tracker host"), tr("Status"), tr("Peers"), tr("Seeds"), tr("Leechers")};
            break;
        case Detail::Peers:
            m_headers = {tr("IP"), tr("Port"), tr("Client"), tr("Progress"), tr("Down Speed"), tr("Up Speed")};
            break;
        case Detail::WebSeeds:
            m_headers = {tr("Web seed host")};
            break;
        case Detail::Pieces:
            m_headers = {tr("First piece"), tr("Last piece"), tr("State")};
            break;
        }
        endResetModel();
    }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_rows.size(); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_headers.size(); }

    QVariant headerData(const int section, const Qt::Orientation orientation, const int role) const override
    {
        if ((role == Qt::DisplayRole) && (orientation == Qt::Horizontal))
            return m_headers.value(section);
        return {};
    }

    QVariant data(const QModelIndex &index, const int role) const override
    {
        if (!index.isValid() || (role != Qt::DisplayRole))
            return {};
        const int row = index.row();
        const int column = index.column();
        if ((m_tab == Detail::General) && !column)
            return m_properties.value(row);
        const auto value = m_rows.at(row).value((m_tab == Detail::General) ? 0 : column);
        if (!value.isValid())
            return tr("Unavailable");
        if (((m_tab == Detail::Files) && (column == 1)) || ((m_tab == Detail::General) && (row >= 1) && (row <= 3)))
            return Utils::Misc::friendlyUnit(value.toLongLong());
        if (((m_tab == Detail::Files) && (column == 2)) || ((m_tab == Detail::Peers) && (column == 3)))
            return tr("%1%").arg(value.toDouble() * 100, 0, 'f', 1);
        if ((m_tab == Detail::Files) && (column == 3))
        {
            switch (value.toInt())
            {
            case 0: return tr("Do not download");
            case 1: return tr("Normal");
            case 6: return tr("High");
            case 7: return tr("Maximum");
            default: return tr("Unknown");
            }
        }
        if ((m_tab == Detail::Peers) && (column >= 4))
            return Utils::Misc::friendlyUnit(value.toLongLong(), true);
        if ((m_tab == Detail::Pieces) && (column == 2))
            return QStringList {tr("Missing"), tr("Downloading"), tr("Complete")}.value(value.toInt());
        if ((m_tab == Detail::Trackers) && (column == 1))
            return QStringList {tr("Disabled"), tr("Not contacted"), tr("Working"), tr("Updating"), tr("Error")}
                    .value(value.toInt(), tr("Unknown"));
        return value;
    }

private:
    const QStringList m_properties {tr("Server save path"), tr("Total size"), tr("Downloaded"), tr("Uploaded"),
            tr("Completed pieces"), tr("Total pieces"), tr("Connections"), tr("Active time (seconds)")};
    Detail m_tab = Detail::General;
    QStringList m_headers;
    QList<QVariantList> m_rows;
    QList<int> m_fileIds;
};

RemoteDetails::RemoteDetails(Remote::Connection &connection, TransferListWidget &list, QWidget *parent)
    : QWidget(parent)
    , m_connection {connection}
    , m_list {list}
    , m_tabs {new QTabBar(this)}
    , m_table {new QTableView(this)}
    , m_model {new RemoteDetailsModel(this)}
    , m_message {new QLabel(this)}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_tabs);
    layout->addWidget(m_message, 1);
    layout->addWidget(m_table, 1);
    m_tabs->setExpanding(false);
    m_tabs->addTab(tr("General"));
    m_tabs->addTab(tr("Files"));
    m_tabs->addTab(tr("Trackers"));
    m_tabs->addTab(tr("Peers"));
    m_tabs->addTab(tr("Web Seeds"));
    m_tabs->addTab(tr("Pieces"));
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        if ((m_tab != static_cast<int>(Detail::Files)) || !m_online)
            return;
        auto *feed = qobject_cast<RemoteTransferFeed *>(&m_list.feed());
        if (!feed || !feed->contains(m_target))
            return;

        auto *menu = new QMenu(m_table);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto rows = m_table->selectionModel()->selectedRows();
        if (!feed->canSubmit(Remote::Action::FilePriority))
            menu->addAction(tr("Enable controls and wait for pending actions"))->setEnabled(false);
        else if (m_model->fileIds().isEmpty())
            menu->addAction(tr("Server file indexes unavailable"))->setEnabled(false);
        else if (rows.isEmpty() || (rows.size() > Remote::Command::MAX_TARGETS))
            menu->addAction(tr("Select 1–100 files"))->setEnabled(false);
        else
        {
            QList<int> files;
            for (const auto &row : rows)
                files.append(m_model->fileIds().at(row.row()));
            const auto option = [this, feed, menu, files](const QString &title, const int priority)
            {
                menu->addAction(title, this, [this, feed, target = m_target, files, priority]
                {
                    if ((m_target == target) && (m_tab == static_cast<int>(Detail::Files)))
                        feed->submit({Remote::Action::FilePriority, {}, priority, {}, files}, {target});
                });
            };
            option(tr("Do not download"), 0);
            option(tr("Normal"), 1);
            option(tr("High"), 6);
            option(tr("Maximum"), 7);
        }
        menu->popup(m_table->viewport()->mapToGlobal(point));
    });
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setDefaultSectionSize(135);
    m_message->setAlignment(Qt::AlignCenter);
    clear(tr("Select a torrent to see details."));

    connect(m_tabs, &QTabBar::currentChanged, this, &RemoteDetails::select);
    connect(list.selectionModel(), &QItemSelectionModel::selectionChanged, this, &RemoteDetails::select);
    connect(list.selectionModel(), &QItemSelectionModel::currentChanged, this, &RemoteDetails::select);
    connect(&list.feed(), &TransferFeed::batchFinished, this, &RemoteDetails::select);
    connect(&connection, &Remote::Connection::detailReceived, this, [this](const Remote::DetailRows &data)
    {
        if (!m_online || !isVisible() || !m_list.feed().contains(m_target))
            return;
        if (!data.available || data.rows.isEmpty())
            return clear(data.available ? tr("No entries") : tr("Unavailable"));

        m_message->hide();
        m_model->replace(static_cast<Detail>(m_tab), data);
        m_table->show();
    });
}

void RemoteDetails::setOnline(const bool online)
{
    m_online = online;
    m_tab = -1;
    select();
}

void RemoteDetails::showEvent(QShowEvent *)
{
    select();
}

void RemoteDetails::hideEvent(QHideEvent *)
{
    if (!m_target.binding.isNull())
    {
        m_connection.selectDetail();
        m_target = {};
        m_tab = -1;
        clear({});
    }
}

void RemoteDetails::clear(const QString &message)
{
    m_table->hide();
    m_model->replace(Detail::General, {});
    m_message->setText(message);
    m_message->show();
}

void RemoteDetails::select()
{
    if (!Remote::isEnabled(Remote::Feature::Details))
    {
        m_tabs->setEnabled(false);
        clear(tr("Torrent details are disabled for this launch."));
        return;
    }
    TransferTarget next;
    const auto index = m_list.currentIndex();
    if (m_online && isVisible() && index.isValid() && m_list.selectionModel()->isSelected(index))
    {
        const auto *proxy = static_cast<QAbstractProxyModel *>(m_list.model());
        next = m_list.feed().target(proxy->mapToSource(index).row());
    }

    const int tab = m_tabs->currentIndex();
    if ((m_target == next) && (tab == m_tab))
        return;

    m_tab = tab;
    m_target = next;
    if (next.binding.isNull())
    {
        m_connection.selectDetail();
        clear(m_online ? tr("Select a torrent to see details.") : tr("Unavailable while disconnected"));
        return;
    }
    clear(tr("Loading…"));
    m_connection.selectDetail(next.id.toString(), static_cast<Detail>(m_tab));
}

#include "remotedetails.moc"
