/*
 * qBitRelay remote connections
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

#include <atomic>
#include <memory>
#include <optional>

#include <QObject>
#include <QVersionNumber>

#include "commands.h"
#include "details.h"
#include "maindata.h"
#include "profiles.h"

namespace Remote
{
    enum class State
    {
        Idle,
        LookingUpPassword,
        PasswordRequired,
        Connecting,
        Authenticating,
        Negotiating,
        Negotiated,
        Synchronizing,
        Ready,
        Backoff,
        Failed
    };

    enum class Failure
    {
        None,
        Disabled,
        UnknownProfile,
        MissingPassword,
        VaultLocked,
        VaultDenied,
        InvalidCredentials,
        AccessDenied,
        RateLimited,
        Server,
        Network,
        Timeout,
        Certificate,
        Redirect,
        UnexpectedResponse,
        ResponseTooLarge,
        UnsupportedVersion
    };

    struct ServerInfo
    {
        QVersionNumber apiVersion;
        QString applicationVersion;
        bool canReadMainData = false;
        bool hasSessionState = false;
        bool newerThanTested = false;
    };

    // No URLs, response text, cookies or credentials in observable state.
    struct ConnectionStatus
    {
        QUuid profileId;
        quint64 generation = 0;
        State state = State::Idle;
        Failure failure = Failure::None;
        int retryAfterMs = 0;
        ServerInfo server {};
        quint64 attempt = 0;
    };

    struct ConnectionOptions
    {
        int timeoutMs = 10000;
        int initialBackoffMs = 1000;
        int maxRetries = 4;
        int maxSnapshotAgeMs = 30000;
    };

    struct SyncToken
    {
        QUuid profileId;
        quint64 generation = 0;
        quint64 attempt = 0;
        quint64 sequence = 0;

        friend bool operator==(const SyncToken &, const SyncToken &) = default;
    };

    class ConnectionWorker;

    // Lives on the caller's event loop. The store and provider must outlive the connection.
    class Connection final : public QObject
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(Connection)

    public:
        explicit Connection(ProfileStore &profiles, QObject *parent = nullptr, ConnectionOptions options = {});
        ~Connection() override;

        const ConnectionStatus &status() const;
        void open(const QUuid &id, std::optional<QString> password = {});
        void close();
        void refresh();
        void startSync();
        void setBackground(bool background);
        void acknowledge(const SyncToken &token, bool applied);
        // An empty ID cancels the visible selection and resets its peer cursor.
        void selectDetail(const QString &id = {}, Detail tab = Detail::General);
        QString serverLabel() const;
        QStringList recentFolders() const { return m_profiles.recentFolders(m_status.profileId); }
        void rememberFolder(const QString &path, bool persist) { m_profiles.rememberFolder(m_status.profileId, path, persist); }
        void clearFolders() { m_profiles.clearFolders(m_status.profileId); }
        void setControlsEnabled(bool enabled);
        bool controlsEnabled() const { return static_cast<bool>(m_permission); }
        bool commandPending() const { return !m_commandId.isNull(); }
        bool submit(const SyncToken &token, const Command &command);
        void invalidateReview();
        void invalidateDetailReview();
        QUuid inspect(Query query, const ServerPath &path = {});
        void cancelInspection(const QUuid &id);
        void shutdown();

    signals:
        void changed(const Remote::ConnectionStatus &status);
        // Acknowledge only after the entire update has been applied on the receiver thread.
        void mainDataReceived(const Remote::SyncToken &token, const Remote::MainDataUpdate &update);
        void detailReceived(const Remote::DetailRows &data);
        void commandChanged(const Remote::CommandResult &result);
        void controlsRevoked();
        void inspected(const QUuid &id, const Remote::Inspection &result);
        void drained();

    private:
        void start(const ServerProfile &profile, const QString &password);
        void publish(ConnectionStatus status);

        ProfileStore &m_profiles;
        ConnectionWorker *m_worker;
        ConnectionStatus m_status;
        std::shared_ptr<std::atomic_bool> m_permission;
        std::shared_ptr<std::atomic_bool> m_review;
        bool m_detailReview = false;
        QUuid m_inspectionId;
        QUuid m_commandId;
        SyncToken m_committed;
        quint64 m_generation = 0;
        quint64 m_selection = 0;
    };
}

Q_DECLARE_METATYPE(Remote::ConnectionStatus)
Q_DECLARE_METATYPE(Remote::SyncToken)
