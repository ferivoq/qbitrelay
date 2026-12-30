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

#include "sessionpanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "base/path.h"
#include "base/profile.h"
#include "base/utils/misc.h"
#include "desktop/connection.h"
#include "lineedit.h"
#include "remotecontrols.h"
#include "remotedetails.h"
#include "remotetransferfeed.h"
#include "transferlistfilterswidget.h"
#include "transferlistwidget.h"
#include "uithememanager.h"

using namespace Qt::Literals::StringLiterals;
using namespace Remote;

namespace
{
    QLabel *plainLabel(QWidget *parent)
    {
        auto *label = new QLabel(parent);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        return label;
    }

    void setFormMessage(QLabel *label, const QString &text)
    {
        // QFormLayout can otherwise give a wrapped label only one line after a text change.
        label->setMinimumSize(400, 0);
        label->setText(text);
        label->setMinimumHeight(label->heightForWidth(label->minimumWidth()));
    }

    QString httpWarning()
    {
        return SessionPanel::tr("HTTP sends passwords and transfer data without encryption. Use HTTPS when possible.");
    }

    QComboBox *storageChoices(QWidget *parent)
    {
        auto *choice = new QComboBox(parent);
        choice->setObjectName(u"passwordStorage"_s);
        choice->addItem(SessionPanel::tr("Ask every time"));
        choice->addItem(SessionPanel::tr("Remember until I quit"));
        if (DesktopSecrets::supportsKeychain())
            choice->addItem(SessionPanel::tr("Save in system keychain"));
        return choice;
    }

    QString failureText(const Failure reason)
    {
        switch (reason)
        {
        case Failure::Disabled: return SessionPanel::tr("Remote sessions are disabled for this launch.");
        case Failure::InvalidCredentials: return SessionPanel::tr("Login failed. Check the username and password.");
        case Failure::Certificate: return SessionPanel::tr("Certificate verification failed.");
        case Failure::Redirect: return SessionPanel::tr("Redirect refused. Check the server URL.");
        case Failure::UnsupportedVersion: return SessionPanel::tr("Unsupported Web API version.");
        case Failure::AccessDenied: return SessionPanel::tr("Access denied.");
        case Failure::RateLimited: return SessionPanel::tr("Too many requests. Try again later.");
        case Failure::UnexpectedResponse: return SessionPanel::tr("Unexpected response from the server.");
        case Failure::ResponseTooLarge: return SessionPanel::tr("The response exceeds the size limit.");
        default: return SessionPanel::tr("Could not connect. Check the address and network.");
        }
    }
}

// One page per full snapshot. Build its feed before constructing any of the views.
class RemotePage final : public QWidget
{
    Q_OBJECT

public:
    RemotePage(IGUIApplication *app, Connection &connection, QWidget *parent)
        : QWidget(parent)
        , m_app {app}
        , m_connection {connection}
    {
        hide();
        connect(&m_feed, &RemoteTransferFeed::applied, this, [this]
        {
            m_connection.acknowledge(m_token, true);
            if (m_online)
                m_feed.bind(&m_connection, m_token);
            m_lastUpdate = QDateTime::currentDateTime();
            if (!m_list)
                build();
            updateStats();
            emit refreshed();
        });
    }

    void apply(const SyncToken &token, const MainDataUpdate &update)
    {
        m_token = token;
        m_feed.apply(update);
    }

    void setOnline(const bool online)
    {
        m_online = online;
        m_feed.bind(online ? &m_connection : nullptr, m_token);
        setEnabled(online);
        m_details->setOnline(online);
    }

    RemoteTransferFeed &feed() { return m_feed; }
    TransferListWidget *list() const { return m_list; }
    QString lastUpdate() const { return m_lastUpdate.time().toString(Qt::ISODate); }

signals:
    void refreshed();

private:
    void build()
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(&m_splitter, 1);
        auto *right = new QWidget;
        auto *column = new QVBoxLayout(right);
        column->setContentsMargins(0, 0, 0, 0);
        auto *search = new LineEdit(right);
        search->setObjectName(u"remoteFilter"_s);
        search->setAccessibleName(tr("Filter server torrents"));
        search->setPlaceholderText(tr("Filter torrents (%1)").arg(QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText)));
        auto *field = new QComboBox(right);
        field->setObjectName(u"remoteFilterColumn"_s);
        field->setAccessibleName(tr("Filter by"));
        auto *filterBar = new QHBoxLayout;
        filterBar->addWidget(search, 1);
        filterBar->addWidget(new QLabel(tr("Filter by"), right));
        filterBar->addWidget(field);
        m_count = new QLabel(right);
        m_count->setObjectName(u"remoteResultCount"_s);
        m_count->setTextFormat(Qt::PlainText);
        filterBar->addWidget(m_count);
        column->addLayout(filterBar);
        auto *vertical = new QSplitter(Qt::Vertical, right);
        column->addWidget(vertical, 1);
        m_list = new TransferListWidget(m_app, vertical, m_feed);
        using Model = TransferListModel;
        for (const auto type : {Model::TR_NAME, Model::TR_CATEGORY, Model::TR_TAGS, Model::TR_SAVE_PATH,
                Model::TR_DOWNLOAD_PATH, Model::TR_TRACKER, Model::TR_INFOHASH_V1, Model::TR_INFOHASH_V2})
        {
            const auto title = m_list->model()->headerData(type, Qt::Horizontal, Qt::DisplayRole).toString();
            field->addItem(title, type);
        }
        const auto applyFilter = [this, search, field]
        {
            m_list->applyFilter(search->text(), field->currentData().value<Model::Column>());
        };
        connect(field, &QComboBox::currentIndexChanged, this, applyFilter);
        connect(search, &LineEdit::textUpdated, this, applyFilter);
        connect(search, &QLineEdit::returnPressed, this, [this, applyFilter]
        {
            applyFilter();
            if (m_list->model()->rowCount() == 0)
                return;
            m_list->setCurrentIndex(m_list->model()->index(0, Model::TR_NAME));
            m_list->setFocus(Qt::ShortcutFocusReason);
        });
        connect(m_list, &QWidget::customContextMenuRequested, this, [this]
        {
            RemoteControls::menu(*m_list, m_feed);
        });
        connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]
        {
            if (m_online)
                m_connection.invalidateReview();
        });
        m_list->viewport()->setAcceptDrops(true);
        m_list->viewport()->installEventFilter(this);
        auto *paste = new QShortcut(QKeySequence::Paste, m_list);
        paste->setContext(Qt::WidgetShortcut);
        connect(paste, &QShortcut::activated, this, [this]
        {
            if (!m_online || !m_feed.canSubmit(Action::AddMagnet))
                return;
            if (const auto *mime = QApplication::clipboard()->mimeData())
                RemoteControls::reviewInput(this, m_feed, *mime, true);
        });
        const auto *find = new QShortcut(QKeySequence::Find, this);
        connect(find, &QShortcut::activated, this, [this, search]
        {
            if ((search->hasFocus() || m_details->isAncestorOf(QApplication::focusWidget())) && m_details->focusFileFilter())
                return;
            search->setFocus(Qt::ShortcutFocusReason);
            search->selectAll();
        });
        auto *escape = new QShortcut(Qt::Key_Escape, search);
        escape->setContext(Qt::WidgetShortcut);
        connect(escape, &QShortcut::activated, search, [this, search, applyFilter]
        {
            search->clear();
            applyFilter();
            m_list->setFocus(Qt::ShortcutFocusReason);
        });
        auto *model = m_list->model();
        connect(model, &QAbstractItemModel::rowsInserted, this, &RemotePage::updateCount);
        connect(model, &QAbstractItemModel::rowsRemoved, this, &RemotePage::updateCount);
        connect(model, &QAbstractItemModel::modelReset, this, &RemotePage::updateCount);
        m_details = new RemoteDetails(m_connection, *m_list, vertical);
        vertical->setSizes({390, 240});
        vertical->setCollapsible(0, false);
        connect(m_list, &TransferListWidget::remoteFilesRequested, this, [this, vertical]
        {
            if (!m_online || !Remote::isEnabled(Feature::Details) || (m_list->selectedTargets().size() != 1)
                    || !m_list->selectionModel()->isSelected(m_list->currentIndex()))
                return;

            if (vertical->sizes().last() == 0)
                vertical->setSizes({390, 240});
            m_details->showFiles();
        });
        m_splitter.addWidget(new TransferListFiltersWidget(nullptr, m_list, false));
        m_splitter.addWidget(right);
        m_splitter.setSizes({200, 800});
        m_splitter.setStretchFactor(1, 1);
        m_stats = plainLabel(this);
        layout->addWidget(m_stats);
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if ((event->type() != QEvent::DragEnter) && (event->type() != QEvent::DragMove) && (event->type() != QEvent::Drop))
            return QWidget::eventFilter(watched, event);

        // Only the remote list viewport installs this filter. A drop opens a review
        // for the active account and can never move the original file.
        auto *drop = static_cast<QDropEvent *>(event);
        if (m_online && drop->possibleActions().testFlag(Qt::CopyAction)
                && ((event->type() == QEvent::DragMove)
                    || RemoteControls::reviewInput(this, m_feed, *drop->mimeData(), event->type() == QEvent::Drop)))
        {
            drop->setDropAction(Qt::CopyAction);
            drop->accept();
        }
        else
            drop->ignore();
        return true;
    }

    void updateCount()
    {
        const auto total = m_feed.rows().size();
        const int shown = m_list->model()->rowCount();
        m_count->setText((shown == total) ? tr("Torrents %1").arg(total) : tr("%1 of %2").arg(shown).arg(total));
    }

    void updateStats()
    {
        updateCount();
        const auto &stats = m_feed.statistics();
        const auto size = [](const std::optional<qint64> &value, const bool speed)
        {
            return (value && (*value >= 0)) ? Utils::Misc::friendlyUnit(*value, speed) : tr("Unavailable");
        };
        m_stats->setText(tr("↓ %1    ↑ %2    ·    Free space %3    ·    DHT nodes %4")
                .arg(size(stats.downloadSpeed, true), size(stats.uploadSpeed, true),
                        size(stats.freeSpace, false), stats.dhtNodes ? QString::number(*stats.dhtNodes) : tr("Unavailable")));
        m_stats->setToolTip(tr("Server peer connection status — %1").arg(stats.connectionStatus.value_or(tr("Unavailable")).toHtmlEscaped()));
    }

    IGUIApplication *m_app;
    Connection &m_connection;
    RemoteTransferFeed m_feed;
    // Destroy the list and its filters before their feed.
    QSplitter m_splitter {this};
    SyncToken m_token;
    bool m_online = false;
    QDateTime m_lastUpdate;
    TransferListWidget *m_list = nullptr;
    RemoteDetails *m_details = nullptr;
    QLabel *m_stats = nullptr;
    QLabel *m_count = nullptr;
};

SessionPanel::SessionPanel(IGUIApplication *app, QWidget *local, QWidget *parent)
    : QWidget(parent)
    , m_app {app}
    , m_secrets {specialFolderLocation(SpecialFolder::Config).data()}
    , m_profiles {specialFolderLocation(SpecialFolder::Config).data(), m_secrets}
    , m_selector {new QComboBox(this)}
    , m_controls {new QCheckBox(tr("Enable controls"), this)}
    , m_results {new QMenu(this)}
    , m_activity {plainLabel(this)}
    , m_clearActivity {new QTimer(this)}
    , m_history {new QToolButton(this)}
    , m_status {plainLabel(this)}
    , m_notice {plainLabel(this)}
    , m_manage {new QPushButton(tr("Servers…"), this)}
    , m_retry {new QPushButton(tr("Reconnect"), this)}
    , m_cancel {new QPushButton(tr("Cancel"), this)}
    , m_stack {new QStackedWidget(this)}
    , m_local {local}
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout;
    layout->addLayout(bar);
    auto *sessionLabel = new QLabel(tr("&Session"), this);
    sessionLabel->setBuddy(m_selector);
    bar->addWidget(sessionLabel);
    bar->addWidget(m_selector);
    m_manage->setObjectName(u"manageServers"_s);
    connect(m_manage, &QPushButton::clicked, this, [this]
    {
        if (m_profiles.profiles().isEmpty())
            editProfile({});
    });
    bar->addWidget(m_manage);
    m_status->setWordWrap(false);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(m_status, 1);
    m_history->setObjectName(u"toggleHistory"_s);
    m_activity->setWordWrap(false);
    m_activity->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_activity->setObjectName(u"remoteActivity"_s);
    m_activity->hide();
    bar->addWidget(m_activity, 3);
    m_clearActivity->setSingleShot(true);
    connect(m_clearActivity, &QTimer::timeout, m_activity, &QWidget::hide);
    m_history->setMenu(m_results);
    m_history->setPopupMode(QToolButton::InstantPopup);
    m_results->setToolTipsVisible(true);
    m_history->setText(tr("History"));
    m_history->setToolTip(tr("Show recent remote actions"));
    m_history->setAccessibleName(tr("Show recent remote actions"));
    m_history->hide();
    bar->addWidget(m_history);
    connect(m_results, &QMenu::aboutToShow, this, [this]
    {
        m_activity->hide();
        m_history->setIcon({});
    });
    bar->addWidget(m_controls);
    bar->addWidget(m_retry);
    bar->addWidget(m_cancel);
    layout->addWidget(m_notice);
    m_results->setObjectName(u"commandHistory"_s);
    m_results->setAccessibleName(tr("Recent remote actions"));
    connect(&m_profiles, &ProfileStore::invalidated, &m_secrets, &DesktopSecrets::clearControls);
    connect(&m_secrets, &DesktopSecrets::storageError, this, [this](const QString &message)
    {
        m_activity->setText(message);
        m_activity->setToolTip(message);
        m_activity->show();
        m_clearActivity->start(15000);
    });
    m_controls->setObjectName(u"remoteControls"_s);
    connect(m_controls, &QCheckBox::clicked, this, [this](const bool enabled)
    {
        if (m_active && !m_candidate)
        {
            m_active->setControlsEnabled(enabled);
            if (!enabled)
                m_secrets.setControlsOnConnect(*m_profiles.find(m_active->status().profileId), false);
        }
        refresh();
    });
    layout->addWidget(m_stack, 1);
    m_stack->addWidget(local);
    m_selector->setObjectName(u"sessionSelector"_s);
    m_selector->setAccessibleName(tr("Session"));
    m_selector->setMinimumContentsLength(14);
    m_retry->setIcon(UIThemeManager::instance()->getIcon(u"view-refresh"_s));
    m_retry->setObjectName(u"refreshServer"_s);
    m_selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_status->setObjectName(u"sessionStatus"_s);
    m_notice->setObjectName(u"sessionNotice"_s);
    m_notice->hide();
    if (!Remote::isEnabled(Feature::Sessions))
    {
        m_manage->setEnabled(false);
        m_selector->setEnabled(false);
        m_notice->setText(failureText(Failure::Disabled));
        m_notice->show();
    }
    else if (!m_profiles.load())
    {
        m_manage->setEnabled(false);
        m_notice->setText(tr("Could not read the server profiles. The file has been left unchanged."));
        m_notice->show();
    }
    rebuildSelector();
    connect(m_selector, &QComboBox::activated, this, [this](const int index)
    {
        select(m_selector->itemData(index).toUuid());
    });
    connect(m_retry, &QPushButton::clicked, this, [this]
    {
        if (!m_active || m_candidate)
            return;
        if (m_active->status().state == State::Ready)
            m_active->refresh();
        else if (m_active->status().state == State::Failed)
            select(m_active->status().profileId);
    });
    connect(m_cancel, &QPushButton::clicked, this, [this]
    {
        stop(m_candidate);
        m_notice->hide();
        refresh();
    });
}

SessionPanel::~SessionPanel()
{
    shutdown();
    delete m_stack;
    // Drop connections before the profile store and secret provider.
    for (auto *connection : findChildren<Connection *>(QString(), Qt::FindDirectChildrenOnly))
        delete connection;
}

void SessionPanel::rebuildSelector()
{
    m_selector->clear();
    m_selector->addItem(style()->standardIcon(QStyle::SP_ComputerIcon), tr("Local"), QUuid {});
    const bool first = m_profiles.profiles().isEmpty();
    m_manage->setText(first ? tr("Add server…") : tr("Servers…"));
    m_manage->setIcon(UIThemeManager::instance()->getIcon(first ? u"list-add"_s : u"network-server"_s));
    if (auto *old = m_manage->menu())
    {
        m_manage->setMenu(nullptr);
        old->deleteLater();
    }
    if (first)
        return refresh();

    auto *menu = new QMenu(m_manage);
    menu->addAction(tr("Add server…"), this, [this] { editProfile({}); });
    for (const auto &profile : m_profiles.profiles())
    {
        m_selector->addItem(UIThemeManager::instance()->getIcon(u"network-server"_s), profile.label, profile.id);
        auto *entry = menu->addMenu(QString(profile.label).replace(u'&', u"&&"_s));
        entry->addAction(tr("Edit…"), this, [this, profile] { editProfile(profile); });
        entry->addAction(tr("Forget password and control preference"), this, [this, profile] { m_profiles.forget(profile.id); });
        entry->addAction(tr("Remove…"), this, [this, profile]
        {
            if (QMessageBox::question(this, tr("Remove server"), tr("Remove this saved connection from this computer?"),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
            if (m_profiles.remove(profile.id))
                rebuildSelector();
            else
                QMessageBox::warning(this, tr("Remove server"), tr("Could not save server profiles."));
        });
    }
    m_manage->setMenu(menu);
    refresh();
}

void SessionPanel::editProfile(ServerProfile profile)
{
    QDialog dialog(this);
    dialog.setWindowTitle(profile.id.isNull() ? tr("Add server") : tr("Edit server"));
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(profile.label, &dialog);
    auto *url = new QLineEdit(profile.endpoint.toString(QUrl::FullyEncoded), &dialog);
    auto *http = new QCheckBox(tr("Allow unencrypted HTTP to this host"), &dialog);
    http->setObjectName(u"allowInsecureHttp"_s);
    http->setChecked(profile.allowInsecureHttp);
    auto *user = new QLineEdit(profile.username, &dialog);
    auto *password = new QLineEdit(&dialog);
    password->setEchoMode(QLineEdit::Password);
    name->setObjectName(u"serverName"_s);
    url->setObjectName(u"serverUrl"_s);
    user->setObjectName(u"serverUser"_s);
    password->setObjectName(u"serverPassword"_s);
    auto *storage = storageChoices(&dialog);
    const auto previous = m_secrets.storage(profile);
    if (static_cast<int>(previous) < storage->count())
        storage->setCurrentIndex(static_cast<int>(previous));
    auto *anonymous = new QCheckBox(tr("Connect without a password"), &dialog);
    anonymous->setChecked(profile.authentication == Authentication::Anonymous);
    auto *controls = new QCheckBox(tr("Enable controls when I connect to this server"), &dialog);
    controls->setObjectName(u"controlsOnConnect"_s);
    controls->setChecked(m_secrets.controlsOnConnect(profile));
    controls->setEnabled(Remote::isEnabled(Feature::Controls));
    name->setPlaceholderText(tr("e.g. Home server"));
    url->setPlaceholderText(u"https://example.org/qbittorrent/"_s);
    name->setMaxLength(128);
    url->setMaxLength(2048);
    user->setMaxLength(256);
    form->addRow(tr("Name"), name);
    form->addRow(tr("Web UI URL"), url);
    form->addRow(http);
    form->addRow(tr("Username"), user);
    form->addRow(tr("Password"), password);
    form->addRow(tr("Remember"), storage);
    form->addRow(anonymous);
    form->addRow(controls);
    auto *warning = plainLabel(&dialog);
    warning->setObjectName(u"serverTransportHint"_s);
    form->addRow(warning);
    auto *error = plainLabel(&dialog);
    error->hide();
    form->addRow(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Save)->setText(tr("Save && connect"));
    QPushButton *saveOnly = nullptr;
    if (!profile.id.isNull())
    {
        saveOnly = buttons->addButton(tr("Save only"), QDialogButtonBox::ActionRole);
        saveOnly->setObjectName(u"saveServerOnly"_s);
        saveOnly->setToolTip(tr("To save a new password, use Save & connect."));
    }
    form->addRow(buttons);

    const auto resetConsent = [controls, password, storage]
    {
        controls->setChecked(false);
        password->clear();
        storage->setCurrentIndex(0);
    };
    connect(url, &QLineEdit::textEdited, &dialog, [http, resetConsent]
    {
        http->setChecked(false);
        resetConsent();
    });
    connect(user, &QLineEdit::textEdited, &dialog, resetConsent);
    connect(anonymous, &QCheckBox::clicked, &dialog, resetConsent);
    const auto readProfile = [profile, name, url, anonymous, user, http]() -> ServerProfile
    {
        ServerProfile edited = profile;
        edited.label = name->text().trimmed();
        edited.endpoint = QUrl(url->text().trimmed(), QUrl::StrictMode);
        edited.username = anonymous->isChecked() ? QString() : user->text();
        edited.authentication = anonymous->isChecked() ? Authentication::Anonymous : Authentication::Password;
        edited.allowInsecureHttp = http->isChecked() && (edited.endpoint.scheme() == u"http");
        return edited;
    };
    const auto updateStorage = [storage, readProfile, profile, previous, password, saveOnly, error]
    {
        const auto selected = static_cast<DesktopSecrets::Storage>(storage->currentIndex());
        const auto current = readProfile().sameAccount(profile) ? previous : DesktopSecrets::Storage::Once;
        const bool unchanged = (selected == current) && (current != DesktopSecrets::Storage::Once);
        QString hint;
        if (unchanged)
            hint = tr("Leave empty to use the saved password");
        else if (selected != DesktopSecrets::Storage::Once)
            hint = tr("Enter a password to remember it");
        else if (current != DesktopSecrets::Storage::Once)
            hint = tr("Use Save only to forget the password");
        password->setPlaceholderText(hint);
        if (saveOnly)
            saveOnly->setEnabled(password->text().isEmpty() && (unchanged || (selected == DesktopSecrets::Storage::Once)));
        error->hide();
    };
    const auto updateTransport = [readProfile, user, password, anonymous, storage, http, warning, updateStorage]
    {
        const auto edited = readProfile();
        const bool unencrypted = (edited.endpoint.scheme() == u"http");
        user->setEnabled(!anonymous->isChecked());
        password->setEnabled(!anonymous->isChecked());
        storage->setEnabled(edited.canRememberPassword());
        if (!storage->isEnabled())
            storage->setCurrentIndex(0);
        http->setVisible(unencrypted);
        if (!unencrypted)
            setFormMessage(warning, tr("Enter the base address of the server Web UI, including any proxy prefix."));
        else if (!http->isChecked() && !anonymous->isChecked())
            setFormMessage(warning, tr("HTTP sends passwords and transfer data without encryption. To remember your password, use HTTPS or allow HTTP above."));
        else
            setFormMessage(warning, httpWarning());
        updateStorage();
    };
    connect(url, &QLineEdit::textChanged, &dialog, updateTransport);
    connect(anonymous, &QCheckBox::toggled, &dialog, updateTransport);
    connect(http, &QCheckBox::toggled, &dialog, updateTransport);
    connect(storage, &QComboBox::currentIndexChanged, &dialog, updateStorage);
    connect(password, &QLineEdit::textChanged, &dialog, updateStorage);
    connect(user, &QLineEdit::textChanged, &dialog, updateStorage);
    connect(name, &QLineEdit::textChanged, error, &QWidget::hide);
    updateTransport();

    // Resetting the selector during a URL edit must never erase a saved credential.
    bool forgetPassword = false;
    connect(storage, &QComboBox::activated, &dialog, [&forgetPassword](const int index)
    {
        forgetPassword = (index == static_cast<int>(DesktopSecrets::Storage::Once));
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto showError = [error](const QString &message)
    {
        setFormMessage(error, message);
        error->show();
    };
    bool openNow = false;
    const auto save = [&](const bool login)
    {
        profile = readProfile();
        if (profile.id.isNull())
            profile.id = QUuid::createUuid();
        if (!profile.normalize() || (profile.label.compare(tr("Local"), Qt::CaseInsensitive) == 0))
        {
            showError(tr("Check the name, URL, username and HTTP permission. Use a URL without credentials or a query."));
            return;
        }
        for (const auto &other : m_profiles.profiles())
        {
            if ((other.id != profile.id) && (other.label.compare(profile.label, Qt::CaseInsensitive) == 0))
            {
                showError(tr("Choose a unique server name."));
                return;
            }
        }
        const auto selected = static_cast<DesktopSecrets::Storage>(storage->currentIndex());
        const auto current = m_secrets.storage(profile);
        if (login && !anonymous->isChecked() && password->text().isEmpty()
                && ((current == DesktopSecrets::Storage::Once) || (current != selected)))
        {
            showError(tr("Enter the password to connect."));
            password->setFocus();
            return;
        }
        if (!m_profiles.save(profile))
        {
            showError(tr("Could not save server profiles."));
            return;
        }
        if (!login && forgetPassword && (current != DesktopSecrets::Storage::Once))
            m_secrets.forget(profile.id);
        if (controls->isEnabled())
            m_secrets.setControlsOnConnect(profile, controls->isChecked());
        openNow = login;
        dialog.accept();
    };
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] { save(true); });
    if (saveOnly)
        connect(saveOnly, &QPushButton::clicked, &dialog, [&] { save(false); });

    if (dialog.exec() != QDialog::Accepted)
        return;

    rebuildSelector();
    if (openNow)
        select(profile.id, anonymous->isChecked() ? QString() : password->text(),
                static_cast<DesktopSecrets::Storage>(storage->currentIndex()));
}

void SessionPanel::promptPassword(Connection *connection, const ServerProfile &profile)
{
    auto *dialog = new QDialog(m_addHost ? static_cast<QWidget *>(m_addHost.data()) : this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Connect to server"));
    auto *form = new QFormLayout(dialog);
    auto *account = plainLabel(dialog);
    setFormMessage(account, tr("%1 on %2").arg(profile.username, profile.endpoint.toString()));
    form->addRow(account);
    auto *password = new QLineEdit(dialog);
    password->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Password"), password);
    auto *remember = storageChoices(dialog);
    if (profile.canRememberPassword())
        form->addRow(tr("Remember"), remember);
    else
        remember->hide();
    if (profile.endpoint.scheme() == u"http")
    {
        auto *warning = plainLabel(dialog);
        setFormMessage(warning, httpWarning());
        form->addRow(warning);
    }
    if (connection->status().failure == Failure::VaultDenied)
    {
        auto *notice = plainLabel(dialog);
        setFormMessage(notice, tr("The system keychain is unavailable. Enter the password to continue."));
        form->addRow(notice);
    }
    auto *controls = new QCheckBox(tr("Enable controls when I connect to this server"), dialog);
    controls->setObjectName(u"controlsOnConnect"_s);
    controls->setChecked(m_secrets.controlsOnConnect(profile));
    controls->setEnabled(Remote::isEnabled(Feature::Controls));
    form->addRow(controls);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(password, &QLineEdit::textChanged, dialog, [buttons](const QString &value)
    {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!value.isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, connection, [this, connection, profile, remember, password, controls](const int result)
    {
        if (connection != m_candidate)
            return;
        if (result == QDialog::Accepted)
        {
            if (controls->isEnabled())
                m_secrets.setControlsOnConnect(profile, controls->isChecked());
            m_password = password->text();
            m_storage = static_cast<DesktopSecrets::Storage>(remember->currentIndex());
            connection->open(profile.id, m_password);
            password->clear();
        }
        else
            m_cancel->click();
    });
    dialog->open();
}

bool SessionPanel::dialogOpen(const QDialog *except) const
{
    for (const auto *widget : QApplication::topLevelWidgets())
    {
        if ((widget != except) && widget->isVisible() && qobject_cast<const QDialog *>(widget))
            return true;
    }
    return false;
}

void SessionPanel::select(const QUuid &id, const QString &password, const DesktopSecrets::Storage storage, QDialog *host)
{
    refresh();
    if (m_closing || (m_candidate && (m_candidate->status().profileId == id)))
        return;

    stop(m_candidate);
    m_notice->hide();
    if (dialogOpen(host))
    {
        m_notice->setText(tr("Close open dialogs before changing sessions."));
        m_notice->show();
        refresh();
        return;
    }
    if (id.isNull())
    {
        install(nullptr, nullptr);
        return;
    }

    if (m_active)
        m_active->setControlsEnabled(false);
    const auto profile = m_profiles.find(id);
    if (!profile)
    {
        refresh();
        return;
    }
    auto *connection = new Connection(m_profiles, this);
    m_candidate = connection;
    m_addHost = host;
    ++m_connections;
    connect(connection, &Connection::commandChanged, this, [this, label = profile->label](const CommandResult &result)
    {
        const QString message = tr("%1 · %2 — %3 — %4").arg(QTime::currentTime().toString(), label,
                RemoteControls::actionName(result.action), RemoteControls::describe(result));
        for (auto *entry : m_results->actions())
        {
            if (entry->data().toUuid() == result.id)
            {
                m_results->removeAction(entry);
                entry->deleteLater();
                break;
            }
        }
        QStyle::StandardPixmap icon = QStyle::SP_MessageBoxInformation;
        switch (result.outcome)
        {
        case Outcome::FilesVerified:
        case Outcome::Confirmed:
            icon = QStyle::SP_DialogApplyButton;
            break;
        case Outcome::FilesUnverified:
        case Outcome::Rejected:
        case Outcome::Invalid:
        case Outcome::Partial:
        case Outcome::Unknown:
        case Outcome::Conflict:
        case Outcome::Unavailable:
            icon = QStyle::SP_MessageBoxWarning;
            break;
        default:
            break;
        }
        auto *entry = new QAction(style()->standardIcon(icon), QString(message).replace(u'&', u"&&"_s), m_results);
        entry->setData(result.id);
        entry->setToolTip(result.unconfirmed.isEmpty() ? message
                : tr("Unconfirmed items — %1").arg(result.unconfirmed.join(u", "_s)));
        m_results->insertAction(m_results->actions().value(0), entry);
        if (m_results->actions().size() > 100)
            delete m_results->actions().last();
        m_history->show();
        const bool warning = (icon == QStyle::SP_MessageBoxWarning) || (result.outcome == Outcome::Pending);
        if (warning)
            m_history->setIcon(style()->standardIcon(QStyle::SP_MessageBoxWarning));
        m_activity->setText((result.outcome == Outcome::Unknown) ? tr("Outcome unknown · See History")
                : tr("%1 · %2 — %3").arg(label, RemoteControls::actionName(result.action), RemoteControls::describe(result)));
        m_activity->setToolTip(u"<qt>%1</qt>"_s.arg(message.toHtmlEscaped()));
        m_activity->show();
        m_clearActivity->start(warning ? 12000 : 3500);
        refresh();
    });
    connect(connection, &Connection::drained, this, [this, connection]
    {
        connection->deleteLater();
        if ((--m_connections == 0) && m_closing)
            emit drained();
    });
    connect(connection, &Connection::changed, this, [this, connection](const ConnectionStatus &status)
    {
        if ((connection == m_candidate) || (connection == m_active))
            stateChanged(connection, status);
    });
    connect(connection, &Connection::mainDataReceived, this, [this, connection](const SyncToken &token, const MainDataUpdate &update)
    {
        if ((connection != m_candidate) && (connection != m_active))
            return;
        if (!update.full)
        {
            if ((connection == m_active) && m_page)
                m_page->apply(token, update);
            else
                connection->acknowledge(token, false);
            return;
        }

        auto *page = new RemotePage(m_app, *connection, m_stack);
        connect(connection, &Connection::changed, page, [page](const ConnectionStatus &status)
        {
            if (status.state == State::Idle)
                page->deleteLater();
        });
        connect(page, &RemotePage::refreshed, this, [this, page, connection]
        {
            if (page == m_page)
                refresh();
            else if ((connection == m_candidate) || (connection == m_active))
            {
                if (connection->status().state == State::Ready)
                    install(connection, page);
                else
                {
                    connect(connection, &Connection::changed, page, [this, connection, page](const ConnectionStatus &status)
                    {
                        if ((status.state == State::Ready) && ((connection == m_candidate) || (connection == m_active)))
                            install(connection, page);
                        else
                            page->deleteLater();
                    }, Qt::SingleShotConnection);
                }
            }
        });
        page->apply(token, update);
    });
    connection->setBackground(!isVisible());
    m_password = password;
    m_storage = storage;
    connection->open(id, password);
    refresh();
}

void SessionPanel::stateChanged(Connection *connection, const ConnectionStatus &status)
{
    if (status.state == State::Negotiated)
    {
        if ((connection == m_candidate) && !m_password.isEmpty())
        {
            m_secrets.remember(*m_profiles.find(status.profileId), m_password, m_storage);
            m_password.clear();
        }
        connection->startSync();
    }
    if (connection == m_candidate)
    {
        if (status.state == State::PasswordRequired)
            promptPassword(connection, *m_profiles.find(status.profileId));
        else if (status.state == State::Failed)
        {
            if ((status.failure == Failure::InvalidCredentials) && m_password.isEmpty())
                m_secrets.forget(status.profileId);
            stop(connection);
            m_notice->setText(failureText(status.failure));
            m_notice->show();
        }
    }
    else if (status.state != State::Ready)
        m_page->setOnline(false);
    refresh();
}

void SessionPanel::install(Connection *connection, RemotePage *page)
{
    if (connection && (connection != m_active) && dialogOpen(m_addHost))
    {
        stop(connection);
        m_notice->setText(tr("Close open dialogs before changing sessions."));
        m_notice->show();
        refresh();
        return;
    }

    if (m_page)
    {
        m_page->setOnline(false);
        m_stack->removeWidget(m_page);
        m_page->deleteLater();
    }
    if (m_active != connection)
        stop(m_active);
    m_page = page;
    m_active = connection;
    if (connection)
    {
        const auto profile = m_profiles.find(connection->status().profileId);
        connection->setControlsEnabled((connection == m_candidate) && profile && m_secrets.controlsOnConnect(*profile));
    }
    if (m_candidate == connection)
    {
        m_candidate = nullptr;
        m_addHost.clear();
        m_notice->hide();
    }
    m_local->setEnabled(!page);
    if (page)
    {
        m_stack->addWidget(page);
        m_stack->setCurrentWidget(page);
        page->setOnline(true);
    }
    else
        m_stack->setCurrentWidget(m_local);
    refresh();
    emit bindingChanged();
}

void SessionPanel::stop(Connection *connection)
{
    if (!connection)
        return;
    if (connection == m_candidate)
    {
        m_password.clear();
        m_candidate = nullptr;
        m_addHost.clear();
    }
    if (connection == m_active)
        m_active = nullptr;
    connection->shutdown();
}

void SessionPanel::refresh()
{
    m_retry->setVisible(m_active && !m_candidate);
    m_cancel->setVisible(m_candidate);
    m_controls->setVisible(m_active);
    m_controls->setChecked(m_active && m_active->controlsEnabled());
    m_controls->setText(m_controls->isChecked() ? tr("Controls enabled") : tr("Enable controls"));
    const bool ready = m_active && !m_candidate && (m_active->status().state == State::Ready);
    const auto refreshText = ready ? tr("Refresh") : tr("Reconnect");
    if (m_retry->text() != refreshText)
        m_retry->setText(refreshText);
    if (m_retry->shortcut().isEmpty())
        m_retry->setShortcut(Qt::Key_F5);
    m_retry->setEnabled(ready || (m_active && (m_active->status().state == State::Failed)));
    m_retry->setToolTip(ready ? tr("Refresh the server list (F5)") : tr("Reconnect after automatic retries finish (F5)"));
    m_controls->setEnabled(ready && supportsControls(m_active->status().server.apiVersion));
    if (!Remote::isEnabled(Feature::Controls))
        m_controls->setToolTip(tr("Remote controls are disabled for this launch."));
    else if (ready && !m_controls->isEnabled())
        m_controls->setToolTip(tr("This Web API version has not been verified for remote controls."));
    else
        m_controls->setToolTip(tr("Allow changes on the selected server until you switch or reconnect."));
    m_manage->setVisible(!m_active && !m_candidate);
    m_selector->setCurrentIndex(m_active ? m_selector->findData(m_active->status().profileId) : 0);
    if (!m_active)
    {
        m_status->clear();
        m_status->setToolTip({});
    }
    else
    {
        const auto &status = m_active->status();
        auto state = tr("Stale — reconnecting");
        if (status.state == State::Ready)
            state = tr("Connected");
        else if (status.state == State::Failed)
            state = tr("Stale — %1").arg(failureText(status.failure));
        else if (status.state == State::Synchronizing)
            state = tr("Stale — refreshing the full list");
        else if (status.state == State::Backoff)
            state = tr("Stale — retry in %1 s").arg((status.retryAfterMs + 999) / 1000);
        m_status->setText(status.state == State::Ready
                ? (m_controls->isChecked() ? state : tr("Connected · Read only"))
                : tr("Stale · %1").arg(m_page->lastUpdate()));
        m_status->setToolTip(status.state == State::Ready
                ? tr("qBittorrent %1 · Web API %2 · Updated %3\nLocal transfers continue running. Select Local to manage saved servers.")
                        .arg(status.server.applicationVersion.toHtmlEscaped(), status.server.apiVersion.toString(), m_page->lastUpdate())
                : tr("%1\nLast update %2. Changes are disabled until reconnection.").arg(state, m_page->lastUpdate()));
    }
    if (m_candidate)
    {
        const auto &status = m_candidate->status();
        const auto profile = m_profiles.find(status.profileId);
        m_notice->setText((status.state == State::Backoff ? tr("Retrying %1…") : tr("Connecting to %1…"))
                .arg(profile ? profile->label : QString()));
        m_notice->show();
    }
    emit controlsChanged();
}

RemoteTransferFeed *SessionPanel::remoteFeed() const
{
    return m_page ? &m_page->feed() : nullptr;
}

RemoteTransferFeed *SessionPanel::uploadFeed(const QUuid &id) const
{
    if (!m_active || m_candidate || (m_active->status().profileId != id) || (m_active->status().state != State::Ready))
        return nullptr;
    return remoteFeed();
}

QString SessionPanel::connectionNotice() const
{
    return m_notice->isHidden() ? QString() : m_notice->text();
}

void SessionPanel::selectForUpload(QDialog *host, const QUuid &id)
{
    if (!host || id.isNull() || m_closing || !isEnabled() || !Remote::isEnabled(Feature::Adds))
        return;
    if (auto *feed = uploadFeed(id))
    {
        if (!feed->connection()->controlsEnabled())
            m_controls->click();
        return;
    }
    if (!m_candidate)
        select(id, {}, DesktopSecrets::Storage::Once, host);
}

void SessionPanel::cancelUploadSelection(QDialog *host)
{
    if (host && (host == m_addHost))
        m_cancel->click();
}

void SessionPanel::showServerPreferences()
{
    if (m_page && !m_candidate && m_page->feed().canSubmit(Action::SetPreferences))
        RemoteControls::preferences(m_page, m_page->feed());
}

void SessionPanel::addRemote(const bool upload)
{
    if (m_page && !m_candidate)
        RemoteControls::add(m_page, m_page->feed(), m_selector->currentText(), upload);
}

void SessionPanel::changeRemoteSession(const bool pause)
{
    if (m_page && !m_candidate)
        RemoteControls::changeSession(m_page, m_page->feed(), m_selector->currentText(), pause);
}

TransferListWidget *SessionPanel::remoteList() const
{
    return m_page ? m_page->list() : nullptr;
}

QString SessionPanel::remoteTitle() const
{
    if (!m_active)
        return {};
    const auto state = (m_active->status().state == State::Ready) ? tr("Connected") : tr("Stale");
    return tr("%1 — %2 · %3").arg(m_selector->currentText(),
            m_active->controlsEnabled() ? tr("Controls enabled") : tr("Read only"), state);
}

void SessionPanel::showEvent(QShowEvent *)
{
    if (m_active)
        m_active->setBackground(false);
    if (m_candidate)
        m_candidate->setBackground(false);
}

void SessionPanel::hideEvent(QHideEvent *)
{
    if (m_active)
        m_active->setBackground(true);
    if (m_candidate)
        m_candidate->setBackground(true);
}

bool SessionPanel::shutdown()
{
    if (m_closing)
        return m_connections == 0;
    m_closing = true;
    setEnabled(false);
    if (m_page)
        m_page->setOnline(false);
    m_page = nullptr;
    stop(m_candidate);
    stop(m_active);
    return m_connections == 0;
}

#include "sessionpanel.moc"
