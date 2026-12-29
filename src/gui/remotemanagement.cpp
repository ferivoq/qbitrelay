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

#include <algorithm>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>

#include "remotetransferfeed.h"
#include "transferlistwidget.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Action;
using Remote::Connection;
using Remote::ServerPath;

namespace
{
    QLabel *plainLabel(QWidget *parent, const QString &text)
    {
        auto *label = new QLabel(parent);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setText(text);
        return label;
    }

    QDialog *managementDialog(QWidget *parent, RemoteTransferFeed &feed, const QString &title)
    {
        auto *dialog = new QDialog(parent);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(title);
        dialog->setMinimumWidth(520);
        QObject::connect(&feed, &RemoteTransferFeed::retired, dialog, &QDialog::reject);
        QObject::connect(feed.connection(), &Connection::controlsRevoked, dialog, &QDialog::reject);
        return dialog;
    }
}

QLineEdit *RemoteControls::serverPath(QDialog *dialog, QFormLayout *form, RemoteTransferFeed &feed)
{
    auto *connection = feed.connection();
    auto *path = new QLineEdit(dialog);
    path->setObjectName(u"serverPath"_s);
    // Keep an extra character so an oversized paste cannot silently become a valid destination.
    path->setMaxLength(4097);
    path->setClearButtonEnabled(true);
    form->addRow(tr("Server save path"), path);
    auto *browse = new QPushButton(tr("Browse server…"), dialog);
    browse->setObjectName(u"browseServer"_s);
    browse->setAutoDefault(false);
    const bool browsing = Remote::isEnabled(Remote::Feature::Browsing);
    browse->setEnabled(browsing);
    if (!browsing)
        browse->setToolTip(tr("Server browsing is disabled for this launch. Enter the path manually."));
    auto *up = new QPushButton(tr("Parent folder"), dialog);
    up->setAutoDefault(false);
    up->setEnabled(false);
    form->addRow(browse, up);
    auto *status = plainLabel(dialog, {});
    auto *directories = new QListWidget(dialog);
    directories->setAccessibleName(tr("Server folders"));
    directories->setMaximumHeight(160);
    form->addRow(status);
    form->addRow(directories);
    directories->hide();
    status->hide();

    const auto cancel = [connection, path]
    {
        connection->cancelInspection(path->property("requestId").toUuid());
        path->setProperty("requestId", QUuid());
    };
    QObject::connect(dialog, &QDialog::finished, connection, cancel);
    QObject::connect(path, &QLineEdit::textChanged, dialog, [=](const QString &text)
    {
        cancel();
        directories->hide();
        directories->clear();
        const ServerPath entered {text};
        const bool valid = text.isEmpty() || entered.valid();
        up->setEnabled(browsing && !entered.parent().isEmpty());
        browse->setEnabled(browsing && valid);
        status->setText(tr("Enter an absolute path on the server, such as /data or D:\\Data."));
        status->setVisible(!valid);
    });
    QObject::connect(browse, &QPushButton::clicked, dialog, [=]
    {
        // Browsing from an empty field must preserve the server default for adds.
        const ServerPath root {path->text().isEmpty() ? u"/"_s : path->text()};
        const auto id = connection->inspect(Remote::Query::Directories, root);
        path->setProperty("requestId", id);
        directories->hide();
        directories->clear();
        status->setText(id.isNull() ? tr("Browsing unavailable.") : tr("Reading server folders…"));
        status->show();
    });
    QObject::connect(up, &QPushButton::clicked, dialog, [path, browse]
    {
        path->setText(ServerPath {path->text()}.parent());
        browse->click();
    });
    QObject::connect(connection, &Connection::inspected, dialog, [=](const QUuid &id, const Remote::Inspection &result)
    {
        if (id != path->property("requestId").toUuid())
            return;

        if (!result.available)
        {
            status->setText(tr("Cannot browse this folder. You can enter a server path manually."));
            return;
        }
        directories->addItems(result.directories);
        directories->setVisible(!result.directories.isEmpty());
        status->setText(result.directories.isEmpty() ? tr("No folders reported.") : tr("Open a folder below to set the server save path."));
    });
    QObject::connect(directories, &QListWidget::itemActivated, dialog, [path, browse](const QListWidgetItem *item)
    {
        path->setText(item->text());
        browse->click();
    });
    return path;
}

void RemoteControls::review(TransferListWidget &list, RemoteTransferFeed &feed, const QList<TransferTarget> &targets,
        const Action action)
{
    if (!feed.canSubmit(action) || targets.isEmpty() || (targets != list.selectedTargets())
            || !Remote::needsReview(action) || (action == Action::DeleteFiles))
        return;

    const auto frozen = feed.review(targets);
    if (frozen.isEmpty())
        return;

    const auto server = feed.connection()->serverLabel();
    auto *dialog = managementDialog(&list, feed, actionName(action));
    dialog->setObjectName(u"remoteReview"_s);
    auto *form = new QFormLayout(dialog);
    form->addRow(plainLabel(dialog, tr("Server — %1").arg(server)));
    form->addRow(plainLabel(dialog, tr("Selected torrents — %1").arg(frozen.size())));
    QStringList summaries;
    for (const auto &target : frozen)
    {
        const auto &item = *target.review;
        summaries.append(tr("%1\nID — %2\nSave path — %3\nDownload path — %4\nContent — %5\nCategory — %6\nAutomatic management — %7")
                .arg(item.name, target.id, item.save.text, item.download.text.isEmpty() ? tr("Not set") : item.download.text,
                        item.content.text.isEmpty() ? tr("Not reported") : item.content.text,
                        item.category.isEmpty() ? tr("Uncategorized") : item.category, item.automatic ? tr("On") : tr("Off")));
    }
    auto *summary = new QPlainTextEdit(dialog);
    summary->setAccessibleName(tr("Selected torrents and server paths"));
    summary->setReadOnly(true);
    summary->setPlainText(summaries.join(u"\n\n"_s));
    form->addRow(summary);

    QCheckBox *deletion = nullptr;
    QComboBox *choice = nullptr;
    QLineEdit *path = nullptr;
    if (action == Action::Remove)
    {
        deletion = new QCheckBox(tr("Also delete files on this server"), dialog);
        deletion->setObjectName(u"deleteServerFiles"_s);
        deletion->setEnabled(std::ranges::all_of(frozen, [](const Remote::Target &target)
        {
            return !target.review->content.parent().isEmpty();
        }));
        form->addRow(deletion);
        form->addRow(plainLabel(dialog, deletion->isEnabled()
                ? tr("Leave unchecked to keep the files. The Web API can confirm removal from the list only.")
                : tr("Files will be kept. A complete content path is required for deletion.")));
    }
    else if (action == Action::Move)
    {
        path = serverPath(dialog, form, feed);
        path->setPlaceholderText(tr("New absolute path on this server"));
        form->addRow(plainLabel(dialog, tr("The server may create this folder and move data. This disables automatic management for these torrents.")));
    }
    else
    {
        choice = new QComboBox(dialog);
        if (action == Action::SetCategory)
        {
            auto categories = feed.serverCategories();
            categories.sort(Qt::CaseInsensitive);
            choice->addItem(tr("Uncategorized"), QString());
            for (const auto &category : categories)
                choice->addItem(category, category);
            form->addRow(tr("New category"), choice);
            form->addRow(plainLabel(dialog, tr("Changing category may move data or disable automatic management, depending on server settings.")));
        }
        else
        {
            choice->addItem(tr("Disable"), 0);
            choice->addItem(tr("Enable"), 1);
            form->addRow(tr("Automatic management"), choice);
            form->addRow(plainLabel(dialog, tr("Enabling automatic management may move data to the server's default or category folder.")));
        }
        choice->setCurrentIndex(-1);
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *send = buttons->button(QDialogButtonBox::Ok);
    send->setAutoDefault(false);
    send->setText(deletion ? tr("Remove and keep files") : actionName(action));
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    if (deletion)
    {
        QObject::connect(deletion, &QCheckBox::toggled, send, [send](const bool checked)
        {
            send->setText(checked ? tr("Continue…") : tr("Remove and keep files"));
        });
    }
    if (path)
    {
        send->setEnabled(false);
        QObject::connect(path, &QLineEdit::textChanged, send, [send](const QString &text)
        {
            send->setEnabled(ServerPath {text}.valid());
        });
    }
    if (choice)
    {
        send->setEnabled(false);
        QObject::connect(choice, &QComboBox::currentIndexChanged, send, [send](const int index)
        {
            send->setEnabled(index >= 0);
        });
    }

    QObject::connect(list.selectionModel(), &QItemSelectionModel::selectionChanged, dialog, &QDialog::reject);
    QObject::connect(&feed, &RemoteTransferFeed::applied, dialog, [dialog, &feed, targets, frozen]
    {
        if (feed.review(targets) != frozen)
            dialog->reject();
    });
    const auto submit = [dialog, &feed, &list, targets](const Remote::Command &command)
    {
        if (dialog->isVisible() && (targets == list.selectedTargets()) && feed.submit(command, targets))
            dialog->accept();
        else
            dialog->reject();
    };
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=]
    {
        Remote::Command command {action, frozen};
        command.reviewed = true;
        if (path)
            command.serverPath = path->text();
        if (action == Action::SetCategory)
            command.text = choice->currentData().toString();
        if (action == Action::SetAutomatic)
            command.value = choice->currentData().toInt();
        if (!deletion || !deletion->isChecked())
            return submit(command);

        auto *warning = new QMessageBox(QMessageBox::Warning, actionName(Action::DeleteFiles), {},
                QMessageBox::Cancel, dialog);
        warning->setObjectName(u"confirmRemoteDeletion"_s);
        warning->setAttribute(Qt::WA_DeleteOnClose);
        warning->setTextFormat(Qt::PlainText);
        warning->setText(tr("Delete the files for %1 torrent(s) on %2?\nThis can permanently destroy data, including shared files. It cannot be undone here.")
                .arg(frozen.size()).arg(server));
        auto *confirm = warning->addButton(tr("Delete server files"), QMessageBox::DestructiveRole);
        warning->setDefaultButton(QMessageBox::Cancel);
        warning->setEscapeButton(QMessageBox::Cancel);
        QObject::connect(warning, &QMessageBox::finished, dialog, [=]() mutable
        {
            deletion->setChecked(false);
            if (warning->clickedButton() == confirm)
            {
                command.action = Action::DeleteFiles;
                command.confirmedDeletion = true;
                submit(command);
            }
        });
        warning->open();
    });
    dialog->open();
}

void RemoteControls::preferences(QWidget *parent, RemoteTransferFeed &feed)
{
    if (!feed.canSubmit(Action::SetPreferences))
        return;

    auto *connection = feed.connection();
    auto *dialog = managementDialog(parent, feed, actionName(Action::SetPreferences));
    dialog->setObjectName(u"remotePreferences"_s);
    auto *form = new QFormLayout(dialog);
    form->addRow(plainLabel(dialog, tr("Server — %1").arg(connection->serverLabel())));
    form->addRow(plainLabel(dialog, tr("These limits apply to the entire server. Use 0 for unlimited.")));
    QMap<QString, QSpinBox *> fields;
    const auto add = [&](const QString &key, const QString &label)
    {
        auto *spin = new QSpinBox(dialog);
        spin->setObjectName(key);
        spin->setRange(-1, 2097151);
        spin->setSpecialValueText(tr("Unavailable"));
        spin->setValue(-1);
        spin->setSuffix(tr(" KiB/s"));
        spin->setEnabled(false);
        form->addRow(label, spin);
        fields.insert(key, spin);
    };
    add(u"dl_limit"_s, tr("Download"));
    add(u"up_limit"_s, tr("Upload"));
    add(u"alt_dl_limit"_s, tr("Alternative download"));
    add(u"alt_up_limit"_s, tr("Alternative upload"));
    auto *status = plainLabel(dialog, tr("Reading server limits…"));
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *save = buttons->button(QDialogButtonBox::Save);
    save->setEnabled(false);
    save->setText(tr("Save on server"));
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    const auto id = connection->inspect(Remote::Query::Limits);
    if (id.isNull())
    {
        dialog->deleteLater();
        return;
    }
    QObject::connect(dialog, &QDialog::finished, connection, [connection, id] { connection->cancelInspection(id); });
    QObject::connect(connection, &Connection::inspected, dialog, [=, &feed](const QUuid &request, const Remote::Inspection &result)
    {
        if (request != id)
            return;
        if (!result.available)
        {
            status->setText(tr("Could not read editable limits. Reopen to try again."));
            return;
        }
        status->setText(tr("Only changed limits are sent. If another client edited one of them, reopen to review the new values."));
        const auto changes = [fields, baseline = result.limits]
        {
            Remote::LimitChanges patch {baseline, {}};
            for (auto it = baseline.cbegin(); it != baseline.cend(); ++it)
            {
                const int value = fields.value(it.key())->value() * 1024;
                if (value != it.value())
                    patch.changes.insert(it.key(), value);
            }
            return patch;
        };
        for (auto it = result.limits.cbegin(); it != result.limits.cend(); ++it)
        {
            auto *spin = fields.value(it.key());
            spin->setSpecialValueText({});
            spin->setMinimum(0);
            spin->setValue(it.value() / 1024);
            spin->setEnabled(true);
            QObject::connect(spin, &QSpinBox::valueChanged, save, [save, changes]
            {
                save->setEnabled(!changes().changes.isEmpty());
            });
        }
        QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [changes, &feed, dialog]
        {
            Remote::Command command {Action::SetPreferences};
            command.limits = changes();
            if (feed.submit(command))
                dialog->accept();
        });
    });
    dialog->open();
}
