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
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

#include "base/bittorrent/torrentdescriptor.h"
#include "base/utils/string.h"
#include "remotetransferfeed.h"
#include "remoteupload.h"
#include "torrenttagsdialog.h"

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

bool RemoteControls::reviewInput(QWidget *parent, RemoteTransferFeed &feed, const QMimeData &data, const bool open)
{
    if (!feed.canSubmit(Action::AddMagnet))
        return false;

    // File managers supply URLs, often with a second plain-text representation.
    // Accept one local file URL only. Never open a clipboard path or a network URL.
    AddPreview preview;
    bool upload = false;
    if (data.hasUrls())
    {
        const auto urls = data.urls();
        if ((urls.size() != 1) || !urls.first().isValid())
            return false;
        const auto &url = urls.first();
        if (url.isLocalFile() && url.authority().isEmpty() && !url.hasFragment() && !url.hasQuery())
        {
            preview.source = QDir::fromNativeSeparators(url.toLocalFile());
            if (!QDir::isAbsolutePath(preview.source) || preview.source.startsWith(u"//") || preview.source.contains(QChar::Null)
                    || !preview.source.endsWith(u".torrent", Qt::CaseInsensitive))
                return false;
            upload = true;
        }
        else if (url.scheme() == u"magnet")
            preview = magnetPreview(url.toString(QUrl::FullyEncoded));
    }
    else if (data.hasText())
        preview = magnetPreview(data.text().trimmed());

    if (preview.source.isEmpty() || !feed.canSubmit(upload ? Action::UploadTorrent : Action::AddMagnet))
        return false;
    if (!open)
        return true;
    auto *dialog = addForm(parent, feed, feed.connection()->serverLabel(), upload, preview, false);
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
        auto *picker = new QFileDialog(parent, tr("Select a local torrent file"), {}, tr("Torrent files (*.torrent)"));
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setFileMode(QFileDialog::ExistingFile);
        QObject::connect(&feed, &RemoteTransferFeed::retired, picker, &QDialog::reject);
        QObject::connect(feed.connection(), &Remote::Connection::controlsRevoked, picker, &QDialog::reject);
        QObject::connect(picker, &QFileDialog::accepted, &feed, [picker, parent, &feed, server]
        {
            const auto paths = picker->selectedFiles();
            if (paths.size() != 1)
                return;
            if (auto *dialog = addForm(parent, feed, server, true, {paths.first(), {}, {}}, false))
                dialog->open();
        });
        picker->open();
        return;
    }

    if (auto *dialog = addForm(parent, feed, server, false, {}, false))
        dialog->open();
}

QDialog *RemoteControls::addForm(QWidget *parent, RemoteTransferFeed &feed, const QString &server, const bool upload,
        const AddPreview &preview, const bool embedded)
{
    const auto action = upload ? Action::UploadTorrent : Action::AddMagnet;
    if (!feed.canSubmit(action))
        return nullptr;

    auto *dialog = new QDialog(parent);
    dialog->setObjectName(u"remoteAddTorrent"_s);
    if (embedded)
        dialog->setWindowFlags(Qt::Widget);
    else
        dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("%1 — %2").arg(upload ? tr("Add torrent") : tr("Add magnet"), server));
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

    const bool editable = preview.source.isEmpty();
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
    left->addWidget(location);
    QObject::connect(mode, &QComboBox::currentIndexChanged, dialog, [location, path](const int index)
    {
        location->setEnabled(index != Automatic);
        location->setVisible(index != Automatic);
        if (index == ServerDefault)
            path->clear();
        path->setPlaceholderText(index == Manual ? tr("Choose a folder on the server") : tr("Use the server's default folder"));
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
    fields->addRow(tr("Name:"), name);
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
    top->setVisible(feed.statistics().queueing.value_or(false));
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
    fields->addRow(tr("Content layout:"), layout);

    RemoteUpload *files = nullptr;
    if (!editable)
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
    send->setText(tr("Add to server"));

    const auto validate = [=]
    {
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
        send->setEnabled(error.isEmpty() && (!files || files->ready()));
        if (!error.isEmpty())
            notice->setText(error);
        else if (selective)
            notice->setText(tr("The torrent will stay stopped so you can verify your file choices."));
        else if (start->isChecked())
            notice->setText(tr("The server will start this torrent."));
        else
            notice->setText(tr("The torrent will stay stopped until you start it."));
    };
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
        add.top = top->isChecked();
        if (feed.submit(command))
            dialog->accept();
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
