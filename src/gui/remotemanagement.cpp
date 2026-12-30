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
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>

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
            || ((action == Action::Rename) && (targets.size() != 1))
            || !Remote::needsReview(action) || Remote::isTransferOption(action) || (action == Action::DeleteFiles))
        return;

    const auto frozen = feed.review(targets);
    if (frozen.isEmpty())
        return;

    const auto server = feed.connection()->serverLabel();
    auto *dialog = managementDialog(&list, feed, actionName(action));
    dialog->setObjectName(u"remoteReview"_s);
    auto *form = new QFormLayout(dialog);
    form->addRow(plainLabel(dialog, tr("Server — %1").arg(server)));
    QLineEdit *name = nullptr;
    if (action == Action::Rename)
    {
        name = new QLineEdit(frozen.first().review->name, dialog);
        name->setObjectName(u"remoteRename"_s);
        name->selectAll();
        form->addRow(tr("Display name"), name);
        form->addRow(plainLabel(dialog, tr("Files and folders on the server keep their names.")));
    }
    else
    {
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
    }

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
    else if (!name)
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
    if (name)
    {
        send->setDefault(true);
        send->setEnabled(false);
        QObject::connect(name, &QLineEdit::textChanged, send, [send, original = name->text()](const QString &text)
        {
            send->setEnabled(Remote::validName(text) && (text != original));
        });
    }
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
        if (name)
            command.text = name->text();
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

void RemoteControls::labelMenu(QWidget *parent, RemoteTransferFeed &feed, const bool tag, const QString &name)
{
    auto *menu = new QMenu(parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    const auto create = tag ? Action::CreateTag : Action::CreateCategory;
    if (!feed.canSubmit(create))
        menu->addAction(tr("Server management requires an active connection and controls"))->setEnabled(false);
    else
    {
        const auto add = [=, &feed](const Action action)
        {
            auto *item = menu->addAction(actionName(action) + u'…', &feed, [=, &feed]
            {
                editLabel(parent, feed, action, name);
            });
            if ((action != create) && !feed.unusedLabel(name, tag))
            {
                item->setEnabled(false);
                item->setToolTip(tag ? tr("Remove this tag from all torrents first.")
                        : tr("Only empty categories without subcategories can be changed."));
            }
        };
        add(create);
        if (!name.isEmpty())
        {
            if (!tag)
                add(Action::EditCategory);
            add(tag ? Action::DeleteTag : Action::DeleteCategory);
        }
    }
    menu->popup(QCursor::pos());
}

void RemoteControls::editLabel(QWidget *parent, RemoteTransferFeed &feed, const Action action, const QString &selected)
{
    const bool tag = (action == Action::CreateTag) || (action == Action::DeleteTag);
    const bool create = (action == Action::CreateCategory) || (action == Action::CreateTag);
    const bool remove = (action == Action::DeleteTag) || (action == Action::DeleteCategory);
    if (!feed.canSubmit(action) || (!create && !feed.unusedLabel(selected, tag)))
        return;

    auto *dialog = managementDialog(parent, feed, actionName(action));
    dialog->setObjectName(u"remoteLabel"_s);
    auto *form = new QFormLayout(dialog);
    form->addRow(plainLabel(dialog, tr("Server — %1").arg(feed.connection()->serverLabel())));
    auto *name = new QLineEdit(dialog);
    name->setObjectName(u"labelName"_s);
    name->setReadOnly(!create);
    if (!create)
        name->setText(selected);
    else
        name->setPlaceholderText(tag ? tr("One tag, without commas") : tr("Examples include Music and Music/Live"));
    form->addRow(tag ? tr("Tag") : tr("Category"), name);
    Remote::Command command {action};
    command.reviewed = true;
    if (!tag && !create)
        command.categoryBefore = feed.categoryOptions().value(selected);
    QLineEdit *path = nullptr;
    if (!tag && !remove)
    {
        path = serverPath(dialog, form, feed);
        path->setPlaceholderText(tr("Leave empty to use the server default"));
        if (!create)
            path->setText(command.categoryBefore->savePath.value_or(QString()));
    }
    if (remove)
        form->addRow(plainLabel(dialog, tag ? tr("Delete this unused tag from the server?")
                                            : tr("Delete this empty category from the server?")));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *send = buttons->button(QDialogButtonBox::Ok);
    send->setText(actionName(action));
    buttons->button(remove ? QDialogButtonBox::Cancel : QDialogButtonBox::Ok)->setDefault(true);
    const auto validate = [=, &feed]
    {
        const QString text = name->text();
        bool valid = Remote::validLabel(text, tag) && feed.canSubmit(action);
        if (create)
            valid = valid && !(tag ? feed.tags().contains(Tag(text)) : feed.categoryOptions().contains(text));
        else
            valid = valid && feed.unusedLabel(text, tag) && (tag || (feed.categoryOptions().value(text) == command.categoryBefore));
        if (path)
        {
            const ServerPath folder {path->text()};
            valid = valid && (folder.text.isEmpty() || folder.valid())
                    && (create || (command.categoryBefore->savePath
                            && (folder.comparable() != ServerPath {*command.categoryBefore->savePath}.comparable())));
        }
        send->setEnabled(valid);
    };
    QObject::connect(name, &QLineEdit::textChanged, dialog, validate);
    if (path)
        QObject::connect(path, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(&feed, &RemoteTransferFeed::applied, dialog, validate);
    validate();
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=, &feed]() mutable
    {
        validate();
        if (!send->isEnabled())
            return;
        command.text = name->text();
        if (path)
            command.serverPath = path->text();
        if (feed.submit(command))
            dialog->accept();
        else
            dialog->reject();
    });
    dialog->open();
}

QString RemoteControls::rateSummary(const QMap<QString, int> &rates)
{
    if (rates.isEmpty())
        return tr("Unavailable");
    const int first = std::max(0, rates.first());
    if (std::ranges::any_of(rates, [first](const int rate) { return std::max(0, rate) != first; }))
        return tr("Mixed");
    if (first == 0)
        return tr("Unlimited");
    return (first % 1024) ? tr("%1 B/s").arg(first) : tr("%1 KiB/s").arg(first / 1024);
}

void RemoteControls::rateLimit(TransferListWidget &list, RemoteTransferFeed &feed,
        const QList<TransferTarget> &targets, const Action action)
{
    const auto rates = feed.rates(action, targets);
    if (rates.isEmpty() || (targets != list.selectedTargets()))
        return;
    auto *dialog = managementDialog(&list, feed, actionName(action));
    dialog->setObjectName(u"remoteRateLimit"_s);
    auto *form = new QFormLayout(dialog);
    form->addRow(plainLabel(dialog, feed.connection()->serverLabel()));
    form->addRow(plainLabel(dialog, tr("Selected torrents — %1   ·   Current limit — %2").arg(rates.size()).arg(rateSummary(rates))));
    auto *value = new QSpinBox(dialog);
    value->setObjectName(u"torrentRate"_s);
    value->setRange(-1, 2097151);
    value->setSuffix(tr(" KiB/s"));
    value->setSpecialValueText(tr("Choose a limit"));
    const int first = std::max(0, rates.first());
    const bool same = std::ranges::all_of(rates, [first](const int rate) { return std::max(0, rate) == first; });
    const int initial = (same && !(first % 1024)) ? (first / 1024) : -1;
    value->setValue(initial);
    auto *line = new QHBoxLayout;
    line->addWidget(value, 1);
    auto *clear = new QPushButton(tr("Unlimited"), dialog);
    clear->setAutoDefault(false);
    line->addWidget(clear);
    QObject::connect(clear, &QPushButton::clicked, value, [value] { value->setValue(0); });
    form->addRow(tr("Limit per torrent"), line);
    form->addRow(plainLabel(dialog, tr("The same limit applies to each selected torrent. Use 0 for unlimited.")));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *apply = buttons->button(QDialogButtonBox::Ok);
    apply->setText(tr("Apply limit"));
    apply->setEnabled(false);
    QObject::connect(value, &QSpinBox::valueChanged, dialog, [apply, initial](const int rate)
    {
        apply->setEnabled((rate >= 0) && (rate != initial));
    });
    QObject::connect(list.selectionModel(), &QItemSelectionModel::selectionChanged, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=, &feed, &list]
    {
        if ((list.selectedTargets() != targets) || !feed.canSubmit(action))
            return dialog->reject();
        Remote::Command command {action, {}, value->value() * 1024};
        command.previousRates = rates;
        if (feed.submit(command, targets))
            dialog->accept();
    });
    dialog->open();
    value->selectAll();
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
    auto *tabs = new QTabWidget(dialog);
    tabs->setObjectName(u"serverLimitTabs"_s);
    form->addRow(tabs);
    const auto tab = [tabs](const QString &title, const QString &hint)
    {
        auto *page = new QWidget(tabs);
        tabs->addTab(page, title);
        auto *layout = new QFormLayout(page);
        layout->addRow(plainLabel(page, hint));
        return layout;
    };
    auto *speed = tab(tr("Speed"), tr("These limits apply to the entire server. Use 0 for unlimited."));
    auto *queue = tab(tr("Queueing"), tr("Changing the queue can start or stop transfers on this server."));
    using Remote::LimitUnit;
    QMap<QString, QWidget *> fields;
    const auto add = [&](QFormLayout *layout, const QString &key, const QString &label)
    {
        const auto field = std::ranges::find(Remote::limitFields(), key, &Remote::LimitField::key);
        Q_ASSERT(field != Remote::limitFields().cend());
        QWidget *widget = nullptr;
        if (field->unit == LimitUnit::Toggle)
        {
            auto *toggle = new QCheckBox(label, dialog);
            toggle->setCheckState(Qt::PartiallyChecked);
            layout->addRow(toggle);
            widget = toggle;
        }
        else
        {
            auto *spin = new QSpinBox(dialog);
            spin->setRange(field->minimum - 1, field->maximum / ((field->unit == LimitUnit::Bytes) ? 1024 : 1));
            spin->setSpecialValueText(tr("Unavailable"));
            spin->setValue(spin->minimum());
            if ((field->unit == LimitUnit::Bytes) || (field->unit == LimitUnit::KiB))
                spin->setSuffix(tr(" KiB/s"));
            else if (field->unit == LimitUnit::Seconds)
                spin->setSuffix(tr(" s"));
            layout->addRow(label, spin);
            widget = spin;
        }
        widget->setObjectName(key);
        widget->setEnabled(false);
        fields.insert(key, widget);
    };
    add(speed, u"dl_limit"_s, tr("Download"));
    add(speed, u"up_limit"_s, tr("Upload"));
    add(speed, u"alt_dl_limit"_s, tr("Alternative download"));
    add(speed, u"alt_up_limit"_s, tr("Alternative upload"));
    add(speed, u"limit_utp_rate"_s, tr("Apply limits to µTP connections"));
    add(speed, u"limit_tcp_overhead"_s, tr("Include transport overhead in limits"));
    add(speed, u"limit_lan_peers"_s, tr("Apply limits to peers on the server’s LAN"));
    add(queue, u"queueing_enabled"_s, tr("Enable torrent queueing"));
    add(queue, u"max_active_downloads"_s, tr("Maximum active downloads"));
    add(queue, u"max_active_uploads"_s, tr("Maximum active uploads"));
    add(queue, u"max_active_torrents"_s, tr("Maximum active torrents"));
    add(queue, u"dont_count_slow_torrents"_s, tr("Exclude slow torrents from queue limits"));
    add(queue, u"slow_torrent_dl_rate_threshold"_s, tr("Slow download threshold"));
    add(queue, u"slow_torrent_ul_rate_threshold"_s, tr("Slow upload threshold"));
    add(queue, u"slow_torrent_inactive_timer"_s, tr("Inactivity timer"));
    auto *status = plainLabel(dialog, tr("Reading server settings…"));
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
            status->setText(tr("Could not read editable settings. Reopen to try again."));
            return;
        }
        const auto changes = [fields, baseline = result.limits]
        {
            Remote::LimitChanges patch {baseline, {}};
            for (const auto &field : Remote::limitFields())
            {
                const auto key = field.key.toString();
                if (!baseline.contains(key))
                    continue;
                auto *widget = fields.value(key);
                const int value = (field.unit == LimitUnit::Toggle) ? static_cast<QCheckBox *>(widget)->isChecked()
                        : static_cast<QSpinBox *>(widget)->value() * ((field.unit == LimitUnit::Bytes) ? 1024 : 1);
                if (value != baseline.value(key))
                    patch.changes.insert(key, value);
            }
            return patch;
        };
        const auto update = [save, status, changes]
        {
            const auto count = changes().changes.size();
            save->setEnabled(count > 0);
            status->setText(count ? tr("Changed settings to save on this server — %1").arg(count)
                                  : tr("Only changed settings are sent. Unavailable settings are disabled."));
        };
        for (const auto &field : Remote::limitFields())
        {
            const auto key = field.key.toString();
            const auto it = result.limits.constFind(key);
            if (it == result.limits.cend())
                continue;
            auto *widget = fields.value(key);
            if (field.unit == LimitUnit::Toggle)
            {
                auto *toggle = static_cast<QCheckBox *>(widget);
                toggle->setCheckState(it.value() ? Qt::Checked : Qt::Unchecked);
                toggle->setTristate(false);
                QObject::connect(toggle, &QCheckBox::toggled, save, update);
            }
            else
            {
                auto *spin = static_cast<QSpinBox *>(widget);
                spin->setSpecialValueText((field.unit == LimitUnit::Count) ? tr("Unlimited") : QString());
                spin->setMinimum(field.minimum);
                spin->setValue(it.value() / ((field.unit == LimitUnit::Bytes) ? 1024 : 1));
                QObject::connect(spin, &QSpinBox::valueChanged, save, update);
            }
            widget->setEnabled(true);
        }
        update();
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
