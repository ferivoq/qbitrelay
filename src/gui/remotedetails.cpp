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

#include <algorithm>

#include <QAbstractProxyModel>
#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QResizeEvent>
#include <QTabBar>
#include <QTableView>
#include <QTreeView>
#include <QVBoxLayout>

#include "base/types.h"
#include "base/utils/misc.h"
#include "desktop/connection.h"
#include "remotecontrols.h"
#include "remotefiletree.h"
#include "remotetransferfeed.h"
#include "transferlistmodel.h"
#include "transferlistwidget.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Action;
using Remote::Detail;

class RemoteDetailsModel final : public QAbstractTableModel
{
    Q_OBJECT

public:
    using QAbstractTableModel::QAbstractTableModel;

    const QByteArray &trackerRevision() const { return m_revision; }

    bool general() const { return m_tab == Detail::General; }

    void setPropertyColumns(const int pairs)
    {
        if (m_pairs == pairs)
            return;
        if (general())
            beginResetModel();
        m_pairs = pairs;
        if (general())
            endResetModel();
    }

    void replace(const Detail tab, const Remote::DetailRows &data)
    {
        // Preserve the viewport while a large peers tab refreshes.
        if ((tab == m_tab) && (data.trackerRevision == m_revision) && !data.rows.isEmpty() && (m_rows.size() == data.rows.size()))
        {
            m_rows = data.rows;
            emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::DisplayRole});
            return;
        }

        beginResetModel();
        m_tab = tab;
        m_revision = data.trackerRevision;
        m_rows = data.rows;
        switch (tab)
        {
        case Detail::General:
            m_headers = {tr("Property"), tr("Value")};
            break;
        case Detail::Files:
            Q_UNREACHABLE();
        case Detail::Trackers:
            m_headers = {tr("Tracker host"), tr("Status"), tr("Peers"), tr("Seeds"), tr("Leechers"), tr("Tier")};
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

    int rowCount(const QModelIndex &parent = {}) const override
    {
        if (parent.isValid())
            return 0;
        return general() ? ((m_rows.size() + m_pairs - 1) / m_pairs) : m_rows.size();
    }

    int columnCount(const QModelIndex &parent = {}) const override
    {
        if (parent.isValid())
            return 0;
        return general() ? (2 * m_pairs) : m_headers.size();
    }

    QVariant headerData(const int section, const Qt::Orientation orientation, const int role) const override
    {
        if ((role == Qt::DisplayRole) && (orientation == Qt::Horizontal))
            return m_headers.value(general() ? (section % 2) : section);
        return {};
    }

    QVariant data(const QModelIndex &index, const int role) const override
    {
        if (!index.isValid())
            return {};
        const int row = index.row();
        const int column = index.column();
        if (general())
        {
            const int field = (row * m_pairs) + (column / 2);
            if ((field >= m_rows.size()) || ((role != Qt::DisplayRole) && (role != Qt::ToolTipRole)))
                return {};
            const auto &property = Remote::generalFields().at(field);
            if ((column % 2) == 0)
                return tr(property.label);
            const auto &value = m_rows.at(field).first();
            const auto text = value.isValid() ? propertyValue(property.format, value) : tr("Unavailable");
            return (role == Qt::ToolTipRole) ? u"<qt>%1</qt>"_s.arg(text.toHtmlEscaped()) : text;
        }
        if (role != Qt::DisplayRole)
            return {};
        const auto value = m_rows.at(row).value(column);
        if (!value.isValid())
            return tr("Unavailable");
        if ((m_tab == Detail::Peers) && (column == 3))
            return tr("%1%").arg(value.toDouble() * 100, 0, 'f', 1);
        if ((m_tab == Detail::Peers) && (column >= 4))
            return Utils::Misc::friendlyUnit(value.toLongLong(), true);
        if ((m_tab == Detail::Pieces) && (column == 2))
            return QStringList {tr("Missing"), tr("Downloading"), tr("Complete")}.value(value.toInt());
        if ((m_tab == Detail::Trackers) && (column >= 2) && (value.toInt() < 0))
            return (column == 5) ? QVariant() : QVariant(u"—"_s);
        if ((m_tab == Detail::Trackers) && (column == 1))
            return QStringList {tr("Disabled"), tr("Not contacted"), tr("Working"), tr("Updating"), tr("Error")}
                    .value(value.toInt(), tr("Unknown"));
        return value;
    }

private:
    static QString propertyValue(const Remote::GeneralField::Format format, const QVariant &value)
    {
        using Format = Remote::GeneralField::Format;
        const auto number = value.toLongLong();
        switch (format)
        {
        case Format::Path:
        case Format::Hash:
            return value.toString().isEmpty() ? tr("Not set") : value.toString();
        case Format::Private:
            return value.toBool() ? tr("Yes") : tr("No");
        case Format::Size:
            return (number < 0) ? tr("Unavailable") : Utils::Misc::friendlyUnit(number);
        case Format::Duration:
            return Utils::Misc::userFriendlyDuration(number);
        case Format::Eta:
            return Utils::Misc::userFriendlyDuration(number, MAX_ETA);
        case Format::Limit:
            if (number <= 0)
                return tr("Unlimited");
            [[fallthrough]];
        case Format::Speed:
            return (number < 0) ? tr("Unavailable") : Utils::Misc::friendlyUnit(number, true);
        case Format::Count:
            return (number < 0) ? tr("Unavailable") : QLocale().toString(number);
        case Format::Date:
            return (number > 0) ? QLocale().toString(QDateTime::fromSecsSinceEpoch(number), QLocale::ShortFormat) : u"—"_s;
        case Format::Ratio:
            return (value.toDouble() < 0) ? u"∞"_s : QLocale().toString(value.toDouble(), 'f', 2);
        case Format::Progress:
            return tr("%1%").arg(QLocale().toString(value.toDouble() * 100, 'f', 1));
        }
        Q_UNREACHABLE();
    }

    int m_pairs = 1;
    Detail m_tab = Detail::General;
    QStringList m_headers;
    QList<QVariantList> m_rows;
    QByteArray m_revision;
};

RemoteDetails::RemoteDetails(Remote::Connection &connection, TransferListWidget &list, QWidget *parent)
    : QWidget(parent)
    , m_connection {connection}
    , m_list {list}
    , m_tabs {new QTabBar(this)}
    , m_trackers {new QPushButton(tr("Manage trackers"), this)}
    , m_table {new QTableView(this)}
    , m_model {new RemoteDetailsModel(this)}
    , m_fileFilter {new QLineEdit(this)}
    , m_files {new QTreeView(this)}
    , m_tree {new RemoteFileTree(this)}
    , m_message {new QLabel(this)}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout;
    bar->addWidget(m_tabs, 1);
    bar->addWidget(m_trackers);
    bar->addWidget(m_fileFilter);
    m_fileFilter->setPlaceholderText(tr("Filter server files…"));
    m_fileFilter->setClearButtonEnabled(true);
    connect(m_fileFilter, &QLineEdit::textChanged, m_tree, &RemoteFileTree::setFilter);
    layout->addLayout(bar);
    m_trackers->hide();
    m_trackers->setObjectName(u"manageTrackers"_s);
    auto *trackerMenu = new QMenu(m_trackers);
    m_trackers->setMenu(trackerMenu);
    connect(trackerMenu, &QMenu::aboutToShow, this, [this, trackerMenu] { populateTrackers(trackerMenu); });
    layout->addWidget(m_message, 1);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_files, 1);
    m_files->setObjectName(u"remoteFiles"_s);
    m_files->setModel(m_tree);
    m_files->setUniformRowHeights(true);
    m_files->setAlternatingRowColors(true);
    m_files->setTextElideMode(Qt::ElideMiddle);
    m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_files->header()->setStretchLastSection(false);
    connect(m_tree, &QAbstractItemModel::modelReset, this, [this]
    {
        if (!m_tree->rowCount())
            return;
        if (m_tree->rowCount() == 1)
            m_files->expand(m_tree->index(0, 0));
        m_files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_files->header()->resizeSection(3, 145);
    });
    m_tabs->setExpanding(false);
    m_tabs->addTab(tr("General"));
    m_tabs->addTab(tr("Files"));
    m_tabs->addTab(tr("Trackers"));
    m_tabs->addTab(tr("Peers"));
    m_tabs->addTab(tr("Web Seeds"));
    m_tabs->addTab(tr("Pieces"));
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, &connection, &Remote::Connection::invalidateTrackerReview);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        if (m_online && (m_tab == static_cast<int>(Detail::Trackers)))
        {
            auto *menu = new QMenu(m_table);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            populateTrackers(menu);
            menu->popup(m_table->viewport()->mapToGlobal(point));
        }
    });
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_files, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        if ((m_tab != static_cast<int>(Detail::Files)) || !m_online)
            return;
        auto *feed = qobject_cast<RemoteTransferFeed *>(&m_list.feed());
        if (!feed || !feed->contains(m_target))
            return;

        auto *menu = new QMenu(m_files);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto files = m_tree->selectedFiles(m_files->selectionModel()->selectedRows());
        if (!feed->canSubmit(Remote::Action::FilePriority))
            menu->addAction(tr("Enable controls and wait for pending actions"))->setEnabled(false);
        else if (!m_tree->hasFileIds())
            menu->addAction(tr("Server file indexes unavailable"))->setEnabled(false);
        else if (files.isEmpty() || (files.size() > Remote::Command::MAX_TARGETS))
            menu->addAction(tr("Select 1–100 files"))->setEnabled(false);
        else
        {
            const auto option = [this, feed, menu, files](const QString &title, const int priority)
            {
                menu->addAction(title, this, [this, feed, target = m_target, files, priority]
                {
                    if (m_online && (m_target == target) && (m_tab == static_cast<int>(Detail::Files))
                            && (m_list.selectedTargets() == QList<TransferTarget> {target}) && m_tree->hasFileIds()
                            && (m_tree->selectedFiles(m_files->selectionModel()->selectedRows()) == files))
                        feed->submit({Remote::Action::FilePriority, {}, priority, {}, files}, {target});
                });
            };
            option(tr("Do not download"), 0);
            option(tr("Normal"), 1);
            option(tr("High"), 6);
            option(tr("Maximum"), 7);
        }
        menu->popup(m_files->viewport()->mapToGlobal(point));
    });
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setDefaultSectionSize(135);
    connect(m_model, &QAbstractItemModel::modelReset, this, [this]
    {
        if (!m_model->rowCount())
            return;
        const bool general = m_model->general();
        auto *header = m_table->horizontalHeader();
        header->setVisible(!general);
        header->setStretchLastSection(!general);
        header->setSectionResizeMode(QHeaderView::Interactive);
        m_table->setAlternatingRowColors(general);
        m_table->setShowGrid(!general);
        m_table->setSelectionBehavior(general ? QAbstractItemView::SelectItems : QAbstractItemView::SelectRows);
        if (general)
        {
            m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() + 6);
            for (int i = 0; i < m_model->columnCount(); i += 2)
            {
                header->setSectionResizeMode(i, QHeaderView::ResizeToContents);
                header->setSectionResizeMode(i + 1, QHeaderView::Stretch);
            }
        }
        else
        {
            m_table->verticalHeader()->resetDefaultSectionSize();
            for (int i = 0; i < m_model->columnCount(); ++i)
                header->resizeSection(i, header->defaultSectionSize());
        }
    });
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
        if (m_tab == static_cast<int>(Detail::Files))
        {
            m_tree->updateFiles(data);
            m_fileFilter->show();
            m_files->show();
            return;
        }
        m_model->replace(static_cast<Detail>(m_tab), data);
        m_trackers->setVisible((m_tab == static_cast<int>(Detail::Trackers)) && Remote::isEnabled(Remote::Feature::Management));
        m_table->show();
    });
}

void RemoteDetails::populateTrackers(QMenu *menu)
{
    menu->clear();
    auto *feed = qobject_cast<RemoteTransferFeed *>(&m_list.feed());
    const auto revision = m_model->trackerRevision();
    if (!feed || !m_online || !feed->contains(m_target) || !feed->canSubmit(Action::AddTracker)
            || (m_list.selectedTargets() != QList<TransferTarget> {m_target}) || revision.isEmpty())
    {
        const auto hint = revision.isEmpty() ? tr("This tracker list is view-only.")
                : tr("Select one torrent, enable controls and wait for pending actions.");
        menu->addAction(hint)->setEnabled(false);
        return;
    }

    const auto selected = m_table->selectionModel()->selectedRows();
    const int row = (selected.size() == 1) ? selected.first().row() : -1;
    const auto tier = m_model->index(row, 5).data();
    for (const auto action : {Action::AddTracker, Action::EditTracker, Action::RemoveTracker})
    {
        auto *item = menu->addAction(RemoteControls::actionName(action) + u"…", this,
                [this, action, row, target = m_target, revision]
        {
            if ((target == m_target) && (revision == m_model->trackerRevision()))
                editTracker(action, row);
        });
        if (action != Action::AddTracker)
            item->setEnabled(tier.isValid());
    }
}

void RemoteDetails::editTracker(const Action action, const int row)
{
    auto *feed = qobject_cast<RemoteTransferFeed *>(&m_list.feed());
    const auto revision = m_model->trackerRevision();
    const auto valid = [this, feed, target = m_target, revision, row, action]
    {
        const auto rows = m_table->selectionModel()->selectedRows();
        return m_online && feed && (m_target == target) && !revision.isEmpty() && (revision == m_model->trackerRevision())
                && (m_list.selectedTargets() == QList<TransferTarget> {target}) && feed->contains(target)
                && feed->canSubmit(action) && ((action == Action::AddTracker)
                        || ((rows.size() == 1) && (rows.first().row() == row)));
    };
    if (!valid())
        return;

    const auto title = RemoteControls::actionName(action);
    auto *dialog = new QDialog(this);
    dialog->setObjectName(u"remoteTracker"_s);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->setMinimumWidth(480);
    auto *form = new QFormLayout(dialog);
    const auto label = [form, dialog](const QString &text)
    {
        auto *line = new QLabel(dialog);
        line->setTextFormat(Qt::PlainText);
        line->setWordWrap(true);
        line->setText(text);
        form->addRow(line);
        return line;
    };
    label(m_connection.serverLabel());
    const auto name = m_list.currentIndex().siblingAtColumn(TransferListModel::TR_NAME).data().toString();
    label(tr("Torrent — %1").arg(name))->setToolTip(m_target.id.toString());
    if (action != Action::AddTracker)
    {
        const auto host = m_model->index(row, 0).data().toString();
        const auto tier = m_model->index(row, 5).data().toString();
        label(tr("Tracker %1 — %2 · Tier %3").arg(row + 1).arg(host, tier));
    }

    const bool remove = (action == Action::RemoveTracker);
    QLineEdit *address = nullptr;
    QLabel *destination = nullptr;
    if (remove)
        label(tr("Remove this tracker from the selected torrent? Removing its last tracker can prevent peer discovery."));
    else
    {
        address = new QLineEdit(dialog);
        address->setObjectName(u"trackerAddress"_s);
        address->setMaxLength(4097);
        address->setEchoMode(QLineEdit::Password);
        address->setPlaceholderText(tr("Paste one HTTP, HTTPS or UDP tracker URL"));
        form->addRow(tr("New tracker"), address);
        auto *show = new QCheckBox(tr("Show new URL"), dialog);
        form->addRow(show);
        connect(show, &QCheckBox::toggled, dialog, [address](const bool visible)
        {
            address->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
        });
        destination = label({});
        label(tr("The server may announce this torrent to the new tracker. Only use trackers you trust, especially for private torrents."));
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *apply = buttons->button(QDialogButtonBox::Ok);
    apply->setText(title);
    apply->setEnabled(remove);
    if (remove)
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    if (address)
    {
        connect(address, &QLineEdit::textChanged, dialog, [apply, destination](const QString &text)
        {
            const bool allowed = Remote::validTracker(text);
            apply->setEnabled(allowed);
            destination->setText(allowed ? tr("New host — %1").arg(QUrl(text).host())
                                         : tr("Enter one valid tracker URL without credentials or a fragment."));
        });
    }
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(feed, &RemoteTransferFeed::retired, dialog, &QDialog::reject);
    connect(&m_connection, &Remote::Connection::controlsRevoked, dialog, &QDialog::reject);
    connect(m_model, &QAbstractItemModel::modelAboutToBeReset, dialog, &QDialog::reject);
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, dialog, &QDialog::reject);
    connect(m_list.selectionModel(), &QItemSelectionModel::selectionChanged, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=, this]
    {
        if (!valid())
            return dialog->reject();
        Remote::Command change {action, {}, row, address ? address->text() : QString()};
        change.trackerRevision = revision;
        if (feed->submit(change, {m_target}))
            dialog->accept();
    });
    dialog->open();
}

void RemoteDetails::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int pairWidth = 48 * std::max(1, fontMetrics().averageCharWidth());
    m_model->setPropertyColumns(std::clamp(event->size().width() / pairWidth, 1, 3));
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
    m_trackers->hide();
    m_table->hide();
    m_fileFilter->hide();
    m_fileFilter->clear();
    m_files->hide();
    if (m_tree->rowCount())
        m_tree->reset({}, false);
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
