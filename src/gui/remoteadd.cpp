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
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QShortcut>
#include <QSplitter>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include "base/bittorrent/torrentdescriptor.h"
#include "base/utils/misc.h"
#include "base/utils/string.h"
#include "remotebatch.h"
#include "remotetransferfeed.h"
#include "remoteupload.h"
#include "sessionpanel.h"
#include "torrenttagsdialog.h"
#include "uithememanager.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Action;

namespace
{
    enum ManagementMode
    {
        ServerDefault,
        Manual,
        Automatic
    };

    RemoteControls::AddPreview magnetPreview(const QString &text)
    {
        if (text.isEmpty() || (text.size() > 32768) || text.contains(u'\n') || text.contains(u'\r') || text.contains(QChar::Null))
            return {};

        // Accept a single magnet or bare info hash. Never fetch the clipboard as a URL.
        const auto parsed = BitTorrent::TorrentDescriptor::parse(text);
        if (!parsed || !parsed.value().source().startsWith(u"magnet:?"))
            return {};
        const auto &descriptor = parsed.value();
        return {descriptor.source(), descriptor.infoHash().toTorrentID().toString(), descriptor.name()};
    }

    TagSet selectedTags(const QLineEdit *field)
    {
        TagSet result;
        for (const auto &text : field->text().split(u',', Qt::SkipEmptyParts))
        {
            const Tag tag {text};
            if (tag.isValid())
                result.insert(tag);
        }
        return result;
    }

    QLineEdit *readOnlyField(QWidget *parent)
    {
        auto *field = new QLineEdit(parent);
        field->setReadOnly(true);
        field->setFrame(false);
        field->setStyleSheet(u"background: transparent;"_s);
        field->setMinimumWidth(0);
        field->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        return field;
    }
}

QDialog *RemoteControls::chooseBatch(SessionPanel *panel, const QStringList &sources)
{
    if (!panel || panel->profiles().isEmpty() || !Remote::isEnabled(Remote::Feature::Adds)
            || (sources.size() < 2) || (sources.size() > RemoteBatch::MAX_INPUTS))
        return nullptr;

    QList<AddPreview> inputs;
    for (const auto &source : sources)
    {
        const auto magnet = magnetPreview(source);
        if (!magnet.source.isEmpty())
        {
            inputs.append(magnet);
            continue;
        }
        // Preserve the original handling of HTTP downloads and other non-file sources.
        const QUrl url(source);
        if (url.isLocalFile() && (!url.authority().isEmpty() || url.hasQuery() || url.hasFragment()))
            return nullptr;
        const QString path = QDir::fromNativeSeparators(url.isLocalFile() ? url.toLocalFile() : source);
        if ((!url.scheme().isEmpty() && !url.isLocalFile() && !QDir::isAbsolutePath(path))
                || !path.endsWith(u".torrent", Qt::CaseInsensitive) || path.startsWith(u"//") || path.contains(QChar::Null))
            return nullptr;
        inputs.append(AddPreview {QFileInfo(path).absoluteFilePath(), {}, {}});
    }

    auto *dialog = new QDialog(panel->window());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(u"batchDestination"_s);
    dialog->setWindowTitle(tr("Add %1 torrents").arg(inputs.size()));
    auto *main = new QVBoxLayout(dialog);
    auto *bar = new QHBoxLayout;
    auto *destination = new QComboBox(dialog);
    destination->setObjectName(u"addDestination"_s);
    destination->setMinimumContentsLength(16);
    destination->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    destination->addItem(dialog->style()->standardIcon(QStyle::SP_ComputerIcon), tr("Local"), QUuid {});
    for (const auto &profile : panel->profiles())
        destination->addItem(UIThemeManager::instance()->getIcon(u"network-server"_s), profile.label, profile.id);
    auto *label = new QLabel(tr("Add &to"), dialog);
    label->setBuddy(destination);
    bar->addWidget(label);
    bar->addWidget(destination);
    auto *status = new QLabel(dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    bar->addWidget(status, 1);
    main->addLayout(bar);
    auto *list = new QListWidget(dialog);
    for (const auto &item : inputs)
        list->addItem(item.torrentId.isEmpty() ? QFileInfo(item.source).fileName() : item.torrentId);
    main->addWidget(list, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    main->addWidget(buttons);
    auto *next = buttons->button(QDialogButtonBox::Ok);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(dialog, &QDialog::finished, panel, [dialog, panel] { panel->cancelUploadSelection(dialog); });
    const auto refresh = [=]
    {
        if (buttons->isHidden())
            return;
        const auto id = destination->currentData().toUuid();
        if (id.isNull())
        {
            status->setText(tr("Review each torrent on this computer, or choose one server for the whole list."));
            next->setText(tr("Review locally"));
            next->setEnabled(true);
            return;
        }
        auto *feed = panel->uploadFeed(id);
        if (!feed)
        {
            status->setText(panel->connectionNotice());
            next->setText(tr("Connect"));
            next->setEnabled(!panel->connecting());
            return;
        }
        if (!feed->canSubmit(Action::UploadTorrent))
        {
            const bool supported = Remote::supportsCommand(Action::UploadTorrent,
                    feed->connection()->status().server.apiVersion, feed->statistics());
            const bool busy = feed->connection()->commandPending();
            next->setText(tr("Enable controls"));
            next->setEnabled(supported && !busy);
            status->setText(!supported ? tr("Remote adds are unavailable on this server.")
                    : (busy ? tr("Waiting for the previous command to finish…") : tr("Enable controls to review these torrents.")));
            return;
        }
        auto *form = addForm(dialog, *feed, destination->currentText(), true, {}, true, inputs);
        if (!form)
            return;
        list->hide();
        buttons->hide();
        main->addWidget(form, 1);
        status->setText(tr("The server will receive the selected torrent metadata and magnet links, including trackers."));
        QObject::connect(form, &QDialog::rejected, dialog, &QDialog::reject);
        QObject::connect(form->findChild<QDialogButtonBox *>(u"remoteAddButtons"_s), &QDialogButtonBox::accepted,
                destination, [destination] { destination->setEnabled(false); });
        dialog->resize(qMax(920, dialog->width()), qMax(590, dialog->height()));
        form->show();
    };
    QObject::connect(next, &QPushButton::clicked, panel, [=]
    {
        const auto id = destination->currentData().toUuid();
        if (id.isNull())
            dialog->accept();
        else
            panel->selectForUpload(dialog, id);
    });
    QObject::connect(destination, &QComboBox::currentIndexChanged, panel, [=]
    {
        panel->cancelUploadSelection(dialog);
        if (auto *form = dialog->findChild<QDialog *>(u"remoteAddTorrent"_s))
        {
            form->disconnect(dialog);
            form->reject();
            delete form;
        }
        list->show();
        buttons->show();
        const auto id = destination->currentData().toUuid();
        if (!id.isNull() && !panel->uploadFeed(id))
            panel->selectForUpload(dialog, id);
        refresh();
    });
    QObject::connect(panel, &SessionPanel::controlsChanged, dialog, refresh);
    refresh();
    dialog->resize(580, 340);
    return dialog;
}

bool RemoteControls::reviewInput(QWidget *parent, RemoteTransferFeed &feed, const QMimeData &data, const bool open)
{
    if (!feed.canSubmit(Action::AddMagnet))
        return false;

    // Prefer file-manager URLs to their plain-text fallback. Never fetch clipboard URLs.
    QList<AddPreview> inputs;
    QSet<QString> sources;
    const auto append = [&](const AddPreview &item)
    {
        if (item.source.isEmpty() || sources.contains(item.source))
            return false;
        sources.insert(item.source);
        inputs.append(item);
        return true;
    };
    if (data.hasUrls())
    {
        const auto urls = data.urls();
        if (urls.size() > RemoteBatch::MAX_INPUTS)
            return false;
        for (const auto &url : urls)
        {
            if (!url.isValid())
                return false;
            if (url.isLocalFile() && url.authority().isEmpty() && !url.hasFragment() && !url.hasQuery())
            {
                const auto path = QDir::fromNativeSeparators(url.toLocalFile());
                if (!QDir::isAbsolutePath(path) || path.startsWith(u"//") || path.contains(QChar::Null)
                        || !path.endsWith(u".torrent", Qt::CaseInsensitive) || !append({path, {}, {}}))
                    return false;
            }
            else if ((url.scheme() != u"magnet") || !append(magnetPreview(url.toString(QUrl::FullyEncoded))))
                return false;
        }
    }
    else if (data.hasText())
    {
        const auto text = data.text().trimmed();
        if ((text.size() > 32770 * RemoteBatch::MAX_INPUTS) || (text.count(u'\n') >= RemoteBatch::MAX_INPUTS))
            return false;
        for (const auto &line : text.split(u'\n'))
        {
            if (!append(magnetPreview(line.trimmed())))
                return false;
        }
    }
    if (inputs.isEmpty() || !feed.canSubmit(Action::UploadTorrent))
        return false;
    if (!open)
        return true;
    const auto server = feed.connection()->serverLabel();
    auto *dialog = (inputs.size() == 1)
            ? addForm(parent, feed, server, inputs.first().torrentId.isEmpty(), inputs.first(), false)
            : addForm(parent, feed, server, true, {}, false, inputs);
    if (!dialog)
        return false;
    dialog->open();
    return true;
}

void RemoteControls::add(QWidget *parent, RemoteTransferFeed &feed, const QString &server, const bool upload)
{
    if (!feed.canSubmit(upload ? Action::UploadTorrent : Action::AddMagnet))
        return;

    if (upload)
    {
        // Match Local's Open action. Show the review only after a file has been chosen.
        auto *picker = new QFileDialog(parent, tr("Select local torrent files"), {}, tr("Torrent files (*.torrent)"));
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setFileMode(QFileDialog::ExistingFiles);
        QObject::connect(&feed, &RemoteTransferFeed::retired, picker, &QDialog::reject);
        QObject::connect(feed.connection(), &Remote::Connection::controlsRevoked, picker, &QDialog::reject);
        QObject::connect(picker, &QFileDialog::accepted, &feed, [picker, parent, &feed, server]
        {
            const auto paths = picker->selectedFiles();
            if (paths.isEmpty())
                return;
            if (paths.size() > RemoteBatch::MAX_INPUTS)
            {
                QMessageBox::warning(parent, tr("Too many torrents"), tr("Choose up to %1 torrents at a time.").arg(RemoteBatch::MAX_INPUTS));
                return;
            }
            QList<AddPreview> inputs;
            for (const auto &path : paths)
                inputs.append(AddPreview {path, {}, {}});
            auto *dialog = (inputs.size() == 1) ? addForm(parent, feed, server, true, inputs.first(), false)
                                                : addForm(parent, feed, server, true, {}, false, inputs);
            if (dialog)
                dialog->open();
        });
        picker->open();
        return;
    }

    if (auto *dialog = addForm(parent, feed, server, false, {}, false))
        dialog->open();
}

QDialog *RemoteControls::addForm(QWidget *parent, RemoteTransferFeed &feed, const QString &server, const bool upload,
        const AddPreview &preview, const bool embedded, const QList<AddPreview> &inputs)
{
    if (inputs.size() > RemoteBatch::MAX_INPUTS)
        return nullptr;
    const auto action = upload ? Action::UploadTorrent : Action::AddMagnet;
    if (!feed.canSubmit(action))
        return nullptr;

    auto *dialog = new QDialog(parent);
    dialog->setObjectName(u"remoteAddTorrent"_s);
    if (embedded)
        dialog->setWindowFlags(Qt::Widget);
    else
        dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto title = inputs.isEmpty() ? (upload ? tr("Add torrent") : tr("Add magnet")) : tr("Add torrents");
    dialog->setWindowTitle(tr("%1 — %2").arg(title, server));
    QObject::connect(&feed, &RemoteTransferFeed::retired, dialog, &QDialog::reject);
    QObject::connect(feed.connection(), &Remote::Connection::controlsRevoked, dialog, &QDialog::reject);

    auto *main = new QVBoxLayout(dialog);
    if (embedded)
        main->setContentsMargins(0, 0, 0, 0);
    else
    {
        auto *target = new QLabel(dialog);
        target->setTextFormat(Qt::PlainText);
        target->setWordWrap(true);
        target->setText(tr("Add to %1").arg(server));
        main->addWidget(target);
    }

    // Keep the destination and confirmation visible even on short screens.
    auto *splitter = new QSplitter(Qt::Horizontal, dialog);
    splitter->setObjectName(u"remoteAddSplit"_s);
    splitter->setChildrenCollapsible(false);
    main->addWidget(splitter, 1);
    auto *scroll = new QScrollArea(splitter);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto *settings = new QWidget;
    auto *left = new QVBoxLayout(settings);
    left->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(settings);

    const bool editable = inputs.isEmpty() && preview.source.isEmpty();
    auto *source = editable ? new QLineEdit(settings) : readOnlyField(settings);
    source->setObjectName(u"remoteSource"_s);
    if (editable)
    {
        auto *link = new QGroupBox(tr("Magnet link or info hash"), settings);
        auto *row = new QVBoxLayout(link);
        source->setMaxLength(32769); // Reject oversized input rather than accepting a truncated link.
        source->setPlaceholderText(tr("Paste one magnet link or info hash"));
        source->setClearButtonEnabled(true);
        row->addWidget(source);
        left->addWidget(link);
    }
    else if (!inputs.isEmpty())
        source->hide();
    else
    {
        // Private tracker URLs never appear in a link preview.
        source->setText(upload ? preview.source : preview.torrentId);
        source->setCursorPosition(upload ? source->text().size() : 0);
    }

    auto *mode = new QComboBox(settings);
    mode->setObjectName(u"remoteManagementMode"_s);
    mode->addItems({tr("Server default"), tr("Manual"), tr("Automatic")});
    auto *management = new QFormLayout;
    management->addRow(tr("Torrent Management Mode:"), mode);
    left->addLayout(management);
    auto *location = new QGroupBox(tr("Save at"), settings);
    auto *folders = new QFormLayout(location);
    folders->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto *path = serverPath(dialog, folders, feed, false);
    path->setPlaceholderText(tr("Use the server's default folder"));
    auto *account = feed.connection();
    const auto recent = account->recentFolders();
    if (!recent.isEmpty())
    {
        auto *history = new QMenu(path);
        history->setObjectName(u"recentServerFolders"_s);
        auto *button = path->addAction(UIThemeManager::instance()->getIcon(u"go-down"_s), QLineEdit::TrailingPosition);
        button->setText(tr("Recent server folders"));
        button->setToolTip(button->text());
        for (const auto &folder : recent)
        {
            history->addAction(QString(folder).replace(u'&', u"&&"_s), path, [path, folder] { path->setText(folder); });
        }
        history->addSeparator();
        history->addAction(tr("Clear recent folders"), account, [account, button]
        {
            account->clearFolders();
            button->setVisible(false);
        });
        QObject::connect(button, &QAction::triggered, history, [path, history]
        {
            history->popup(path->mapToGlobal(path->rect().bottomLeft()));
        });
    }
    auto *remember = new QCheckBox(tr("Remember this folder after quitting"), location);
    remember->setObjectName(u"rememberServerFolder"_s);
    remember->setToolTip(tr("Save this path in this account's local settings. Otherwise it is forgotten when you quit."));
    remember->hide();
    folders->addRow(remember);
    const auto rememberPath = [path, mode, account, remember]
    {
        if (mode->currentIndex() == Manual)
            account->rememberFolder(path->text(), remember->isChecked());
    };
    QObject::connect(path, &QLineEdit::textChanged, remember, [remember](const QString &text)
    {
        remember->setChecked(false);
        remember->setVisible(Remote::ServerPath {text}.valid());
    });
    left->addWidget(location);
    auto *space = new QLabel(settings);
    space->setObjectName(u"serverFreeSpace"_s);
    space->setTextFormat(Qt::PlainText);
    space->setWordWrap(true);
    space->setToolTip(tr("Free space reported for the server's default download folder. Other folders may be on different disks."));
    left->addWidget(space);
    const auto updateSpace = [&feed, space]
    {
        const auto free = feed.statistics().freeSpace;
        space->setVisible(free && (*free >= 0));
        if (free && (*free >= 0))
            space->setText(tr("Free at server default: %1").arg(Utils::Misc::friendlyUnit(*free)));
    };
    QObject::connect(&feed, &RemoteTransferFeed::applied, space, updateSpace);
    updateSpace();
    QObject::connect(mode, &QComboBox::currentIndexChanged, dialog, [location, path](const int index)
    {
        location->setEnabled(index != Automatic);
        location->setVisible(index != Automatic);
        if (index == ServerDefault)
            path->clear();
    });
    QObject::connect(path, &QLineEdit::textChanged, mode, [mode](const QString &text)
    {
        if (mode->currentIndex() != Automatic)
            mode->setCurrentIndex(text.isEmpty() ? ServerDefault : Manual);
    });

    auto *options = new QGroupBox(tr("Torrent options"), settings);
    left->addWidget(options);
    auto *fields = new QFormLayout(options);
    fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto *name = new QLineEdit(options);
    name->setObjectName(u"remoteName"_s);
    name->setPlaceholderText(preview.name.isEmpty() ? tr("Use the original name") : preview.name.simplified());
    name->setMaxLength(255);
    if (inputs.isEmpty())
        fields->addRow(tr("Name:"), name);
    else
        name->hide();
    auto *category = new QComboBox(options);
    category->setObjectName(u"remoteCategory"_s);
    category->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    category->addItem(tr("Uncategorized"));
    auto categories = feed.serverCategories();
    categories.sort(Qt::CaseInsensitive);
    for (const auto &item : categories)
        category->addItem(item, item);
    fields->addRow(tr("Category:"), category);

    auto *tagRow = new QHBoxLayout;
    auto *tags = new QLineEdit(options);
    tags->setObjectName(u"remoteTags"_s);
    tags->setAccessibleName(tr("Tags"));
    tags->setToolTip(tr("Separate multiple tags with commas."));
    tags->setPlaceholderText(tr("Choose tags or type a list"));
    tagRow->addWidget(tags);
    auto *chooseTags = new QToolButton(options);
    chooseTags->setObjectName(u"remoteChooseTags"_s);
    chooseTags->setText(u"…"_s);
    chooseTags->setAccessibleName(tr("Choose tags"));
    chooseTags->setToolTip(tr("Choose tags from the server"));
    tagRow->addWidget(chooseTags);
    fields->addRow(tr("Tags:"), tagRow);
    QObject::connect(chooseTags, &QToolButton::clicked, dialog, [tags, dialog, &feed]
    {
        auto *picker = new TorrentTagsDialog(selectedTags(tags), feed.tags(), dialog);
        picker->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(dialog, &QDialog::finished, picker, &QDialog::reject);
        QObject::connect(picker, &QDialog::accepted, tags, [tags, picker]
        {
            tags->setText(Utils::String::joinIntoString(picker->tags(), u", "_s));
        });
        picker->open();
    });

    auto *checks = new QGridLayout;
    auto *start = new QCheckBox(tr("Start torrent"), options);
    start->setObjectName(u"remoteStartTorrent"_s);
    checks->addWidget(start, 0, 0);
    auto *top = new QCheckBox(tr("Add to top of queue"), options);
    top->setObjectName(u"remoteQueueTop"_s);
    const auto updateQueueOption = [top, &feed]
    {
        const auto queueing = feed.statistics().queueing;
        top->setEnabled(queueing.value_or(false));
        top->setText(queueing.value_or(false) ? tr("Add to top of queue")
                : (queueing ? tr("Server queueing is off") : tr("Server queueing unavailable")));
        if (!top->isEnabled())
        {
            top->setChecked(false);
            top->setProperty("explicitChoice", false);
        }
    };
    QObject::connect(&feed, &RemoteTransferFeed::applied, top, updateQueueOption);
    updateQueueOption();
    QObject::connect(top, &QCheckBox::clicked, top, [top] { top->setProperty("explicitChoice", true); });
    checks->addWidget(top, 0, 1);
    auto *sequential = new QCheckBox(tr("Download in sequential order"), options);
    auto *firstLast = new QCheckBox(tr("Download first and last pieces first"), options);
    checks->addWidget(sequential, 1, 0, 1, 2);
    checks->addWidget(firstLast, 2, 0, 1, 2);
    fields->addRow(checks);
    auto *layout = new QComboBox(options);
    layout->addItem(tr("Server default"));
    layout->addItem(tr("Original"), u"Original"_s);
    layout->addItem(tr("Create subfolder"), u"Subfolder"_s);
    layout->addItem(tr("Do not create subfolder"), u"NoSubfolder"_s);
    layout->setObjectName(u"remoteLayout"_s);
    fields->addRow(tr("Content layout:"), layout);

    auto *destination = readOnlyField(dialog);
    destination->setObjectName(u"remoteAddFolderSummary"_s);
    destination->setAccessibleName(tr("Server folder"));
    auto *review = new QFormLayout;
    review->addRow(tr("Server folder:"), destination);
    main->addLayout(review);

    // Empty values inherit the live server configuration. Hints never turn
    // into explicit save paths or overwrite changes made during the read.
    const auto updateFolderHint = [path, mode, category, destination, &feed]
    {
        const QString base = path->property("defaultFolder").toString();
        QString hint = base;
        if (mode->currentIndex() == Manual)
            hint = tr("Choose a folder on the server");
        else if (const auto key = category->currentData().toString(); !key.isEmpty())
        {
            const auto folder = feed.categoryOptions().value(key).savePath.value_or(QString());
            if (!folder.isEmpty())
                hint = tr("Category folder: %1").arg(folder);
        }
        path->setPlaceholderText(hint.isEmpty() ? tr("Use the server's default folder") : hint);
        path->setToolTip(base.isEmpty() ? QString() : tr("<qt>Server default: %1</qt>").arg(base.toHtmlEscaped()));

        QString folder;
        if (mode->currentIndex() == Manual)
            folder = path->text().isEmpty() ? tr("Choose a folder on the server") : path->text();
        else if (mode->currentIndex() == Automatic)
            folder = tr("Chosen by the server using automatic management");
        else if (!category->currentData().toString().isEmpty())
            folder = tr("Chosen by the server using the category and its defaults");
        else if (path->property("defaultAutomatic").toBool())
            folder = tr("Chosen by the server using automatic management");
        else if (base.isEmpty())
            folder = tr("Use the server's default folder");
        else
            folder = tr("Default: %1").arg(base);

        if (destination->text() != folder)
        {
            destination->setText(folder);
            destination->setCursorPosition(0);
            destination->setToolTip(tr("<qt>%1</qt>").arg(folder.toHtmlEscaped()));
        }
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, path, updateFolderHint);
    QObject::connect(category, &QComboBox::currentIndexChanged, path, updateFolderHint);
    QObject::connect(path, &QLineEdit::textChanged, path, updateFolderHint);
    QObject::connect(&feed, &RemoteTransferFeed::applied, destination, updateFolderHint);
    updateFolderHint();
    QObject::connect(&feed, &RemoteTransferFeed::addDefaultsReady, dialog,
            [mode, layout, top, path, updateFolderHint](const Remote::Inspection &defaults)
    {
        if (const auto it = defaults.limits.constFind(u"auto_tmm_enabled"_s); it != defaults.limits.cend())
        {
            mode->setItemText(ServerDefault, *it ? tr("Default (Automatic)") : tr("Default (Manual)"));
            path->setProperty("defaultAutomatic", (*it != 0));
        }
        if (const int index = layout->findData(defaults.contentLayout); index > 0)
            layout->setItemText(0, tr("Default (%1)").arg(layout->itemText(index)));
        if (top->isEnabled() && !top->property("explicitChoice").toBool())
            top->setChecked(defaults.limits.value(u"add_to_top_of_queue"_s));
        path->setProperty("defaultFolder", defaults.savePath);
        updateFolderHint();
    });
    feed.requestAddDefaults();

    RemoteUpload *files = nullptr;
    RemoteBatch *batch = nullptr;
    if (!inputs.isEmpty())
    {
        batch = new RemoteBatch(feed, inputs, splitter);
        QObject::connect(dialog, &QDialog::finished, batch, &RemoteBatch::cancel);
        splitter->setSizes({400, 500});
    }
    else if (!editable)
    {
        auto *information = new QGroupBox(tr("Torrent information"), settings);
        auto *info = new QFormLayout(information);
        info->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        info->addRow(upload ? tr("Torrent file:") : tr("Torrent ID:"), source);
        left->addWidget(information);
        if (upload)
        {
            files = new RemoteUpload(feed.connection()->status().server.apiVersion, preview.torrentId, splitter);
            auto *hashV1 = readOnlyField(information);
            auto *hashV2 = readOnlyField(information);
            info->addRow(tr("Info hash v1:"), hashV1);
            info->addRow(tr("Info hash v2:"), hashV2);
            QObject::connect(files, &RemoteUpload::changed, dialog, [files, hashV1, hashV2, name]
            {
                const auto &metadata = files->metadata();
                if (metadata.id().isEmpty())
                    return;
                name->setPlaceholderText(metadata.name.simplified());
                hashV1->setText(metadata.v1.isEmpty() ? tr("N/A") : metadata.v1);
                hashV2->setText(metadata.v2.isEmpty() ? tr("N/A") : metadata.v2);
                hashV1->setCursorPosition(0);
                hashV2->setCursorPosition(0);
            });
            if (!embedded)
            {
                auto *find = new QShortcut(QKeySequence::Find, dialog);
                QObject::connect(find, &QShortcut::activated, files, &RemoteUpload::focusFilter);
            }
            files->load(preview.source);
            splitter->setSizes({400, 500});
        }
    }
    if (!embedded && !upload)
    {
        auto *hint = new QLabel(tr("The server will receive the magnet link, including its trackers."), settings);
        hint->setWordWrap(true);
        left->addWidget(hint);
    }
    left->addStretch();
    auto *footer = new QHBoxLayout;
    auto *notice = new QLabel(dialog);
    notice->setObjectName(u"remoteAddStatus"_s);
    notice->setTextFormat(Qt::PlainText);
    notice->setWordWrap(true);
    footer->addWidget(notice, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->setObjectName(u"remoteAddButtons"_s);
    footer->addWidget(buttons);
    main->addLayout(footer);
    auto *send = buttons->button(QDialogButtonBox::Ok);
    send->setText(batch ? tr("Add selected") : tr("Add to server"));

    const auto validate = [=]
    {
        if (batch && batch->started())
            return;
        const bool selective = files && files->selective();
        if (selective)
            start->setChecked(false);
        start->setEnabled(!selective);
        const bool manual = (mode->currentIndex() == Manual);
        const auto link = editable ? magnetPreview(source->text().trimmed()) : preview;
        if (editable)
            name->setPlaceholderText(link.name.isEmpty() ? tr("Use the original name") : link.name.simplified());

        QString error;
        if (editable && link.source.isEmpty())
            error = tr("Enter a valid magnet link or info hash.");
        else if (manual && !Remote::ServerPath {path->text()}.valid())
            error = tr("Choose a server folder for manual management.");
        else if (selectedTags(tags).size() > 100)
            error = tr("Choose at most 100 tags.");
        send->setEnabled(error.isEmpty() && (!files || files->ready()) && (!batch || batch->ready()));
        if (!error.isEmpty())
            notice->setText(error);
        else if (batch)
            notice->setText(start->isChecked() ? tr("The server will start the selected torrents.")
                                               : tr("The selected torrents will stay stopped."));
        else if (selective)
            notice->setText(tr("The torrent will stay stopped so you can verify your file choices."));
        else if (start->isChecked())
            notice->setText(tr("The server will start this torrent."));
        else
            notice->setText(tr("The torrent will stay stopped until you start it."));
    };
    if (batch)
    {
        QObject::connect(batch, &RemoteBatch::changed, dialog, validate);
        QObject::connect(batch, &RemoteBatch::finished, dialog, [buttons, notice]
        {
            buttons->button(QDialogButtonBox::Cancel)->setText(tr("Close"));
            notice->clear();
        });
    }
    if (files)
        QObject::connect(files, &RemoteUpload::changed, dialog, validate);
    QObject::connect(source, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(tags, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(path, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(mode, &QComboBox::currentIndexChanged, dialog, validate);
    QObject::connect(start, &QCheckBox::toggled, dialog, validate);
    validate();

    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=, &feed]
    {
        if (!send->isEnabled())
            return;
        const auto input = editable ? magnetPreview(source->text().trimmed()) : preview;
        Remote::Command command {action};
        command.text = input.source;
        command.stopped = !start->isChecked();
        if (mode->currentIndex() == Manual)
            command.serverPath = path->text();
        auto &add = command.add;
        if (files)
        {
            if (!files->ready())
                return;
            files->apply(add);
        }
        else
            add.previewId = input.torrentId;
        add.name = name->text().trimmed();
        add.category = category->currentData().toString();
        for (const auto &tag : selectedTags(tags))
            add.tags.append(tag.toString());
        add.layout = layout->currentData().toString();
        add.automatic = (mode->currentIndex() == Automatic);
        add.sequential = sequential->isChecked();
        add.firstLast = firstLast->isChecked();
        if (top->isEnabled() && top->property("explicitChoice").toBool())
            add.top = top->isChecked();
        if (batch)
        {
            if (!batch->ready())
                return;
            settings->setEnabled(false);
            send->setEnabled(false);
            send->hide();
            buttons->button(QDialogButtonBox::Cancel)->setText(tr("Stop remaining"));
            notice->setText(tr("Closing stops the remaining adds. The current request may still complete."));
            if (batch->start(command))
                rememberPath();
            return;
        }
        if (feed.submit(command))
        {
            rememberPath();
            dialog->accept();
        }
        else
            QMessageBox::warning(dialog, tr("Not sent"), tr("Check the server connection and enable controls."));
    });
    if (!embedded)
    {
        const int unit = dialog->fontMetrics().lineSpacing();
        dialog->resize(upload ? qMax(920, 60 * unit) : qMax(500, 33 * unit), qMax(560, 37 * unit));
        if (editable)
            source->setFocus();
    }
    return dialog;
}
