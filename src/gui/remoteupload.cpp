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

#include <QComboBox>
#include <QFuture>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPromise>
#include <QPushButton>
#include <QThreadPool>
#include <QTreeView>
#include <QVBoxLayout>

#include "base/utils/misc.h"
#include "lineedit.h"
#include "remotefiletree.h"

using namespace Qt::Literals::StringLiterals;

RemoteUpload::RemoteUpload(const QVersionNumber &api, const QString &expectedId, QWidget *parent)
    : QWidget(parent)
    , m_supported {Remote::supportsFileSelection(api)}
    , m_expectedId {expectedId}
    , m_model {new RemoteFileTree(this)}
    , m_view {new QTreeView(this)}
    , m_tools {new QWidget(this)}
    , m_filter {new LineEdit(m_tools)}
    , m_summary {new QLabel(this)}
    , m_hint {new QLabel(this)}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout(m_tools);
    bar->setContentsMargins(0, 0, 0, 0);
    auto *all = new QPushButton(tr("Select All"), this);
    auto *none = new QPushButton(tr("Select None"), this);
    auto *reset = new QPushButton(tr("Reset"), this);
    all->setObjectName(u"uploadSelectAll"_s);
    none->setObjectName(u"uploadSelectNone"_s);
    reset->setObjectName(u"uploadReset"_s);
    reset->setToolTip(tr("Use the server's default file priorities"));
    reset->setAutoDefault(false);
    reset->setEnabled(false);
    connect(this, &RemoteUpload::changed, reset, [this, reset] { reset->setEnabled(selective()); });
    for (auto *button : {all, none})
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
    m_filter->setObjectName(u"uploadFilter"_s);
    m_filter->setClearButtonEnabled(true);
    m_filter->setPlaceholderText(tr("Filter files…"));
    bar->addWidget(m_filter, 1);
    layout->addWidget(m_tools);

    m_view->setObjectName(u"uploadFiles"_s);
    m_view->setAccessibleName(tr("Files in this torrent"));
    m_view->setModel(m_model);
    m_view->setAlternatingRowColors(true);
    m_view->setUniformRowHeights(true);
    m_view->setTextElideMode(Qt::ElideMiddle);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->header()->setStretchLastSection(false);
    m_view->setMinimumHeight(m_view->header()->sizeHint().height() + (6 * m_view->fontMetrics().lineSpacing()));
    layout->addWidget(m_view, 1);
    auto *selection = new QHBoxLayout;
    selection->addWidget(m_summary, 1);
    m_summary->setWordWrap(true);
    selection->addWidget(priority);
    selection->addWidget(reset);
    layout->addLayout(selection);
    for (auto *widget : {static_cast<QWidget *>(priority), static_cast<QWidget *>(reset)})
    {
        widget->setVisible(m_supported);
        connect(this, &RemoteUpload::changed, widget, [this, widget]
        {
            widget->setVisible(m_supported && !metadata().files.isEmpty());
        });
    }
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QTreeView::customContextMenuRequested, this, [this, priority](const QPoint &point)
    {
        if (!m_supported || !m_view->indexAt(point).isValid())
            return;

        auto *menu = new QMenu(m_view);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto rows = m_view->selectionModel()->selectedRows();
        for (int i = 1; i < priority->count(); ++i)
        {
            menu->addAction(priority->itemText(i), this, [this, rows, priority, i]
            {
                m_model->prioritize(rows, priority->itemData(i).toInt());
            });
        }
        connect(m_model, &QAbstractItemModel::modelAboutToBeReset, menu, &QMenu::close);
        menu->popup(m_view->viewport()->mapToGlobal(point));
    });
    connect(m_filter, &QLineEdit::textChanged, m_model, &RemoteFileTree::setFilter);
    connect(m_model, &QAbstractItemModel::modelReset, this, [this, priority]
    {
        if (m_model->rowCount() == 1)
            m_view->expand(m_model->index(0, 0));
        priority->setEnabled(false);
    });
    connect(m_model, &RemoteFileTree::prioritiesChanged, this, &RemoteUpload::refresh);
    connect(m_filter, &QLineEdit::textChanged, this, [all, none](const QString &text)
    {
        all->setText(text.isEmpty() ? tr("Select All") : tr("Select visible"));
        none->setText(text.isEmpty() ? tr("Select None") : tr("Clear visible"));
    });
    connect(all, &QPushButton::clicked, this, [this] { m_model->prioritize({}, 1, true); });
    connect(none, &QPushButton::clicked, this, [this] { m_model->prioritize({}, 0); });
    connect(reset, &QPushButton::clicked, this, [this]
    {
        m_filter->clear();
        m_model->reset(m_model->metadata(), true);
        refresh();
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, priority, [this, priority]
    {
        priority->setEnabled(m_view->selectionModel()->hasSelection());
    });
    connect(priority, &QComboBox::activated, this, [this, priority](const int entry)
    {
        const auto rows = m_view->selectionModel()->selectedRows();
        if (entry && !rows.isEmpty())
            m_model->prioritize(rows, priority->itemData(entry).toInt());
        priority->setCurrentIndex(0);
    });
}

const Remote::UploadMetadata &RemoteUpload::metadata() const
{
    return m_model->metadata();
}

void RemoteUpload::focusFilter()
{
    m_filter->setFocus();
    m_filter->selectAll();
}

void RemoteUpload::load(const QString &path)
{
    const quint64 generation = ++m_generation;
    m_filter->clear();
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
        m_view->header()->resizeSection(1, m_view->fontMetrics().horizontalAdvance(u"999.99 GiB"_s) + 16);
        if (m_supported)
            m_view->header()->resizeSection(2, m_view->fontMetrics().horizontalAdvance(tr("Server default")) + 24);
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
    const int count = m_model->metadata().files.size();
    m_summary->setText(count ? tr("%1 of %2 files · %3").arg(m_model->count()).arg(count).arg(Utils::Misc::friendlyUnit(m_model->bytes()))
                             : tr("File selection is unavailable above %1 files.").arg(Remote::UploadMetadata::MAX_SELECTION));
    if (!m_supported || !count)
        m_hint->setText(tr("To choose files, leave Start torrent unchecked and use the Files tab after adding."));
    else if (!m_model->count())
        m_hint->setText(tr("Select at least one file to continue."));
    else if (selective())
        m_hint->setText(tr("Custom priorities replace server defaults. Check them in Files before starting."));
    else
        m_hint->setText(tr("Uncheck files to skip them. Right-click a file or folder to change its priority."));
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
