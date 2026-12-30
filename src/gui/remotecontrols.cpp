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

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>

#include "base/bittorrent/torrentdescriptor.h"
#include "remotetransferfeed.h"
#include "remoteupload.h"
#include "transferlistwidget.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Action;
using Remote::Outcome;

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

void RemoteControls::transferOptions(QMenu *menu, TransferListWidget &list, RemoteTransferFeed &feed,
        const QList<TransferTarget> &targets)
{
    auto *options = menu->addMenu(tr("Transfer options"));
    options->setObjectName(u"remoteTransferOptions"_s);
    options->setToolTipsVisible(true);
    const auto frozen = (targets.size() == 1) ? feed.review(targets) : QList<Remote::Target> {};
    if (frozen.isEmpty() || !Remote::isEnabled(Remote::Feature::Management))
    {
        options->setEnabled(false);
        if (!Remote::isEnabled(Remote::Feature::Management))
            options->menuAction()->setToolTip(tr("Torrent management is disabled for this launch."));
        else if (targets.size() != 1)
            options->menuAction()->setToolTip(tr("Select exactly one torrent to change transfer options."));
        else
            options->menuAction()->setToolTip(tr("Wait for complete server paths and any moves to finish."));
        return;
    }

    const auto add = [options, &list, &feed, targets, frozen](const Action action, const QString &name, const QString &hint)
    {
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
    QObject::connect(list.selectionModel(), &QItemSelectionModel::selectionChanged, menu, &QMenu::close);
    QObject::connect(&feed, &RemoteTransferFeed::retired, menu, &QMenu::close);
    QObject::connect(feed.connection(), &Remote::Connection::controlsRevoked, menu, &QMenu::close);
}

void RemoteControls::menu(TransferListWidget &list, RemoteTransferFeed &feed)
{
    const auto targets = list.selectedTargets();
    if (targets.isEmpty())
        return;

    auto *menu = new QMenu(&list);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    if (!feed.canSubmit(Action::Start) || (targets.size() > Remote::Command::MAX_TARGETS))
    {
        menu->addAction((targets.size() > Remote::Command::MAX_TARGETS) ? tr("Select up to 100 torrents")
                : tr("Enable controls on a connected server and wait for pending actions"))->setEnabled(false);
        menu->popup(QCursor::pos());
        return;
    }

    const auto add = [&list, &feed, targets](QMenu *parent, const Action action)
    {
        const auto title = actionName(action);
        auto *item = parent->addAction(title, &feed, [&list, &feed, targets, action, title]
        {
            if (!feed.canSubmit(action))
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
    for (const auto action : {Action::Rename, Action::Move, Action::SetCategory, Action::SetAutomatic, Action::Remove})
        add(menu, action);
    menu->popup(QCursor::pos());
}

void RemoteControls::add(QWidget *parent, RemoteTransferFeed &feed, const QString &server, const bool upload,
        const QString &pastedMagnet)
{
    AddPreview preview;
    if (!pastedMagnet.isEmpty())
    {
        if (upload || !feed.canSubmit(Action::AddMagnet) || (pastedMagnet.size() > 32768)
                || pastedMagnet.contains(u'\n') || pastedMagnet.contains(u'\r') || pastedMagnet.contains(QChar::Null))
            return;
        // Parse just one magnet or bare info hash. Never fetch the clipboard as a URL.
        const auto parsed = BitTorrent::TorrentDescriptor::parse(pastedMagnet);
        if (!parsed || !parsed.value().source().startsWith(u"magnet:?"))
            return;
        preview = {parsed.value().source(), parsed.value().infoHash().toTorrentID().toString(), parsed.value().name()};
    }
    if (auto *dialog = addForm(parent, feed, server, upload, preview, false))
        dialog->open();
}

QDialog *RemoteControls::addForm(QWidget *parent, RemoteTransferFeed &feed, const QString &server, const bool upload,
        const AddPreview &preview, const bool embedded)
{
    const auto action = upload ? Action::UploadTorrent : Action::AddMagnet;
    if (!feed.canSubmit(action))
        return nullptr;

    auto *dialog = new QDialog(parent);
    if (embedded)
        dialog->setWindowFlags(Qt::Widget);
    else
        dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("%1 — %2").arg(actionName(action), server));
    QObject::connect(&feed, &RemoteTransferFeed::retired, dialog, &QDialog::reject);
    QObject::connect(feed.connection(), &Remote::Connection::controlsRevoked, dialog, &QDialog::reject);
    auto *form = new QFormLayout(dialog);
    if (!embedded)
    {
        auto *target = new QLabel(dialog);
        target->setTextFormat(Qt::PlainText);
        target->setText(tr("Server — %1").arg(server));
        form->addRow(target);
    }
    auto *source = new QLineEdit(dialog);
    source->setObjectName(u"remoteSource"_s);
    source->setMinimumWidth(360);
    if (!preview.source.isEmpty())
    {
        source->setReadOnly(true);
        // Keep private tracker URLs out of the preview.
        source->setText(upload ? preview.source : preview.torrentId);
        source->setCursorPosition(upload ? source->text().size() : 0);
        form->addRow(upload ? tr("Torrent file") : tr("Torrent ID"), source);
        if (!embedded && !upload)
            form->addRow(new QLabel(tr("The server will receive the magnet link, including its trackers."), dialog));
    }
    else if (upload)
    {
        auto *choose = new QPushButton(tr("Choose .torrent…"), dialog);
        source->setReadOnly(true);
        form->addRow(choose, source);
        QObject::connect(choose, &QPushButton::clicked, dialog, [dialog, source]
        {
            auto *picker = new QFileDialog(dialog, tr("Select a local torrent file"), {}, tr("Torrent files (*.torrent)"));
            picker->setAttribute(Qt::WA_DeleteOnClose);
            picker->setFileMode(QFileDialog::ExistingFile);
            QObject::connect(picker, &QFileDialog::fileSelected, source, &QLineEdit::setText);
            picker->open();
        });
    }
    else
    {
        source->setMaxLength(32769); // Reject an oversized paste instead of truncating it to a valid link.
        source->setPlaceholderText(u"magnet:?xt=urn:btih:…"_s);
        form->addRow(tr("Magnet link"), source);
    }
    auto *name = new QLineEdit(dialog);
    name->setObjectName(u"remoteName"_s);
    name->setPlaceholderText(preview.name.isEmpty() ? tr("Use the original name") : preview.name.simplified());
    name->setMaxLength(255);
    form->addRow(tr("Name"), name);
    auto *category = new QComboBox(dialog);
    category->setObjectName(u"remoteCategory"_s);
    category->addItem(tr("Uncategorized"));
    auto categories = feed.serverCategories();
    categories.sort(Qt::CaseInsensitive);
    for (const auto &item : categories)
        category->addItem(item, item);
    form->addRow(tr("Category"), category);
    auto *tags = new QLineEdit(dialog);
    tags->setObjectName(u"remoteTags"_s);
    tags->setPlaceholderText(tr("Separate tags with commas"));
    form->addRow(tr("Tags"), tags);

    auto *automatic = new QCheckBox(tr("Let the server manage the save location automatically"), dialog);
    automatic->setObjectName(u"remoteAutomatic"_s);
    form->addRow(automatic);
    auto *location = new QWidget(dialog);
    auto *folders = new QFormLayout(location);
    folders->setContentsMargins(0, 0, 0, 0);
    auto *path = serverPath(dialog, folders, feed);
    path->setPlaceholderText(tr("Leave empty for server defaults"));
    form->addRow(location);
    QObject::connect(automatic, &QCheckBox::toggled, location, &QWidget::setHidden);

    auto *layout = new QComboBox(dialog);
    layout->addItem(tr("Server default"));
    layout->addItem(tr("Original"), u"Original"_s);
    layout->addItem(tr("Create subfolder"), u"Subfolder"_s);
    layout->addItem(tr("Do not create subfolder"), u"NoSubfolder"_s);
    form->addRow(tr("Content layout"), layout);
    auto *order = new QHBoxLayout;
    auto *sequential = new QCheckBox(tr("Sequential download"), dialog);
    auto *firstLast = new QCheckBox(tr("First and last pieces first"), dialog);
    order->addWidget(sequential);
    order->addWidget(firstLast);
    form->addRow(order);
    auto *start = new QHBoxLayout;
    auto *stopped = new QCheckBox(tr("Add stopped"), dialog);
    stopped->setObjectName(u"addStopped"_s);
    stopped->setChecked(true);
    start->addWidget(stopped);
    auto *top = new QCheckBox(tr("Add to top of queue"), dialog);
    top->setVisible(feed.statistics().queueing.value_or(false));
    start->addWidget(top);
    form->addRow(start);
    RemoteUpload *files = nullptr;
    if (upload)
    {
        files = new RemoteUpload(feed.connection()->status().server.apiVersion, preview.torrentId, dialog);
        form->addRow(files);
        QObject::connect(source, &QLineEdit::textChanged, files, &RemoteUpload::load);
        files->load(source->text());
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *send = buttons->button(QDialogButtonBox::Ok);
    send->setText(upload ? tr("Upload to server") : tr("Add to server"));
    const auto validate = [send, source, path, automatic, files, stopped, preview]
    {
        const auto text = preview.source.isEmpty() ? source->text().trimmed() : preview.source;
        const bool selective = files && files->selective();
        if (selective)
            stopped->setChecked(true);
        stopped->setEnabled(!selective);
        send->setEnabled((files ? files->ready() : (text.startsWith(u"magnet:?") && (text.size() <= 32768)))
                && (automatic->isChecked() || path->text().isEmpty() || Remote::ServerPath {path->text()}.valid()));
    };
    if (files)
        QObject::connect(files, &RemoteUpload::changed, dialog, validate);
    QObject::connect(source, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(path, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(automatic, &QCheckBox::toggled, dialog, validate);
    validate();
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=, &feed]
    {
        Remote::Command command {action};
        command.text = upload ? source->text() : (preview.source.isEmpty() ? source->text().trimmed() : preview.source);
        command.stopped = stopped->isChecked();
        if (!automatic->isChecked())
            command.serverPath = path->text();
        auto &options = command.add;
        if (files)
        {
            if (!files->ready())
                return;
            files->apply(options);
        }
        else
            options.previewId = preview.torrentId;
        options.name = name->text().trimmed();
        options.category = category->currentData().toString();
        for (const auto &tag : tags->text().split(u',', Qt::SkipEmptyParts))
        {
            if (!tag.trimmed().isEmpty())
                options.tags.append(tag.trimmed());
        }
        options.tags.removeDuplicates();
        options.layout = layout->currentData().toString();
        options.automatic = automatic->isChecked();
        options.sequential = sequential->isChecked();
        options.firstLast = firstLast->isChecked();
        options.top = top->isChecked();
        if (feed.submit(command))
            dialog->accept();
        else
            QMessageBox::warning(dialog, tr("Not sent"), tr("Check the server connection and enable controls."));
    });
    return dialog;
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
