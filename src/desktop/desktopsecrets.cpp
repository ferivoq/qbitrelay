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

#include "desktopsecrets.h"

#include <utility>

#include <QCryptographicHash>
#include <QDir>
#include <QTimer>

#ifdef QBITRELAY_KEYCHAIN
#include <qt6keychain/keychain.h>
#endif

using namespace Qt::Literals::StringLiterals;
using namespace Remote;

namespace
{
    QString slotName(const QUuid &id)
    {
        return id.toString(QUuid::Id128);
    }

#ifdef QBITRELAY_KEYCHAIN
    const QString SERVICE = u"io.github.ferivoq.qBitRelay"_s;

    void startJob(QKeychain::Job *job, const QString &key)
    {
        job->setKey(key);
        job->setInsecureFallback(false);
        job->start();
    }
#endif
}

DesktopSecrets::DesktopSecrets(const QString &directory)
    : m_options {QDir(directory).filePath(u"qBitRelay/access.ini"_s), QSettings::IniFormat}
{
}

QString DesktopSecrets::account(const ServerProfile &profile) const
{
    const QByteArray binding = m_options.fileName().toUtf8() + '\0' + profile.id.toRfc4122()
            + profile.endpoint.toEncoded() + '\0' + profile.username.toUtf8()
            + (profile.authentication == Authentication::Anonymous ? "\1" : "\2")
            + (profile.allowInsecureHttp ? "\1" : "\2");
    return QString::fromLatin1(QCryptographicHash::hash(binding, QCryptographicHash::Sha256).toHex());
}

bool DesktopSecrets::supportsKeychain()
{
#ifdef QBITRELAY_KEYCHAIN
    return true;
#else
    return false;
#endif
}

bool DesktopSecrets::saved(const ServerProfile &profile) const
{
    return profile.canRememberPassword()
            && m_options.value(slotName(profile.id) + u"/credential").toString().startsWith(account(profile) + u'-');
}

DesktopSecrets::Storage DesktopSecrets::storage(const ServerProfile &profile) const
{
    if (saved(profile))
        return Storage::Keychain;
    return m_memory.contains(profile) ? Storage::Session : Storage::Once;
}

bool DesktopSecrets::controlsOnConnect(const ServerProfile &profile) const
{
    return m_options.value(slotName(profile.id) + u"/controls").toString() == account(profile);
}

void DesktopSecrets::setControlsOnConnect(const ServerProfile &profile, const bool enabled)
{
    const QString key = slotName(profile.id) + u"/controls";
    if (enabled)
        m_options.setValue(key, account(profile));
    else
        m_options.remove(key);
    m_options.sync();
    if (m_options.status() != QSettings::NoError)
        emit storageError(tr("Could not save the connection preference."));
}

void DesktopSecrets::clearControls(const QUuid &id)
{
    m_options.remove(slotName(id) + u"/controls");
    m_options.sync();
}

void DesktopSecrets::erase(const QString &key)
{
    if (key.isEmpty())
        return;
#ifdef QBITRELAY_KEYCHAIN
    auto *job = new QKeychain::DeletePasswordJob(SERVICE, this);
    connect(job, &QKeychain::Job::finished, this, [this, job]
    {
        if ((job->error() != QKeychain::NoError) && (job->error() != QKeychain::EntryNotFound))
            emit storageError(tr("Could not remove the old password from the system keychain. Remove it there manually."));
    });
    startJob(job, key);
#else
    emit storageError(tr("This build cannot remove passwords from the system keychain."));
#endif
}

void DesktopSecrets::forget(const QUuid &id)
{
    m_memory.forget(id);
    m_pending.remove(id);
    const QString key = slotName(id) + u"/credential";
    const QString previous = m_options.value(key).toString();
    m_options.remove(key);
    m_options.sync();
    erase(previous);
}

void DesktopSecrets::remember(const ServerProfile &profile, const QString &password, const Storage storage)
{
    forget(profile.id);
    if ((storage == Storage::Once) || !m_memory.remember(profile, password) || (storage == Storage::Session))
        return;

#ifdef QBITRELAY_KEYCHAIN
    // Each write owns its own entry. An obsolete completion can only delete its own password.
    const QString key = account(profile) + u'-' + QUuid::createUuid().toString(QUuid::Id128);
    m_pending.insert(profile.id, key);
    auto *job = new QKeychain::WritePasswordJob(SERVICE, this);
    job->setTextData(password);
    connect(job, &QKeychain::Job::finished, this, [this, job, key, id = profile.id]
    {
        if (m_pending.value(id) != key)
        {
            if (job->error() == QKeychain::NoError)
                erase(key);
            return;
        }
        m_pending.remove(id);
        if (job->error() == QKeychain::NoError)
        {
            const QString field = slotName(id) + u"/credential";
            m_options.setValue(field, key);
            m_options.sync();
            if (m_options.status() == QSettings::NoError)
                return;
            m_options.remove(field);
            erase(key);
        }
        emit storageError(tr("Could not save the password in the system keychain. It will be remembered only until you quit."));
    });
    startJob(job, key);
#else
    emit storageError(tr("System keychain support is unavailable. The password will be remembered only until you quit."));
#endif
}

void DesktopSecrets::lookup(const ServerProfile &profile, QObject *context, Callback callback)
{
    if (!saved(profile))
        return m_memory.lookup(profile, context, std::move(callback));

#ifdef QBITRELAY_KEYCHAIN
    const QString field = slotName(profile.id) + u"/credential";
    const QString key = m_options.value(field).toString();
    auto *job = new QKeychain::ReadPasswordJob(SERVICE, this);
    connect(job, &QKeychain::Job::finished, context, [this, field, key, job, callback = std::move(callback)]
    {
        if ((m_options.value(field) != key) || (job->error() == QKeychain::EntryNotFound))
            callback(SecretStatus::Missing, {});
        else if (job->error() == QKeychain::NoError)
            callback(SecretStatus::Available, job->textData());
        else
            callback(SecretStatus::Denied, {});
    });
    // Connection::open publishes LookingUpPassword before a provider can reply.
    QTimer::singleShot(0, job, [job, key] { startJob(job, key); });
#else
    QTimer::singleShot(0, context, [callback = std::move(callback)] { callback(SecretStatus::Denied, {}); });
#endif
}
