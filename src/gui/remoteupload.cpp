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

#include "remoteupload.h"

#include <utility>

#include <QAbstractTableModel>
#include <QComboBox>
#include <QFuture>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPromise>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QThreadPool>
#include <QTreeView>
#include <QVBoxLayout>

#include "base/utils/misc.h"

using namespace Qt::Literals::StringLiterals;

class UploadFiles final : public QAbstractTableModel
{
public:
    explicit UploadFiles(QObject *parent)
        : QAbstractTableModel(parent)
    {
    }

    void reset(Remote::UploadMetadata metadata, const bool editable)
    {
        beginResetModel();
        m_metadata = std::move(metadata);
        m_editable = editable;
        m_priorities.clear();
        m_bytes = 0;
        m_count = m_metadata.files.size();
        for (const auto &file : std::as_const(m_metadata.files))
            m_bytes += file.size;
        endResetModel();
    }

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : m_metadata.files.size();
    }

    int columnCount(const QModelIndex &parent) const override
    {
        return parent.isValid() ? 0 : (m_editable ? 3 : 2);
    }

    QVariant headerData(const int section, const Qt::Orientation orientation, const int role) const override
    {
        if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole))
            return {};
        if (section == 0)
            return RemoteUpload::tr("File");
        return (section == 1) ? RemoteUpload::tr("Size") : RemoteUpload::tr("Priority");
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        auto result = QAbstractTableModel::flags(index);
        if (m_editable && (index.column() == 0))
            result |= Qt::ItemIsUserCheckable;
        return result;
    }

    QVariant data(const QModelIndex &index, const int role) const override
    {
        if (!index.isValid())
            return {};
        const int priority = m_priorities.value(index.row(), 1);
        if (m_editable && (index.column() == 0) && (role == Qt::CheckStateRole))
            return priority ? Qt::Checked : Qt::Unchecked;
        if (role != Qt::DisplayRole)
            return {};
        const auto &file = m_metadata.files.at(index.row());
        if (index.column() == 0)
            return file.path;
        if (index.column() == 1)
            return Utils::Misc::friendlyUnit(file.size);
        if (m_priorities.isEmpty())
            return RemoteUpload::tr("Server default");
        switch (priority)
        {
        case 0: return RemoteUpload::tr("Skip");
        case 6: return RemoteUpload::tr("High");
        case 7: return RemoteUpload::tr("Maximum");
        default: return RemoteUpload::tr("Normal");
        }
    }

    bool setData(const QModelIndex &index, const QVariant &value, const int role) override
    {
        if (!m_editable || !index.isValid() || (index.column() != 0) || (role != Qt::CheckStateRole))
            return false;
        prioritize({index}, (value.toInt() == Qt::Checked) ? 1 : 0);
        return true;
    }

    void prioritize(const QModelIndexList &rows, const int priority, const bool preserveWanted = false)
    {
        if (!m_editable || !rowCount())
            return;
        const bool first = m_priorities.isEmpty();
        if (first)
            m_priorities.fill(1, rowCount());
        const auto update = [this, priority, preserveWanted](const int row)
        {
            int &previous = m_priorities[row];
            if (preserveWanted && previous)
                return;
            const int delta = (priority != 0) - (previous != 0);
            m_count += delta;
            m_bytes += delta * m_metadata.files.at(row).size;
            previous = priority;
        };
        if (rows.isEmpty())
        {
            for (int i = 0; i < rowCount(); ++i)
                update(i);
        }
        else
        {
            for (const auto &row : rows)
                update(row.row());
        }
        const bool single = !first && (rows.size() == 1);
        emit dataChanged(index(single ? rows.first().row() : 0, 0), index(single ? rows.first().row() : rowCount() - 1, 2));
    }

    const Remote::UploadMetadata &metadata() const { return m_metadata; }
    const QList<int> &priorities() const { return m_priorities; }
    int count() const { return m_count; }
    qint64 bytes() const { return m_bytes; }

private:
    Remote::UploadMetadata m_metadata;
    QList<int> m_priorities;
    qint64 m_bytes = 0;
    int m_count = 0;
    bool m_editable = false;
};

RemoteUpload::RemoteUpload(const QVersionNumber &api, const QString &expectedId, QWidget *parent)
    : QWidget(parent)
    , m_supported {Remote::supportsFileSelection(api)}
    , m_expectedId {expectedId}
    , m_model {new UploadFiles(this)}
    , m_view {new QTreeView(this)}
    , m_tools {new QWidget(this)}
    , m_summary {new QLabel(this)}
    , m_hint {new QLabel(this)}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout(m_tools);
    bar->setContentsMargins(0, 0, 0, 0);
    auto *all = new QPushButton(tr("Select all"), this);
    auto *none = new QPushButton(tr("Select none"), this);
    auto *reset = new QPushButton(tr("Reset"), this);
    all->setObjectName(u"uploadSelectAll"_s);
    none->setObjectName(u"uploadSelectNone"_s);
    reset->setObjectName(u"uploadReset"_s);
    reset->setToolTip(tr("Use the server's default file priorities"));
    for (auto *button : {all, none, reset})
    {
        button->setAutoDefault(false);
        bar->addWidget(button);
    }
    auto *priority = new QComboBox(this);
    priority->setObjectName(u"uploadPriority"_s);
    priority->addItem(tr("Set priority…"));
    priority->addItem(tr("Skip"), 0);
    priority->addItem(tr("Normal"), 1);
    priority->addItem(tr("High"), 6);
    priority->addItem(tr("Maximum"), 7);
    priority->setEnabled(false);
    bar->addWidget(priority);
    auto *filter = new QLineEdit(this);
    filter->setObjectName(u"uploadFilter"_s);
    filter->setClearButtonEnabled(true);
    filter->setPlaceholderText(tr("Filter files…"));
    bar->addWidget(filter, 1);
    layout->addWidget(m_tools);

    auto *proxy = new QSortFilterProxyModel(this);
    proxy->setSourceModel(m_model);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_view->setObjectName(u"uploadFiles"_s);
    m_view->setAccessibleName(tr("Files in this torrent"));
    m_view->setModel(proxy);
    m_view->setAlternatingRowColors(true);
    m_view->setUniformRowHeights(true);
    m_view->setRootIsDecorated(false);
    m_view->setTextElideMode(Qt::ElideMiddle);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->header()->setStretchLastSection(false);
    // Standalone Open starts small while the file picker is empty.
    m_view->setMinimumHeight(m_view->header()->sizeHint().height() + (6 * m_view->fontMetrics().lineSpacing()));
    layout->addWidget(m_view, 1);
    layout->addWidget(m_summary);
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    connect(filter, &QLineEdit::textChanged, proxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(m_model, &QAbstractItemModel::modelReset, filter, &QLineEdit::clear);
    connect(m_model, &QAbstractItemModel::dataChanged, this, &RemoteUpload::refresh);
    connect(filter, &QLineEdit::textChanged, this, [all, none](const QString &text)
    {
        all->setText(text.isEmpty() ? tr("Select all") : tr("Select visible"));
        none->setText(text.isEmpty() ? tr("Select none") : tr("Clear visible"));
    });
    const auto setVisiblePriority = [this, proxy](const int value)
    {
        if (!proxy->rowCount())
            return;
        QModelIndexList rows;
        if (proxy->rowCount() != m_model->rowCount())
        {
            rows.reserve(proxy->rowCount());
            for (int i = 0; i < proxy->rowCount(); ++i)
                rows.append(proxy->mapToSource(proxy->index(i, 0)));
        }
        m_model->prioritize(rows, value, value != 0);
    };
    connect(all, &QPushButton::clicked, this, [setVisiblePriority] { setVisiblePriority(1); });
    connect(none, &QPushButton::clicked, this, [setVisiblePriority] { setVisiblePriority(0); });
    connect(reset, &QPushButton::clicked, this, [this]
    {
        m_model->reset(m_model->metadata(), true);
        refresh();
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, priority, [this, priority]
    {
        priority->setEnabled(m_view->selectionModel()->hasSelection());
    });
    connect(priority, &QComboBox::activated, this, [this, priority, proxy](const int entry)
    {
        QModelIndexList rows;
        for (const auto &row : m_view->selectionModel()->selectedRows())
            rows.append(proxy->mapToSource(row));
        if (entry && !rows.isEmpty())
            m_model->prioritize(rows, priority->itemData(entry).toInt());
        priority->setCurrentIndex(0);
    });
}

void RemoteUpload::load(const QString &path)
{
    const quint64 generation = ++m_generation;
    m_model->reset({}, false);
    m_view->hide();
    m_tools->hide();
    m_hint->hide();
    m_summary->setText(path.isEmpty() ? tr("Choose a torrent to review its files.") : tr("Reading torrent…"));
    emit changed();
    if (path.isEmpty())
        return;

    QPromise<Remote::UploadMetadata> promise;
    promise.future().then(this, [this, generation](const Remote::UploadMetadata &metadata)
    {
        if (generation != m_generation)
            return;
        if (metadata.id().isEmpty() || (!m_expectedId.isEmpty() && (m_expectedId != metadata.id())))
        {
            m_summary->setText(tr("Could not verify this .torrent file. Reopen it and check the 16 MiB limit."));
            return;
        }
        m_model->reset(metadata, m_supported);
        m_view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_view->header()->resizeSection(1, 100);
        if (m_supported)
            m_view->header()->resizeSection(2, 130);
        m_view->setVisible(!metadata.files.isEmpty());
        m_tools->setVisible(m_supported && !metadata.files.isEmpty());
        m_hint->show();
        refresh();
    });
    QThreadPool::globalInstance()->start([promise = std::move(promise), path]() mutable
    {
        promise.start();
        promise.addResult(Remote::readUpload(path));
        promise.finish();
    });
}

void RemoteUpload::refresh()
{
    const int count = m_model->rowCount();
    m_summary->setText(count ? tr("%1 of %2 files · %3").arg(m_model->count()).arg(count).arg(Utils::Misc::friendlyUnit(m_model->bytes()))
                             : tr("File selection is unavailable above %1 files.").arg(Remote::UploadMetadata::MAX_SELECTION));
    if (!m_supported || !count)
        m_hint->setText(tr("Add stopped, then choose priorities in Files before starting."));
    else if (!m_model->count())
        m_hint->setText(tr("Select at least one file to upload this torrent."));
    else if (selective())
        m_hint->setText(tr("Your choices replace server defaults. The torrent will be added stopped so you can verify it before starting."));
    else
        m_hint->setText(tr("Change file priorities here or leave the server defaults. Only the .torrent is uploaded."));
    emit changed();
}

bool RemoteUpload::ready() const
{
    return !m_model->metadata().id().isEmpty() && (!selective() || (m_model->count() > 0));
}

bool RemoteUpload::selective() const
{
    return !m_model->priorities().isEmpty();
}

void RemoteUpload::apply(Remote::AddOptions &options) const
{
    options.previewId = m_model->metadata().id();
    options.fingerprint = m_model->metadata().fingerprint;
    options.priorities = m_model->priorities();
}
