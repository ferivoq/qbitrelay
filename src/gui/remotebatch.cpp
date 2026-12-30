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

#include "remotebatch.h"

#include <utility>

#include <QFuture>
#include <QHeaderView>
#include <QLabel>
#include <QPromise>
#include <QPushButton>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "remotetransferfeed.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Action;
using Remote::Outcome;

RemoteBatch::RemoteBatch(RemoteTransferFeed &feed, const QList<RemoteControls::AddPreview> &inputs, QWidget *parent)
    : QWidget(parent)
    , m_feed {&feed}
    , m_connection {feed.connection()}
    , m_target {m_connection->status()}
    , m_list {new QTreeWidget(this)}
    , m_summary {new QLabel(this)}
    , m_toolbar {new QWidget(this)}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout(m_toolbar);
    bar->setContentsMargins(0, 0, 0, 0);
    const auto selectionButton = [this, bar](const QString &text, const Qt::CheckState state)
    {
        auto *button = new QPushButton(text, m_toolbar);
        button->setAutoDefault(false);
        bar->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, state]
        {
            const QSignalBlocker block(m_list);
            for (int i = 0; i < m_list->topLevelItemCount(); ++i)
            {
                auto *item = m_list->topLevelItem(i);
                if (!item->isDisabled())
                    item->setCheckState(0, state);
            }
            updateSelection();
        });
    };
    selectionButton(tr("Select All"), Qt::Checked);
    selectionButton(tr("Select None"), Qt::Unchecked);
    bar->addStretch();
    layout->addWidget(m_toolbar);

    m_list->setObjectName(u"batchTorrents"_s);
    m_list->setAccessibleName(tr("Torrents to add"));
    m_list->setRootIsDecorated(false);
    m_list->setHeaderLabels({tr("Torrent"), tr("Source"), tr("Status")});
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->setTextElideMode(Qt::ElideMiddle);
    layout->addWidget(m_list, 1);
    m_summary->setObjectName(u"batchSummary"_s);
    m_summary->setWordWrap(true);
    m_summary->setTextFormat(Qt::PlainText);
    layout->addWidget(m_summary);

    m_toolbar->setEnabled(false);
    m_list->setEnabled(false);
    for (const auto &input : inputs)
    {
        m_entries.append({input, {}});
        const bool magnet = input.source.startsWith(u"magnet:?");
        const auto title = magnet ? (input.name.isEmpty() ? input.torrentId : input.name.simplified())
                                  : input.source.section(u'/', -1);
        auto *item = new QTreeWidgetItem(m_list, {title, magnet ? tr("Magnet") : tr("File"), tr("Waiting")});
        item->setToolTip(0, u"<qt>%1</qt>"_s.arg((magnet ? input.torrentId : input.source).toHtmlEscaped()));
    }
    connect(m_connection, &Remote::Connection::commandChanged, this, &RemoteBatch::commandChanged);
    connect(m_connection, &Remote::Connection::controlsRevoked, this, &RemoteBatch::cancel);
    connect(m_feed, &RemoteTransferFeed::retired, this, &RemoteBatch::cancel);
    inspectNext();
}

void RemoteBatch::inspectNext()
{
    if (m_closed)
        return;

    while (m_inspected < m_entries.size())
    {
        const auto &input = m_entries.at(m_inspected).input;
        if (input.source.startsWith(u"magnet:?"))
        {
            markEntry({input.torrentId});
            continue;
        }

        // Inspect one file at a time off the GUI thread. Keep only the identity and fingerprint.
        m_summary->setText(tr("Checking torrent %1 of %2…").arg(m_inspected + 1).arg(m_entries.size()));
        QPromise<Remote::UploadMetadata> promise;
        promise.future().then(this, [this](const Remote::UploadMetadata &metadata)
        {
            if (m_closed)
                return;
            auto &entry = m_entries[m_inspected];
            entry.input.torrentId = metadata.id();
            entry.fingerprint = metadata.fingerprint;
            if (!metadata.name.isEmpty())
                m_list->topLevelItem(m_inspected)->setText(0, metadata.name.simplified());
            markEntry(metadata.ids());
            inspectNext();
        });
        QThreadPool::globalInstance()->start([promise = std::move(promise), path = input.source]() mutable
        {
            promise.start();
            promise.addResult(Remote::readUpload(path));
            promise.finish();
        });
        return;
    }
    m_list->setEnabled(true);
    m_toolbar->setEnabled(true);
    connect(m_list, &QTreeWidget::itemChanged, this, &RemoteBatch::updateSelection);
    updateSelection();
}

void RemoteBatch::markEntry(const QStringList &ids)
{
    auto *item = m_list->topLevelItem(m_inspected++);
    if (ids.isEmpty() || ids.first().isEmpty())
    {
        item->setText(2, tr("Invalid file"));
        item->setDisabled(true);
        return;
    }

    for (const auto &id : ids)
    {
        if (m_seen.contains(id))
        {
            item->setText(2, tr("Duplicate"));
            item->setDisabled(true);
            return;
        }
    }
    for (const auto &id : ids)
        m_seen.insert(id);
    item->setCheckState(0, Qt::Checked);
    item->setText(2, tr("Ready"));
}

void RemoteBatch::updateSelection()
{
    if (started() || m_closed)
        return;

    m_selected = 0;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
    {
        if (m_list->topLevelItem(i)->checkState(0) == Qt::Checked)
            ++m_selected;
    }
    m_summary->setText(tr("%1 of %2 selected. All use the same settings. The server receives torrent metadata and tracker links.")
            .arg(m_selected).arg(m_entries.size()));
    emit changed();
}

bool RemoteBatch::started() const
{
    return m_current >= 0;
}

bool RemoteBatch::ready() const
{
    return !m_closed && !started() && (m_selected > 0) && (m_inspected == m_entries.size());
}

bool RemoteBatch::start(const Remote::Command &options)
{
    if (!ready())
        return false;

    m_options = options;
    m_toolbar->hide();
    const QSignalBlocker block(m_list);
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
    {
        auto *item = m_list->topLevelItem(i);
        auto &entry = m_entries[i];
        entry.selected = !item->isDisabled() && (item->checkState(0) == Qt::Checked);
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        if (!item->isDisabled())
            item->setText(2, entry.selected ? tr("Queued") : tr("Skipped"));
    }
    return submitNext();
}

bool RemoteBatch::submitNext()
{
    if (m_closed)
        return false;
    while (++m_current < m_entries.size())
    {
        const auto &entry = m_entries.at(m_current);
        if (!entry.selected)
            continue;

        auto *item = m_list->topLevelItem(m_current);
        Remote::Command command = m_options;
        command.action = entry.input.source.startsWith(u"magnet:?") ? Action::AddMagnet : Action::UploadTorrent;
        command.text = entry.input.source;
        command.add.previewId = entry.input.torrentId;
        command.add.fingerprint = entry.fingerprint;
        if (m_feed && m_connection && (m_feed->connection() == m_connection))
        {
            const auto &status = m_connection->status();
            if ((status.profileId == m_target.profileId) && (status.generation == m_target.generation)
                    && (status.attempt == m_target.attempt) && (status.state == Remote::State::Ready))
            {
                // Connection::submit announces the new ID synchronously. Match only that command.
                m_submitting = true;
                const bool sent = m_feed->submit(command);
                m_submitting = false;
                if (sent)
                {
                    item->setText(2, tr("Sending…"));
                    m_list->scrollToItem(item);
                    m_summary->setText(tr("Sending %1 of %2…").arg(m_processed + 1).arg(m_selected));
                    return true;
                }
            }
        }
        item->setText(2, tr("Not sent"));
        stop(tr("The server or its controls changed. Check the list before trying again."));
        return false;
    }
    stop(tr("Finished. %1 added, %2 already on this server.").arg(m_confirmed).arg(m_selected - m_confirmed));
    return false;
}

void RemoteBatch::commandChanged(const Remote::CommandResult &result)
{
    if (m_closed)
        return;
    if (result.outcome == Outcome::Sending)
    {
        if (m_submitting)
            m_commandId = result.id;
        return;
    }
    if (m_commandId.isNull() || (result.id != m_commandId))
        return;

    m_commandId = {};
    auto *item = m_list->topLevelItem(m_current);
    ++m_processed;
    if (result.outcome == Outcome::Confirmed)
    {
        ++m_confirmed;
        item->setText(2, tr("Added"));
    }
    else if (result.outcome == Outcome::Duplicate)
        item->setText(2, tr("On server"));
    else
    {
        item->setText(2, tr("Check result"));
        stop(RemoteControls::describe(result));
        return;
    }
    QTimer::singleShot(0, this, [this] { submitNext(); });
}

void RemoteBatch::stop(const QString &reason)
{
    cancel();
    for (int i = m_current + 1; i < m_list->topLevelItemCount(); ++i)
    {
        if (m_entries.at(i).selected)
            m_list->topLevelItem(i)->setText(2, tr("Not sent"));
    }
    m_summary->setText(reason);
    emit finished();
}

void RemoteBatch::cancel()
{
    m_closed = true;
}
