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

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "desktop/connection.h"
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
        insecure.allowInsecureHttp = true;
        QVERIFY(insecure.normalize());
        QCOMPARE(insecure.endpoint.path(), u"/x/"_s);
        MemorySecrets secrets;
        QVERIFY(!secrets.remember(insecure, QUuid::createUuid().toString()));
        auto ipv6 = makeProfile(QUrl(u"http://[::1]:8080"_s));
        QVERIFY(ipv6.normalize());
        QCOMPARE(ipv6.endpoint.path(), u"/"_s);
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
        QCOMPARE(connection.status().failure, failure);
        QCOMPARE(f.server.requests.size(), 1);
        QVERIFY(!connection.status().server.canReadMainData);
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

#ifdef Q_OS_LINUX
    void localNox()
    {
        const auto binary = qEnvironmentVariable("QBITRELAY_TEST_NOX");
        if (binary.isEmpty())
            QSKIP("Set QBITRELAY_TEST_NOX to the isolated local server build to run this integration case");

        QTemporaryDir root;
        QVERIFY(root.isValid());
        QTcpServer reserve;
        QVERIFY(reserve.listen(QHostAddress::LocalHost));
        const quint16 port = reserve.serverPort();
        const QString fileName = root.filePath(u"qBittorrent/config/qBittorrent.conf"_s);
        QSettings settings {fileName, QSettings::IniFormat};
        settings.setValue(u"Meta/MigrationVersion"_s, 12);
        settings.setValue(u"WebUI/Enabled"_s, true);
        settings.setValue(u"WebUI/LocalHostAuth"_s, true);
        settings.setValue(u"WebUI/Address"_s, u"127.0.0.1"_s);
        settings.setValue(u"WebUI/Port"_s, port);
        settings.setValue(u"WebUI/UseUPnP"_s, false);
        settings.setValue(u"Network/PortForwardingEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/InterfaceAddress"_s, u"127.0.0.1"_s);
        settings.setValue(u"BitTorrent/Session/Port"_s, 0);
        settings.setValue(u"BitTorrent/Session/DHTEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/LSDEnabled"_s, false);
        settings.setValue(u"BitTorrent/Session/PeXEnabled"_s, false);
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);

        QProcessEnvironment env;
        for (const auto *key : {"HOME", "TMPDIR", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
            env.insert(QString::fromLatin1(key), root.path());
        env.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
        env.insert(u"PATH"_s, qEnvironmentVariable("PATH"));
        QProcess process;
        process.setWorkingDirectory(root.path());
        process.setProcessEnvironment(env);
        QByteArray output;
        connect(&process, &QProcess::readyReadStandardOutput, &process, [&process, &output]
        {
            output += process.readAllStandardOutput();
        });
        reserve.close();
        process.start(binary, {u"--profile="_s + root.path(), u"--confirm-legal-notice"_s});
        const QByteArray marker = "A temporary password is provided for this session: ";
        QTRY_VERIFY_WITH_TIMEOUT(output.contains(marker) && output.sliced(output.indexOf(marker)).contains('\n'), 12000);
        const auto password = output.sliced(output.indexOf(marker) + marker.size()).split('\n').first().trimmed();
        QVERIFY(!password.isEmpty());
        const auto url = QUrl(u"http://127.0.0.1:%1"_s.arg(port));
        QVERIFY(output.contains(url.toEncoded()));

        MemorySecrets secrets;
        ProfileStore profiles {root.path(), secrets};
        QVERIFY(profiles.load());
        auto profile = makeProfile(url);
        profile.username = u"admin"_s;
        QVERIFY(profiles.save(profile));
        Connection connection {profiles};
        connection.open(profile.id, QString::fromUtf8(password));
        QTRY_VERIFY((connection.status().state == State::Negotiated) || (connection.status().state == State::Failed));
        QCOMPARE(connection.status().failure, Failure::None);
        QCOMPARE(connection.status().server.applicationVersion, u"v5.3.2"_s);
        QCOMPARE(connection.status().server.apiVersion, QVersionNumber(2, 16, 2));
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        process.terminate();
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 12000);
        QCOMPARE(process.exitCode(), 0);
    }
#endif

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
