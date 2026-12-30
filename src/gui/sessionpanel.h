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

#pragma once

#include <QPointer>
#include <QWidget>

#include "desktop/desktopsecrets.h"

class IGUIApplication;
class QCheckBox;
class QComboBox;
class QDialog;
class QLabel;
class QMenu;
class QTimer;
class QPushButton;
class QStackedWidget;
class QToolButton;
class RemotePage;
class RemoteTransferFeed;
class TransferListWidget;

namespace Remote
{
    class Connection;
    struct ConnectionStatus;
}

class SessionPanel final : public QWidget
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SessionPanel)

public:
    SessionPanel(IGUIApplication *app, QWidget *local, QWidget *parent);
    ~SessionPanel() override;

    TransferListWidget *remoteList() const;
    RemoteTransferFeed *remoteFeed() const;
    void addRemote(bool upload);
    void showServerPreferences();
    const QList<Remote::ServerProfile> &profiles() const { return m_profiles.profiles(); }
    void selectForUpload(QDialog *host, const QUuid &id);
    void cancelUploadSelection(QDialog *host);
    RemoteTransferFeed *uploadFeed(const QUuid &id) const;
    QString connectionNotice() const;
    bool connecting() const { return m_candidate; }
    void changeRemoteSession(bool pause);
    QString remoteTitle() const;
    bool shutdown();

signals:
    void bindingChanged();
    void controlsChanged();
    void drained();

private:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void rebuildSelector();
    void editProfile(Remote::ServerProfile profile);
    void promptPassword(Remote::Connection *connection, const Remote::ServerProfile &profile);
    void select(const QUuid &id, const QString &password = {},
            Remote::DesktopSecrets::Storage storage = Remote::DesktopSecrets::Storage::Once, QDialog *host = nullptr);
    void stateChanged(Remote::Connection *connection, const Remote::ConnectionStatus &status);
    void install(Remote::Connection *connection, RemotePage *page);
    void stop(Remote::Connection *connection);
    void refresh();
    bool dialogOpen(const QDialog *except = nullptr) const;

    IGUIApplication *m_app;
    Remote::DesktopSecrets m_secrets;
    QString m_password;
    Remote::DesktopSecrets::Storage m_storage = Remote::DesktopSecrets::Storage::Once;
    Remote::ProfileStore m_profiles;
    QComboBox *m_selector;
    QCheckBox *m_controls;
    QMenu *m_results;
    QLabel *m_activity;
    QTimer *m_clearActivity;
    QToolButton *m_history;
    QLabel *m_status;
    QLabel *m_notice;
    QPushButton *m_manage;
    QPushButton *m_retry;
    QPushButton *m_cancel;
    QStackedWidget *m_stack;
    QWidget *m_local;
    RemotePage *m_page = nullptr;
    Remote::Connection *m_active = nullptr;
    Remote::Connection *m_candidate = nullptr;
    QPointer<QDialog> m_addHost;
    int m_connections = 0;
    bool m_closing = false;
};
