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

#include "profiles.h"

#include <algorithm>
#include <utility>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QTimer>

#include "management.h"

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr int MAX_FOLDERS = 8;

    QString folderKey(const ServerProfile &profile)
    {
        const QByteArray account = profile.endpoint.toEncoded() + '\0' + profile.username.toUtf8()
                + (profile.authentication == Authentication::Anonymous ? "\1" : "\2")
                + (profile.allowInsecureHttp ? "\1" : "\2");
        return profile.id.toString(QUuid::Id128) + u'/'
                + QString::fromLatin1(QCryptographicHash::hash(account, QCryptographicHash::Sha256).toHex());
    }

    void addFolder(QStringList &paths, const QString &path)
    {
        paths.removeAll(path);
        paths.prepend(path);
        if (paths.size() > MAX_FOLDERS)
            paths.resize(MAX_FOLDERS);
    }

    constexpr int MAX_PROFILES = 256;
    constexpr int MAX_BYTES = 1024 * 1024;

    bool validText(const QString &text, const int limit)
    {
        return (text.size() <= limit) && std::ranges::none_of(text, [](const QChar ch)
        {
            return ch.category() == QChar::Other_Control;
        });
    }

    bool decode(const QJsonObject &object, const bool legacy, ServerProfile &profile)
    {
        if ((object.size() != (legacy ? 4 : 6)) || !object.value(u"username").isString())
            return false;

        profile.id = QUuid {object.value(u"id").toString()};
        profile.label = object.value(u"label").toString();
        profile.endpoint = QUrl {object.value(u"url").toString(), QUrl::StrictMode};
        profile.username = object.value(u"username").toString();
        if (!legacy)
        {
            const QString mode = object.value(u"authentication").toString();
            if ((mode != u"password") && (mode != u"anonymous"))
                return false;
            profile.authentication = (mode == u"password") ? Authentication::Password : Authentication::Anonymous;
            if (!object.value(u"allowInsecureHttp").isBool())
                return false;
            profile.allowInsecureHttp = object.value(u"allowInsecureHttp").toBool();
        }

        return profile.normalize();
    }
}

bool ServerProfile::sameAccount(const ServerProfile &other) const
{
    return (id == other.id) && (endpoint == other.endpoint) && (username == other.username)
            && (authentication == other.authentication) && (allowInsecureHttp == other.allowInsecureHttp);
}

bool ServerProfile::canRememberPassword() const
{
    // Even loopback HTTP needs explicit consent before a password can be reused.
    return (authentication == Authentication::Password)
            && (allowInsecureHttp ? (endpoint.scheme() == u"http") : (endpoint.scheme() == u"https"));
}

bool ServerProfile::normalize()
{
    label = label.trimmed();
    if (id.isNull() || label.isEmpty() || !validText(label, 128) || !validText(username, 256))
        return false;
    if ((authentication == Authentication::Password) ? username.trimmed().isEmpty() : !username.isEmpty())
        return false;

    if (!endpoint.isValid() || endpoint.host().isEmpty() || endpoint.authority().contains(u'@')
            || endpoint.hasQuery() || endpoint.hasFragment() || (endpoint.port() == 0)
            || (endpoint.toEncoded().size() > 2048))
        return false;

    const bool https = endpoint.scheme() == u"https";
    if (!https && ((endpoint.scheme() != u"http")
            || (!QHostAddress(endpoint.host()).isLoopback() && !allowInsecureHttp)))
        return false;
    if (https && allowInsecureHttp)
        return false;

    // Avoid different interpretations of path boundaries by proxies and the origin.
    QString path = endpoint.path(QUrl::FullyEncoded);
    if (path.contains(u"//") || path.contains(u"%2F", Qt::CaseInsensitive)
            || path.contains(u"%5C", Qt::CaseInsensitive) || path.contains(u"%25")
            || !validText(endpoint.path(QUrl::FullyDecoded), 2048))
        return false;

    const auto parts = path.split(u'/');
    for (const auto &part : parts)
    {
        if ((part == u".") || (part == u".."))
            return false;
    }
    if (!path.endsWith(u'/'))
        path.append(u'/');
    endpoint.setPath(path, QUrl::StrictMode);
    return endpoint.isValid() && (endpoint.toEncoded().size() <= 2048);
}

bool MemorySecrets::contains(const ServerProfile &profile) const
{
    const auto it = m_entries.constFind(profile.id);
    return (it != m_entries.cend()) && it->profile.sameAccount(profile);
}

bool MemorySecrets::remember(ServerProfile profile, const QString &password)
{
    if (!profile.normalize() || !profile.canRememberPassword() || password.isEmpty())
        return false;

    m_entries.insert(profile.id, Entry {profile, password});
    return true;
}

void MemorySecrets::lookup(const ServerProfile &profile, QObject *context, Callback callback)
{
    const auto it = m_entries.constFind(profile.id);
    const bool found = (it != m_entries.cend()) && it->profile.sameAccount(profile);
    const QString password = found ? it->password : QString();
    QTimer::singleShot(0, context, [callback = std::move(callback), password]
    {
        callback(password.isEmpty() ? SecretStatus::Missing : SecretStatus::Available, password);
    });
}

void MemorySecrets::forget(const QUuid &id)
{
    m_entries.remove(id);
}

ProfileStore::ProfileStore(const QString &configDirectory, SecretProvider &secrets, QObject *parent)
    : QObject {parent}
    , m_fileName {QDir(configDirectory).filePath(u"qBitRelay/servers.json"_s)}
    , m_secrets {secrets}
{
}

bool ProfileStore::load()
{
    m_loaded = false;
    QFile file {m_fileName};
    if (!file.exists())
    {
        replace({});
        return true;
    }

    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.read(MAX_BYTES + 1);
    if ((data.size() > MAX_BYTES) || (file.error() != QFileDevice::NoError))
        return false;
    file.close();

    const QJsonObject root = QJsonDocument::fromJson(data).object();
    const int version = root.value(u"version").toInt();
    const auto list = root.value(u"profiles");
    if ((root.size() != 2) || ((version != 1) && (version != 2)) || !list.isArray()
            || (list.toArray().size() > MAX_PROFILES))
        return false;

    QList<ServerProfile> profiles;
    QSet<QUuid> ids;
    const QJsonArray entries = list.toArray();
    for (const QJsonValue &entry : entries)
    {
        ServerProfile profile;
        if (!decode(entry.toObject(), (version == 1), profile) || ids.contains(profile.id))
            return false;
        ids.insert(profile.id);
        profiles.append(profile);
    }

    if ((version == 1) && !write(profiles))
        return false;

    replace(profiles);
    return true;
}

const QList<ServerProfile> &ProfileStore::profiles() const
{
    return m_profiles;
}

std::optional<ServerProfile> ProfileStore::find(const QUuid &id) const
{
    const auto it = std::ranges::find(m_profiles, id, &ServerProfile::id);
    if (it == m_profiles.cend())
        return std::nullopt;
    return *it;
}

bool ProfileStore::save(ServerProfile profile)
{
    if (!m_loaded || !profile.normalize())
        return false;

    auto profiles = m_profiles;
    auto it = std::ranges::find(profiles, profile.id, &ServerProfile::id);
    if (it == profiles.end())
        profiles.append(profile);
    else
        *it = profile;
    if (!write(profiles))
        return false;

    replace(profiles);
    return true;
}

bool ProfileStore::remove(const QUuid &id)
{
    auto profiles = m_profiles;
    if (!m_loaded || !profiles.removeIf([&id](const ServerProfile &profile) { return profile.id == id; })
            || !write(profiles))
        return false;

    replace(profiles);
    return true;
}

void ProfileStore::forget(const QUuid &id)
{
    clearFolders(id);
    m_secrets.forget(id);
    emit invalidated(id);
}

SecretProvider &ProfileStore::secrets() const
{
    return m_secrets;
}

QStringList ProfileStore::recentFolders(const QUuid &id) const
{
    const auto profile = find(id);
    if (!profile)
        return {};
    QStringList paths = m_recent.value(id);
    const QSettings settings {QFileInfo(m_fileName).dir().filePath(u"folders.ini"_s), QSettings::IniFormat};
    const auto saved = settings.value(folderKey(*profile)).toStringList();
    for (const QString &path : saved)
    {
        if (paths.size() == MAX_FOLDERS)
            break;
        if (!paths.contains(path) && ServerPath {path}.valid())
            paths.append(path);
    }
    return paths;
}

void ProfileStore::rememberFolder(const QUuid &id, const QString &path, const bool persist)
{
    const auto profile = find(id);
    if (!profile || !ServerPath {path}.valid())
        return;

    addFolder(m_recent[id], path);
    if (persist)
    {
        // Only persist paths the user explicitly chose to keep across launches.
        QSettings settings {QFileInfo(m_fileName).dir().filePath(u"folders.ini"_s), QSettings::IniFormat};
        const auto key = folderKey(*profile);
        auto saved = settings.value(key).toStringList();
        addFolder(saved, path);
        settings.setValue(key, saved);
    }
}

void ProfileStore::clearFolders(const QUuid &id)
{
    m_recent.remove(id);
    QSettings settings {QFileInfo(m_fileName).dir().filePath(u"folders.ini"_s), QSettings::IniFormat};
    settings.remove(id.toString(QUuid::Id128));
}

bool ProfileStore::write(const QList<ServerProfile> &profiles) const
{
    if (profiles.size() > MAX_PROFILES)
        return false;

    QJsonArray entries;
    for (const auto &profile : profiles)
    {
        entries.append(QJsonObject {
            {u"id"_s, profile.id.toString(QUuid::WithoutBraces)},
            {u"label"_s, profile.label},
            {u"url"_s, profile.endpoint.toString(QUrl::FullyEncoded)},
            {u"username"_s, profile.username},
            {u"authentication"_s, (profile.authentication == Authentication::Password) ? u"password"_s : u"anonymous"_s},
            {u"allowInsecureHttp"_s, profile.allowInsecureHttp}
        });
    }

    const QByteArray data = QJsonDocument(QJsonObject {{u"version"_s, 2}, {u"profiles"_s, entries}}).toJson();
    if ((data.size() > MAX_BYTES) || !QDir().mkpath(QFileInfo(m_fileName).absolutePath()))
        return false;

    QSaveFile file {m_fileName};
    return file.open(QIODevice::WriteOnly) && (file.write(data) == data.size()) && file.commit();
}

void ProfileStore::replace(const QList<ServerProfile> &profiles)
{
    const auto previous = m_profiles;
    m_profiles = profiles;
    m_loaded = true;
    for (const auto &old : previous)
    {
        const auto current = find(old.id);
        if (!current || !current->sameAccount(old))
            forget(old.id);
    }
}
