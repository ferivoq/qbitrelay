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
#include <initializer_list>
#include <utility>

#include <QAbstractProxyModel>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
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
            m_headers.clear();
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
        return m_rows.size();
    }

    int columnCount(const QModelIndex &parent = {}) const override
    {
        if (parent.isValid())
            return 0;
        return m_headers.size();
    }

    QVariant headerData(const int section, const Qt::Orientation orientation, const int role) const override
    {
        if ((role == Qt::DisplayRole) && (orientation == Qt::Horizontal))
            return m_headers.value(section);
        return {};
    }

    QVariant data(const QModelIndex &index, const int role) const override
    {
        if (!index.isValid())
            return {};
        const int row = index.row();
        const int column = index.column();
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
    Detail m_tab = Detail::General;
    QStringList m_headers;
    QList<QVariantList> m_rows;
    QByteArray m_revision;
};

class RemoteGeneral final : public QScrollArea
{
    Q_OBJECT

public:
    explicit RemoteGeneral(QWidget *parent)
        : QScrollArea(parent)
    {
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        auto *content = new QWidget;
        auto *layout = new QVBoxLayout(content);
        for (const auto &field : Remote::generalFields())
        {
            const QString title = RemoteDetailsModel::tr(field.label);
            auto *caption = new QLabel(title + u':', content);
            caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            auto *value = new QLabel(content);
            value->setObjectName(u"remoteProperty_%1"_s.arg(field.key));
            value->setAccessibleName(title);
            value->setTextFormat(Qt::PlainText);
            value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
            if ((field.format == Remote::GeneralField::Format::Path) || (field.format == Remote::GeneralField::Format::Hash))
            {
                value->setWordWrap(true);
                value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            }
            m_fields.insert(field.key, {caption, value});
        }

        auto *progress = new QHBoxLayout;
        const auto field = m_fields.value(u"progress");
        m_progress = new QProgressBar(content);
        m_progress->setAccessibleName(field.caption->text());
        m_progress->setRange(0, 1000);
        m_progress->setTextVisible(false);
        progress->addWidget(field.caption);
        progress->addWidget(m_progress, 1);
        progress->addWidget(field.value);
        layout->addLayout(progress);
        auto *transfer = new QGroupBox(tr("Transfer"), content);
        auto *information = new QGroupBox(tr("Information"), content);
        m_transfer = new QGridLayout(transfer);
        m_information = new QGridLayout(information);
        layout->addWidget(transfer);
        layout->addWidget(information);
        layout->addStretch();
        setColumns(1);
        setWidget(content);
    }

    void setValues(const Remote::DetailRows &data)
    {
        const auto &fields = Remote::generalFields();
        for (qsizetype i = 0; i < fields.size(); ++i)
        {
            const auto &field = fields.at(i);
            const auto value = data.rows.value(i).value(0);
            auto *label = m_fields.value(field.key).value;
            const auto text = value.isValid() ? propertyValue(field.format, value) : tr("Unavailable");
            if (label->text() != text)
            {
                label->setText(text);
                label->setToolTip(u"<qt>%1</qt>"_s.arg(text.toHtmlEscaped()));
            }
            if (field.format == Remote::GeneralField::Format::Progress)
            {
                m_progress->setVisible(value.isValid());
                if (value.isValid())
                    m_progress->setValue(qRound(std::clamp(value.toDouble(), 0.0, 1.0) * m_progress->maximum()));
            }
        }
        show();
    }

    void clear()
    {
        hide();
        for (const auto &field : std::as_const(m_fields))
        {
            field.value->clear();
            field.value->setToolTip({});
        }
        m_progress->reset();
        verticalScrollBar()->setValue(0);
        horizontalScrollBar()->setValue(0);
    }

private:
    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        const int columnWidth = 42 * std::max(1, fontMetrics().averageCharWidth());
        setColumns(std::clamp(viewport()->width() / columnWidth, 1, 3));
    }

    void setColumns(const int columns)
    {
        if (columns == m_columns)
            return;
        m_columns = columns;
        // Match the local properties panel. Keep paths and hashes on full rows.
        const auto arrange = [this, columns](QGridLayout *grid, const std::initializer_list<QStringView> keys)
        {
            while (auto *item = grid->takeAt(0))
                delete item;
            for (int i = 0; i < 3; ++i)
                grid->setColumnStretch(2 * i + 1, (i < columns) ? 1 : 0);

            int index = 0;
            for (const auto key : keys)
            {
                const auto field = m_fields.value(key);
                const int row = index / columns;
                const int column = 2 * (index % columns);
                grid->addWidget(field.caption, row, column);
                grid->addWidget(field.value, row, column + 1);
                ++index;
            }
            return (index + columns - 1) / columns;
        };
        arrange(m_transfer, {u"time_elapsed", u"eta", u"nb_connections",
            u"total_downloaded", u"total_uploaded", u"seeds",
            u"dl_speed", u"up_speed", u"peers",
            u"dl_limit", u"up_limit", u"total_wasted",
            u"total_downloaded_session", u"total_uploaded_session", u"share_ratio",
            u"seeding_time", u"last_seen"});
        int row = arrange(m_information, {u"total_size", u"pieces_have", u"pieces_num",
            u"piece_size", u"private", u"creation_date", u"addition_date", u"completion_date"});
        for (const auto key : {u"save_path", u"download_path", u"infohash_v1", u"infohash_v2"})
        {
            const auto field = m_fields.value(key);
            m_information->addWidget(field.caption, row, 0);
            m_information->addWidget(field.value, row, 1, 1, -1);
            ++row;
        }
    }

    struct Field
    {
        QLabel *caption;
        QLabel *value;
    };

    QHash<QStringView, Field> m_fields;
    QProgressBar *m_progress;
    QGridLayout *m_transfer;
    QGridLayout *m_information;
    int m_columns = 0;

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
    , m_general {new RemoteGeneral(this)}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout;
    bar->addWidget(m_tabs, 1);
    bar->addWidget(m_trackers);
    bar->addWidget(m_fileFilter);
    m_fileFilter->setObjectName(u"remoteFileFilter"_s);
    m_fileFilter->setAccessibleName(tr("Filter server files"));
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
    layout->addWidget(m_general, 1);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_files, 1);
    m_files->setObjectName(u"remoteFiles"_s);
    m_files->setModel(m_tree);
    m_files->setUniformRowHeights(true);
    m_files->setAlternatingRowColors(true);
    m_files->setTextElideMode(Qt::ElideMiddle);
    m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_files->header()->setStretchLastSection(false);
    // Keep names readable in a narrow pane, even if the remaining columns have to scroll.
    m_files->header()->setMinimumSectionSize(m_files->fontMetrics().horizontalAdvance(u"999.99 GiB"_s) + 16);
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
    const auto *back = new QShortcut(Qt::Key_Escape, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(back, &QShortcut::activated, this, [this]
    {
        if (m_fileFilter->hasFocus() && !m_fileFilter->text().isEmpty())
            m_fileFilter->clear();
        else
            m_list.setFocus(Qt::ShortcutFocusReason);
    });
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, &connection, &Remote::Connection::invalidateDetailReview);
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
    connect(m_files->selectionModel(), &QItemSelectionModel::selectionChanged, &connection, &Remote::Connection::invalidateDetailReview);
    const auto *rename = new QShortcut(Qt::Key_F2, m_files, nullptr, nullptr, Qt::WidgetShortcut);
    connect(rename, &QShortcut::activated, this, &RemoteDetails::renameContent);
    const auto copyPath = [this]
    {
        const auto rows = m_files->selectionModel()->selectedRows();
        if (m_online && (m_tab == static_cast<int>(Detail::Files)) && (rows.size() == 1))
            QGuiApplication::clipboard()->setText(m_tree->relativePath(rows.first()));
    };
    const auto *copy = new QShortcut(QKeySequence::Copy, m_files, nullptr, nullptr, Qt::WidgetShortcut);
    connect(copy, &QShortcut::activated, this, copyPath);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_files, &QWidget::customContextMenuRequested, this, [this, copyPath](const QPoint &point)
    {
        if ((m_tab != static_cast<int>(Detail::Files)) || !m_online)
            return;
        auto *feed = qobject_cast<RemoteTransferFeed *>(&m_list.feed());
        if (!feed || !feed->contains(m_target))
            return;

        auto *menu = new QMenu(m_files);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_tree, &QAbstractItemModel::modelAboutToBeReset, menu, &QMenu::close);
        connect(m_files->selectionModel(), &QItemSelectionModel::selectionChanged, menu, &QMenu::close);
        const auto rows = m_files->selectionModel()->selectedRows();
        if (rows.size() == 1)
        {
            const bool folder = m_tree->rowCount(rows.first()) > 0;
            const auto action = folder ? Action::RenameFolder : Action::RenameFile;
            auto *renameAction = menu->addAction(RemoteControls::actionName(action) + u"…", this, &RemoteDetails::renameContent);
            renameAction->setShortcut(Qt::Key_F2);
            renameAction->setEnabled(feed->canSubmit(action) && m_tree->hasFileIds()
                    && (m_tree->metadata().files.size() <= Remote::UploadMetadata::MAX_SELECTION)
                    && (m_list.selectedTargets() == QList<TransferTarget> {m_target}) && !feed->review({m_target}).isEmpty());
            menu->addAction(tr("Copy relative path"), this, copyPath)->setShortcut(QKeySequence::Copy);
            menu->addSeparator();
        }
        const auto files = m_tree->selectedFiles(rows);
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
    m_message->setObjectName(u"detailStatus"_s);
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
        if (m_tab == static_cast<int>(Detail::General))
            return m_general->setValues(data);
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

void RemoteDetails::renameContent()
{
    auto *feed = qobject_cast<RemoteTransferFeed *>(&m_list.feed());
    const auto rows = m_files->selectionModel()->selectedRows();
    if (!feed || !m_online || (m_tab != static_cast<int>(Detail::Files)) || (rows.size() != 1)
            || (m_list.selectedTargets() != QList<TransferTarget> {m_target}) || !m_tree->hasFileIds()
            || (m_tree->metadata().files.size() > Remote::UploadMetadata::MAX_SELECTION))
        return;

    const bool folder = m_tree->rowCount(rows.first()) > 0;
    const auto action = folder ? Action::RenameFolder : Action::RenameFile;
    const auto targets = feed->review({m_target});
    if (targets.isEmpty() || !feed->canSubmit(action))
        return;
    const auto oldPath = m_tree->relativePath(rows.first());
    const QString parent = oldPath.left(oldPath.lastIndexOf(u'/') + 1);
    const QString original = oldPath.sliced(parent.size());
    const auto files = m_tree->metadata().files;
    const auto count = m_tree->selectedFiles(rows).size();
    QSet<QString> siblings;
    for (const auto &file : files)
    {
        if (file.path.startsWith(parent, Qt::CaseInsensitive))
            siblings.insert(file.path.sliced(parent.size()).section(u'/', 0, 0).normalized(QString::NormalizationForm_C).toCaseFolded());
    }

    auto *dialog = new QDialog(this);
    dialog->setObjectName(u"remoteContentRename"_s);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto title = RemoteControls::actionName(action);
    dialog->setWindowTitle(title);
    dialog->setMinimumWidth(460);
    auto *form = new QFormLayout(dialog);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto showText = [dialog, form](const QString &text)
    {
        auto *label = new QLabel(dialog);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setText(text);
        form->addRow(label);
        return label;
    };
    showText(m_connection.serverLabel());
    showText(tr("Torrent — %1").arg(targets.first().review->name));
    showText(tr("Current path — %1").arg(oldPath));
    auto *name = new QLineEdit(original, dialog);
    name->setObjectName(u"contentName"_s);
    name->setMaxLength(256);
    name->setSelection(0, (!folder && (original.lastIndexOf(u'.') > 0)) ? original.lastIndexOf(u'.') : original.size());
    form->addRow(tr("New name"), name);
    auto *hint = showText({});
    showText(folder ? tr("This changes the paths of %1 files on the server. Check that the destination is unused.").arg(count)
                    : tr("This renames the file on the server. Check that the destination is unused."));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *apply = buttons->button(QDialogButtonBox::Ok);
    apply->setText(title);
    const auto validate = [apply, name, original, siblings, parent, hint]
    {
        const auto text = name->text();
        const bool valid = Remote::validContentName(text) && ((parent.size() + text.size()) <= 4096);
        const bool taken = siblings.contains(text.normalized(QString::NormalizationForm_C).toCaseFolded());
        apply->setEnabled(valid && !taken);
        if (!valid)
            hint->setText(tr("Enter a single valid name without a path."));
        else if (text == original)
            hint->setText(tr("Choose a new name in this folder."));
        else if (taken)
            hint->setText(tr("This name is already in use."));
        else
            hint->setText(tr("New path — %1").arg(parent + text));
    };
    connect(name, &QLineEdit::textChanged, dialog, validate);
    validate();
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(feed, &RemoteTransferFeed::retired, dialog, &QDialog::reject);
    connect(&m_connection, &Remote::Connection::controlsRevoked, dialog, &QDialog::reject);
    connect(m_tree, &QAbstractItemModel::modelAboutToBeReset, dialog, &QDialog::reject);
    connect(m_files->selectionModel(), &QItemSelectionModel::selectionChanged, dialog, &QDialog::reject);
    connect(m_list.selectionModel(), &QItemSelectionModel::selectionChanged, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=, this, target = m_target]
    {
        if (!apply->isEnabled() || !m_online || (target != m_target) || !m_tree->hasFileIds()
                || (m_tab != static_cast<int>(Detail::Files)) || (m_list.selectedTargets() != QList<TransferTarget> {target})
                || (m_files->selectionModel()->selectedRows() != rows) || (files != m_tree->metadata().files)
                || (feed->review({target}) != targets) || !feed->canSubmit(action))
            return dialog->reject();
        Remote::Command change {action, targets, 0, name->text()};
        change.reviewed = true;
        change.serverPath = oldPath;
        change.fileLayout = files;
        if (feed->submit(change, {target}))
            dialog->accept();
    });
    dialog->open();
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

void RemoteDetails::setOnline(const bool online)
{
    m_online = online;
    m_tab = -1;
    select();
}

void RemoteDetails::showFiles()
{
    m_tabs->setCurrentIndex(static_cast<int>(Detail::Files));
    if (m_files->isVisible())
        m_files->setFocus(Qt::ShortcutFocusReason);
    else
        m_tabs->setFocus(Qt::ShortcutFocusReason);
}

bool RemoteDetails::focusFileFilter()
{
    if (!m_fileFilter->isVisible() || m_fileFilter->hasFocus() || (height() == 0))
        return false;

    m_fileFilter->setFocus(Qt::ShortcutFocusReason);
    m_fileFilter->selectAll();
    return true;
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
    m_general->clear();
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
