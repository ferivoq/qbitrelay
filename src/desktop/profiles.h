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

#include <functional>
#include <optional>

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QUuid>

namespace Remote
{
    enum class Authentication
    {
        Password,
        Anonymous
    };

    struct ServerProfile
    {
        QUuid id;
        QString label;
        QUrl endpoint;
        QString username;
        Authentication authentication = Authentication::Password;
        bool allowInsecureHttp = false;

        bool sameAccount(const ServerProfile &other) const;
        bool canRememberPassword() const;
        bool normalize();
    };

    enum class SecretStatus
    {
        Available,
        Missing,
        Locked,
        Denied
    };

    // Implementations must deliver on the context thread, and never after context destruction.
    class SecretProvider : public QObject
    {
    public:
        using Callback = std::function<void (SecretStatus, const QString &)>;

        using QObject::QObject;
        virtual void lookup(const ServerProfile &profile, QObject *context, Callback callback) = 0;
        virtual void forget(const QUuid &id) = 0;
    };

    class MemorySecrets final : public SecretProvider
    {
    public:
        using SecretProvider::SecretProvider;
        bool contains(const ServerProfile &profile) const;
        bool remember(ServerProfile profile, const QString &password);
        void lookup(const ServerProfile &profile, QObject *context, Callback callback) override;
        void forget(const QUuid &id) override;

    private:
        struct Entry
        {
            ServerProfile profile;
            QString password;
        };

        QHash<QUuid, Entry> m_entries;
    };

    class ProfileStore final : public QObject
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ProfileStore)

    public:
        explicit ProfileStore(const QString &configDirectory, SecretProvider &secrets, QObject *parent = nullptr);

        bool load();
        const QList<ServerProfile> &profiles() const;
        std::optional<ServerProfile> find(const QUuid &id) const;
        bool save(ServerProfile profile);
        bool remove(const QUuid &id);
        void forget(const QUuid &id);
        SecretProvider &secrets() const;
        QStringList recentFolders(const QUuid &id) const;
        void rememberFolder(const QUuid &id, const QString &path, bool persist);
        void clearFolders(const QUuid &id);

    signals:
        void invalidated(const QUuid &id);

    private:
        bool write(const QList<ServerProfile> &profiles) const;
        void replace(const QList<ServerProfile> &profiles);

        const QString m_fileName;
        SecretProvider &m_secrets;
        QList<ServerProfile> m_profiles;
        QHash<QUuid, QStringList> m_recent;
        bool m_loaded = false;
    };
}
