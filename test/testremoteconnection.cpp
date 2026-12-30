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

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QSslConfiguration>
#include <QTemporaryDir>
#include <QTest>

#include "base/utils/password.h"
#include "desktop/connection.h"
#include "desktop/desktopsecrets.h"
#include "remotehttpserver.h"

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    using Response = RemoteHttpServer::Response;

    const Response LOGIN {204, {}, "Set-Cookie: custom_name=fixture; Path=/; HttpOnly\r\n"};
    const Response API {200, "2.16.2"};
    const Response APP {200, "v5.3.2"};

    ServerProfile makeProfile(const QUrl &url)
    {
        return {QUuid::createUuid(), u"Example"_s, url, u"client"_s};
    }

    // Two real files. The hybrid also has a padding entry between the two pieces.
    QByteArray selectionTorrent(const int version)
    {
        const QByteArray first = "test";
        const QByteArray second(16384, 'b');
        const auto sha256 = [](const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); };
        const auto sha1 = [](const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha1); };
        QByteArray data = "d4:infod";
        if (version != 1)
        {
            data += "9:file treed5:a.bind0:d6:lengthi4e11:pieces root32:" + sha256(first)
                    + "ee5:b.bind0:d6:lengthi16384e11:pieces root32:" + sha256(second) + "eee";
        }
        if (version != 2)
        {
            data += "5:filesld6:lengthi4e4:pathl5:a.binee";
            if (version == 3)
                data += "d4:attr1:p6:lengthi16380e4:pathl4:.pad5:16380ee";
            data += "d6:lengthi16384e4:pathl5:b.bineee";
        }
        if (version != 1)
            data += "12:meta versioni2e";
        data += "4:name4:set" + QByteArray::number(version) + "12:piece lengthi16384e";
        if (version == 1)
            data += "6:pieces40:" + sha1(first + second.first(16380)) + sha1(second.last(4));
        else if (version == 3)
            data += "6:pieces40:" + sha1(first + QByteArray(16380, 0)) + sha1(second);
        data += "7:privatei1eee";
        return data;
    }

    class Vault final : public SecretProvider
    {
    public:
        SecretStatus result = SecretStatus::Locked;
        int delayMs = 0;

        void lookup(const ServerProfile &, QObject *context, Callback callback) override
        {
            QTimer::singleShot(delayMs, context, [callback, status = result] { callback(status, {}); });
        }

        void forget(const QUuid &) override {}
    };

    struct Fixture
    {
        QTemporaryDir root;
        MemorySecrets secrets;
        ProfileStore profiles {root.path(), secrets};
        RemoteHttpServer server;
        ServerProfile profile;
        const QString password = QUuid::createUuid().toString(QUuid::WithoutBraces);

        bool init()
        {
            if (!root.isValid() || !profiles.load() || !server.listen(QHostAddress::LocalHost))
                return false;

            profile = makeProfile(server.endpoint(u"proxy/qbt"_s));
            return profiles.save(profile);
        }

        QString fileName() const
        {
            return root.filePath(u"qBitRelay/servers.json"_s);
        }
    };
}

class TestRemoteConnection final : public QObject
{
    Q_OBJECT

private slots:
    void featureOverrides()
    {
        const Features all = enabledFeatures({});
        QVERIFY(all.testFlag(Feature::Controls));
        QVERIFY(all.testFlag(Feature::Management));
        QCOMPARE(enabledFeatures(u"all"), Features {});
        QCOMPARE(enabledFeatures(u"unknown"), Features {});
        QCOMPARE(enabledFeatures(u"controls"), Feature::Sessions | Feature::Details);
        QCOMPARE(enabledFeatures(u"details, controls"), Features {Feature::Sessions});
        QCOMPARE(enabledFeatures(u"controls, details"), Features {Feature::Sessions});
        const auto limited = enabledFeatures(u"adds, management, preferences, browsing");
        QCOMPARE(limited, Feature::Sessions | Feature::Details | Feature::Controls);
    }

    void desktopAccess()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto profile = makeProfile(QUrl(u"https://example.invalid/"_s));
        QVERIFY(profile.normalize());
        DesktopSecrets secrets(root.path());
        QVERIFY(!secrets.controlsOnConnect(profile));
        secrets.setControlsOnConnect(profile, true);
        DesktopSecrets reopened(root.path());
        QVERIFY(reopened.controlsOnConnect(profile));
        auto changed = profile;
        changed.username += u'2';
        QVERIFY(!reopened.controlsOnConnect(changed));
        changed = profile;
        changed.endpoint.setHost(u"other.invalid"_s);
        QVERIFY(!reopened.controlsOnConnect(changed));
        DesktopSecrets separate(root.filePath(u"other"_s));
        QVERIFY(!separate.controlsOnConnect(profile));
        reopened.setControlsOnConnect(profile, false);
        QVERIFY(!secrets.controlsOnConnect(profile));
        changed = profile;
        changed.endpoint.setScheme(u"http"_s);
        changed.allowInsecureHttp = true;
        QVERIFY(changed.normalize());
        const QString value = QUuid::createUuid().toString();
        QCOMPARE(secrets.storage(changed), DesktopSecrets::Storage::Once);
        secrets.remember(changed, value, DesktopSecrets::Storage::Session);
        QCOMPARE(secrets.storage(changed), DesktopSecrets::Storage::Session);
        QCOMPARE(secrets.storage(profile), DesktopSecrets::Storage::Once);
        QCOMPARE(reopened.storage(changed), DesktopSecrets::Storage::Once);
        QVERIFY(!secrets.saved(changed));
        bool matched = false;
        secrets.lookup(changed, &secrets, [&](const SecretStatus status, const QString &result)
        {
            matched = (status == SecretStatus::Available) && (value == result);
        });
        QTRY_VERIFY(matched);
        secrets.remember(changed, value, DesktopSecrets::Storage::Once);
        QCOMPARE(secrets.storage(changed), DesktopSecrets::Storage::Once);
        bool missing = false;
        secrets.lookup(changed, &secrets, [&](const SecretStatus status, const QString &)
        {
            missing = (status == SecretStatus::Missing);
        });
        QTRY_VERIFY(missing);
        QVERIFY(!secrets.saved(changed));
    }

    void desktopKeychain_data()
    {
        QTest::addColumn<bool>("http");
        QTest::newRow("https") << false;
        QTest::newRow("http-with-consent") << true;
    }

    void desktopKeychain()
    {
        QFETCH(bool, http);
        const int mode = qEnvironmentVariableIntValue("QBITRELAY_TEST_ISOLATED_KEYCHAIN");
        if ((mode != 1) && (mode != 2))
            QSKIP("Requires a disposable OS keychain.");
        QVERIFY(DesktopSecrets::supportsKeychain());
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto profile = makeProfile(QUrl(http ? u"http://example.invalid/"_s : u"https://example.invalid/"_s));
        profile.allowInsecureHttp = http;
        QVERIFY(profile.normalize());
        const QString value = QUuid::createUuid().toString();
        {
            DesktopSecrets secrets(root.path());
            QSignalSpy failures(&secrets, &DesktopSecrets::storageError);
            secrets.remember(profile, value, DesktopSecrets::Storage::Keychain);
            QTRY_VERIFY_WITH_TIMEOUT(secrets.saved(profile) || !failures.isEmpty(), 10000);
            if (mode == 2)
            {
                QVERIFY(!secrets.saved(profile));
                QCOMPARE(secrets.storage(profile), DesktopSecrets::Storage::Session);
                QCOMPARE(failures.size(), 1);
                bool inMemory = false;
                secrets.lookup(profile, &secrets, [&](const SecretStatus status, const QString &result)
                {
                    inMemory = (status == SecretStatus::Available) && (value == result);
                });
                QTRY_VERIFY(inMemory);
                return;
            }
            QVERIFY(failures.isEmpty());
            QFile settings(root.filePath(u"qBitRelay/access.ini"_s));
            QVERIFY(settings.open(QIODevice::ReadOnly));
            const QByteArray data = settings.readAll();
            QVERIFY(!data.contains(value.toUtf8()));
            QVERIFY(!data.contains("example.invalid"));
        }
        DesktopSecrets reopened(root.path());
        QCOMPARE(reopened.storage(profile), DesktopSecrets::Storage::Keychain);
        auto changed = profile;
        changed.endpoint.setScheme(http ? u"https"_s : u"http"_s);
        changed.allowInsecureHttp = !http;
        QVERIFY(changed.normalize());
        QCOMPARE(reopened.storage(changed), DesktopSecrets::Storage::Once);
        QSignalSpy failures(&reopened, &DesktopSecrets::storageError);
        bool matched = false;
        reopened.lookup(profile, &reopened, [&](const SecretStatus status, const QString &result)
        {
            matched = (status == SecretStatus::Available) && (value == result);
        });
        QTRY_VERIFY_WITH_TIMEOUT(matched, 10000);
        reopened.forget(profile.id);
        QVERIFY(!reopened.saved(profile));
        QCOMPARE(reopened.storage(profile), DesktopSecrets::Storage::Once);
        QTRY_VERIFY_WITH_TIMEOUT(reopened.children().isEmpty(), 10000);
        QVERIFY(failures.isEmpty());
    }

    void profileValidation()
    {
        for (const auto &url : {u"file:///tmp/x"_s, u"//host/prefix"_s, u"https://user@host/"_s,
                u"https://user:pass@host/"_s, u"https://@host/"_s, u"https://host:0/"_s,
                u"https://host/?x=1"_s, u"https://host/#x"_s, u"https://host/a/../b"_s,
                u"https://host/%2E%2e/"_s, u"https://host/%252e%252e/"_s, u"https://host/a//b"_s,
                u"https://host/a%2fb"_s, u"https://host/a%5cb"_s, u"https://host/%0a"_s,
                u"http://example.invalid/"_s})
        {
            auto profile = makeProfile(QUrl(url, QUrl::StrictMode));
            QVERIFY2(!profile.normalize(), qPrintable(url));
        }

        auto insecure = makeProfile(QUrl(u"http://example.invalid/x"_s));
        MemorySecrets secrets;
        const QString value = QUuid::createUuid().toString();
        QVERIFY(!secrets.remember(insecure, value));
        insecure.allowInsecureHttp = true;
        QVERIFY(insecure.normalize());
        QCOMPARE(insecure.endpoint.path(), u"/x/"_s);
        QVERIFY(secrets.remember(insecure, value));
        insecure.authentication = Authentication::Anonymous;
        insecure.username.clear();
        QVERIFY(insecure.normalize());
        QVERIFY(!secrets.remember(insecure, value));
        auto ipv6 = makeProfile(QUrl(u"http://[::1]:8080"_s));
        QVERIFY(ipv6.normalize());
        QCOMPARE(ipv6.endpoint.path(), u"/"_s);
        QVERIFY(!secrets.remember(ipv6, value));
    }

    void recentServerFolders()
    {
        Fixture f;
        QVERIFY(f.init());
        const auto id = f.profile.id;
        f.profiles.rememberFolder(id, u"../outside"_s, true);
        QVERIFY(f.profiles.recentFolders(id).isEmpty());
        f.profiles.rememberFolder(id, u"/library"_s, true);
        f.profiles.rememberFolder(id, u"/sample"_s, false);
        f.profiles.rememberFolder(id, u"/sample"_s, false);
        QCOMPARE(f.profiles.recentFolders(id), QStringList({u"/sample"_s, u"/library"_s}));
        ProfileStore reopened {f.root.path(), f.secrets};
        QVERIFY(reopened.load());
        QCOMPARE(reopened.recentFolders(id), QStringList {u"/library"_s});
        auto second = makeProfile(QUrl(u"https://example.invalid/another"_s));
        QVERIFY(f.profiles.save(second));
        QVERIFY(f.profiles.recentFolders(second.id).isEmpty());
        for (int i = 0; i < 10; ++i)
            f.profiles.rememberFolder(second.id, u"/temp/%1"_s.arg(i), true);
        QCOMPARE(f.profiles.recentFolders(second.id).size(), 8);
        f.profiles.clearFolders(second.id);
        QVERIFY(f.profiles.recentFolders(second.id).isEmpty());
        f.profile.endpoint.setPath(u"/new/"_s);
        QVERIFY(f.profiles.save(f.profile));
        QVERIFY(f.profiles.recentFolders(id).isEmpty());
        QVERIFY(reopened.recentFolders(id).isEmpty());
    }

    void profileStorage()
    {
        Fixture f;
        QVERIFY(f.init());
        ServerProfile profile = makeProfile(QUrl(u"https://example.invalid/my%20server"_s));
        QVERIFY(f.profiles.save(profile));
        QVERIFY(f.secrets.remember(profile, f.password));
        QVERIFY(f.profiles.load());
        QCOMPARE(f.profiles.profiles().size(), 2);
        profile = f.profiles.find(profile.id).value();
        QCOMPARE(profile.endpoint.toEncoded(), QByteArray("https://example.invalid/my%20server/"));
        QFile file {f.fileName()};
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto data = file.readAll();
        file.close();
        QVERIFY(!data.contains(f.password.toUtf8()));
        QVERIFY(!data.contains("cookie"));
        QVERIFY(!data.contains("token"));

        QSignalSpy invalidated {&f.profiles, &ProfileStore::invalidated};
        profile.label = u"Renamed"_s;
        QVERIFY(f.profiles.save(profile));
        QCOMPARE(invalidated.size(), 0);

        std::optional<SecretStatus> result;
        const auto read = [&](const ServerProfile &account)
        {
            result.reset();
            f.secrets.lookup(account, this, [&](const SecretStatus status, const QString &password)
            {
                result = status;
                if (status == SecretStatus::Available)
                    QVERIFY(password == f.password);
            });
            QVERIFY(!result);
        };
        read(profile);
        QTRY_VERIFY(result);
        QCOMPARE(*result, SecretStatus::Available);
        auto changed = profile;
        changed.endpoint.setPath(u"/other/"_s);
        QVERIFY(f.profiles.save(changed));
        QCOMPARE(invalidated.size(), 1);
        read(profile);
        QTRY_VERIFY(result);
        QCOMPARE(*result, SecretStatus::Missing);

        QVERIFY(f.secrets.remember(changed, f.password));
        QVERIFY(f.profiles.remove(profile.id));
        QCOMPARE(invalidated.size(), 2);
        read(changed);
        QTRY_VERIFY(result);
        QCOMPARE(*result, SecretStatus::Missing);
        QVERIFY(f.profiles.load());
        QCOMPARE(f.profiles.profiles().size(), 1);
        QVERIFY(!f.profiles.find(profile.id));
    }

    void migrationAndInvalidData()
    {
        Fixture f;
        QVERIFY(f.init());
        QFile file {f.fileName()};
        const auto write = [&file](const QByteArray &data)
        {
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(data), data.size());
            file.close();
        };
        const QJsonObject entry {{u"id"_s, f.profile.id.toString()}, {u"label"_s, f.profile.label},
                {u"url"_s, f.profile.endpoint.toString()}, {u"username"_s, f.profile.username}};
        QJsonObject root {{u"version"_s, 1}, {u"profiles"_s, QJsonArray {entry}}};
        write(QJsonDocument(root).toJson());
        QVERIFY(f.profiles.load());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value(u"version").toInt(), 2);
        file.close();
        QCOMPARE(f.profiles.find(f.profile.id)->authentication, Authentication::Password);

        root.insert(u"profiles"_s, QJsonArray {entry, entry});
        write(QJsonDocument(root).toJson());
        QVERIFY(!f.profiles.load());
        root.insert(u"version"_s, 99);
        root.insert(u"profiles"_s, QJsonArray {});
        const auto future = QJsonDocument(root).toJson();
        write(future);
        QVERIFY(!f.profiles.load());
        QVERIFY(!f.profiles.save(f.profile));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), future);
        file.close();
        write("{");
        QVERIFY(!f.profiles.load());
    }

    void passwordPrompt()
    {
        QTemporaryDir root;
        Vault vault;
        ProfileStore profiles {root.path(), vault};
        QVERIFY(root.isValid() && profiles.load());
        const auto profile = makeProfile(QUrl(u"https://example.invalid/"_s));
        QVERIFY(profiles.save(profile));
        Connection connection {profiles};
        connection.open(profile.id);
        QCOMPARE(connection.status().state, State::LookingUpPassword);
        QTRY_COMPARE(connection.status().state, State::PasswordRequired);
        QCOMPARE(connection.status().failure, Failure::VaultLocked);
        vault.result = SecretStatus::Denied;
        connection.open(profile.id);
        QTRY_COMPARE(connection.status().failure, Failure::VaultDenied);
        vault.delayMs = 60;
        connection.open(profile.id);
        profiles.forget(profile.id);
        QTest::qWait(100);
        QCOMPARE(connection.status().state, State::Idle);
        connection.open(QUuid::createUuid());
        QCOMPARE(connection.status().failure, Failure::UnknownProfile);
    }

    void rememberedHttp()
    {
        Fixture f;
        QVERIFY(f.init());
        Connection connection {f.profiles};
        connection.open(f.profile.id);
        QCOMPARE(connection.status().state, State::PasswordRequired);
        QVERIFY(!f.secrets.remember(f.profile, f.password));

        f.profile.allowInsecureHttp = true;
        QVERIFY(f.profiles.save(f.profile));
        connection.open(f.profile.id);
        QTRY_COMPARE(connection.status().state, State::PasswordRequired);
        QVERIFY(f.server.requests.isEmpty());

        QVERIFY(f.secrets.remember(f.profile, f.password));
        f.server.responses = {LOGIN, API, APP, {200}};
        connection.open(f.profile.id);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        QCOMPARE(f.server.requests.size(), 3);
        QCOMPARE(f.server.requests.first().line, "POST /proxy/qbt/api/v2/auth/login HTTP/1.1");
        QVERIFY(f.server.requests.first().body == ("username=client&password=" + f.password.toLatin1()));
        connection.close();
        QTRY_COMPARE(f.server.requests.size(), 4);

        // Revocation must cancel a pending lookup and discard the password even after re-enabling HTTP.
        connection.open(f.profile.id);
        QCOMPARE(connection.status().state, State::LookingUpPassword);
        f.profile.allowInsecureHttp = false;
        QVERIFY(f.profiles.save(f.profile));
        QCOMPARE(connection.status().state, State::Idle);
        connection.open(f.profile.id);
        QCOMPARE(connection.status().state, State::PasswordRequired);
        f.profile.allowInsecureHttp = true;
        QVERIFY(f.profiles.save(f.profile));
        connection.open(f.profile.id);
        QTRY_COMPARE(connection.status().state, State::PasswordRequired);
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QCOMPARE(f.server.requests.size(), 4);
    }

    void negotiation_data()
    {
        QTest::addColumn<bool>("legacy");
        QTest::addColumn<QByteArray>("api");
        QTest::newRow("legacy") << true << QByteArray("2.11.2");
        QTest::newRow("modern") << false << QByteArray("2.16.2");
        QTest::newRow("newer") << false << QByteArray("2.17.0");
    }

    void negotiation()
    {
        QFETCH(bool, legacy);
        QFETCH(QByteArray, api);
        Fixture f;
        QVERIFY(f.init());
        f.profile.username = u"Ü +&=%"_s;
        QVERIFY(f.profiles.save(f.profile));
        const auto login = legacy ? Response {200, "Ok.", "Set-Cookie: SID=fixture; Path=/proxy/qbt/; HttpOnly\r\n"} : LOGIN;
        f.server.responses = {login, {200, api}, APP, {200}};
        Connection connection {f.profiles};
        connection.open(f.profile.id);
        QCOMPARE(connection.status().state, State::PasswordRequired);
        const QString password = f.password + u" +&=%č"_s;
        connection.open(f.profile.id, password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        const auto &info = connection.status().server;
        QCOMPARE(info.applicationVersion, u"v5.3.2"_s);
        QCOMPARE(info.apiVersion.toString().toLatin1(), api);
        QVERIFY(info.canReadMainData);
        QCOMPARE(info.hasSessionState, (api == "2.16.2"));
        QCOMPARE(info.newerThanTested, (api == "2.17.0"));

        const auto &requests = f.server.requests;
        QCOMPARE(requests.size(), 3);
        QCOMPARE(requests[0].line, QByteArray("POST /proxy/qbt/api/v2/auth/login HTTP/1.1"));
        QVERIFY(requests[0].body == ("username=%C3%9C%20%2B%26%3D%25&password=" + f.password.toLatin1()
                + "%20%2B%26%3D%25%C4%8D"));
        QCOMPARE(requests[0].headers.value("origin"), f.profile.endpoint.adjusted(QUrl::RemovePath).toEncoded());
        QCOMPARE(requests[0].headers.value("content-type"), QByteArray("application/x-www-form-urlencoded"));
        QVERIFY(!requests[0].headers.contains("cookie"));
        QCOMPARE(requests[1].line, QByteArray("GET /proxy/qbt/api/v2/app/webapiVersion HTTP/1.1"));
        QCOMPARE(requests[2].line, QByteArray("GET /proxy/qbt/api/v2/app/version HTTP/1.1"));
        QVERIFY(requests[1].headers.value("cookie") == (legacy ? "SID=fixture" : "custom_name=fixture"));
        QVERIFY(requests[2].headers.value("cookie") == requests[1].headers.value("cookie"));
        connection.close();
        QCOMPARE(connection.status().state, State::Idle);
        QTRY_COMPARE(requests.size(), 4);
        QCOMPARE(requests[3].line, QByteArray("POST /proxy/qbt/api/v2/auth/logout HTTP/1.1"));
        QVERIFY(requests[3].headers.contains("cookie"));
    }

    void rejection_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArray>("headers");
        QTest::addColumn<Failure>("failure");
        QTest::newRow("legacy") << 200 << QByteArray("Fails.") << QByteArray() << Failure::InvalidCredentials;
        QTest::newRow("unauthorized") << 401 << QByteArray() << QByteArray() << Failure::InvalidCredentials;
        QTest::newRow("banned") << 403 << QByteArray("IP banned") << QByteArray() << Failure::AccessDenied;
        QTest::newRow("html") << 200 << QByteArray("<html>login</html>") << QByteArray() << Failure::UnexpectedResponse;
        QTest::newRow("html-type") << 200 << QByteArray("Ok.") << QByteArray("Content-Type: text/html\r\n") << Failure::UnexpectedResponse;
        QTest::newRow("no-cookie") << 204 << QByteArray() << QByteArray() << Failure::InvalidCredentials;
        QTest::newRow("wrong-path") << 204 << QByteArray() << QByteArray("Set-Cookie: a=b; Path=/other\r\n") << Failure::InvalidCredentials;
        QTest::newRow("oversize") << 200 << QByteArray(65536, 'x') << QByteArray() << Failure::ResponseTooLarge;
        QTest::newRow("redirect") << 307 << QByteArray() << QByteArray("Location: /wrong\r\n") << Failure::Redirect;
        QTest::newRow("server") << 503 << QByteArray() << QByteArray() << Failure::Server;
        QTest::newRow("disconnect") << 0 << QByteArray() << QByteArray() << Failure::Network;
        QTest::newRow("long-cooldown") << 429 << QByteArray() << QByteArray("Retry-After: 120\r\n") << Failure::RateLimited;
    }

    void rejection()
    {
        QFETCH(int, code);
        QFETCH(QByteArray, body);
        QFETCH(QByteArray, headers);
        QFETCH(Failure, failure);
        Fixture f;
        QVERIFY(f.init());
        f.server.responses = {{code, body, headers}};
        Connection connection {f.profiles};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Failed);
        // A dropped login must not be retried by the transport, even on older Qt.
        QCOMPARE(f.server.requests.size(), 1);
        QCOMPARE(connection.status().failure, failure);
        QVERIFY(!connection.status().server.canReadMainData);
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
    }

    void incompatibleVersions()
    {
        Fixture f;
        QVERIFY(f.init());
        Connection connection {f.profiles};
        for (const auto &version : {"2.11.1", "3.0", "1.22", "2.16.xyz", "2.16.2<html>", ""})
        {
            f.server.responses = {LOGIN, {200, version}};
            connection.open(f.profile.id, f.password);
            QTRY_COMPARE(connection.status().state, State::Failed);
            QVERIFY((connection.status().failure == Failure::UnsupportedVersion)
                    || (connection.status().failure == Failure::UnexpectedResponse));
        }
        f.server.responses = {LOGIN, API, {200, "<html>"}};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().failure, Failure::UnexpectedResponse);
        QVERIFY(!connection.status().server.canReadMainData);
    }

    void cookieIsolation()
    {
        Fixture f;
        QVERIFY(f.init());
        auto other = makeProfile(f.profile.endpoint);
        other.username.clear();
        other.authentication = Authentication::Anonymous;
        QVERIFY(f.profiles.save(other));
        f.server.responses = {LOGIN, API, APP, {204}, API, APP};
        Connection connection {f.profiles};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.close();
        QTRY_COMPARE(f.server.requests.size(), 4);
        connection.open(other.id);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        QCOMPARE(connection.status().profileId, other.id);
        QCOMPARE(f.server.requests.size(), 6);
        for (int i = 4; i < 6; ++i)
        {
            QVERIFY(!f.server.requests[i].headers.contains("cookie"));
            QVERIFY(f.server.requests[i].body.isEmpty());
        }
        QVERIFY(f.profiles.remove(other.id));
        QCOMPARE(connection.status().state, State::Idle);
    }

    void expiry_data()
    {
        QTest::addColumn<int>("code");
        QTest::newRow("unauthorized") << 401;
        QTest::newRow("forbidden") << 403;
    }

    void expiry()
    {
        QFETCH(int, code);
        Fixture f;
        QVERIFY(f.init());
        Connection connection {f.profiles};
        f.server.responses = {LOGIN, {code}, LOGIN, API, APP, {code}, LOGIN, {code}};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        QCOMPARE(f.server.requests.size(), 5);
        QVERIFY(!f.server.requests[2].headers.contains("cookie"));
        connection.refresh();
        QTRY_COMPARE(connection.status().state, State::Failed);
        QCOMPARE(f.server.requests.size(), 8);
        QVERIFY(!connection.status().server.canReadMainData);
    }

    void backoff()
    {
        Fixture f;
        QVERIFY(f.init());
        Connection connection {f.profiles, nullptr, {1500, 20, 2}};
        QSignalSpy changes {&connection, &Connection::changed};
        f.server.responses = {{429, {}, "Retry-After: 1\r\n"}, LOGIN, {503}, LOGIN, API, APP};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Backoff);
        QCOMPARE(connection.status().retryAfterMs, 1000);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        QCOMPARE(f.server.requests.size(), 6);
        QCOMPARE(connection.status().attempt, 3);
        int pauses = 0;
        for (const auto &entry : std::as_const(changes))
        {
            if (entry.first().value<ConnectionStatus>().state == State::Backoff)
                ++pauses;
        }
        QCOMPARE(pauses, 2);

        f.server.responses = {{500}, LOGIN, {500}, LOGIN, {500}};
        connection.refresh();
        QTRY_COMPARE(connection.status().state, State::Failed);
        QCOMPARE(connection.status().failure, Failure::Server);
        QCOMPARE(f.server.requests.size(), 11);
    }

    void timeoutAndCancellation()
    {
        Fixture f;
        QVERIFY(f.init());
        Connection connection {f.profiles, nullptr, {200, 30, 2}};
        auto slow = LOGIN;
        slow.delayMs = 600;
        f.server.responses = {slow};
        bool responsive = false;
        connection.open(f.profile.id, f.password);
        QTimer::singleShot(20, this, [&responsive] { responsive = true; });
        QTRY_COMPARE(connection.status().failure, Failure::Timeout);
        QVERIFY(responsive);
        QCOMPARE(f.server.requests.size(), 1);

        f.server.responses = {slow, LOGIN, API, APP};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(f.server.requests.size(), 2);
        const auto oldGeneration = connection.status().generation;
        f.profile.username = u"new user"_s;
        QVERIFY(f.profiles.save(f.profile));
        QCOMPARE(connection.status().state, State::Idle);
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        QVERIFY(connection.status().generation > oldGeneration);
        QTest::qWait(650);
        QCOMPARE(connection.status().state, State::Negotiated);
        QCOMPARE(f.server.requests.size(), 5);
    }

    void commands_data()
    {
        QTest::addColumn<Action>("action");
        QTest::addColumn<QByteArray>("method");
        const auto row = [](const Action action, const char *path)
        {
            QTest::newRow((action == Action::UploadTorrent) ? "upload" : path) << action << QByteArray(path);
        };
        row(Action::Start, "torrents/start");
        row(Action::Stop, "torrents/stop");
        row(Action::QueueUp, "torrents/increasePrio");
        row(Action::QueueDown, "torrents/decreasePrio");
        row(Action::QueueTop, "torrents/topPrio");
        row(Action::QueueBottom, "torrents/bottomPrio");
        row(Action::DownloadLimit, "torrents/setDownloadLimit");
        row(Action::UploadLimit, "torrents/setUploadLimit");
        row(Action::AddTag, "torrents/addTags");
        row(Action::RemoveTag, "torrents/removeTags");
        row(Action::FilePriority, "torrents/filePrio");
        row(Action::Recheck, "torrents/recheck");
        row(Action::Reannounce, "torrents/reannounce");
        row(Action::AddMagnet, "torrents/add");
        row(Action::UploadTorrent, "torrents/add");
        row(Action::PauseSession, "transfer/pauseSession");
        row(Action::ResumeSession, "transfer/resumeSession");
    }

    void commands()
    {
        QFETCH(Action, action);
        QFETCH(QByteArray, method);
        Fixture f;
        QVERIFY(f.init());
        const QString key(40, u'a');
        const auto hash = key.toLatin1();
        const auto paused = (action == Action::ResumeSession);
        const QByteArray full = "{\"rid\":8,\"full_update\":true,\"server_state\":{\"refresh_interval\":5000,\"queueing\":true,\"session_state\":"
                + QByteArray(paused ? "true" : "false") + "},\"torrents\":{\"" + hash + "\":{\"name\":\"sample\",\"state\":\"stoppedDL\",\"priority\":2,\"dl_limit\":-1,\"up_limit\":-1}}}";
        f.server.responses = {LOGIN, API, APP, {200, full}};
        Connection connection {f.profiles, nullptr, {300, 10, 0}};
        SyncToken committed;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token)
        {
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);

        Command command {action, {{key, 1}}};
        QByteArray expected = "hashes=" + hash;
        QByteArray added;
        QByteArray fileBytes;
        const QString tag = u"A + B&é"_s;
        QByteArray state = (action == Action::Stop) ? "stoppedDL" : "stalledDL";
        QByteArray priority = ((action == Action::QueueDown) || (action == Action::QueueBottom)) ? "3" : "1";
        QByteArray tags = (action == Action::AddTag) ? tag.toUtf8() : QByteArray();
        if ((action == Action::AddTag) || (action == Action::RemoveTag))
        {
            command.text = tag;
            expected += "&tags=A%20%2B%20B%26%C3%A9";
        }
        else if ((action == Action::DownloadLimit) || (action == Action::UploadLimit))
        {
            command.previousRates.insert(key, -1);
            command.value = 1024;
            expected += "&limit=1024";
        }
        else if (action == Action::FilePriority)
        {
            f.server.responses.append({200, R"([{"index":0,"name":"pair/0","size":10,"priority":1},{"index":1,"name":"pair/1","size":10,"priority":1}])"});
            QSignalSpy details {&connection, &Connection::detailReceived};
            connection.selectDetail(key, Detail::Files);
            QTRY_COMPARE(details.size(), 1);
            command.files = {1, 0};
            command.value = 6;
            expected = "hash=" + hash + "&id=1%7C0&priority=6";
        }
        else if ((action == Action::PauseSession) || (action == Action::ResumeSession))
        {
            command.targets.clear();
            expected.clear();
        }
        else if ((action == Action::AddMagnet) || (action == Action::UploadTorrent))
        {
            command.targets.clear();
            command.serverPath = u"Z:/a + b&c"_s;
            command.add = {u"Movie & 1"_s, {}, {tag, u"two"_s}, u"Subfolder"_s, false, true, true, true};
            if (action == Action::AddMagnet)
            {
                added = QByteArray(40, 'b');
                command.text = u"magnet:?xt=urn:btih:"_s + QString::fromLatin1(added) + u"&dn=Test+1";
                expected = "urls=magnet%3A%3Fxt%3Durn%3Abtih%3A" + added
                        + "%26dn%3DTest%2B1&stopped=true&autoTMM=false&savepath=Z%3A%2Fa%20%2B%20b%26c"
                          "&tags=A%20%2B%20B%26%C3%A9%2Ctwo&rename=Movie%20%26%201&contentLayout=Subfolder"
                          "&sequentialDownload=true&firstLastPiecePrio=true&addToTopOfQueue=true";
            }
            else
            {
                const QByteArray info = "d6:lengthi10e4:name10:sample.bin12:piece lengthi16384e6:pieces20:"
                        + QCryptographicHash::hash("local data", QCryptographicHash::Sha1) + "7:privatei1ee";
                added = QCryptographicHash::hash(info, QCryptographicHash::Sha1).toHex();
                fileBytes = "d4:info" + info + "e";
                command.text = f.root.filePath(u"private-name.torrent"_s);
                QFile file(command.text);
                QVERIFY(file.open(QIODevice::WriteOnly));
                QCOMPARE(file.write(fileBytes), fileBytes.size());
                file.close();
                Submission request;
                command.add.previewId = QString(40, u'f');
                MainDataSnapshot snapshot;
                snapshot.serverState.queueing = true;
                QCOMPARE(prepare(command, snapshot, {}, request), Outcome::Invalid);
                QVERIFY(request.body.isEmpty());
                command.add.previewId = QString::fromLatin1(added);
                QCOMPARE(prepare(command, snapshot, {}, request), Outcome::Sending);
            }
        }

        QVERIFY(!connection.submit(committed, command));
        connection.setControlsEnabled(true);
        auto stale = committed;
        ++stale.generation;
        QVERIFY(!connection.submit(stale, command));
        stale = committed;
        ++stale.attempt;
        QVERIFY(!connection.submit(stale, command));
        stale = committed;
        stale.profileId = QUuid::createUuid();
        QVERIFY(!connection.submit(stale, command));

        QSignalSpy results {&connection, &Connection::commandChanged};
        const auto send = [&](const Response &response, const Outcome outcome)
        {
            const auto first = f.server.requests.size();
            results.clear();
            f.server.responses.prepend(response);
            if (isRateAction(action))
                f.server.responses.prepend({200, "[{\"hash\":\"" + hash + "\",\"dl_limit\":-1,\"up_limit\":-1}]"});
            QVERIFY(connection.submit(committed, command));
            QVERIFY(!connection.submit(committed, command));
            QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 2000);
            QVERIFY(!connection.commandPending());
            const auto result = results.last().first().value<CommandResult>();
            QCOMPARE(result.id, results.first().first().value<CommandResult>().id);
            QCOMPARE(result.outcome, outcome);
            const auto write = first + isRateAction(action);
            QVERIFY(f.server.requests.size() > write);
            if (isRateAction(action))
                QCOMPARE(f.server.requests.at(first).line, "GET /proxy/qbt/api/v2/torrents/info?hashes=" + hash + " HTTP/1.1");
            const auto &request = f.server.requests.at(write);
            QCOMPARE(request.line, "POST /proxy/qbt/api/v2/" + method + " HTTP/1.1");
            QCOMPARE(request.headers.value("cookie"), f.server.requests.at(3).headers.value("cookie"));
            if (action == Action::UploadTorrent)
            {
                QVERIFY(request.headers.value("content-type").startsWith("multipart/form-data; boundary="));
                QVERIFY(request.body.contains(fileBytes));
                QVERIFY(request.body.contains("name=\"rename\"\r\n\r\nMovie & 1"));
                QVERIFY(request.body.contains(QByteArray("name=\"tags\"\r\n\r\n" + tag.toUtf8() + ",two")));
                QVERIFY(request.body.contains("name=\"contentLayout\"\r\n\r\nSubfolder"));
                QVERIFY(request.body.contains("name=\"sequentialDownload\"\r\n\r\ntrue"));
                QVERIFY(request.body.contains("name=\"firstLastPiecePrio\"\r\n\r\ntrue"));
                QVERIFY(request.body.contains("name=\"addToTopOfQueue\"\r\n\r\ntrue"));
                QVERIFY(!request.body.contains("private-name"));
                QVERIFY(request.body.contains("Z:/a + b&c"));
                QVERIFY(request.body.contains("name=\"stopped\"\r\n\r\ntrue"));
                QVERIFY(QFileInfo::exists(command.text));
            }
            else
                QCOMPARE(request.body, expected);
        };
        send({409}, Outcome::Rejected);
        send({200, {}, {}, 800}, Outcome::Unknown);
        send({0}, Outcome::Unknown);
        send({302, {}, "Location: /wrong\r\n"}, Outcome::Unknown);
        const bool accepted = (action == Action::Recheck) || (action == Action::Reannounce);
        if (!accepted)
        {
            const QByteArray row = "\"" + hash + "\":{\"state\":\"" + state + "\",\"priority\":" + priority
                    + ",\"tags\":\"" + tags + "\",\"dl_limit\":1024,\"up_limit\":1024}";
            f.server.responses.append({200, "{\"rid\":9,\"torrents\":{" + row
                    + (added.isEmpty() ? QByteArray() : ",\"" + added + "\":{\"name\":\"new\",\"state\":\"stoppedDL\"}")
                    + "},\"server_state\":{\"session_state\":" + (paused ? "false" : "true") + "}}"});
            if (action == Action::FilePriority)
                f.server.responses.append({200, R"([{"index":0,"name":"pair/0","size":10,"priority":6},{"index":1,"name":"pair/1","size":10,"priority":6}])"});
        }
        if (!added.isEmpty())
            send({200, "{\"success_count\":1,\"failure_count\":0,\"pending_count\":0,\"added_torrent_ids\":[\"" + added + "\"]}"}, Outcome::Confirmed);
        else
            send({204}, accepted ? Outcome::Accepted : Outcome::Confirmed);

        int writes = 0;
        for (const auto &request : std::as_const(f.server.requests))
        {
            if (request.line.startsWith("POST ") && !request.line.contains("/auth/"))
                ++writes;
        }
        QCOMPARE(writes, 5);
        if (!added.isEmpty())
        {
            results.clear();
            QVERIFY(connection.submit(committed, command));
            QTRY_COMPARE(results.size(), 2);
            QCOMPARE(results.last().first().value<CommandResult>().outcome, Outcome::Duplicate);
        }
        connection.close();
        QVERIFY(!connection.controlsEnabled());
    }

    void incompleteCommands()
    {
        Fixture f;
        QVERIFY(f.init());
        const QString first(40, u'a');
        const QString second(40, u'b');
        const Response full {200, R"({"rid":1,"full_update":true,"server_state":{"refresh_interval":5000},"torrents":{)"
                R"("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"first","state":"stoppedDL"},)"
                R"("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb":{"name":"second","state":"stoppedDL"}}})"};
        f.server.responses = {LOGIN, API, APP, full};
        Connection connection {f.profiles, nullptr, {350, 10, 0}};
        SyncToken committed;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token)
        {
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        connection.setControlsEnabled(true);
        const auto initial = committed;
        QSignalSpy operations {&connection, &Connection::commandChanged};
        const auto run = [&](const Command &command, const Outcome expected)
        {
            operations.clear();
            QVERIFY(connection.submit(committed, command));
            QVERIFY(operations.wait(2000));
            QCOMPARE(operations.size(), 2);
            QCOMPARE(operations.last().first().value<CommandResult>().outcome, expected);
        };
        run({Action::QueueUp, {{first, 1}}}, Outcome::Invalid);
        run({Action::FilePriority, {{first, 1}}, 1, {}, {0}}, Outcome::Invalid);
        run({Action::Start, {{first, 1}, {second, 2}}}, Outcome::Invalid);
        run({Action::AddMagnet, {}, 0, u"magnet:?xt=invalid"_s}, Outcome::Invalid);
        QCOMPARE(f.server.requests.size(), 4);

        // The confirmation poll schedules another read before the command times out.
        // Drain it before installing the next script, even on a busy event loop.
        f.server.responses = {{204}, {200, R"({"rid":2,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"state":"stalledDL"}}})"},
                {200, R"({"rid":3})"}};
        run({Action::Start, {{first, 1}, {second, 1}}}, Outcome::Partial);
        QTRY_COMPARE(committed.sequence, 3);
        QCOMPARE(f.server.requests.size(), 7);
        QCOMPARE(f.server.requests.last().line, "GET /proxy/qbt/api/v2/sync/maindata?rid=2 HTTP/1.1");
        QCOMPARE(operations.last().first().value<CommandResult>().unconfirmed, QStringList {second});
        QCOMPARE(f.server.requests.at(4).body, "hashes=" + first.toLatin1() + "%7C" + second.toLatin1());
        QVERIFY(!connection.submit(initial, {Action::Stop, {{first, 1}}}));

        f.server.responses = {{202, R"({"success_count":0,"pending_count":1,"failure_count":0,"added_torrent_ids":[]})"},
                {200, R"({"rid":4})"}, {200, R"({"rid":5})"}};
        run({Action::AddMagnet, {}, 0, u"magnet:?xt=urn:btih:"_s + QString(40, u'c')}, Outcome::Pending);
        QTRY_COMPARE(committed.sequence, 5);
        QCOMPARE(f.server.requests.size(), 10);
        QCOMPARE(f.server.requests.last().line, "GET /proxy/qbt/api/v2/sync/maindata?rid=4 HTTP/1.1");

        // A 401 on a later read may start a fresh login. It cannot replay the lost write.
        f.server.responses = {{0}, {401}, LOGIN, API, APP, full};
        run({Action::Stop, {{first, 1}}}, Outcome::Unknown);
        connection.refresh();
        QTRY_VERIFY((committed.attempt != initial.attempt) && (connection.status().state == State::Ready));
        QVERIFY(!connection.controlsEnabled());
        QCOMPARE(f.server.requests.size(), 16);
        QCOMPARE(f.server.requests.at(10).line, "POST /proxy/qbt/api/v2/torrents/stop HTTP/1.1");
        QCOMPARE(f.server.requests.at(11).line, "GET /proxy/qbt/api/v2/sync/maindata?rid=5 HTTP/1.1");
        int writes = 0;
        for (const auto &request : std::as_const(f.server.requests))
        {
            if (request.line.startsWith("POST /proxy/qbt/api/v2/torrents/"))
                ++writes;
        }
        QCOMPARE(writes, 3);
    }

    void serverPaths()
    {
        for (const auto &path : {u"/"_s, u"/media/春 + a&b"_s, u"D:\\"_s, u"d:/downloads/"_s,
                u"\\\\server\\share"_s, u"//server/share/test"_s})
            QVERIFY(ServerPath {path}.valid());
        for (const auto &path : {QString(), u"relative"_s, u"file:///tmp"_s, u"http://example.invalid"_s,
                u"//"_s, u"//host"_s, u"/dir//file"_s, u"/dir/../data"_s, u"/one\n/two"_s, u"/dir/\u202eexe"_s,
                u"D:relative"_s, u"C:\\..\\temp"_s, u"\\\\?\\C:\\temp"_s, u"//host/share/.."_s, u"D:/data:stream"_s})
            QVERIFY(!ServerPath {path}.valid());
        QCOMPARE(ServerPath {u"/downloads/"_s}.parent(), u"/"_s);
        QCOMPARE(ServerPath {u"C:\\downloads"_s}.parent(), u"C:\\"_s);
        QCOMPARE(ServerPath {u"\\\\host\\share\\folder"_s}.parent(), u"\\\\host\\share"_s);
        QVERIFY(ServerPath {u"\\\\host\\share"_s}.parent().isEmpty());
        QVERIFY(ServerPath {u"/"_s}.parent().isEmpty());
        QVERIFY(ServerPath {u"D:/"_s}.parent().isEmpty());

        const ServerPath root {u"Z:\\server"_s};
        const auto listing = inspectResponse(Query::Directories, R"(["Z:/server/ok","Z:\\server\\test"])", root);
        QVERIFY(listing.available);
        QCOMPARE(listing.directories.size(), 2);
        for (const auto &body : {"{}", "[null]", R"(["Z:/server2/other"])", R"(["Z:/server/deep/child"])", R"(["/local"])"})
            QVERIFY(!inspectResponse(Query::Directories, body, root).available);

        const auto limits = inspectResponse(Query::Limits,
                R"({"up_limit":1024,"dl_limit":null,"alt_up_limit":-1,"alt_dl_limit":0.5,"web_ui_port":1024,"autorun_enabled":true})");
        QCOMPARE(limits.limits.size(), 1);
        QCOMPARE(limits.limits.value(u"up_limit"_s), 1024);
        LimitChanges patch {limits.limits, limits.limits};
        QVERIFY(patch.form().isEmpty());
        patch.changes[u"up_limit"_s] = 1;
        QVERIFY(patch.form().isEmpty());
        patch.changes[u"up_limit"_s] = 0;
        QVERIFY(!patch.form().isEmpty());
        patch.baseline.insert(u"web_ui_port"_s, 1024);
        patch.changes.insert(u"web_ui_port"_s, 2048);
        QVERIFY(patch.form().isEmpty());
    }

    void labelValidation()
    {
        QVERIFY(!validName(u" "_s));
        QVERIFY(!validName(u"New\nName"_s));
        QVERIFY(!validName(QString(256, u'a')));
        QVERIFY(!validLabel(u"a,b"_s, true));
        QVERIFY(!validLabel(u"A/../B"_s, false));
        QVERIFY(validLabel(u"A/B"_s, false));

        MainDataSnapshot snapshot;
        Command change {Action::EditCategory, {}, 0, u"Test"_s};
        change.serverPath = u"/new + path"_s;
        auto &old = snapshot.categories[change.text];
        old.savePath = u"/old"_s;
        old.downloadPath = u"/incomplete"_s;
        change.categoryBefore = old;
        Submission request;
        QCOMPARE(prepare(change, snapshot, {}, request), Outcome::Invalid);
        change.reviewed = true;
        QCOMPARE(prepare(change, snapshot, {}, request), Outcome::Sending);
        QCOMPARE(request.body, "category=Test&savePath=%2Fnew%20%2B%20path&downloadPathEnabled=true&downloadPath=%2Fincomplete");
        QVERIFY(matchesReview(change, R"({"Test":{"name":"Test","savePath":"/old","download_path":"/incomplete"}})"));
        QVERIFY(!matchesReview(change, R"({"Test":{"name":"Test","savePath":"/old","download_path":false}})"));
        QVERIFY(!matchesReview(change, R"({"Test":{"name":"Test","savePath":"/old","download_path":"/incomplete"},"Test/Sub":{}})"));
        old.downloadPath = false;
        QCOMPARE(prepare(change, snapshot, {}, request), Outcome::Conflict);
        change.categoryBefore = old;
        QCOMPARE(prepare(change, snapshot, {}, request), Outcome::Sending);
        QVERIFY(request.body.endsWith("&downloadPathEnabled=false"));
        snapshot.categories.insert(u"Test/Sub"_s, {});
        QCOMPARE(prepare(change, snapshot, {}, request), Outcome::Conflict);
        snapshot.categories.remove(u"Test/Sub"_s);
        snapshot.torrents[u"unknown"_s].category = u"Test/Sub"_s;
        QCOMPARE(prepare(change, snapshot, {}, request), Outcome::Conflict);
        Command tag {Action::DeleteTag, {}, 0, u"Review"_s};
        tag.reviewed = true;
        snapshot.tags.insert(tag.text);
        QCOMPARE(prepare(tag, snapshot, {}, request), Outcome::Conflict);
        snapshot.torrents.clear();
        QCOMPARE(prepare(tag, snapshot, {}, request), Outcome::Sending);
        QVERIFY(!matchesReview(tag, "[]"));
        QVERIFY(!matchesReview(tag, R"(["Review",1])"));
        QVERIFY(matchesReview(tag, R"(["Review"])"));
    }

    void labelPreflight()
    {
        Fixture f;
        QVERIFY(f.init());
        f.server.responses = {LOGIN, API, APP,
            {200, R"({"rid":1,"full_update":true,"tags":["A + B"],"server_state":{"refresh_interval":5000}})"}};
        Connection connection {f.profiles, nullptr, {300, 10, 0}};
        SyncToken committed;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &)
        {
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        Command command {Action::DeleteTag, {}, 0, u"A + B"_s};
        command.reviewed = true;
        QVERIFY(!connection.submit(committed, command));
        connection.setControlsEnabled(true);
        QSignalSpy operations {&connection, &Connection::commandChanged};
        const auto run = [&](const QList<Response> &replies, const Outcome expected)
        {
            operations.clear();
            const auto before = f.server.requests.size();
            f.server.responses = replies;
            QVERIFY(connection.submit(committed, command));
            QTRY_COMPARE(operations.size(), 2);
            QCOMPARE(operations.last().first().value<CommandResult>().outcome, expected);
            QCOMPARE(f.server.requests.size(), before + replies.size());
            QCOMPARE(f.server.requests.at(before).line, "GET /proxy/qbt/api/v2/torrents/info?limit=1&tag=A%20%2B%20B HTTP/1.1");
            if (replies.size() > 1)
                QCOMPARE(f.server.requests.at(before + 1).line, "GET /proxy/qbt/api/v2/torrents/tags HTTP/1.1");
        };
        run({{200, "[{}]"}}, Outcome::Conflict);
        run({{200, "{}"}}, Outcome::Unavailable);
        run({{200, "[]"}, {200, "[]"}}, Outcome::Conflict);
        run({{200, "[]"}, {200, R"(["A + B"])"}, {0}}, Outcome::Unknown);
        QCOMPARE(f.server.requests.last().body, "tags=A%20%2B%20B");
        const auto count = f.server.requests.size();
        QTest::qWait(100);
        QCOMPARE(f.server.requests.size(), count);
    }

    void generalProperties()
    {
        DetailReader reader;
        const auto data = reader.parse(Detail::General, R"({"progress":0.5,"is_private":true,"comment":"ignored","dl_limit":"123"})");
        const auto lookup = [&data](const QStringView key)
        {
            for (int i = 0; i < generalFields().size(); ++i)
            {
                if (generalFields().at(i).key == key)
                    return data.rows.at(i).first();
            }
            return QVariant();
        };
        QCOMPARE(data.rows.size(), generalFields().size());
        QVERIFY(data.available);
        QVERIFY(lookup(u"private").toBool());
        QCOMPARE(lookup(u"progress").toDouble(), 0.5);
        QVERIFY(!lookup(u"comment").isValid());
        QVERIFY(!lookup(u"dl_limit").isValid());
        QVERIFY(!reader.parse(Detail::Files, R"([{"size":-1,"name":"file"}])").available);
        QVERIFY(!reader.parse(Detail::Files, R"([{"size":9223372036854775807,"name":"one"},{"size":1,"name":"two"}])").available);
        const auto files = reader.parse(Detail::Files, R"([{"index":1,"size":1,"name":"one","priority":1}])");
        QVERIFY(files.available && files.fileIds.isEmpty());
    }

    void contentRename()
    {
        Fixture f;
        QVERIFY(f.init());
        const QString id(40, u'a');
        const QJsonObject row {{u"hash"_s, id}, {u"name"_s, u"sample"_s}, {u"state"_s, u"stoppedDL"_s},
            {u"save_path"_s, u"/server"_s}, {u"content_path"_s, u"/server/sample"_s}, {u"download_path"_s, u""_s},
            {u"added_on"_s, 42}, {u"category"_s, u""_s}, {u"auto_tmm"_s, false}};
        const QJsonObject full {{u"rid"_s, 1}, {u"full_update"_s, true},
            {u"server_state"_s, QJsonObject {{u"refresh_interval"_s, 5000}}}, {u"torrents"_s, QJsonObject {{id, row}}}};
        const Response info {200, QJsonDocument(QJsonArray {row}).toJson()};
        const QByteArray files = R"([{"index":0,"size":4,"priority":1,"name":"root/a","availability":0.5,"piece_range":[1,3]},)"
                R"({"index":1,"size":6,"priority":1,"name":"root/b"},{"index":2,"size":1,"priority":1,"name":"rooted/c"}])";
        f.server.responses = {LOGIN, API, APP, {200, QJsonDocument(full).toJson()}, {200, files}};
        Connection connection {f.profiles};
        SyncToken committed;
        MainDataSnapshot snapshot;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &change)
        {
            snapshot.torrents.insert(change.torrents);
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        const auto torrent = snapshot.torrents.value(id);
        Command rename {Action::RenameFile, {{id, torrent.incarnation, TorrentReview::from(torrent)}}, 0, u"new + name"_s};
        rename.reviewed = true;
        rename.serverPath = u"root/a"_s;
        rename.fileLayout = {{u"root/a"_s, 4}, {u"root/b"_s, 6}, {u"rooted/c"_s, 1}};
        QVERIFY(!connection.submit(committed, rename));
        QVERIFY(!supportsCommand(rename.action, QVersionNumber(2, 17), {}));
        connection.setControlsEnabled(true);
        QSignalSpy operations {&connection, &Connection::commandChanged};
        QSignalSpy detail {&connection, &Connection::detailReceived};
        const auto run = [&](const Command &command, const QList<Response> &replies, const Outcome expected)
        {
            operations.clear();
            const auto first = f.server.requests.size();
            const auto priorDetails = detail.size();
            if (!replies.isEmpty())
                f.server.responses = replies;
            QVERIFY(connection.submit(committed, command));
            QVERIFY(operations.wait());
            QCOMPARE(operations.size(), 2);
            QCOMPARE(operations.last().first().value<CommandResult>().outcome, expected);
            // The first Files read confirms the rename. Its preceding sync already
            // scheduled a follow-up poll, which also refreshes the selected files.
            if (expected == Outcome::Confirmed)
                QTRY_COMPARE(detail.size(), priorDetails + 2);
            QCOMPARE(f.server.requests.size(), first + replies.size());
            if (expected == Outcome::Confirmed)
            {
                QVERIFY(f.server.requests.at(first + 5).line.startsWith("GET /proxy/qbt/api/v2/sync/maindata?rid="));
                QCOMPARE(f.server.requests.at(first + 6).line, f.server.requests.at(first + 1).line);
            }
            if (!replies.isEmpty())
                QCOMPARE(f.server.requests.at(first).line, "GET /proxy/qbt/api/v2/torrents/info?hashes=" + id.toLatin1() + " HTTP/1.1");
            if (replies.size() > 1)
                QCOMPARE(f.server.requests.at(first + 1).line, "GET /proxy/qbt/api/v2/torrents/files?hash=" + id.toLatin1() + " HTTP/1.1");
            if (replies.size() > 2)
            {
                const auto &write = f.server.requests.at(first + 2);
                const auto folder = (command.action == Action::RenameFolder);
                const QByteArray method = folder ? "renameFolder" : "renameFile";
                QCOMPARE(write.line, "POST /proxy/qbt/api/v2/torrents/" + method + " HTTP/1.1");
                const QByteArray suffix = folder ? "&oldPath=root&newPath=renamed" : "&oldPath=root%2Fa&newPath=root%2Fnew%20%2B%20name";
                QCOMPARE(write.body, "hash=" + id.toLatin1() + suffix);
            }
        };
        run(rename, {}, Outcome::Invalid);
        connection.selectDetail(id, Detail::Files);
        QTRY_COMPARE(detail.size(), 1);
        const auto firstFile = detail.first().first().value<DetailRows>().rows.first();
        QCOMPARE(firstFile.at(4).toDouble(), 0.5);
        QCOMPARE(firstFile.at(5).toString(), u"1–3"_s);
        auto invalid = rename;
        invalid.reviewed = false;
        run(invalid, {}, Outcome::Invalid);
        invalid = rename;
        invalid.fileLayout[0].size = 5;
        run(invalid, {}, Outcome::Invalid);
        invalid = rename;
        invalid.serverPath = u"root/../a"_s;
        run(invalid, {}, Outcome::Invalid);
        invalid = rename;
        for (const auto &name : {u"../escape"_s, u"escape\\file"_s, u"C:drive"_s, u"NUL.txt"_s, u"."_s, u"b"_s, u"B"_s, u"a"_s})
        {
            invalid.text = name;
            run(invalid, {}, Outcome::Invalid);
        }
        run(rename, {{200, "[]"}}, Outcome::Conflict);
        run(rename, {info, {200, QByteArray(files).replace("root/a", "root/x")}}, Outcome::Conflict);
        run(rename, {info, {200, QByteArray(files).replace("\"index\":1", "\"index\":2")}}, Outcome::Conflict);
        f.server.beforeReply = [&]
        {
            if (f.server.requests.last().line.contains("torrents/files"))
                connection.invalidateDetailReview();
        };
        run(rename, {info, {200, files}}, Outcome::Invalid);
        f.server.beforeReply = {};
        run(rename, {info, {200, files}, {0}}, Outcome::Unknown);
        const auto changed = QByteArray(files).replace("root/a", "root/new + name");
        run(rename, {info, {200, files}, {204}, {200, R"({"rid":2})"}, {200, changed},
                {200, R"({"rid":3})"}, {200, changed}}, Outcome::Confirmed);
        run(rename, {}, Outcome::Invalid);
        rename.action = Action::RenameFolder;
        rename.serverPath = u"root"_s;
        rename.fileLayout[0].path = u"root/new + name"_s;
        rename.text = u"rooted"_s;
        run(rename, {}, Outcome::Invalid);
        rename.text = u"renamed"_s;
        const auto moved = QByteArray(changed).replace("root/", "renamed/");
        run(rename, {info, {200, changed}, {200}, {200, R"({"rid":4})"}, {200, moved},
                {200, R"({"rid":5})"}, {200, moved}}, Outcome::Confirmed);

        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QTRY_VERIFY(f.server.findChildren<QTcpSocket *>().isEmpty());
    }

    void transferOptions_data()
    {
        QTest::addColumn<Action>("action");
        QTest::addColumn<QString>("key");
        QTest::addColumn<QByteArray>("method");
        QTest::newRow("force") << Action::ForceStart << u"force_start"_s << QByteArray("setForceStart");
        QTest::newRow("sequential") << Action::Sequential << u"seq_dl"_s << QByteArray("toggleSequentialDownload");
        QTest::newRow("first-last") << Action::FirstLast << u"f_l_piece_prio"_s << QByteArray("toggleFirstLastPiecePrio");
    }

    void transferOptions()
    {
        QFETCH(Action, action);
        QFETCH(QString, key);
        QFETCH(QByteArray, method);
        Fixture f;
        QVERIFY(f.init());
        const QString id(40, u'a');
        const QString other(40, u'b');
        const QJsonObject row {{u"hash"_s, id}, {u"name"_s, u"sample"_s}, {u"state"_s, u"stoppedDL"_s},
            {u"save_path"_s, u"/server"_s}, {u"content_path"_s, u"/server/sample"_s}, {u"download_path"_s, u""_s},
            {u"added_on"_s, 42}, {u"category"_s, u""_s}, {u"auto_tmm"_s, false}, {key, false}};
        auto second = row;
        second.insert(u"hash"_s, other);
        const QJsonObject full {{u"rid"_s, 1}, {u"full_update"_s, true},
            {u"server_state"_s, QJsonObject {{u"refresh_interval"_s, 5000}}},
            {u"torrents"_s, QJsonObject {{id, row}, {other, second}}}};
        f.server.responses = {LOGIN, API, APP, {200, QJsonDocument(full).toJson()}};
        Connection connection {f.profiles};
        SyncToken committed;
        MainDataSnapshot snapshot;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &change)
        {
            snapshot.torrents.insert(change.torrents);
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        const auto target = [&](const QString &hash)
        {
            const auto torrent = snapshot.torrents.value(hash);
            return Target {hash, torrent.incarnation, TorrentReview::from(torrent)};
        };
        Command change {action, {target(id)}, 1};
        change.reviewed = true;
        QVERIFY(!connection.submit(committed, change));
        QVERIFY(!supportsCommand(action, QVersionNumber(2, 17), {}));
        connection.setControlsEnabled(true);
        QSignalSpy operations {&connection, &Connection::commandChanged};
        const auto valid = QJsonDocument(QJsonArray {row}).toJson();
        const auto run = [&](const Command &command, const QList<Response> &replies, const Outcome expected)
        {
            QByteArray hashes = "hashes=" + id.toLatin1();
            if (command.targets.size() == 2)
                hashes += "%7C" + other.toLatin1();
            operations.clear();
            const auto first = f.server.requests.size();
            f.server.responses = replies;
            QVERIFY(connection.submit(committed, command));
            QTRY_COMPARE(operations.size(), 2);
            QCOMPARE(operations.last().first().value<CommandResult>().outcome, expected);
            QCOMPARE(f.server.requests.size(), first + replies.size());
            if (!replies.isEmpty())
                QCOMPARE(f.server.requests.at(first).line, "GET /proxy/qbt/api/v2/torrents/info?" + hashes + " HTTP/1.1");
            if (replies.size() > 1)
            {
                const auto &write = f.server.requests.at(first + 1);
                QCOMPARE(write.line, "POST /proxy/qbt/api/v2/torrents/" + method + " HTTP/1.1");
                QCOMPARE(write.body, (action == Action::ForceStart) ? (hashes + "&value=true") : hashes);
            }
        };
        auto invalid = change;
        invalid.targets.append(target(id));
        run(invalid, {}, Outcome::Invalid);
        auto batch = change;
        batch.targets.append(target(other));
        auto conflicting = second;
        conflicting.insert(key, true);
        run(batch, {{200, QJsonDocument(QJsonArray {row, conflicting}).toJson()}}, Outcome::Conflict);
        run(batch, {{200, QJsonDocument(QJsonArray {row, second}).toJson()}, {409}}, Outcome::Rejected);
        invalid = change;
        invalid.value = 0;
        run(invalid, {}, Outcome::Invalid);
        invalid.value = 2;
        run(invalid, {}, Outcome::Invalid);
        invalid = change;
        invalid.reviewed = false;
        run(invalid, {}, Outcome::Invalid);
        for (const auto &value : {QJsonValue(true), QJsonValue(0), QJsonValue(QJsonValue::Undefined)})
        {
            auto changed = row;
            changed.insert(key, value);
            run(change, {{200, QJsonDocument(QJsonArray {changed}).toJson()}}, Outcome::Conflict);
        }
        f.server.beforeReply = [&connection] { connection.invalidateReview(); };
        run(change, {{200, valid}}, Outcome::Invalid);
        f.server.beforeReply = {};
        run(change, {{200, valid}, {409}}, Outcome::Rejected);
        run(change, {{200, valid}, {0}}, Outcome::Unknown);
        const QJsonObject update {{u"rid"_s, 2}, {u"torrents"_s, QJsonObject {{id, QJsonObject {{key, true}}}}}};
        run(change, {{200, valid}, {204}, {200, QJsonDocument(update).toJson()}}, Outcome::Confirmed);
        run(change, {}, Outcome::Invalid);
        batch.targets = {target(id), target(other)};
        run(batch, {}, Outcome::Invalid);
        batch.value = 0;
        run(batch, {}, Outcome::Invalid);
        // A replacement with the same hash and flags cannot confirm this operation.
        ++snapshot.torrents[id].incarnation;
        QCOMPARE(unconfirmedTargets(change, {}, snapshot), QStringList {id});
    }

    void management_data()
    {
        QTest::addColumn<Action>("action");
        QTest::addColumn<QByteArray>("method");
        QTest::newRow("keep") << Action::Remove << QByteArray("torrents/delete");
        QTest::newRow("delete") << Action::DeleteFiles << QByteArray("torrents/delete");
        QTest::newRow("move") << Action::Move << QByteArray("torrents/setLocation");
        QTest::newRow("category") << Action::SetCategory << QByteArray("torrents/setCategory");
        QTest::newRow("auto") << Action::SetAutomatic << QByteArray("torrents/setAutoManagement");
        QTest::newRow("preferences") << Action::SetPreferences << QByteArray("app/setPreferences");
    }

    void management()
    {
        QFETCH(Action, action);
        QFETCH(QByteArray, method);
        Fixture f;
        QVERIFY(f.init());
        const bool preferences = (action == Action::SetPreferences);
        const QByteArray first(40, 'a');
        const QByteArray second(40, 'b');
        const auto key = QString::fromLatin1(first);
        const auto other = QString::fromLatin1(second);

        // A server can report a path that happens to exist on the desktop.
        QFile sentinel(f.root.filePath(u"sample"_s));
        QVERIFY(sentinel.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        QCOMPARE(sentinel.write("untouched"), 9);
        sentinel.close();
        const auto row = [&](const QByteArray &id)
        {
            return QJsonObject {{u"hash"_s, QString::fromLatin1(id)}, {u"name"_s, u"sample"_s}, {u"state"_s, u"stoppedDL"_s},
                {u"save_path"_s, f.root.path()}, {u"content_path"_s, sentinel.fileName()}, {u"download_path"_s, u""_s},
                {u"added_on"_s, 42}, {u"category"_s, u""_s}, {u"auto_tmm"_s, false}};
        };
        const QJsonObject full {{u"rid"_s, 1}, {u"full_update"_s, true},
            {u"server_state"_s, QJsonObject {{u"refresh_interval"_s, 5000}}},
            {u"torrents"_s, QJsonObject {{key, row(first)}, {other, row(second)}}}};
        f.server.responses = {LOGIN, API, APP, {200, QJsonDocument(full).toJson()}};
        Connection connection {f.profiles, nullptr, {300, 10, 0}};
        SyncToken committed;
        Command command {action};
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &change)
        {
            if (change.full && !preferences)
            {
                for (const auto &name : {key, other})
                {
                    const auto torrent = change.torrents.value(name);
                    command.targets.append({name, torrent.incarnation, TorrentReview::from(torrent)});
                }
            }
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        QVERIFY(connection.inspect(Query::Limits).isNull());
        connection.setControlsEnabled(true);

        const QByteArray hashes = "hashes=" + first + "%7C" + second;
        const QByteArray check = preferences ? QByteArray("app/preferences") : ("torrents/info?" + hashes);
        const QByteArray valid = preferences ? QByteArray(R"({"up_limit":1024,"dl_limit":2048})")
                : QJsonDocument(QJsonArray {row(first), row(second)}).toJson();
        QByteArray expected = hashes;
        if (preferences)
        {
            command.limits.baseline = {{u"up_limit"_s, 1024}, {u"dl_limit"_s, 0}};
            command.limits.changes = {{u"up_limit"_s, 0}};
            expected = "json=%7B%22up_limit%22%3A0%7D";
        }
        else
        {
            QCOMPARE(command.targets.size(), 2);
            QVERIFY(command.targets.first().review);
            command.reviewed = true;
            if (action == Action::Move)
            {
                command.serverPath = u"\\\\host\\share\\A + B&é"_s;
                expected += "&location=%5C%5Chost%5Cshare%5CA%20%2B%20B%26%C3%A9";
            }
            else if (action == Action::SetAutomatic)
            {
                command.value = 1;
                expected += "&enable=true";
            }
            else if (action == Action::SetCategory)
                expected += "&category=";
            else
            {
                command.confirmedDeletion = (action == Action::DeleteFiles);
                expected += command.confirmedDeletion ? "&deleteFiles=true" : "&deleteFiles=false";
            }
        }

        QSignalSpy results {&connection, &Connection::commandChanged};
        const auto run = [&](const Command &input, const QList<Response> &replies, const Outcome expectedResult, const bool revoke = false)
        {
            const auto before = f.server.requests.size();
            results.clear();
            f.server.responses = replies;
            if (expectedResult == Outcome::Partial)
                f.server.responses.append({200, R"({"rid":3})"});
            // Revoke while the review response is still on the fixture server. A timed
            // sleep can let a slow CI runner miss the interval before the request timeout.
            if (revoke)
                f.server.beforeReply = [&connection] { connection.invalidateReview(); };
            QVERIFY(connection.submit(committed, input));
            QVERIFY(!connection.submit(committed, input));
            // Wait directly for completion so a subsequent 500 ms reconciliation
            // poll cannot race this assertion after a partial result.
            QVERIFY(results.wait(2000));
            f.server.beforeReply = {};
            QCOMPARE(results.size(), 2);
            const auto result = results.last().first().value<CommandResult>();
            QCOMPARE(result.outcome, expectedResult);
            if (expectedResult == Outcome::Partial)
            {
                // A scheduled follow-up poll after a partial result must be a read.
                QTRY_COMPARE(committed.sequence, 3);
                QCOMPARE(f.server.requests.size(), before + replies.size() + 1);
                QCOMPARE(f.server.requests.last().line, "GET /proxy/qbt/api/v2/sync/maindata?rid=2 HTTP/1.1");
            }
            else
                QCOMPARE(f.server.requests.size(), before + replies.size());
            if (!replies.isEmpty())
                QCOMPARE(f.server.requests.at(before).line, "GET /proxy/qbt/api/v2/" + check + " HTTP/1.1");
            if (replies.size() > 1)
            {
                const auto request = f.server.requests.at(before + 1);
                QCOMPARE(request.line, "POST /proxy/qbt/api/v2/" + method + " HTTP/1.1");
                QCOMPARE(request.body, expected);
                if (expectedResult == Outcome::Partial)
                    QCOMPARE(f.server.requests.at(before + 2).line, "GET /proxy/qbt/api/v2/sync/maindata?rid=1 HTTP/1.1");
                if (preferences && (replies.size() == 3))
                    QCOMPARE(f.server.requests.last().line, "GET /proxy/qbt/api/v2/app/preferences HTTP/1.1");
            }
        };
        auto stale = committed;
        stale.profileId = QUuid::createUuid();
        QVERIFY(!connection.submit(stale, command));
        stale = committed;
        ++stale.generation;
        QVERIFY(!connection.submit(stale, command));
        stale = committed;
        ++stale.attempt;
        QVERIFY(!connection.submit(stale, command));
        if (!preferences)
        {
            auto invalid = command;
            invalid.reviewed = false;
            run(invalid, {}, Outcome::Invalid);
            invalid = command;
            invalid.confirmedDeletion = !command.confirmedDeletion;
            run(invalid, {}, Outcome::Invalid);
            invalid = command;
            invalid.targets.first().incarnation++;
            run(invalid, {}, Outcome::Invalid);
            invalid = command;
            invalid.targets.first().id = u"all"_s;
            run(invalid, {}, Outcome::Invalid);
            invalid = command;
            invalid.targets.first().review->save.text = u"/other"_s;
            run(invalid, {}, Outcome::Invalid);
            run(command, {{200, valid}}, Outcome::Invalid, true);
            auto changed = row(first);
            changed.insert(u"content_path"_s, u"/different"_s);
            run(command, {{200, QJsonDocument(QJsonArray {changed, row(second)}).toJson()}}, Outcome::Conflict);
            run(command, {{200, QJsonDocument(QJsonArray {row(first)}).toJson()}}, Outcome::Conflict);
            run(command, {{200, QJsonDocument(QJsonArray {row(first), row(first)}).toJson()}}, Outcome::Conflict);
        }
        else
            run(command, {{200, R"({"up_limit":0})"}}, Outcome::Conflict);

        run(command, {{403}}, Outcome::Unavailable);
        run(command, {{200, valid}, {409}}, Outcome::Rejected);
        run(command, {{200, valid}, {0}}, Outcome::Unknown);
        run(command, {{200, valid}, {200, {}, {}, 900}}, Outcome::Unknown);
        if (preferences)
        {
            run(command, {{200, valid}, {204}, {200, valid}}, Outcome::Unknown);
            run(command, {{200, valid}, {204}, {200, R"({"up_limit":0})"}}, Outcome::Confirmed);
        }
        else if ((action == Action::Remove) || (action == Action::DeleteFiles))
        {
            run(command, {{200, valid}, {204}, {200, "{\"rid\":2,\"torrents_removed\":[\"" + first + "\"]}"}}, Outcome::Partial);
            QCOMPARE(results.size(), 2);
            QCOMPARE(results.last().first().value<CommandResult>().unconfirmed, QStringList {other});
            run(command, {}, Outcome::Invalid);
        }
        else if (action == Action::Move)
        {
            // A new connection must never inherit an in-flight review.
            const auto before = f.server.requests.size();
            f.server.responses = {{200, valid, {}, 200}, {204}};
            results.clear();
            QVERIFY(connection.submit(committed, command));
            QTRY_COMPARE(f.server.requests.size(), before + 1);
            connection.close();
            QTRY_COMPARE(results.size(), 2);
            QCOMPARE(results.last().first().value<CommandResult>().outcome, Outcome::Invalid);
            QVERIFY(!connection.controlsEnabled());
            QTRY_COMPARE(f.server.requests.size(), before + 2);
            QVERIFY(f.server.requests.last().line.startsWith("POST /proxy/qbt/api/v2/auth/logout "));
        }
        else if (action == Action::SetAutomatic)
        {
            // Even an identical row with the same hash is a different target after removal.
            f.server.responses = {{200, "{\"rid\":2,\"torrents_removed\":[\"" + first + "\"]}"}};
            connection.refresh();
            QTRY_COMPARE(committed.sequence, 2);
            const QJsonObject replacement {{u"rid"_s, 3}, {u"torrents"_s, QJsonObject {{key, row(first)}}}};
            f.server.responses = {{200, QJsonDocument(replacement).toJson()}};
            connection.refresh();
            QTRY_COMPARE(committed.sequence, 3);
            run(command, {}, Outcome::Invalid);
        }
        QVERIFY(sentinel.open(QIODevice::ReadOnly));
        QCOMPARE(sentinel.readAll(), "untouched");
    }

    void serverLimits()
    {
        const auto defaults = inspectResponse(Query::Limits, R"({"save_path":"D:/Data/","torrent_content_layout":"Subfolder",)"
                R"("auto_tmm_enabled":true,"add_stopped_enabled":false,"add_to_top_of_queue":true,"preallocate_all":true,)"
                R"("max_connec":-1,"max_uploads":1,"dht":false,"pex":false,"lsd":false,"max_active_checking_torrents":1,)"
                R"("listen_port":1234,"proxy_port":1234,"delete_torrent_content_files":true,"autorun_enabled":true})");
        QVERIFY(defaults.available);
        QCOMPARE(defaults.savePath, u"D:/Data/"_s);
        QCOMPARE(defaults.contentLayout, u"Subfolder"_s);
        QCOMPARE(defaults.limits.size(), 11);
        const auto invalid = inspectResponse(Query::Limits, R"({"save_path":"/unsafe/../data","torrent_content_layout":"Invalid",)"
                R"("max_connec":0,"max_connec_per_torrent":1,"max_uploads":0,"max_uploads_per_torrent":1.5,)"
                R"("add_stopped_enabled":1,"auto_tmm_enabled":null,"max_active_checking_torrents":100000,"dht":"false"})");
        QVERIFY(!invalid.available);
        QVERIFY(invalid.savePath.isEmpty());
        QVERIFY(invalid.contentLayout.isEmpty());
        QVERIFY(invalid.limits.isEmpty());

        LimitChanges settings {defaults.limits, {{u"torrent_content_layout"_s, 2}, {u"max_connec"_s, 300},
                {u"max_uploads"_s, -1}, {u"preallocate_all"_s, 0}}};
        const auto patch = QJsonDocument::fromJson(QByteArray::fromPercentEncoding(settings.form().sliced(5))).object();
        QCOMPARE(patch.size(), 4);
        QCOMPARE(patch.value(u"torrent_content_layout").toString(), u"NoSubfolder"_s);
        QCOMPARE(patch.value(u"max_connec").toInt(), 300);
        QCOMPARE(patch.value(u"max_uploads").toInt(), -1);
        QCOMPARE(patch.value(u"preallocate_all"), QJsonValue(false));
        auto current = defaults.limits;
        current[u"dht"_s] = 1;
        QVERIFY(settings.matches(current));
        current[u"torrent_content_layout"_s] = 0;
        QVERIFY(!settings.matches(current));
        settings.changes[u"torrent_content_layout"_s] = 3;
        QVERIFY(settings.form().isEmpty());
        settings.changes = {{u"max_connec"_s, 0}};
        QVERIFY(settings.form().isEmpty());
        settings.baseline.insert(u"save_path"_s, 0);
        settings.changes = {{u"save_path"_s, 1}};
        QVERIFY(settings.form().isEmpty());

        const auto values = inspectResponse(Query::Limits, R"({"queueing_enabled":false,"max_active_downloads":-1,)"
                R"("dont_count_slow_torrents":0,"max_active_uploads":true,"max_active_torrents":-2,)"
                R"("slow_torrent_dl_rate_threshold":12,"slow_torrent_inactive_timer":86401,"web_ui_port":1024})");
        QCOMPARE(values.limits.size(), 3);
        LimitChanges changes {values.limits, {{u"queueing_enabled"_s, 1}, {u"max_active_downloads"_s, 4}}};
        const auto object = QJsonDocument::fromJson(QByteArray::fromPercentEncoding(changes.form().sliced(5))).object();
        QCOMPARE(object.size(), 2);
        QCOMPARE(object.value(u"queueing_enabled"), QJsonValue(true));
        QCOMPARE(object.value(u"max_active_downloads").toInt(), 4);
        QVERIFY(changes.matches(values.limits));
        QVERIFY(!changes.matches({{u"queueing_enabled"_s, 0}}));
        changes.changes[u"queueing_enabled"_s] = 2;
        QVERIFY(changes.form().isEmpty());
        changes.changes.remove(u"queueing_enabled"_s);
        changes.baseline.remove(u"max_active_downloads"_s);
        QVERIFY(changes.form().isEmpty());

        const QString first(40, u'a');
        const QString second(40, u'b');
        Command rate {Action::DownloadLimit, {{first, 1}, {second, 1}}, 1024};
        rate.previousRates = {{first, 2048}, {second, -1}};
        MainDataSnapshot snapshot;
        snapshot.torrents[first].incarnation = 1;
        snapshot.torrents[first].downloadLimit = 2048;
        snapshot.torrents[second].incarnation = 1;
        snapshot.torrents[second].downloadLimit = -1;
        Submission request;
        QCOMPARE(prepare(rate, snapshot, {}, request), Outcome::Sending);
        const QByteArray firstRow = "{\"hash\":\"" + first.toLatin1() + "\",\"dl_limit\":2048}";
        const QByteArray secondRow = "{\"hash\":\"" + second.toLatin1() + "\",\"dl_limit\":-1}";
        QVERIFY(matchesReview(rate, "[" + secondRow + "," + firstRow + "]"));
        QVERIFY(!matchesReview(rate, "[" + firstRow + "," + firstRow + "]"));
        QVERIFY(!matchesReview(rate, "[" + firstRow + "]"));
        QVERIFY(!matchesReview(rate, "[" + secondRow + "," + QByteArray(firstRow).replace("2048", "1024") + "]"));
        snapshot.torrents[second].downloadLimit = 1024;
        QCOMPARE(prepare(rate, snapshot, {}, request), Outcome::Invalid);
    }

    void trackerCommands()
    {
        for (const auto *invalid : {"", "file:///data", "udp://tracker.invalid", "https://a@tracker.invalid/",
                "https://tracker.invalid/#a", "https://tracker.invalid/|udp://b:88", "http://a/\nhttps://b/", "https://%zz"})
            QVERIFY(!validTracker(QString::fromLatin1(invalid)));
        QVERIFY(validTracker(u"udp://tracker.invalid:80/announce"_s));
        const auto sticky = QJsonObject {{u"url"_s, u"** [DHT] **"_s}, {u"tier"_s, -1}};
        const auto first = QJsonObject {{u"url"_s, u"https://one.invalid/path?x=a%2Fb"_s}, {u"tier"_s, 3}};
        const auto other = QJsonObject {{u"url"_s, u"https://one.invalid/other"_s}, {u"tier"_s, 3}};
        const QJsonArray rows {sticky, first, other};
        const auto current = TrackerList::parse(rows);
        QVERIFY(!current.revision.isEmpty());
        QVERIFY(TrackerList::parse({sticky, first, first}).revision.isEmpty());
        QVERIFY(TrackerList::parse({sticky, QJsonObject {}}).revision.isEmpty());
        const auto body = QJsonDocument(rows).toJson();
        DetailReader reader;
        const auto view = reader.parse(Detail::Trackers, body);
        QCOMPARE(view.trackerRevision, current.revision);
        QCOMPARE(view.rows.at(1).first().toString(), u"one.invalid"_s);
        for (const auto &cell : view.rows.at(1))
            QVERIFY(!cell.toString().contains(u"path"));
        const QString id(40, u'a');
        Command change {Action::EditTracker, {{id, 1}}, 1, u"https://two.invalid/announce?a=1&b=2"_s};
        change.trackerRevision = current.revision;
        const QVersionNumber api(2, 16, 2);
        Submission request;
        QVERIFY(!TrackerList::parse({sticky, other, first}).prepare(change, api, request));
        QVERIFY(current.prepare(change, QVersionNumber(2, 11, 4), request));
        QVERIFY(request.body.contains("&origUrl="));
        QVERIFY(current.prepare(change, api, request));
        QVERIFY(request.body.contains("&url="));
        QVERIFY(request.body.endsWith("&newUrl=https%3A%2F%2Ftwo.invalid%2Fannounce%3Fa%3D1%26b%3D2"));
        QCOMPARE(request.expectedTrackers.size(), 2);
        change.text = other.value(u"url").toString();
        QVERIFY(!current.prepare(change, api, request));
        change.action = Action::RemoveTracker;
        change.text.clear();
        QVERIFY(current.prepare(change, api, request));
        QVERIFY(request.body.contains("a%25252Fb"));
        QCOMPARE(request.expectedTrackers.size(), 1);
        change.value = 0;
        QVERIFY(!current.prepare(change, api, request));
        change.value = -1;
        QVERIFY(!current.prepare(change, api, request));
    }

    void trackerReview()
    {
        Fixture f;
        QVERIFY(f.init());
        const QString key(40, u'a');
        const auto hash = key.toLatin1();
        const QByteArray rows = R"([{"url":"https://tracker.invalid/first","tier":0}])";
        const QByteArray full = "{\"rid\":1,\"full_update\":true,\"server_state\":{\"refresh_interval\":5000},\"torrents\":{\""
                + hash + "\":{\"name\":\"sample\",\"state\":\"stoppedDL\"}}}";
        f.server.responses = {LOGIN, API, APP, {200, full}, {200, rows}};
        Connection connection {f.profiles, nullptr, {600, 10, 0}};
        SyncToken committed;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token)
        {
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        connection.setControlsEnabled(true);
        QSignalSpy details {&connection, &Connection::detailReceived};
        QSignalSpy results {&connection, &Connection::commandChanged};
        connection.selectDetail(key, Detail::Trackers);
        QTRY_COMPARE(details.size(), 1);
        Command command {Action::RemoveTracker, {{key, 1}}, 0};
        command.trackerRevision = details.first().first().value<DetailRows>().trackerRevision;
        const auto run = [&](const QList<Response> &replies, const Outcome expected)
        {
            results.clear();
            f.server.responses = replies;
            QVERIFY(connection.submit(committed, command));
            QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 2000);
            QCOMPARE(results.last().first().value<CommandResult>().outcome, expected);
        };
        run({{200, QByteArray(rows).replace("first", "other")}}, Outcome::Conflict);
        run({{200, rows}, {0}}, Outcome::Unknown);
        f.server.beforeReply = [&connection] { connection.selectDetail(); };
        run({{200, rows}}, Outcome::Invalid);
        f.server.beforeReply = {};
        run({}, Outcome::Invalid);
        int writes = 0;
        for (const auto &request : std::as_const(f.server.requests))
        {
            QVERIFY(!request.line.contains("/first"));
            if (request.line.startsWith("POST ") && !request.line.contains("/auth/"))
            {
                ++writes;
                QCOMPARE(request.line, "POST /proxy/qbt/api/v2/torrents/removeTrackers HTTP/1.1");
                QVERIFY(request.body.startsWith(QByteArray("hash=" + hash + "&urls=")));
            }
        }
        QCOMPARE(writes, 1);
    }

    void uploadSelection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile file(root.filePath(u"private.torrent"_s));
        for (const int version : {1, 2, 3})
        {
#ifndef QBT_USES_LIBTORRENT2
            if (version != 1)
                continue;
#endif
            const auto bytes = selectionTorrent(version);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(bytes), bytes.size());
            file.close();
            const auto metadata = readUpload(file.fileName());
            QCOMPARE(metadata.files.size(), 2);
            QCOMPARE(metadata.files.first().size, 4);
            QCOMPARE(metadata.files.last().size, 16384);
            QVERIFY(metadata.isPrivate);
            QCOMPARE(metadata.v1.isEmpty(), version == 2);
            QCOMPARE(metadata.v2.isEmpty(), version == 1);
            Command add {Action::UploadTorrent, {}, 0, file.fileName()};
            add.add.previewId = metadata.id();
            add.add.fingerprint = metadata.fingerprint;
            add.add.priorities = {0, 6};
            Submission submission;
            QCOMPARE(prepare(add, {}, {}, submission), Outcome::Sending);
            QCOMPARE(submission.resource, u"torrents/parseMetadata"_s);
            QVERIFY(submission.body.contains(bytes));
            QVERIFY(!submission.body.contains("filePriorities"));
            QVERIFY(!submission.body.contains("private.torrent"));
            QCOMPARE(submission.cachedAdd, "urls=" + (version == 1 ? metadata.v1 : metadata.v2).toLatin1()
                    + "&stopped=true&filePriorities=0%2C6");
            const auto check = [&]
            {
                Submission request;
                return prepare(add, {}, {}, request);
            };
            add.stopped = false;
            QCOMPARE(check(), Outcome::Invalid);
            add.stopped = true;
            add.add.priorities = {0, 0};
            QCOMPARE(check(), Outcome::Invalid);
            add.add.priorities = {1, 2};
            QCOMPARE(check(), Outcome::Invalid);
            add.add.priorities = {1};
            QCOMPARE(check(), Outcome::Invalid);
            add.add.priorities = {1, 7};
            add.add.fingerprint.clear();
            QCOMPARE(check(), Outcome::Invalid);
            add.add.fingerprint = metadata.fingerprint;
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write("d7:comment4:test" + bytes.sliced(1)) > 0);
            file.close();
            QCOMPARE(check(), Outcome::Invalid);
        }
    }

    void selectiveRequests_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<Outcome>("expected");
        QTest::addColumn<int>("requests");
        const auto row = [](const char *name, const Outcome expected, const int requests)
        {
            QTest::newRow(name) << QString::fromLatin1(name) << expected << requests;
        };
        row("verified", Outcome::FilesVerified, 4);
        row("reordered", Outcome::Conflict, 1);
        row("wrongTorrent", Outcome::Conflict, 1);
        row("revoked", Outcome::Invalid, 1);
        row("concurrentDuplicate", Outcome::Duplicate, 2);
        row("parseDropped", Outcome::Unavailable, 1);
        row("expired", Outcome::Rejected, 2);
        row("addDropped", Outcome::Unknown, 2);
        row("wrongPriority", Outcome::FilesUnverified, 4);
        row("badIndex", Outcome::FilesUnverified, 4);
        row("readDropped", Outcome::FilesUnverified, 4);
    }

    void selectiveRequests()
    {
        QFETCH(QString, scenario);
        QFETCH(Outcome, expected);
        QFETCH(int, requests);
        Fixture f;
        QVERIFY(f.init());
        const auto bytes = selectionTorrent(1);
        QFile input(f.root.filePath(u"selection.torrent"_s));
        QVERIFY(input.open(QIODevice::WriteOnly));
        QCOMPARE(input.write(bytes), bytes.size());
        input.close();
        const auto metadata = readUpload(input.fileName());
        const QByteArray id = metadata.id().toLatin1();
        QCOMPARE(id.size(), 40);
        const QByteArray full = "{\"rid\":1,\"full_update\":true,\"server_state\":{\"refresh_interval\":5000},\"torrents\":{}}";
        QByteArray parsed = "[{\"hash\":\"" + id + "\",\"infohash_v1\":\"" + id
                + "\",\"infohash_v2\":\"\",\"info\":{\"private\":true,\"files\":[{\"path\":\"set1/a.bin\",\"length\":4},{\"path\":\"set1/b.bin\",\"length\":16384}]}}]";
        if (scenario == u"wrongTorrent")
            parsed.replace(id, QByteArray(40, 'a'));
        if (scenario == u"reordered")
            parsed.replace("set1/a.bin", "set1/b.bin");
        const QByteArray added = "{\"success_count\":1,\"pending_count\":0,\"failure_count\":0,\"added_torrent_ids\":[\"" + id + "\"]}";
        const QByteArray delta = "{\"rid\":2,\"torrents\":{\"" + id + "\":{\"name\":\"set1\",\"state\":\"stoppedDL\"}}}";
        QByteArray files = "[{\"index\":0,\"size\":4,\"priority\":0},{\"index\":1,\"size\":16384,\"priority\":6}]";
        if (scenario == u"badIndex")
            files.replace("\"index\":1", "\"index\":0");
        if (scenario == u"wrongPriority")
            files.replace("\"priority\":6", "\"priority\":1");
        f.server.responses = {LOGIN, API, APP, {200, full},
                {(scenario == u"parseDropped") ? 0 : 200, parsed},
                {(scenario == u"expired") ? 400 : ((scenario == u"addDropped") ? 0 : 200), added},
                {200, delta}, {(scenario == u"readDropped") ? 0 : 200, files}};
        if (scenario == u"concurrentDuplicate")
        {
            f.server.responses[4].delayMs = 500;
            f.server.responses[5] = {200, delta};
        }
        Connection connection {f.profiles, nullptr, {1500, 10, 0}};
        SyncToken committed;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token)
        {
            committed = token;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        connection.setControlsEnabled(true);
        if (scenario == u"revoked")
            f.server.beforeReply = [&connection] { connection.setControlsEnabled(false); };
        Command add {Action::UploadTorrent, {}, 0, input.fileName()};
        add.add.previewId = metadata.id();
        add.add.fingerprint = metadata.fingerprint;
        add.add.priorities = {0, 6};
        add.add.name = u"A & B"_s;
        QSignalSpy operations(&connection, &Connection::commandChanged);
        QVERIFY(connection.submit(committed, add));
        QVERIFY(!connection.submit(committed, add));
        if (scenario == u"concurrentDuplicate")
        {
            QTRY_COMPARE(f.server.requests.size(), 5);
            connection.refresh();
            QTRY_COMPARE(committed.sequence, 2);
        }
        QTRY_COMPARE(operations.size(), 2);
        f.server.beforeReply = {};
        QCOMPARE(operations.last().first().value<CommandResult>().outcome, expected);
        // Qt may transparently repeat a dropped GET. Only the exact readback may recur.
        if (scenario == u"readDropped")
        {
            QVERIFY((f.server.requests.size() == 8) || (f.server.requests.size() == 9));
            if (f.server.requests.size() == 9)
                QCOMPARE(f.server.requests.at(8).line, f.server.requests.at(7).line);
        }
        else
            QCOMPARE(f.server.requests.size(), 4 + requests);
        const auto &parse = f.server.requests.at(4);
        QCOMPARE(parse.line, "POST /proxy/qbt/api/v2/torrents/parseMetadata HTTP/1.1");
        QVERIFY(parse.body.contains(bytes));
        QVERIFY(!parse.body.contains("selection.torrent"));
        if (scenario == u"concurrentDuplicate")
            QVERIFY(f.server.requests.at(5).line.startsWith("GET /proxy/qbt/api/v2/sync/maindata?"));
        else if (requests >= 2)
        {
            const auto &request = f.server.requests.at(5);
            QCOMPARE(request.line, "POST /proxy/qbt/api/v2/torrents/add HTTP/1.1");
            QCOMPARE(request.body, "urls=" + id + "&stopped=true&rename=A%20%26%20B&filePriorities=0%2C6");
            QCOMPARE(request.headers.value("cookie"), parse.headers.value("cookie"));
        }
        if (requests == 4)
        {
            QVERIFY(f.server.requests.at(6).line.startsWith("GET /proxy/qbt/api/v2/sync/maindata?"));
            QCOMPARE(f.server.requests.at(7).line, "GET /proxy/qbt/api/v2/torrents/files?hash=" + id + " HTTP/1.1");
        }
        QSignalSpy drained(&connection, &Connection::drained);
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
    }

    void commandValidation()
    {
        const QVersionNumber api(2, 16, 2);
        QVERIFY(!supportsControls(QVersionNumber(2, 17)));
        QVERIFY(!supportsCommand(Action::QueueUp, api, {}));
        QVERIFY(!supportsCommand(Action::PauseSession, api, {}));
        const QString key(40, u'a');
        const QString other(40, u'b');
        MainDataSnapshot snapshot;
        snapshot.torrents[key].incarnation = 1;
        snapshot.torrents[other].incarnation = 2;
        const auto check = [&](const Command &command)
        {
            Submission request;
            return prepare(command, snapshot, {0, 1}, request);
        };
        QCOMPARE(check({Action::Stop}), Outcome::Invalid);
        QCOMPARE(check({Action::Stop, {{u"all"_s, 1}}}), Outcome::Invalid);
        QCOMPARE(check({Action::Start, {{key, 2}}}), Outcome::Invalid);
        QCOMPARE(check({Action::Stop, {{key, 1}, {key, 1}}}), Outcome::Invalid);
        QCOMPARE(check({Action::Start, {{key, 1}, {other, 2}}}), Outcome::Sending);
        QCOMPARE(check({Action::RemoveTag, {{key, 1}}, 0, u" "_s}), Outcome::Invalid);
        QCOMPARE(check({Action::AddTag, {{key, 1}}, 0, u"a,b"_s}), Outcome::Invalid);
        QCOMPARE(check({Action::FilePriority, {{key, 1}}, 6, {}, {2}}), Outcome::Invalid);
        QCOMPARE(check({Action::FilePriority, {{key, 1}}, 2, {}, {0}}), Outcome::Invalid);
        QCOMPARE(check({Action::AddMagnet, {}, 0, u"file:///tmp/test.torrent"_s}), Outcome::Invalid);
        QCOMPARE(check({Action::AddMagnet, {}, 0, u"magnet:?xt=urn:btih:" + key + u"\nhttps://invalid"}), Outcome::Invalid);
        Command add {Action::AddMagnet, {}, 0, u"magnet:?xt=urn:btih:"_s + QString(40, u'c')};
        add.add.category = u"missing"_s;
        QCOMPARE(check(add), Outcome::Invalid);
        add.add.category.clear();
        add.add.name = u"bad\r\nname"_s;
        QCOMPARE(check(add), Outcome::Invalid);
        add.add.name.clear();
        add.add.tags = {u"one,two"_s};
        QCOMPARE(check(add), Outcome::Invalid);
        add.add.tags.clear();
        add.add.automatic = true;
        add.serverPath = u"/downloads"_s;
        QCOMPARE(check(add), Outcome::Invalid);
        add.serverPath.clear();
        QCOMPARE(check(add), Outcome::Sending);
        QCOMPARE(interpretReply(200, "Fails.", key, api), Outcome::Rejected);
        QCOMPARE(interpretReply(200, "Ok.", key, QVersionNumber(2, 11, 2)), Outcome::Pending);
        QCOMPARE(interpretReply(200, "Ok.", key, api), Outcome::Unknown);
        QCOMPARE(interpretReply(200, "oops", {}, api), Outcome::Unknown);
        QCOMPARE(interpretReply(202, R"({"success_count":0,"pending_count":1,"failure_count":0,"added_torrent_ids":[]})", key, api),
                Outcome::Pending);
        QCOMPARE(interpretReply(500, {}, {}, api), Outcome::Unknown);
    }

    void detailSelection()
    {
        Fixture f;
        QVERIFY(f.init());
        const QString key(40, u'a');
        const Response full {200, R"({"rid":77,"full_update":true,"server_state":{"refresh_interval":5000},)"
                R"("torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"preview","state":"downloading"}}})"};
        f.server.responses = {LOGIN, API, APP, full,
                {200, R"({"rid":21,"full_update":true,"peers":{"one":{"client":"a","port":12},"two":{"client":"b"}}})"},
                {200, R"({"rid":78})"},
                {200, R"({"rid":22,"peers":{"one":{"port":34}},"peers_removed":["two"]})"},
                {200, R"({"save_path":"late"})", {}, 450}, {200, "[0,0,1,2,2]"},
                {302, {}, "Location: /other\r\n"}, {204}};
        Connection connection {f.profiles};
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token)
        {
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        const auto &requests = f.server.requests;
        QSignalSpy details {&connection, &Connection::detailReceived};
        connection.selectDetail(key, Detail::Peers);
        QTRY_COMPARE(details.size(), 1);
        QVERIFY(requests.last().line.endsWith("&rid=0 HTTP/1.1"));
        QVERIFY(requests.last().headers.value("cookie") == requests.at(3).headers.value("cookie"));
        connection.refresh();
        QTRY_COMPARE(details.size(), 2);
        QVERIFY(requests.at(5).line.contains("maindata?rid=77 "));
        QVERIFY(requests.at(6).line.endsWith("&rid=21 HTTP/1.1"));
        const auto peers = details.last().first().value<DetailRows>();
        QCOMPARE(peers.rows.size(), 1);
        QCOMPARE(peers.rows.first().at(1).toInt(), 34);
        QCOMPARE(peers.rows.first().at(2).toString(), u"a"_s);
        connection.selectDetail(key, Detail::General);
        QTRY_COMPARE(requests.size(), 8);
        connection.selectDetail(key, Detail::Pieces);
        QTRY_COMPARE(details.size(), 3);
        const auto pieces = details.last().first().value<DetailRows>();
        QCOMPARE(pieces.rows.size(), 3);
        QCOMPARE(pieces.rows.last().first().toInt(), 3);
        QTest::qWait(500);
        QCOMPARE(details.size(), 3);
        connection.selectDetail(key, Detail::Files);
        QTRY_COMPARE(details.size(), 4);
        QVERIFY(!details.last().first().value<DetailRows>().available);
        connection.selectDetail(QString(40, u'b'), Detail::Peers);
        QTRY_COMPARE(details.size(), 5);
        QVERIFY(!details.last().first().value<DetailRows>().available);
        QCOMPARE(requests.size(), 10);
        QCOMPARE(connection.status().state, State::Ready);
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QCOMPARE(requests.size(), 11);
        QVERIFY(requests.last().line.startsWith("POST /proxy/qbt/api/v2/auth/logout "));
    }

    void foregroundRecovery()
    {
        Fixture f;
        QVERIFY(f.init());
        const Response full {200, R"({"rid":24,"full_update":true,"server_state":{"refresh_interval":5000}})"};
        f.server.responses = {LOGIN, API, APP, full, {200, R"({"rid":25})", {}, 80}, full};
        ConnectionOptions options;
        options.maxSnapshotAgeMs = 1000;
        Connection connection {f.profiles, nullptr, options};
        QSignalSpy grants {&connection, &Connection::controlsRevoked};
        SyncToken committed;
        int frames = 0;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &)
        {
            committed = token;
            ++frames;
            connection.acknowledge(token, true);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.setBackground(true);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Ready);
        connection.setControlsEnabled(true);
        connection.setBackground(false);
        connection.setBackground(false);
        connection.refresh();
        QTRY_COMPARE(frames, 2);
        QCOMPARE(f.server.requests.size(), 5);
        QVERIFY(f.server.requests.last().line.contains("maindata?rid=24 "));
        QVERIFY(connection.controlsEnabled());
        connection.setBackground(true);
        QTest::qWait(1100);
        QSignalSpy changes {&connection, &Connection::commandChanged};
        QVERIFY(connection.submit(committed, {Action::AddMagnet, {}, 0, u"magnet:?xt=urn:btih:"_s + QString(40, u'd')}));
        QTRY_COMPARE(changes.size(), 2);
        QCOMPARE(changes.last().first().value<CommandResult>().outcome, Outcome::Invalid);
        QCOMPARE(f.server.requests.size(), 5);
        connection.setBackground(false);
        QTRY_COMPARE(frames, 3);
        QTRY_COMPARE(connection.status().state, State::Ready);
        QVERIFY(f.server.requests.last().line.contains("maindata?rid=0 "));
        QCOMPARE(f.server.requests.size(), 6);
        QCOMPARE(grants.size(), 1);
        QVERIFY(!connection.controlsEnabled());

        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QTRY_VERIFY(f.server.findChildren<QTcpSocket *>().isEmpty());
    }

    void syncAcknowledgement()
    {
        Fixture f;
        QVERIFY(f.init());
        const Response full {200, R"({"rid":1000000,"full_update":true,"server_state":{"refresh_interval":1}})"};
        const Response replacement {200, R"({"rid":17,"full_update":true})"};
        const Response truncated {200, R"({"rid":18,"torrents":)"};
        f.server.responses = {LOGIN, API, APP, full, {200, R"({"rid":1})"}, replacement,
                truncated, replacement, truncated, {200, R"({"rid":99})"}};
        Connection connection {f.profiles};
        QList<SyncToken> tokens;
        QList<int> cursors;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &change)
        {
            tokens.append(token);
            cursors.append(change.rid);
        });
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        connection.startSync();
        QTRY_COMPARE(tokens.size(), 1);
        QCOMPARE(connection.status().state, State::Synchronizing);
        QCOMPARE(cursors.first(), 1000000);
        const auto &requests = f.server.requests;
        QCOMPARE(requests.at(3).line, QByteArray("GET /proxy/qbt/api/v2/sync/maindata?rid=0 HTTP/1.1"));
        QVERIFY(requests.at(3).headers.value("cookie") == requests.at(2).headers.value("cookie"));
        QCOMPARE(requests.at(3).headers.value("accept"), QByteArray("application/json"));

        auto wrong = tokens.first();
        ++wrong.sequence;
        connection.acknowledge(wrong, true);
        QTest::qWait(650);
        QCOMPARE(requests.size(), 4);
        connection.acknowledge(tokens.first(), true);
        QTRY_COMPARE(connection.status().state, State::Ready);
        QTRY_COMPARE(tokens.size(), 2);
        QCOMPARE(cursors.last(), 1);
        QVERIFY(requests.at(4).line.contains("maindata?rid=1000000 "));

        connection.setBackground(true);
        connection.acknowledge(tokens.first(), true);
        connection.refresh();
        connection.acknowledge(tokens.last(), false);
        QTRY_COMPARE(tokens.size(), 3);
        QVERIFY(requests.at(5).line.contains("maindata?rid=0 "));
        QCOMPARE(cursors.last(), 17);
        connection.acknowledge(tokens.last(), true);
        QTRY_COMPARE(connection.status().state, State::Ready);
        connection.refresh();
        QTRY_COMPARE(tokens.size(), 4);
        QVERIFY(requests.at(6).line.contains("maindata?rid=17 "));
        QVERIFY(requests.at(7).line.contains("maindata?rid=0 "));
        QCOMPARE(cursors.last(), 17);

        // A bad frame followed by a delta on bootstrap must stop recovery.
        connection.acknowledge(tokens.last(), true);
        QTRY_COMPARE(connection.status().state, State::Ready);
        connection.refresh();
        QTRY_COMPARE(connection.status().state, State::Failed);
        QCOMPARE(connection.status().failure, Failure::UnexpectedResponse);
        QVERIFY(!connection.status().server.canReadMainData);
        QCOMPARE(requests.size(), 10);
        QCOMPARE(tokens.size(), 4);
    }

    void syncReconnectLimit_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<Failure>("reason");
        QTest::newRow("expired") << 401 << Failure::InvalidCredentials;
        QTest::newRow("server") << 503 << Failure::Server;
        QTest::newRow("lost") << 0 << Failure::Network;
    }

    void syncReconnectLimit()
    {
        QFETCH(int, code);
        QFETCH(Failure, reason);
        Fixture f;
        QVERIFY(f.init());
        // Qt can transparently repeat a GET if the socket closes before the headers.
        // Drop the final byte after sending headers to exercise a lost response.
        const Response rejection = code ? Response {code} : Response {200, R"({"rid":9,"full_update":true})", {}, 0, true};
        f.server.responses = {LOGIN, API, APP, rejection, LOGIN, API, APP, rejection};
        Connection connection {f.profiles, nullptr, {.initialBackoffMs = 10, .maxRetries = 1}};
        QSignalSpy updates {&connection, &Connection::mainDataReceived};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        connection.startSync();
        QTRY_COMPARE(connection.status().state, State::Failed);
        QCOMPARE(connection.status().failure, reason);
        QCOMPARE(updates.size(), 0);
        QCOMPARE(f.server.requests.size(), 8);
        QVERIFY(!f.server.requests.at(4).headers.contains("cookie"));
        QVERIFY(f.server.requests.at(7).line.contains("maindata?rid=0 "));
    }

    void syncSwitching()
    {
        Fixture f;
        QVERIFY(f.init());
        ServerProfile first {QUuid::createUuid(), u"One"_s, f.server.endpoint(u"first/"_s), {}, Authentication::Anonymous};
        ServerProfile second {QUuid::createUuid(), u"Two"_s, f.server.endpoint(u"second/"_s), {}, Authentication::Anonymous};
        QVERIFY(f.profiles.save(first));
        QVERIFY(f.profiles.save(second));
        const QByteArray body = R"({"rid":5,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"shared","state":"unknown"}}})";
        f.server.responses = {API, APP, {200, body, {}, 350}};
        for (int i = 0; i < 100; ++i)
            f.server.responses.append({API, APP, {200, body}});

        Connection connection {f.profiles};
        QList<SyncToken> tokens;
        connect(&connection, &Connection::changed, this, [&](const ConnectionStatus &status)
        {
            if (status.state == State::Negotiated)
                connection.startSync();
        });
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &change)
        {
            QCOMPARE(token.profileId, (tokens.size() % 2) ? first.id : second.id);
            QCOMPARE(token.generation, quint64(tokens.size() + 2));
            QCOMPARE(change.torrents.size(), 1);
            QVERIFY(change.full);
            if (!tokens.isEmpty())
                connection.acknowledge(tokens.last(), false);
            tokens.append(token);
            if (tokens.size() < 100)
                connection.open((tokens.size() % 2) ? first.id : second.id);
        });
        connection.open(first.id);
        QTRY_COMPARE(f.server.requests.size(), 3);
        connection.open(second.id);
        // The 100 serialized handshakes can take over 15 seconds on loaded macOS runners.
        QTRY_COMPARE_WITH_TIMEOUT(tokens.size(), 100, 30000);
        QTest::qWait(400);
        QCOMPARE(f.server.requests.size(), 303);
        QCOMPARE(connection.status().state, State::Synchronizing);
        connection.acknowledge(tokens.last(), true);
        QTRY_COMPARE(connection.status().state, State::Ready);
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QTRY_VERIFY(f.server.findChildren<QTcpSocket *>().isEmpty());
    }

    void syncRecoveryCycles()
    {
        Fixture f;
        QVERIFY(f.init());
        const Response snapshot {200, R"({"rid":77,"full_update":true,"server_state":{"refresh_interval":1000}})"};
        const int seconds = qEnvironmentVariableIntValue("QBITRELAY_SOAK_SECONDS");
        Connection connection {f.profiles, nullptr, {.initialBackoffMs = 10}};
        int snapshots = 0;
        int retries = 0;
        connect(&connection, &Connection::changed, this, [&](const ConnectionStatus &status)
        {
            if (status.state == State::Negotiated)
                connection.startSync();
            if (status.state == State::Backoff)
                ++retries;
        });
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &update)
        {
            QVERIFY(update.full);
            QCOMPARE(update.rid, 77);
            QCOMPARE(token.attempt, quint64(snapshots + 1));
            const auto &requests = f.server.requests;
            QCOMPARE(requests.size(), snapshots ? 5 : 4);
            if (snapshots)
                QVERIFY(requests.first().line.contains("maindata?rid=77 "));
            QVERIFY(requests.last().line.contains("maindata?rid=0 "));
            f.server.requests.clear();
            f.server.responses = {{503}, LOGIN, API, APP, snapshot};
            ++snapshots;
            connection.acknowledge(token, true);
        });
        f.server.responses = {LOGIN, API, APP, snapshot};
        QElapsedTimer timer;
        timer.start();
        connection.open(f.profile.id, f.password);
        do
        {
            const int previous = snapshots;
            QTRY_VERIFY_WITH_TIMEOUT(snapshots > previous, 5000);
            QCOMPARE(retries, snapshots - 1);
            if (!seconds && (snapshots < 3))
            {
                QTRY_COMPARE(connection.status().state, State::Ready);
                connection.refresh();
            }
        } while ((snapshots < 3) || (timer.elapsed() < (1000LL * seconds)));

        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QTRY_VERIFY(f.server.findChildren<QTcpSocket *>().isEmpty());
        qInfo() << "Recovery cycles" << retries << "elapsed ms" << timer.elapsed();
    }

    void localServer()
    {
        // The short smoke check limits writes to one stopped upload of fixture metadata.
        // Only the isolated Linux matrix exercises moving and deleting content.
        const auto package = qEnvironmentVariable("QBITRELAY_TEST_PACKAGED_DESKTOP");
        const auto desktop = package.isEmpty() ? qEnvironmentVariable("QBITRELAY_TEST_DESKTOP") : package;
        const auto binary = desktop.isEmpty() ? qEnvironmentVariable("QBITRELAY_TEST_NOX") : desktop;
        if (binary.isEmpty())
            QSKIP("Set a disposable qBittorrent executable for the loopback integration case");
        const auto proxyScript = qEnvironmentVariable("QBITRELAY_TEST_HTTPS_PROXY");
#ifdef Q_OS_LINUX
        const bool smoke = !package.isEmpty() || !proxyScript.isEmpty()
                || (qEnvironmentVariableIntValue("QBITRELAY_TEST_STOCK_SMOKE") == 1);
#else
        const bool smoke = true;
#endif

        QTemporaryDir root;
        QVERIFY(root.isValid());
        QTcpServer reserve;
        QVERIFY(reserve.listen(QHostAddress::LocalHost));
        const quint16 port = reserve.serverPort();
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        const QString fileName = root.filePath(u"qBittorrent/config/qBittorrent.ini"_s);
#else
        const QString fileName = root.filePath(u"qBittorrent/config/qBittorrent.conf"_s);
#endif
        QSettings settings {fileName, QSettings::IniFormat};
        settings.setValue(u"Meta/MigrationVersion"_s, 12);
        // The WebUI settings moved out of Preferences in 5.3.
        for (const auto &group : {u"WebUI"_s, u"Preferences/WebUI"_s})
        {
            settings.beginGroup(group);
            settings.setValue(u"Enabled"_s, true);
            settings.setValue(u"LocalHostAuth"_s, true);
            settings.setValue(u"Address"_s, u"127.0.0.1"_s);
            settings.setValue(u"Port"_s, port);
            settings.setValue(u"UseUPnP"_s, false);
            if (!proxyScript.isEmpty())
            {
                settings.setValue(u"ReverseProxySupportEnabled"_s, true);
                settings.setValue(u"TrustedReverseProxiesList"_s, u"127.0.0.1"_s);
            }
            settings.endGroup();
        }
        settings.setValue(u"Network/PortForwardingEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/InterfaceAddress"_s, u"127.0.0.1"_s);
        settings.setValue(u"BitTorrent/Session/Port"_s, 0);
        settings.setValue(u"BitTorrent/Session/DHTEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/LSDEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/PeXEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/QueueingSystemEnabled"_s, true);
        QString password;
        if (!desktop.isEmpty())
        {
            password = QUuid::createUuid().toString(QUuid::WithoutBraces);
            const auto verifier = Utils::Password::PBKDF2::generate(password);
            settings.setValue(u"WebUI/Password_PBKDF2"_s, verifier);
            settings.setValue(u"Preferences/WebUI/Password_PBKDF2"_s, verifier);
        }
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);

        QProcessEnvironment env;
        for (const auto *key : {"HOME", "TMPDIR", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
            env.insert(QString::fromLatin1(key), root.path());
        env.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
#ifdef Q_OS_LINUX
        env.insert(u"QT_QPA_PLATFORM"_s, u"offscreen"_s);
#elif defined(Q_OS_WIN)
        for (const auto *key : {"USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"})
            env.insert(QString::fromLatin1(key), root.path());
#endif
        env.insert(u"PATH"_s, qEnvironmentVariable("PATH"));
        QProcess process;
        process.setWorkingDirectory(root.path());
        process.setProcessEnvironment(env);
        QByteArray output;
        connect(&process, &QProcess::readyReadStandardOutput, &process, [&process, &output]
        {
            output += process.readAllStandardOutput();
        });
        QFile torrent {root.filePath(u"sample.torrent"_s)};
        QVERIFY(torrent.open(QIODevice::WriteOnly));
        const QByteArray info = "d6:lengthi10e4:name10:sample.bin12:piece lengthi16384e6:pieces20:"
                + QCryptographicHash::hash("local data", QCryptographicHash::Sha1) + "7:privatei1ee";
        const QByteArray bytes = "d4:info" + info + "e";
        QCOMPARE(torrent.write(bytes), bytes.size());
        torrent.close();
        const auto id = QString::fromLatin1(QCryptographicHash::hash(info, QCryptographicHash::Sha1).toHex());
        auto url = QUrl(u"http://127.0.0.1:%1"_s.arg(port));
        reserve.close();
        process.start(binary, {u"--profile="_s + root.path(), u"--confirm-legal-notice"_s,
                u"--skip-dialog=true"_s, u"--add-stopped=true"_s, u"--save-path="_s + root.path(),
                u"--category=sample"_s, torrent.fileName()});
        if (desktop.isEmpty())
        {
            const QByteArray marker = "A temporary password is provided for this session: ";
            QTRY_VERIFY_WITH_TIMEOUT(output.contains(marker) && output.sliced(output.indexOf(marker)).contains('\n'), 12000);
            password = QString::fromUtf8(output.sliced(output.indexOf(marker) + marker.size()).split('\n').first().trimmed());
            QVERIFY(!password.isEmpty());
        }

        QProcess proxy;
        const auto stopProxy = qScopeGuard([&proxy]
        {
            if (proxy.state() != QProcess::NotRunning)
            {
                proxy.kill();
                proxy.waitForFinished(5000);
            }
        });
        const auto originalTls = QSslConfiguration::defaultConfiguration();
        const auto restoreTls = qScopeGuard([&originalTls] { QSslConfiguration::setDefaultConfiguration(originalTls); });
        const auto certificate = root.filePath(u"proxy.crt"_s);
        const auto key = root.filePath(u"proxy.key"_s);
        const auto startProxy = [&](const quint16 frontend)
        {
            proxy.start(u"python3"_s, {proxyScript, QString::number(port), QString::number(frontend), certificate, key});
            QByteArray ready;
            QTRY_VERIFY_WITH_TIMEOUT((ready += proxy.readAllStandardOutput()).contains('\n'), 5000);
            bool parsed = false;
            const auto runningPort = ready.trimmed().toUShort(&parsed);
            QVERIFY(parsed && (runningPort != 0));
            if (frontend != 0)
                QCOMPARE(runningPort, frontend);
            url = QUrl(u"https://127.0.0.1:%1/relay/qbt/"_s.arg(runningPort));
        };
        if (!proxyScript.isEmpty())
        {
            QVERIFY(QFileInfo(proxyScript).isAbsolute());
            QProcess openssl;
            openssl.start(u"openssl"_s, {u"req"_s, u"-x509"_s, u"-newkey"_s, u"rsa:2048"_s, u"-noenc"_s,
                    u"-days"_s, u"1"_s, u"-subj"_s, u"/CN=qBitRelay loopback fixture"_s,
                    u"-addext"_s, u"subjectAltName=IP:127.0.0.1"_s, u"-out"_s, certificate, u"-keyout"_s, key});
            QVERIFY(openssl.waitForFinished(10000));
            QCOMPARE(openssl.exitCode(), 0);
            const auto certificates = QSslCertificate::fromPath(certificate);
            QCOMPARE(certificates.size(), 1);
            auto tls = originalTls;
            tls.addCaCertificates(certificates);
            QSslConfiguration::setDefaultConfiguration(tls);
            startProxy(0);
            QCOMPARE(url.scheme(), u"https"_s);
        }

        MemorySecrets secrets;
        ProfileStore profiles {root.path(), secrets};
        QVERIFY(profiles.load());
        auto profile = makeProfile(url);
        profile.username = u"admin"_s;
        QVERIFY(profiles.save(profile));
        Connection connection {profiles};
        connection.open(profile.id, password);
        QTRY_VERIFY_WITH_TIMEOUT((connection.status().state == State::Negotiated) || (connection.status().state == State::Failed), 15000);
        QCOMPARE(connection.status().failure, Failure::None);
        const QHash<QString, QVersionNumber> versions {
            {u"v5.0.5"_s, {2, 11, 2}}, {u"v5.1.4"_s, {2, 11, 4}},
            {u"v5.2.4"_s, {2, 15, 1}}, {u"v5.3.2"_s, {2, 16, 2}}
        };
        const ServerInfo server = connection.status().server;
        QCOMPARE(server.apiVersion, versions.value(server.applicationVersion));
        qInfo() << (package.isEmpty() ? "Stock server" : "Packaged desktop") << server.applicationVersion << server.apiVersion;
        SyncToken committed;
        quint64 incarnation = 0;
        int frames = 0;
        QHash<QString, TorrentData> current;
        bool haveRow = false;
        QHash<QString, CategoryData> categories;
        bool haveCategory = false;
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &change)
        {
            QCOMPARE(change.full, (frames == 0) || (committed.attempt != token.attempt));
            committed = token;
            if (change.full)
            {
                current.clear();
                categories.clear();
            }
            QVERIFY(change.serverState.downloadSpeed.has_value());
            if (change.torrents.contains(id))
            {
                const auto row = change.torrents.value(id);
                QCOMPARE(row.name.value_or(QString()), u"sample.bin"_s);
                QCOMPARE(row.category.value_or(QString()), u"sample"_s);
                QCOMPARE(row.size.value_or(-1), 10);
                incarnation = row.incarnation;
                haveRow = true;
            }
            for (auto it = change.torrents.cbegin(); it != change.torrents.cend(); ++it)
                current.insert(it.key(), it.value());
            for (const auto &removed : change.removedTorrents)
                current.remove(removed);
            categories.insert(change.categories);
            for (const auto &name : change.removedCategories)
                categories.remove(name);
            haveCategory |= change.categories.contains(u"sample"_s);
            ++frames;
            connection.acknowledge(token, true);
        });
        connection.startSync();
        QTRY_VERIFY_WITH_TIMEOUT(((frames >= 2) && haveRow && haveCategory) || (connection.status().state == State::Failed), 12000);
        QCOMPARE(connection.status().state, State::Ready);
        QSignalSpy detail {&connection, &Connection::detailReceived};
        for (const auto tab : {Detail::General, Detail::Files, Detail::Trackers, Detail::Peers, Detail::WebSeeds, Detail::Pieces})
        {
            detail.clear();
            connection.selectDetail(id, tab);
            QTRY_VERIFY_WITH_TIMEOUT(!detail.isEmpty(), 5000);
            const auto response = detail.first().first().value<DetailRows>();
            QVERIFY2(response.available, qPrintable(QString::number(static_cast<int>(tab))));
            if (tab == Detail::Files)
            {
                QCOMPARE(response.rows.size(), 1);
                QCOMPARE(response.rows.first().first().toString(), u"sample.bin"_s);
            }
            if (tab == Detail::Pieces)
                QCOMPARE(response.rows.size(), 1);
        }
        connection.selectDetail();
        if (smoke)
        {
            const QByteArray addedInfo = QByteArray(info).replace("sample.bin", "upload.bin");
            QFile upload {root.filePath(u"upload.torrent"_s)};
            QVERIFY(upload.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            const QByteArray uploadBytes = "d4:info" + addedInfo + "e";
            QCOMPARE(upload.write(uploadBytes), uploadBytes.size());
            upload.close();
            const auto addedId = QString::fromLatin1(QCryptographicHash::hash(addedInfo, QCryptographicHash::Sha1).toHex());
            const auto folder = root.filePath(u"server files"_s);
            QVERIFY(QDir().mkpath(folder));
            Command add {Action::UploadTorrent, {}, 0, upload.fileName(), {}, folder};
            add.stopped = true;
            QVERIFY(!connection.controlsEnabled());
            QVERIFY(!connection.submit(committed, add));
            QVERIFY(!current.contains(addedId));
            connection.setControlsEnabled(true);
            QVERIFY(connection.controlsEnabled());
            QSignalSpy operations {&connection, &Connection::commandChanged};
            QVERIFY(connection.submit(committed, add));
            QTRY_COMPARE_WITH_TIMEOUT(operations.size(), 2, 12000);
            QCOMPARE(operations.last().first().value<CommandResult>().outcome, Outcome::Confirmed);
            QVERIFY(current.contains(addedId));
            const auto added = current.value(addedId);
            QCOMPARE(added.name.value_or(QString()), u"upload.bin"_s);
            QVERIFY((added.state == u"stoppedDL") || (added.state == u"pausedDL"));
            const auto actualFolder = QFileInfo(added.savePath.value_or(QString())).canonicalFilePath();
            QVERIFY(!actualFolder.isEmpty());
            QCOMPARE(actualFolder, QFileInfo(folder).canonicalFilePath());
            QVERIFY(upload.exists());
            QVERIFY(!QFile::exists(QDir(folder).filePath(u"upload.bin"_s)));

            if (!proxyScript.isEmpty())
            {
                QFile requestDrop {root.filePath(u"drop-upload-reply"_s)};
                QVERIFY(requestDrop.open(QIODevice::WriteOnly | QIODevice::NewOnly));
                requestDrop.close();
                const QByteArray lostInfo = QByteArray(info).replace("sample.bin", "unseen.bin");
                const QByteArray lostBytes = "d4:info" + lostInfo + "e";
                const auto lostId = QString::fromLatin1(QCryptographicHash::hash(lostInfo, QCryptographicHash::Sha1).toHex());
                QVERIFY(upload.open(QIODevice::WriteOnly | QIODevice::Truncate));
                QCOMPARE(upload.write(lostBytes), lostBytes.size());
                upload.close();
                operations.clear();
                QVERIFY(connection.submit(committed, add));
                QTRY_COMPARE_WITH_TIMEOUT(operations.size(), 2, 12000);
                QCOMPARE(operations.last().first().value<CommandResult>().outcome, Outcome::Unknown);
                QVERIFY(!requestDrop.exists());
                connection.refresh();
                QTRY_VERIFY_WITH_TIMEOUT(current.contains(lostId), 10000);

                const auto attempt = committed.attempt;
                const int frontend = url.port();
                QVERIFY((frontend > 0) && (frontend <= 65535));
                proxy.kill();
                QVERIFY(proxy.waitForFinished(5000));
                connection.refresh();
                QTRY_VERIFY_WITH_TIMEOUT(connection.status().state == State::Backoff, 5000);
                QVERIFY(!connection.controlsEnabled());
                QVERIFY(!connection.submit(committed, add));
                startProxy(static_cast<quint16>(frontend));
                QTRY_VERIFY_WITH_TIMEOUT((connection.status().state == State::Ready)
                        && (committed.attempt != attempt), 15000);
                QVERIFY(!connection.controlsEnabled());
                QCOMPARE(operations.size(), 2);
                QVERIFY(current.contains(id) && current.contains(addedId) && current.contains(lostId));
                QFile calls {root.filePath(u"upload-calls"_s)};
                QVERIFY(calls.open(QIODevice::ReadOnly));
                QCOMPARE(calls.readAll(), "add\nadd\n");
                qInfo() << "TLS proxy lost an upload reply without replay and reconnected with controls revoked.";
            }

            QSignalSpy drained {&connection, &Connection::drained};
            connection.shutdown();
            QTRY_COMPARE(drained.size(), 1);
            // Close only our disposable child. Some native tray configurations
            // keep the process alive after the window receives a close event.
            process.terminate();
            if (!process.waitForFinished(5000) && (process.state() != QProcess::NotRunning))
            {
                process.kill();
                QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 5000);
            }
            return;
        }
        connection.setControlsEnabled(true);
        QVERIFY(connection.controlsEnabled());
        QSignalSpy operations {&connection, &Connection::commandChanged};
        const auto run = [&](const Command &command, const Outcome expected = Outcome::Confirmed)
        {
            operations.clear();
            QVERIFY(connection.submit(committed, command));
            QTRY_COMPARE_WITH_TIMEOUT(operations.size(), 2, 12000);
            const auto outcome = operations.last().first().value<CommandResult>().outcome;
            if (outcome != expected)
                qInfo() << "Action" << static_cast<int>(command.action);
            QCOMPARE(outcome, expected);
        };
        const QList<Target> targets {{id, incarnation}};
        Command category {Action::CreateCategory, {}, 0, u"Work + test"_s};
        category.reviewed = true;
        category.serverPath = root.filePath(u"first"_s);
        run(category);
        run(category, Outcome::Conflict);
        category.action = Action::EditCategory;
        category.categoryBefore = categories.value(category.text);
        category.serverPath = root.filePath(u"second"_s);
        run(category);
        category.action = Action::DeleteCategory;
        category.serverPath.clear();
        run(category, Outcome::Conflict);
        category.categoryBefore = categories.value(category.text);
        run(category);
        category.text = u"sample"_s;
        category.categoryBefore = categories.value(category.text);
        run(category, Outcome::Conflict);
        Command tag {Action::CreateTag, {}, 0, u"client + test"_s};
        tag.reviewed = true;
        run(tag);
        run({Action::AddTag, targets, 0, tag.text});
        tag.action = Action::DeleteTag;
        run(tag, Outcome::Conflict);
        run({Action::RemoveTag, targets, 0, tag.text});
        run(tag);
        Command download {Action::DownloadLimit, targets, 32768};
        download.previousRates.insert(id, current.value(id).downloadLimit.value_or(-2));
        run(download);
        run(download, Outcome::Invalid);
        Command uploadLimit {Action::UploadLimit, targets, 8192};
        uploadLimit.previousRates.insert(id, current.value(id).uploadLimit.value_or(-2));
        run(uploadLimit);
        download.previousRates[id] = 32768;
        download.value = 0;
        run(download);

        detail.clear();
        connection.selectDetail(id, Detail::Trackers);
        QTRY_VERIFY(!detail.isEmpty());
        const auto trackerChange = [&](const Action action, const QString &url, const int expectedRows)
        {
            const auto before = detail.last().first().value<DetailRows>();
            QVERIFY(!before.trackerRevision.isEmpty());
            Command change {action, targets, 3, url};
            change.trackerRevision = before.trackerRevision;
            detail.clear();
            run(change);
            QTRY_VERIFY(!detail.isEmpty());
            const auto after = detail.last().first().value<DetailRows>();
            QVERIFY(after.trackerRevision != before.trackerRevision);
            QCOMPARE(after.rows.size(), expectedRows);
            if (expectedRows == 4)
                QCOMPARE(after.rows.last().first().toString(), u"127.0.0.1"_s);
        };
        trackerChange(Action::AddTracker, u"http://127.0.0.1:1/announce?a=1&b=2"_s, 4);
        trackerChange(Action::EditTracker, u"http://127.0.0.1:1/changed?x=a%2Fb"_s, 4);
        trackerChange(Action::RemoveTracker, {}, 3);
        connection.selectDetail();
        for (const auto action : {Action::Sequential, Action::FirstLast, Action::ForceStart})
        {
            for (const int desired : {1, 0})
            {
                const auto row = current.value(id);
                Command option {action, {{id, row.incarnation, TorrentReview::from(row)}}, desired};
                option.reviewed = true;
                run(option);
                const auto after = TorrentReview::from(current.value(id));
                QVERIFY(after && (transferOption(action, *after) == static_cast<bool>(desired)));
            }
        }
        // Disabling force start resumes ordinary queueing. Stop before testing Start.
        run({Action::Stop, targets});
        run({Action::Start, targets});
        run({Action::Reannounce, targets}, Outcome::Accepted);
        run({Action::Stop, targets});
        if (server.hasSessionState)
        {
            run({Action::PauseSession});
            run({Action::ResumeSession});
        }
        detail.clear();
        connection.selectDetail(id, Detail::Files);
        QTRY_VERIFY(!detail.isEmpty());
        run({Action::FilePriority, targets, 6, {}, {0}});
        connection.selectDetail();
        run({Action::UploadTorrent, {}, 0, torrent.fileName()}, Outcome::Duplicate);
        const QByteArray second = QByteArray(info).replace("sample.bin", "second.bin");
        QFile upload {root.filePath(u"upload.torrent"_s)};
        QVERIFY(upload.open(QIODevice::WriteOnly));
        QVERIFY(upload.write("d4:info" + second + "e") > 0);
        upload.close();
        const auto path = root.filePath(u"server + files"_s);
        Command addFile {Action::UploadTorrent, {}, 0, upload.fileName(), {}, path};
        addFile.add = {u"Renamed"_s, u"sample"_s, {u"test"_s}, u"Original"_s};
        run(addFile);
        const auto uploadedId = QString::fromLatin1(QCryptographicHash::hash(second, QCryptographicHash::Sha1).toHex());
        const auto uploaded = current.value(uploadedId);
        QCOMPARE(uploaded.name.value_or(QString()), u"Renamed"_s);
        QCOMPARE(uploaded.category.value_or(QString()), u"sample"_s);
        QVERIFY(uploaded.tags && uploaded.tags->contains(u"test"_s));
        QVERIFY(upload.exists());
        Command rename {Action::Rename, {{uploadedId, uploaded.incarnation, TorrentReview::from(uploaded)}}, 0, u"New + name & test"_s};
        rename.reviewed = true;
        run(rename);
        QCOMPARE(current.value(uploadedId).name.value_or(QString()), rename.text);
        QVERIFY(current.value(uploadedId).contentPath == uploaded.contentPath);
        run(rename, Outcome::Invalid);
        run({Action::AddMagnet, {}, 0, u"magnet:?xt=urn:btih:"_s + QString(40, u'd'), {}, path});
        QCOMPARE(current.value(QString::fromLatin1(QCryptographicHash::hash(second, QCryptographicHash::Sha1).toHex())).savePath.value_or(QString()), path);
        QCOMPARE(current.value(QString(40, u'd')).savePath.value_or(QString()), path);
        run({Action::QueueDown, targets});
        run({Action::QueueUp, targets});
        run({Action::QueueBottom, targets});
        run({Action::QueueTop, targets});
        run({Action::Recheck, targets}, Outcome::Accepted);
        QSignalSpy reads {&connection, &Connection::inspected};
        QVERIFY(!connection.inspect(Query::Limits).isNull());
        QTRY_COMPARE(reads.size(), 1);
        const auto preferences = reads.takeFirst().at(1).value<Inspection>();
        QVERIFY(ServerPath {preferences.savePath}.valid());
        QVERIFY(!preferences.contentLayout.isEmpty());
        auto limits = preferences.limits;
        QCOMPARE(limits.size(), limitFields().size());
        Command settingsChange {Action::SetPreferences};
        settingsChange.limits.baseline = limits;
        settingsChange.limits.changes = {
            {u"up_limit"_s, 123 * 1024}, {u"max_active_downloads"_s, -1},
            {u"slow_torrent_dl_rate_threshold"_s, 12}, {u"slow_torrent_inactive_timer"_s, 90},
            {u"dont_count_slow_torrents"_s, !limits.value(u"dont_count_slow_torrents"_s)},
            {u"limit_lan_peers"_s, !limits.value(u"limit_lan_peers"_s)},
            {u"add_to_top_of_queue"_s, !limits.value(u"add_to_top_of_queue"_s)},
            {u"max_connec"_s, 313},
            {u"max_active_checking_torrents"_s, 2}
        };
        limits.insert(settingsChange.limits.changes);
        run(settingsChange);
        run(settingsChange, Outcome::Conflict);
        QVERIFY(!connection.inspect(Query::Limits).isNull());
        QTRY_COMPARE(reads.size(), 1);
        QCOMPARE(reads.takeFirst().at(1).value<Inspection>().limits, limits);

        const QString moved = root.filePath(u"moved + files"_s);
        QVERIFY(QDir().mkpath(moved));
        QVERIFY(!connection.inspect(Query::Directories, {root.path()}).isNull());
        QTRY_COMPARE(reads.size(), 1);
        const auto listing = reads.takeFirst().at(1).value<Inspection>();
        QVERIFY(listing.available);
        QVERIFY(listing.directories.contains(moved));
        QVERIFY(!listing.directories.contains(upload.fileName()));

        // Only fixture-owned files are eligible for removal. Check the actual server
        // directory independently of a successful response and disappearance from sync.
        for (const bool removeFiles : {false, true})
        {
            const QByteArray name = removeFiles ? "delete.bin" : "retain.bin";
            const QByteArray metadata = QByteArray(info).replace("sample.bin", name);
            const auto key = QString::fromLatin1(QCryptographicHash::hash(metadata, QCryptographicHash::Sha1).toHex());
            const QString content = path + u'/' + QString::fromLatin1(name);
            const QString destination = moved + u'/' + QString::fromLatin1(name);
            QVERIFY(QDir().mkpath(path));
            QFile payload(content);
            QVERIFY(payload.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            QCOMPARE(payload.write("local data"), 10);
            payload.close();
            QVERIFY(upload.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(upload.write("d4:info" + metadata + "e") > 0);
            upload.close();
            run({Action::UploadTorrent, {}, 0, upload.fileName(), {}, path});
            const auto reviewed = [&](const Action action)
            {
                const auto row = current.value(key);
                Command command {action, {{key, row.incarnation, TorrentReview::from(row)}}};
                command.reviewed = true;
                return command;
            };
            QVERIFY(TorrentReview::from(current.value(key)));
            if (!removeFiles)
            {
                auto category = reviewed(Action::SetCategory);
                category.text = u"sample"_s;
                run(category);
                auto automatic = reviewed(Action::SetAutomatic);
                automatic.value = 1;
                run(automatic);
                // The flag can reach sync while libtorrent is still moving the payload.
                // Wait for that move and a fresh snapshot before reviewing the next change.
                QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(content), 12000);
                const int beforeMove = frames;
                connection.refresh();
                QTRY_VERIFY_WITH_TIMEOUT((frames > beforeMove) && current.value(key).state
                        && (current.value(key).state != u"moving"), 12000);
                run(reviewed(Action::SetAutomatic));
            }
            auto move = reviewed(Action::Move);
            move.serverPath = moved;
            run(move);
            QTRY_VERIFY(QFile::exists(destination));
            QVERIFY(!QFile::exists(content));
            auto removal = reviewed(removeFiles ? Action::DeleteFiles : Action::Remove);
            removal.confirmedDeletion = removeFiles;
            const auto &review = removal.targets.first().review;
            QVERIFY(review);
            QCOMPARE(review->content.text, destination);
            QCOMPARE(review->save.text, moved);
            QVERIFY(QFileInfo(destination).canonicalFilePath().startsWith(QFileInfo(root.path()).canonicalFilePath() + u'/'));
            run(removal);
            QVERIFY(!current.contains(key));
            if (removeFiles)
                QTRY_VERIFY(!QFile::exists(destination));
            else
                QVERIFY(QFile::exists(destination));
        }
        QFile retained(moved + u"/retain.bin");
        QVERIFY(retained.open(QIODevice::ReadOnly));
        QCOMPARE(retained.readAll(), "local data");
        QVERIFY(upload.exists());
        QVERIFY(current.contains(id));

        // Use an independent two-file payload so even older stock servers can exercise both renames.
        QVERIFY(QDir().mkpath(path + u"/bundle"));
        QFile firstContent {path + u"/bundle/a.bin"};
        QFile secondContent {path + u"/bundle/b.bin"};
        QVERIFY(firstContent.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QVERIFY(secondContent.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QCOMPARE(firstContent.write("test"), 4);
        QCOMPARE(secondContent.write(QByteArray(16384, 'b')), 16384);
        firstContent.close();
        secondContent.close();
        QVERIFY(upload.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(upload.write(selectionTorrent(1).replace("4:set1", "6:bundle")) > 0);
        upload.close();
        const auto bundle = readUpload(upload.fileName());
        QCOMPARE(bundle.files.size(), 2);
        run({Action::UploadTorrent, {}, 0, upload.fileName(), {}, path});
        QVERIFY(current.contains(bundle.id()));
        detail.clear();
        connection.selectDetail(bundle.id(), Detail::Files);
        QTRY_VERIFY(!detail.isEmpty());
        const auto renamePath = [&](const Action action, const QString &source, const QString &newName)
        {
            const auto before = detail.last().first().value<DetailRows>();
            QCOMPARE(before.fileIds.size(), 2);
            const auto transfer = current.value(bundle.id());
            Command change {action, {{bundle.id(), transfer.incarnation, TorrentReview::from(transfer)}}, 0, newName};
            change.reviewed = true;
            change.serverPath = source;
            for (const auto &fields : before.rows)
                change.fileLayout.append({fields.at(0).toString(), fields.at(1).toLongLong()});
            run(change);
        };
        renamePath(Action::RenameFile, u"bundle/a.bin"_s, u"file + 1.bin"_s);
        QTRY_VERIFY(QFile::exists(path + u"/bundle/file + 1.bin"));
        QVERIFY(!firstContent.exists());
        renamePath(Action::RenameFolder, u"bundle"_s, u"renamed"_s);
        QTRY_VERIFY(QFile::exists(path + u"/renamed/b.bin"));
        QVERIFY(!secondContent.exists());
        QFile renamed {path + u"/renamed/file + 1.bin"};
        QVERIFY(renamed.open(QIODevice::ReadOnly));
        QCOMPARE(renamed.readAll(), "test");
        connection.selectDetail();

        for (const int version : {1, 2, 3})
        {
#ifndef QBT_USES_LIBTORRENT2
            if (version != 1)
                continue;
#endif
            QVERIFY(upload.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(upload.write(selectionTorrent(version)) > 0);
            upload.close();
            const auto metadata = readUpload(upload.fileName());
            QCOMPARE(metadata.files.size(), 2);
            Command selected {Action::UploadTorrent, {}, 0, upload.fileName(), {}, path};
            selected.add.previewId = metadata.id();
            selected.add.fingerprint = metadata.fingerprint;
            selected.add.priorities = {0, 6};
            selected.add.category = u"sample"_s;
            if (!supportsFileSelection(server.apiVersion))
            {
                QVERIFY(!connection.submit(committed, selected));
                break;
            }
            qInfo() << "Selective upload, format" << version;
            run(selected, Outcome::FilesVerified);
            QVERIFY(current.contains(metadata.id()));
            const auto row = current.value(metadata.id());
            QCOMPARE(row.state, u"stoppedDL"_s);
            QCOMPARE(row.category.value_or(QString()), u"sample"_s);
            QCOMPARE(row.downloaded.value_or(-1), 0);
            run(selected, Outcome::Duplicate);
        }
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        process.terminate();
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 12000);
        QCOMPARE(process.exitCode(), 0);
    }

    void cancelBackoffAndShutdown()
    {
        Fixture f;
        QVERIFY(f.init());
        f.server.responses = {LOGIN, {503}};
        Connection connection {f.profiles, nullptr, {1500, 300, 2}};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Backoff);
        connection.close();
        QTest::qWait(450);
        QCOMPARE(f.server.requests.size(), 2);
        QCOMPARE(connection.status().state, State::Idle);

        f.server.responses = {LOGIN, API, APP, {200, {}, {}, 3000}};
        connection.open(f.profile.id, f.password);
        QTRY_COMPARE(connection.status().state, State::Negotiated);
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        connection.shutdown();
        connection.open(f.profile.id, f.password);
        QCOMPARE(connection.status().state, State::Idle);
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 2000);
        QCOMPARE(f.server.requests.size(), 6);
        QVERIFY(f.server.requests.last().line.startsWith("POST /proxy/qbt/api/v2/auth/logout "));
    }

    void untrustedCertificate()
    {
        Fixture f;
        QVERIFY(f.init());
        QVERIFY(QSslSocket::supportsSsl());
        QVERIFY(f.server.enableTls());
        f.profile.endpoint = f.server.endpoint();
        QVERIFY(f.profiles.save(f.profile));
        QVERIFY(f.secrets.remember(f.profile, f.password));
        Connection connection {f.profiles};
        connection.open(f.profile.id);
        QTRY_COMPARE(connection.status().state, State::Failed);
        QCOMPARE(connection.status().failure, Failure::Certificate);
        QVERIFY(f.server.requests.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestRemoteConnection)
#include "testremoteconnection.moc"
