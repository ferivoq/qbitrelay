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
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTime>
#include <QToolButton>
#include <QVBoxLayout>

#include "base/path.h"
#include "base/profile.h"
#include "base/utils/misc.h"
#include "desktop/connection.h"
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
        auto *search = new QLineEdit(right);
        search->setObjectName(u"remoteFilter"_s);
        search->setAccessibleName(tr("Filter remote torrents by name"));
        search->setPlaceholderText(tr("Filter torrents by name (%1)").arg(QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText)));
        search->setClearButtonEnabled(true);
        search->addAction(UIThemeManager::instance()->getIcon(u"edit-find"_s), QLineEdit::LeadingPosition);
        auto *filterBar = new QHBoxLayout;
        filterBar->addWidget(search, 1);
        m_count = new QLabel(right);
        m_count->setObjectName(u"remoteResultCount"_s);
        m_count->setTextFormat(Qt::PlainText);
        filterBar->addWidget(m_count);
        column->addLayout(filterBar);
        auto *vertical = new QSplitter(Qt::Vertical, right);
        column->addWidget(vertical, 1);
        m_list = new TransferListWidget(m_app, vertical, m_feed);
        connect(m_list, &QWidget::customContextMenuRequested, this, [this]
        {
            RemoteControls::menu(*m_list, m_feed);
        });
        connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]
        {
            if (m_online)
                m_connection.invalidateReview();
        });
        const auto *find = new QShortcut(QKeySequence::Find, this);
        connect(find, &QShortcut::activated, search, [search]
        {
            search->setFocus(Qt::ShortcutFocusReason);
            search->selectAll();
        });
        auto *escape = new QShortcut(Qt::Key_Escape, search);
        escape->setContext(Qt::WidgetShortcut);
        connect(escape, &QShortcut::activated, search, [this, search]
        {
            search->clear();
            m_list->setFocus(Qt::ShortcutFocusReason);
        });
        auto *model = m_list->model();
        connect(model, &QAbstractItemModel::rowsInserted, this, &RemotePage::updateCount);
        connect(model, &QAbstractItemModel::rowsRemoved, this, &RemotePage::updateCount);
        connect(model, &QAbstractItemModel::modelReset, this, &RemotePage::updateCount);
        m_details = new RemoteDetails(m_connection, *m_list, vertical);
        vertical->setSizes({450, 180});
        vertical->setCollapsible(0, false);
        m_splitter.addWidget(new TransferListFiltersWidget(nullptr, m_list, false));
        m_splitter.addWidget(right);
        m_splitter.setSizes({200, 800});
        m_splitter.setStretchFactor(1, 1);
        connect(search, &QLineEdit::textChanged, this, [this](const QString &text)
        {
            m_list->applyFilter(text, TransferListModel::TR_NAME);
        });
        m_stats = plainLabel(this);
        layout->addWidget(m_stats);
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
    , m_profiles {specialFolderLocation(SpecialFolder::Config).data(), m_secrets}
    , m_selector {new QComboBox(this)}
    , m_controls {new QCheckBox(tr("Enable controls"), this)}
    , m_preferences {new QPushButton(tr("Server preferences…"), this)}
    , m_results {new QComboBox(this)}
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
    bar->addWidget(m_manage);
    bar->addWidget(m_status, 1);
    m_history->setObjectName(u"toggleHistory"_s);
    m_history->setCheckable(true);
    m_history->setText(tr("History"));
    m_history->setToolTip(tr("Show or hide recent remote actions"));
    m_history->setAccessibleName(tr("Show recent remote actions"));
    m_history->hide();
    bar->addWidget(m_history);
    connect(m_history, &QToolButton::toggled, m_results, &QWidget::setVisible);
    bar->addWidget(m_preferences);
    bar->addWidget(m_controls);
    m_preferences->setObjectName(u"serverPreferences"_s);
    connect(m_preferences, &QPushButton::clicked, this, [this]
    {
        if (m_page && !m_candidate)
            RemoteControls::preferences(m_page, m_page->feed());
    });
    bar->addWidget(m_retry);
    bar->addWidget(m_cancel);
    layout->addWidget(m_notice);
    layout->addWidget(m_results);
    m_results->setObjectName(u"commandHistory"_s);
    m_results->setAccessibleName(tr("Recent remote actions"));
    m_results->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_results->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_results->hide();
    m_controls->setObjectName(u"remoteControls"_s);
    connect(m_controls, &QCheckBox::clicked, this, [this](const bool enabled)
    {
        if (m_active && !m_candidate)
            m_active->setControlsEnabled(enabled);
        refresh();
    });
    layout->addWidget(m_stack, 1);
    m_stack->addWidget(local);
    m_selector->setObjectName(u"sessionSelector"_s);
    m_selector->setAccessibleName(tr("Session"));
    m_selector->setMinimumContentsLength(14);
    m_retry->setIcon(UIThemeManager::instance()->getIcon(u"view-refresh"_s));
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
    connect(m_retry, &QPushButton::clicked, this, [this] { select(m_active->status().profileId); });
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
    m_selector->addItem(tr("Local"), QUuid {});
    auto *menu = new QMenu(m_manage);
    menu->addAction(tr("Add server…"), this, [this] { editProfile({}); });
    for (const auto &profile : m_profiles.profiles())
    {
        m_selector->addItem(profile.label, profile.id);
        auto *entry = menu->addMenu(QString(profile.label).replace(u'&', u"&&"_s));
        entry->addAction(tr("Edit…"), this, [this, profile] { editProfile(profile); });
        entry->addAction(tr("Forget password"), this, [this, profile] { m_profiles.forget(profile.id); });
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
    if (auto *old = m_manage->menu())
        old->deleteLater();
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
    auto *user = new QLineEdit(profile.username, &dialog);
    auto *anonymous = new QCheckBox(tr("Connect without a password"), &dialog);
    auto *http = new QCheckBox(tr("Allow unencrypted HTTP to this host"), &dialog);
    name->setPlaceholderText(tr("e.g. Home server"));
    url->setPlaceholderText(u"https://example.org/qbittorrent/"_s);
    name->setMaxLength(128);
    url->setMaxLength(2048);
    user->setMaxLength(256);
    form->addRow(tr("Name"), name);
    form->addRow(tr("Web UI URL"), url);
    form->addRow(tr("Username"), user);
    form->addRow(anonymous);
    form->addRow(http);
    auto *warning = plainLabel(&dialog);
    dialog.setMinimumWidth(420);
    const auto updateTransport = [url, warning, http]
    {
        const bool unencrypted = url->text().trimmed().startsWith(u"http://", Qt::CaseInsensitive);
        http->setVisible(unencrypted);
        warning->setText(unencrypted
                ? tr("HTTP exposes credentials and transfer data. Use HTTPS outside loopback.")
                : tr("Enter the base address of the server Web UI, including any proxy prefix."));
    };
    connect(url, &QLineEdit::textChanged, &dialog, updateTransport);
    updateTransport();
    form->addRow(warning);
    connect(anonymous, &QCheckBox::toggled, user, &QWidget::setDisabled);
    anonymous->setChecked(profile.authentication == Authentication::Anonymous);
    http->setChecked(profile.allowInsecureHttp);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]
    {
        if (profile.id.isNull())
            profile.id = QUuid::createUuid();
        profile.label = name->text().trimmed();
        profile.endpoint = QUrl(url->text().trimmed(), QUrl::StrictMode);
        profile.username = anonymous->isChecked() ? QString() : user->text();
        profile.authentication = anonymous->isChecked() ? Authentication::Anonymous : Authentication::Password;
        profile.allowInsecureHttp = http->isChecked() && (profile.endpoint.scheme() == u"http");
        if (!profile.normalize() || (profile.label.compare(tr("Local"), Qt::CaseInsensitive) == 0))
        {
            warning->setText(tr("Check the name, URL, username and HTTP permission. Use a URL without credentials or a query."));
            return;
        }
        for (const auto &other : m_profiles.profiles())
        {
            if ((other.id != profile.id) && (other.label.compare(profile.label, Qt::CaseInsensitive) == 0))
            {
                warning->setText(tr("Choose a unique server name."));
                return;
            }
        }
        if (!m_profiles.save(profile))
        {
            warning->setText(tr("Could not save server profiles."));
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted)
        rebuildSelector();
}

void SessionPanel::promptPassword(Connection *connection, const ServerProfile &profile)
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Connect to server"));
    auto *form = new QFormLayout(dialog);
    auto *account = plainLabel(dialog);
    account->setText(tr("%1 on %2").arg(profile.username, profile.endpoint.toString()));
    form->addRow(account);
    auto *password = new QLineEdit(dialog);
    password->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Password"), password);
    auto *remember = new QCheckBox(tr("Remember until the application exits"), dialog);
    remember->setEnabled(profile.endpoint.scheme() == u"https");
    if (!remember->isEnabled())
        remember->setToolTip(tr("Remembering a password requires HTTPS."));
    form->addRow(remember);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(password, &QLineEdit::textChanged, dialog, [buttons](const QString &value)
    {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!value.isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, connection, [this, connection, profile, remember, password](const int result)
    {
        if (connection != m_candidate)
            return;
        if (result == QDialog::Accepted)
        {
            if (remember->isChecked())
                m_secrets.remember(profile, password->text());
            connection->open(profile.id, password->text());
            password->clear();
        }
        else
            m_cancel->click();
    });
    dialog->open();
}

bool SessionPanel::dialogOpen() const
{
    for (const auto *widget : QApplication::topLevelWidgets())
    {
        if (widget->isVisible() && qobject_cast<const QDialog *>(widget))
            return true;
    }
    return false;
}

void SessionPanel::select(const QUuid &id)
{
    refresh();
    if (m_closing || (m_candidate && (m_candidate->status().profileId == id)))
        return;

    stop(m_candidate);
    m_notice->hide();
    if (dialogOpen())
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
    ++m_connections;
    connect(connection, &Connection::commandChanged, this, [this, label = profile->label](const CommandResult &result)
    {
        const QString message = tr("%1 · %2 — %3 — %4").arg(QTime::currentTime().toString(), label,
                RemoteControls::actionName(result.action), RemoteControls::describe(result));
        const int index = m_results->findData(result.id);
        if (index >= 0)
            m_results->removeItem(index);
        QStyle::StandardPixmap icon = QStyle::SP_MessageBoxInformation;
        switch (result.outcome)
        {
        case Outcome::Confirmed:
            icon = QStyle::SP_DialogApplyButton;
            break;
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
        m_results->insertItem(0, style()->standardIcon(icon), message, result.id);
        if (!result.unconfirmed.isEmpty())
            m_results->setItemData(0, tr("Unconfirmed items — %1").arg(result.unconfirmed.join(u", "_s)), Qt::ToolTipRole);
        if (m_results->count() > 100)
            m_results->removeItem(100);
        m_results->setCurrentIndex(0);
        m_history->show();
        m_history->setChecked(true);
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
    connection->open(id);
    refresh();
}

void SessionPanel::stateChanged(Connection *connection, const ConnectionStatus &status)
{
    if (status.state == State::Negotiated)
        connection->startSync();
    if (connection == m_candidate)
    {
        if (status.state == State::PasswordRequired)
            promptPassword(connection, *m_profiles.find(status.profileId));
        else if (status.state == State::Failed)
        {
            if (status.failure == Failure::InvalidCredentials)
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
    if (connection && (connection != m_active) && dialogOpen())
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
        connection->setControlsEnabled(false);
    if (m_candidate == connection)
    {
        m_candidate = nullptr;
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
        m_candidate = nullptr;
    if (connection == m_active)
        m_active = nullptr;
    connection->shutdown();
}

void SessionPanel::refresh()
{
    m_retry->setVisible(m_active && !m_candidate);
    m_cancel->setVisible(m_candidate);
    m_preferences->setVisible(m_active);
    if (!Remote::isEnabled(Feature::Preferences))
        m_preferences->setToolTip(tr("Server preferences are disabled for this launch."));
    else
        m_preferences->setToolTip(m_active && m_active->controlsEnabled() ? tr("Edit the server's speed limits.")
                : tr("Enable controls to edit the server's speed limits."));
    m_preferences->setEnabled(m_page && !m_candidate && m_page->feed().canSubmit(Action::SetPreferences));
    m_controls->setVisible(m_active);
    m_controls->setChecked(m_active && m_active->controlsEnabled());
    const bool ready = m_active && !m_candidate && (m_active->status().state == State::Ready);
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
        const auto state = (status.state == State::Ready) ? tr("Connected")
                : ((status.state == State::Failed) ? tr("Stale — %1").arg(failureText(status.failure)) : tr("Stale — reconnecting"));
        m_status->setText(tr("%1 · %2 · Updated %3").arg(m_active->controlsEnabled() ? tr("Controls enabled") : tr("Read only"),
                state, m_page->lastUpdate()));
        m_status->setToolTip(status.state == State::Ready
                ? tr("qBittorrent %1 · Web API %2\nLocal transfers continue running. Select Local to manage saved servers.")
                        .arg(status.server.applicationVersion.toHtmlEscaped(), status.server.apiVersion.toString())
                : tr("Updates have stopped. Changes are disabled until reconnection."));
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
