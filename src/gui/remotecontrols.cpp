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

#include "remotecontrols.h"

#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>

#include "remotetransferfeed.h"
#include "transferlistwidget.h"
#include "uithememanager.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Action;
using Remote::Outcome;

namespace
{
    QStringList copyValues(const QModelIndexList &rows, const TransferListModel::Column column)
    {
        QStringList values;
        values.reserve(rows.size());
        for (const auto &row : rows)
        {
            // Read the reported values, never localized placeholders or a fallback torrent ID.
            const auto data = row.siblingAtColumn(column).data(TransferListModel::UnderlyingDataRole);
            QString value;
            if (column == TransferListModel::TR_INFOHASH_V1)
                value = data.value<SHA1Hash>().toString();
            else if (column == TransferListModel::TR_INFOHASH_V2)
                value = data.value<SHA256Hash>().toString();
            else
                value = data.toString();
            if (value.isEmpty() || value.contains(u'\0') || value.contains(u'\r') || value.contains(u'\n')
                    || value.contains(QChar::LineSeparator) || value.contains(QChar::ParagraphSeparator))
                return {};
            values.append(value);
        }
        return values;
    }
}

QString RemoteControls::actionName(const Action action)
{
    switch (action)
    {
    case Action::Remove: return tr("Remove torrents");
    case Action::DeleteFiles: return tr("Delete server files");
    case Action::Move: return tr("Set location");
    case Action::Rename: return tr("Rename torrent");
    case Action::CreateCategory: return tr("New category");
    case Action::EditCategory: return tr("Edit category path");
    case Action::DeleteCategory: return tr("Delete category");
    case Action::CreateTag: return tr("New tag");
    case Action::DeleteTag: return tr("Delete tag");
    case Action::SetCategory: return tr("Set category");
    case Action::SetAutomatic: return tr("Automatic management");
    case Action::SetPreferences: return tr("Server preferences");
    case Action::AddTracker: return tr("Add tracker");
    case Action::EditTracker: return tr("Replace tracker");
    case Action::RemoveTracker: return tr("Remove tracker");
    case Action::Start: return tr("Start");
    case Action::Stop: return tr("Stop");
    case Action::ForceStart: return tr("Force start");
    case Action::Sequential: return tr("Download in sequential order");
    case Action::FirstLast: return tr("Download first and last pieces first");
    case Action::QueueUp: return tr("Move up");
    case Action::QueueDown: return tr("Move down");
    case Action::QueueTop: return tr("Move to top");
    case Action::QueueBottom: return tr("Move to bottom");
    case Action::Recheck: return tr("Force recheck");
    case Action::Reannounce: return tr("Force reannounce");
    case Action::DownloadLimit: return tr("Download limit");
    case Action::UploadLimit: return tr("Upload limit");
    case Action::AddTag: return tr("Add tag");
    case Action::RemoveTag: return tr("Remove tag");
    case Action::FilePriority: return tr("File priority");
    case Action::RenameFile: return tr("Rename file");
    case Action::RenameFolder: return tr("Rename folder");
    case Action::AddMagnet: return tr("Add magnet");
    case Action::UploadTorrent: return tr("Upload torrent");
    case Action::PauseSession: return tr("Pause server session");
    case Action::ResumeSession: return tr("Resume server session");
    }
    Q_UNREACHABLE();
}

QString RemoteControls::describe(const Remote::CommandResult &result)
{
    switch (result.outcome)
    {
    case Outcome::Sending: return tr("Waiting for server…");
    case Outcome::Invalid: return tr("Not sent. Check the selection and input (maximum 100 items).");
    case Outcome::Duplicate: return tr("Already on this server. No torrent added.");
    case Outcome::Rejected: return tr("Server rejected the request.");
    case Outcome::Accepted: return tr("Accepted by server. Result unconfirmed.");
    case Outcome::Pending: return tr("Add pending. Check the list before trying again.");
    case Outcome::Unavailable:
        if (result.action == Action::UploadTorrent)
            return tr("Could not verify metadata. No torrent added.");
        return tr("Not sent. Could not check the server. Review again.");
    case Outcome::Conflict:
        if (Remote::isLabelAction(result.action))
            return tr("Check for a duplicate, a new assignment or a changed server setting. No change sent.");
        if (Remote::isTrackerAction(result.action))
            return tr("Check for a duplicate or a changed tracker list. No change sent.");
        if (result.action == Action::UploadTorrent)
            return tr("Server metadata differs from the preview. No torrent added.");
        return tr("Not sent. Server data changed. Reopen and review.");
    case Outcome::FilesVerified: return tr("Added stopped. File priorities verified. Start when ready.");
    case Outcome::FilesUnverified: return tr("Check priorities in Files before starting. The server did not confirm them.");
    case Outcome::Confirmed:
        if (result.action == Action::DeleteFiles)
            return tr("Removed from the list. File deletion cannot be verified.");
        if (result.action == Action::Remove)
            return tr("Removed from the list. Files were requested to be kept.");
        if (result.action == Action::Move)
            return tr("Save path updated. Check the files on the server.");
        return tr("Confirmed");
    case Outcome::Partial:
        if ((result.action == Action::DeleteFiles) || (result.action == Action::Remove))
            return tr("%1 of %2 removed from the list. Check the files on the server.")
                    .arg(result.total - result.unconfirmed.size()).arg(result.total);
        return tr("%1 of %2 confirmed. Check the remaining items.")
            .arg(result.total - result.unconfirmed.size()).arg(result.total);
    case Outcome::Unknown: return tr("Outcome unknown. Check the server before trying again.");
    }
    Q_UNREACHABLE();
}

void RemoteControls::readActions(QMenu *menu, TransferListWidget &list, RemoteTransferFeed &feed,
        const QList<TransferTarget> &targets)
{
    const auto current = [&list, &feed, targets]
    {
        return list.isEnabled() && feed.connection() && (list.selectedTargets() == targets);
    };
    if ((targets.size() == 1) && Remote::isEnabled(Remote::Feature::Details))
    {
        auto *files = menu->addAction(tr("Show files") + u'\t' + QKeySequence(Qt::Key_Enter).toString(QKeySequence::NativeText),
                &feed, [&list, current]
        {
            if (current() && Remote::isEnabled(Remote::Feature::Details))
                emit list.remoteFilesRequested();
        });
        files->setObjectName(u"remoteShowFiles"_s);
    }

    auto *copy = menu->addMenu(UIThemeManager::instance()->getIcon(u"edit-copy"_s), tr("&Copy"));
    copy->setObjectName(u"remoteCopyMenu"_s);
    copy->setToolTipsVisible(true);
    const auto rows = list.selectionModel()->selectedRows();
    const auto add = [&](const QString &title, const QString &name, const TransferListModel::Column column)
    {
        const auto values = copyValues(rows, column);
        auto *item = copy->addAction(title, &feed, [&list, current, column, values]
        {
            if (!values.isEmpty() && current() && (copyValues(list.selectionModel()->selectedRows(), column) == values))
                QGuiApplication::clipboard()->setText(values.join(u'\n'));
        });
        item->setObjectName(name);
        if (values.isEmpty())
        {
            item->setEnabled(false);
            item->setToolTip(tr("A single-line value is required for every selected torrent."));
        }
    };
    add(tr("&Name"), u"remoteCopyName"_s, TransferListModel::TR_NAME);
    add(tr("Info &hash v1"), u"remoteCopyHashV1"_s, TransferListModel::TR_INFOHASH_V1);
    add(tr("Info h&ash v2"), u"remoteCopyHashV2"_s, TransferListModel::TR_INFOHASH_V2);
    add(tr("Server save &path"), u"remoteCopySavePath"_s, TransferListModel::TR_SAVE_PATH);
}

void RemoteControls::transferOptions(QMenu *menu, TransferListWidget &list, RemoteTransferFeed &feed,
        const QList<TransferTarget> &targets)
{
    auto *options = menu->addMenu(tr("Transfer options"));
    options->setObjectName(u"remoteTransferOptions"_s);
    options->setToolTipsVisible(true);
    const auto frozen = feed.review(targets);
    if (frozen.isEmpty() || !Remote::isEnabled(Remote::Feature::Management))
    {
        options->setEnabled(false);
        if (!Remote::isEnabled(Remote::Feature::Management))
            options->menuAction()->setToolTip(tr("Torrent management is disabled for this launch."));
        else
            options->menuAction()->setToolTip(tr("Wait for complete server paths and any moves to finish."));
        return;
    }

    const auto add = [options, &list, &feed, targets, frozen](const Action action, const QString &name, const QString &hint)
    {
        if (targets.size() > 1)
        {
            auto *group = options->addMenu(actionName(action));
            group->setToolTipsVisible(true);
            group->setObjectName(name);
            group->menuAction()->setToolTip(hint);
            for (const bool desired : {true, false})
            {
                QList<TransferTarget> affected;
                QList<Remote::Target> changes;
                for (qsizetype i = 0; i < frozen.size(); ++i)
                {
                    const auto value = Remote::transferOption(action, *frozen.at(i).review);
                    if (!value)
                    {
                        group->setEnabled(false);
                        group->menuAction()->setToolTip(tr("This option is missing for at least one selected torrent."));
                        return;
                    }
                    if (*value != desired)
                    {
                        affected.append(targets.at(i));
                        changes.append(frozen.at(i));
                    }
                }
                const auto label = desired ? tr("Enable for %1") : tr("Disable for %1");
                auto *item = group->addAction(label.arg(affected.size()));
                item->setEnabled(!affected.isEmpty() && feed.canSubmit(action));
                item->setToolTip(hint);
                QObject::connect(item, &QAction::triggered, &feed, [&list, &feed, targets, frozen, action, desired, affected, changes]
                {
                    if ((list.selectedTargets() != targets) || (feed.review(targets) != frozen))
                        return;
                    Remote::Command change {action, changes, desired};
                    change.reviewed = true;
                    feed.submit(change, affected);
                });
            }
            return;
        }
        const auto current = Remote::transferOption(action, *frozen.first().review);
        auto *item = options->addAction(actionName(action));
        item->setObjectName(name);
        if (!current)
        {
            item->setEnabled(false);
            item->setToolTip(tr("The server did not report this option."));
            return;
        }
        item->setCheckable(true);
        item->setChecked(*current);
        item->setEnabled(feed.canSubmit(action));
        item->setToolTip(hint);
        QObject::connect(item, &QAction::triggered, &feed, [&list, &feed, targets, frozen, action, desired = !*current]
        {
            if (list.selectedTargets() != targets)
                return;
            // Request the opposite of the displayed value. submit() rejects a changed review.
            Remote::Command change {action, frozen, desired};
            change.reviewed = true;
            feed.submit(change, targets);
        });
    };
    add(Action::ForceStart, u"remoteForceStart"_s,
            tr("Start immediately and bypass the queue. Uncheck to return to normal queueing. Use Stop to pause."));
    add(Action::Sequential, u"remoteSequential"_s, tr("Download pieces in order from the beginning of the torrent."));
    add(Action::FirstLast, u"remoteFirstLast"_s, tr("Prioritize the beginning and end of each file."));

    QObject::connect(&feed, &RemoteTransferFeed::applied, menu, [menu, &feed, targets, frozen]
    {
        if (feed.review(targets) != frozen)
            menu->close();
    });
    QObject::connect(feed.connection(), &Remote::Connection::controlsRevoked, menu, &QMenu::close);
}

void RemoteControls::menu(TransferListWidget &list, RemoteTransferFeed &feed)
{
    const auto targets = list.selectedTargets();
    if (targets.isEmpty() || !list.isEnabled() || !feed.connection() || (&list.feed() != &feed))
        return;

    auto *menu = new QMenu(&list);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    QObject::connect(list.selectionModel(), &QItemSelectionModel::selectionChanged, menu, &QMenu::close);
    QObject::connect(&feed, &RemoteTransferFeed::retired, menu, &QMenu::close);
    if (!feed.canSubmit(Action::Start) || (targets.size() > Remote::Command::MAX_TARGETS))
    {
        readActions(menu, list, feed, targets);
        menu->addSeparator();
        menu->addAction((targets.size() > Remote::Command::MAX_TARGETS) ? tr("Select up to 100 torrents to change them")
                : tr("Enable controls on a connected server and wait for pending actions"))->setEnabled(false);
        menu->popup(QCursor::pos());
        return;
    }

    const auto add = [&list, &feed, targets](QMenu *parent, const Action action)
    {
        const auto title = actionName(action);
        auto *item = parent->addAction(title, &feed, [&list, &feed, targets, action, title]
        {
            if (!feed.canSubmit(action) || (list.selectedTargets() != targets))
                return;
            if (Remote::needsReview(action))
                review(list, feed, targets, action);
            else if (Remote::isRateAction(action))
                rateLimit(list, feed, targets, action);
            else if ((action == Action::AddTag) || (action == Action::RemoveTag))
            {
                auto *dialog = new QInputDialog(&list);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->setWindowTitle(title);
                dialog->setLabelText(tr("One tag (no commas)"));
                QStringList tags;
                for (const auto &tag : feed.tags())
                    tags.append(tag.toString());
                tags.sort(Qt::CaseInsensitive);
                tags.prepend(QString());
                dialog->setComboBoxItems(tags);
                dialog->setComboBoxEditable(true);
                QObject::connect(dialog, &QInputDialog::textValueSelected, &feed, [&feed, action, targets](const QString &text)
                {
                    feed.submit({action, {}, 0, text.trimmed()}, targets);
                });
                dialog->open();
            }
            else if (action == Action::Recheck)
            {
                auto *dialog = new QMessageBox(QMessageBox::Question, title, tr("Recheck the selected torrents on the server?"),
                        QMessageBox::Yes | QMessageBox::No, &list);
                dialog->setDefaultButton(QMessageBox::No);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                QObject::connect(dialog, &QMessageBox::finished, &feed, [&feed, action, targets](const int answer)
                {
                    if (answer == QMessageBox::Yes)
                        feed.submit({action}, targets);
                });
                dialog->open();
            }
            else
                feed.submit({action}, targets);
        });
        item->setEnabled(feed.canSubmit(action));
        // These shortcuts already belong to the list. Only show their labels here.
        const auto showKey = [item, title](const QKeySequence &key)
        {
            item->setText(title + u'\t' + key.toString(QKeySequence::NativeText));
        };
        switch (action)
        {
        case Action::Start: showKey(Qt::CTRL | Qt::Key_S); break;
        case Action::Stop: showKey(Qt::CTRL | Qt::Key_P); break;
        case Action::Recheck: showKey(Qt::CTRL | Qt::Key_R); break;
        case Action::Rename: showKey(Qt::Key_F2); break;
        default: break;
        }
        if (Remote::isRateAction(action))
        {
            const auto rates = feed.rates(action, targets);
            item->setText(tr("%1…  ·  %2").arg(title, rateSummary(rates)));
            item->setEnabled(item->isEnabled() && !rates.isEmpty());
        }
        else if (Remote::needsReview(action) && !Remote::isEnabled(Remote::Feature::Management))
            item->setToolTip(tr("Torrent management is disabled for this launch."));
        else if ((action == Action::Rename) && (targets.size() != 1))
        {
            item->setEnabled(false);
            item->setToolTip(tr("Select exactly one torrent to rename."));
        }
        else if (Remote::needsReview(action) && feed.review(targets).isEmpty())
        {
            item->setEnabled(false);
            item->setToolTip(tr("Wait for complete server paths and any moves to finish."));
        }
    };

    add(menu, Action::Start);
    add(menu, Action::Stop);
    auto *queue = menu->addMenu(tr("Queue"));
    if (!feed.canSubmit(Action::QueueUp))
    {
        queue->setEnabled(false);
        queue->menuAction()->setToolTip(tr("Queueing is disabled or unavailable on this server."));
    }
    for (const auto action : {Action::QueueTop, Action::QueueUp, Action::QueueDown, Action::QueueBottom})
        add(queue, action);
    menu->addSeparator();
    for (const auto action : {Action::DownloadLimit, Action::UploadLimit, Action::AddTag, Action::RemoveTag})
        add(menu, action);
    menu->addSeparator();
    transferOptions(menu, list, feed, targets);
    add(menu, Action::Recheck);
    add(menu, Action::Reannounce);
    menu->addSeparator();
    readActions(menu, list, feed, targets);
    menu->addSeparator();
    for (const auto action : {Action::Rename, Action::Move, Action::SetCategory, Action::SetAutomatic, Action::Remove})
        add(menu, action);
    menu->popup(QCursor::pos());
}

void RemoteControls::changeSession(QWidget *parent, RemoteTransferFeed &feed, const QString &server, const bool pause)
{
    const auto action = pause ? Action::PauseSession : Action::ResumeSession;
    if (!feed.canSubmit(action))
        return;
    auto *dialog = new QMessageBox(QMessageBox::Question, actionName(action), {}, QMessageBox::Yes | QMessageBox::No, parent);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setText((pause ? tr("Pause the entire session on %1?") : tr("Resume the entire session on %1?")).arg(server));
    dialog->setDefaultButton(QMessageBox::No);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    QObject::connect(dialog, &QDialog::finished, &feed, [&feed, action](const int answer)
    {
        if (answer == QMessageBox::Yes)
            feed.submit({action});
    });
    dialog->open();
}
