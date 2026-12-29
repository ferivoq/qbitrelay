/*
 * qBitRelay local session regression tests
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

#include <optional>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#ifndef DISABLE_GUI
#include <QAbstractItemModelTester>
#include <QItemSelectionModel>
#endif

#include "base/bittorrent/infohash.h"
#include "base/bittorrent/session.h"
#include "base/bittorrent/torrentdescriptor.h"
#include "base/global.h"
#include "base/logger.h"
#include "base/net/portforwarder.h"
#include "base/net/proxyconfigurationmanager.h"
#include "base/preferences.h"
#include "base/profile.h"
#include "base/settingsstorage.h"
#ifndef DISABLE_GUI
#include "gui/transferlistmodel.h"
#include "gui/transferlistsortmodel.h"
#include "gui/uithememanager.h"
#endif

using namespace BitTorrent;

namespace
{
    const QByteArray PAYLOAD = "local data";
    const QString CATEGORY = u"Local"_s;
    const Tag TAG {u"offline"_s};

    // One v1 piece, no trackers, web seeds or peers.
    QByteArray makeTorrent(const QByteArray &name)
    {
        return "d4:infod6:lengthi" + QByteArray::number(PAYLOAD.size())
            + "e4:name" + QByteArray::number(name.size()) + ':' + name
            + "12:piece lengthi16384e6:pieces20:" + QCryptographicHash::hash(PAYLOAD, QCryptographicHash::Sha1)
            + "7:privatei1eee";
    }

    // Configure the engine before it creates any sockets. Each restart reads
    // the same temporary profile from disk, including the storage setting.
    void configureProfile(const ResumeDataStorageType storage)
    {
        auto *settings = SettingsStorage::instance();
        settings->storeValue(u"Meta/MigrationVersion"_s, 12);
        settings->storeValue(u"WebUI/Enabled"_s, false);
        settings->storeValue(u"Network/PortForwardingEnabled"_s, false);
        settings->storeValue(u"BitTorrent/Session/InterfaceAddress"_s, u"127.0.0.1"_s);
        settings->storeValue(u"BitTorrent/Session/Port"_s, 0);
        settings->storeValue(u"BitTorrent/Session/DHTEnabled"_s, false);
        settings->storeValue(u"BitTorrent/Session/LSDEnabled"_s, false);
        settings->storeValue(u"BitTorrent/Session/PeXEnabled"_s, false);
        settings->storeValue(u"BitTorrent/Session/ResumeDataStorageType"_s, storage);
    }

    class LocalProfile final
    {
        Q_DISABLE_COPY_MOVE(LocalProfile)

    public:
        explicit LocalProfile(const QTemporaryDir &root, const std::optional<ResumeDataStorageType> storage)
        {
            Logger::initInstance();
            Profile::initInstance(Path(root.path()), {}, false);
            SettingsStorage::initInstance();
            if (storage)
                configureProfile(*storage);
        }

        ~LocalProfile()
        {
            SettingsStorage::freeInstance();
            Profile::freeInstance();
            Logger::freeInstance();
        }
    };

    class LocalSession final
    {
        Q_DISABLE_COPY_MOVE(LocalSession)

    public:
        explicit LocalSession(const QTemporaryDir &root, const std::optional<ResumeDataStorageType> storage = {})
            : m_profile {root, storage}
        {
            Preferences::initInstance();
            Net::ProxyConfigurationManager::initInstance();
            Session::initInstance();
#ifndef DISABLE_GUI
            UIThemeManager::initInstance();
#endif
        }

        ~LocalSession()
        {
#ifndef DISABLE_GUI
            UIThemeManager::freeInstance();
#endif
            Session::freeInstance();
            Net::ProxyConfigurationManager::freeInstance();
            Preferences::freeInstance();
        }

    private:
        LocalProfile m_profile;
    };
}

class TestLocalSession final : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TestLocalSession)

public:
    TestLocalSession() = default;

private slots:
    void initTestCase() const
    {
        // CustomProfile includes the application name in its directory.
        // The driver and the child must resolve exactly the same profile.
        QCoreApplication::setApplicationName(u"qBittorrent"_s);
    }

    void initTestCase_data() const
    {
        QTest::addColumn<ResumeDataStorageType>("storage");
        QTest::newRow("legacy") << ResumeDataStorageType::Legacy;
        QTest::newRow("sqlite") << ResumeDataStorageType::SQLite;
    }

    void testResume() const
    {
        QFETCH_GLOBAL(ResumeDataStorageType, storage);
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString fileName = u"alpha.bin"_s;
        const QString savePath = root.filePath(u"content"_s);
        QVERIFY(QDir().mkpath(savePath));
        QFile file {QDir(savePath).filePath(fileName)};
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QCOMPARE(file.write(PAYLOAD), PAYLOAD.size());
        file.close();

        TorrentID id;
        QString dataPath;
        {
            const LocalSession firstRun {root, storage};
            auto *session = Session::instance();
            QSignalSpy restored {session, &Session::restored};
            QTRY_COMPARE_WITH_TIMEOUT(restored.size(), 1, 10000);
            QVERIFY(session->isRestored());
            QCOMPARE(session->torrentsCount(), 0);
            QCOMPARE(session->resumeDataStorageType(), storage);
            QCOMPARE(session->networkInterfaceAddress(), u"127.0.0.1"_s);
            QVERIFY(!session->isDHTEnabled());
            QVERIFY(!session->isLSDEnabled());
            QVERIFY(!session->isPeXEnabled());
            QVERIFY(!Net::PortForwarder::instance()->isEnabled());
            dataPath = specialFolderLocation(SpecialFolder::Data).data();

            const auto descriptor = TorrentDescriptor::load(makeTorrent(fileName.toUtf8()));
            QVERIFY(descriptor);
            id = descriptor.value().infoHash().toTorrentID();
            AddTorrentParams params;
            params.addStopped = true;
            params.seedMode = true;
            params.savePath = Path(savePath);
            params.category = CATEGORY;
            params.tags.insert(TAG);

            QSignalSpy added {session, &Session::torrentAdded};
            QSignalSpy loaded {session, &Session::torrentsLoaded};
            QVERIFY(session->addTorrent(descriptor.value(), params));
            QTRY_COMPARE_WITH_TIMEOUT(added.size(), 1, 10000);
            QCOMPARE(loaded.size(), 1);
            const Torrent *torrent = session->getTorrent(id);
            QVERIFY(torrent);
            QVERIFY(torrent->isStopped());
            QTRY_COMPARE_WITH_TIMEOUT(torrent->state(), TorrentState::StoppedUploading, 10000);
        }

        const QDir dataDir {dataPath};
        const bool sqlite = (storage == ResumeDataStorageType::SQLite);
        QCOMPARE(dataDir.exists(u"torrents.db"_s), sqlite);
        QCOMPARE(dataDir.exists(u"BT_backup/%1.fastresume"_s.arg(id.toString())), !sqlite);

        {
            const LocalSession restart {root};
            auto *session = Session::instance();
            QSignalSpy restored {session, &Session::restored};
            QSignalSpy added {session, &Session::torrentAdded};
            QSignalSpy loaded {session, &Session::torrentsLoaded};
            QTRY_COMPARE_WITH_TIMEOUT(restored.size(), 1, 10000);
            QCOMPARE(session->resumeDataStorageType(), storage);
            QCOMPARE(added.size(), 0);
            QCOMPARE(loaded.size(), 1);
            QCOMPARE(session->torrentsCount(), 1);
            Torrent *torrent = session->getTorrent(id);
            QVERIFY(torrent);
            QCOMPARE(torrent->name(), fileName);
            QCOMPARE(torrent->category(), CATEGORY);
            QVERIFY(torrent->tags().contains(TAG));
            QVERIFY(torrent->savePath() == Path(savePath));
            QVERIFY(torrent->isStopped());
            QTRY_COMPARE_WITH_TIMEOUT(torrent->state(), TorrentState::StoppedUploading, 10000);

#ifndef DISABLE_GUI
            TransferListModel model;
            TransferListSortModel proxy;
            proxy.setSourceModel(&model);
            const QAbstractItemModelTester modelTester {&model};
            const QAbstractItemModelTester proxyTester {&proxy};
            QItemSelectionModel selection {&proxy};
            checkTransferList(model, proxy, selection, torrent);
            if (QTest::currentTestFailed())
                return;
#endif

            QSignalSpy started {session, &Session::torrentStarted};
            QSignalSpy stopped {session, &Session::torrentStopped};
            torrent->start();
            QTRY_COMPARE(started.size(), 1);
            QVERIFY(torrent->isRunning());
            QTRY_COMPARE_WITH_TIMEOUT(torrent->state(), TorrentState::StalledUploading, 10000);
#ifndef DISABLE_GUI
            proxy.setStatusFilter(TorrentFilter::Running);
            QCOMPARE(proxy.rowCount(), 1);
            QVERIFY(selection.hasSelection());
            proxy.setStatusFilter(TorrentFilter::All);
            QSignalSpy removed {&model, &QAbstractItemModel::rowsRemoved};
#endif
            torrent->stop();
            QTRY_COMPARE(stopped.size(), 1);
            QVERIFY(torrent->isStopped());
            QTRY_COMPARE_WITH_TIMEOUT(torrent->state(), TorrentState::StoppedUploading, 10000);

            QSignalSpy removing {session, &Session::torrentAboutToBeRemoved};
            QVERIFY(session->removeTorrent(id, TorrentRemoveOption::KeepContent));
            QCOMPARE(removing.size(), 1);
            QVERIFY(!session->getTorrent(id));
#ifndef DISABLE_GUI
            QCOMPARE(removed.size(), 1);
            QCOMPARE(model.rowCount(), 1);
            QCOMPARE(proxy.rowCount(), 1);
            QVERIFY(!selection.hasSelection());
            QCOMPARE(proxy.index(0, TransferListModel::TR_NAME).data().toString(), u"beta.bin"_s);
#endif
        }

        // Wait for shutdown to flush pending storage jobs before checking removal.
        {
            const LocalSession finalRun {root};
            auto *session = Session::instance();
            QTRY_VERIFY_WITH_TIMEOUT(session->isRestored(), 10000);
            QVERIFY(!session->getTorrent(id));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), PAYLOAD);
        }
    }

#ifdef Q_OS_LINUX
    // Exercise the real executable and its SIGTERM cleanup path, including
    // the application services that are absent from the model test.
    void testApplicationRestart() const
    {
        QFETCH_GLOBAL(ResumeDataStorageType, storage);
        const QString app = qEnvironmentVariable("QBT_TEST_APP");
        QVERIFY2(!app.isEmpty(), "Run through CTest to locate the application");
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        QString logPath;
        {
            const LocalProfile profile {root, storage};
            logPath = QDir(specialFolderLocation(SpecialFolder::Data).data()).filePath(u"logs/qbittorrent.log"_s);
            QVERIFY(SettingsStorage::instance()->save());
        }
        QProcessEnvironment env;
        for (const auto *key : {"PATH", "LD_LIBRARY_PATH", "QT_PLUGIN_PATH"})
        {
            if (qEnvironmentVariableIsSet(key))
                env.insert(QString::fromLatin1(key), qEnvironmentVariable(key));
        }
        for (const auto *key : {"HOME", "TMPDIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_RUNTIME_DIR"})
            env.insert(QString::fromLatin1(key), root.path());
        env.insert(u"QT_QPA_PLATFORM"_s, u"offscreen"_s);
        env.insert(u"LC_ALL"_s, u"C.UTF-8"_s);

        for (const bool restart : {false, true})
        {
            // Refuse to launch with defaults if the profile layout changes.
            const QSettings config {root.filePath(u"qBittorrent/config/qBittorrent.conf"_s), QSettings::IniFormat};
            QCOMPARE(config.value(u"BitTorrent/Session/InterfaceAddress"_s).toString(), u"127.0.0.1"_s);
            for (const auto &key : {u"BitTorrent/Session/DHTEnabled"_s, u"BitTorrent/Session/LSDEnabled"_s
                    , u"BitTorrent/Session/PeXEnabled"_s, u"Network/PortForwardingEnabled"_s, u"WebUI/Enabled"_s})
            {
                QVERIFY2(!config.value(key, true).toBool(), qPrintable(key));
            }

            // Only inspect messages written during this launch.
            const qint64 offset = QFileInfo(logPath).size();
            const auto readLog = [&logPath, offset]() -> QByteArray
            {
                QFile log {logPath};
                if (!log.open(QIODevice::ReadOnly) || !log.seek(offset))
                    return {};
                return log.readAll();
            };
            // "Restored torrent" is logged before Session::restored and GUI
            // initialization. A fresh command-line add runs after both.
            const QByteArray name = restart ? "second.bin" : "sample.bin";
            QFile fixture {root.filePath(QString::fromLatin1(name) + u".torrent"_s)};
            QVERIFY(fixture.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            const QByteArray metadata = makeTorrent(name);
            QCOMPARE(fixture.write(metadata), metadata.size());
            fixture.close();
            QStringList args {u"--profile="_s + root.path(), u"--confirm-legal-notice"_s
                , u"--skip-dialog=true"_s, u"--add-stopped=true"_s, u"--save-path="_s + root.path()};
#ifndef DISABLE_GUI
            args << u"--no-splash"_s;
#endif
            args << fixture.fileName();

            QProcess process;
            process.setWorkingDirectory(root.path());
            process.setProcessEnvironment(env);
            process.start(app, args);
            QVERIFY2(process.waitForStarted(), qPrintable(process.errorString()));
            const QByteArray event = "Added new torrent. Torrent: \"" + name + '"';
            QTRY_VERIFY_WITH_TIMEOUT(readLog().contains(event) || (process.state() == QProcess::NotRunning), 15000);
            QVERIFY(readLog().contains(event));
            process.terminate();
            QVERIFY2(process.waitForFinished(15000), restart ? "Timed out on restart" : "Timed out on first launch");
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            const QByteArray log = readLog();
            if (restart)
                QVERIFY(log.contains("Restored torrent. Torrent: \"sample.bin\""));
            QVERIFY(log.contains("Trying to listen on the following list of IP addresses: \"127.0.0.1:"));
            QVERIFY(log.contains("Distributed Hash Table (DHT) support: OFF"));
            QVERIFY(!log.contains("UPnP/NAT-PMP support: ON"));
            QVERIFY(!log.contains("WebUI: Now listening"));
            QVERIFY(log.contains("Saving resume data completed."));
            QVERIFY(log.contains("BitTorrent session successfully finished."));
            QVERIFY(log.contains("qBittorrent is now ready to exit"));
        }
    }
#endif

#ifndef DISABLE_GUI
private:
    void checkTransferList(TransferListModel &model, TransferListSortModel &proxy
            , QItemSelectionModel &selection, const Torrent *torrent) const
    {
        using Model = TransferListModel;
        QCOMPARE(model.rowCount(), 1);
        const auto value = [&model](const Model::Column column, const int role = Model::UnderlyingDataRole)
        {
            return model.index(0, column).data(role);
        };
        QCOMPARE(value(Model::TR_NAME, Qt::DisplayRole).toString(), u"alpha.bin"_s);
        QCOMPARE(value(Model::TR_NAME).toString(), torrent->name());
        QCOMPARE(value(Model::TR_STATUS, Qt::DisplayRole).toString(), u"Completed"_s);
        QCOMPARE(value(Model::TR_STATUS).value<TorrentState>(), TorrentState::StoppedUploading);
        QCOMPARE(value(Model::TR_SIZE).toLongLong(), PAYLOAD.size());
        QCOMPARE(value(Model::TR_PROGRESS, Qt::DisplayRole).toString(), u"100%"_s);
        QCOMPARE(value(Model::TR_PROGRESS).toReal(), 100.0);
        QCOMPARE(value(Model::TR_CATEGORY).toString(), CATEGORY);
        QVERIFY(value(Model::TR_TAGS).value<TagSet>().contains(TAG));
        QCOMPARE(value(Model::TR_PEERS, Model::AdditionalUnderlyingDataRole), QVariant(torrent->totalLeechersCount()));

        proxy.sort(Model::TR_NAME, Qt::AscendingOrder);
        selection.select(proxy.index(0, Model::TR_NAME), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QSignalSpy inserted {&model, &QAbstractItemModel::rowsInserted};
        const auto other = TorrentDescriptor::load(makeTorrent("beta.bin"));
        QVERIFY(other);
        AddTorrentParams params;
        params.addStopped = true;
        params.savePath = torrent->savePath();
        QVERIFY(Session::instance()->addTorrent(other.value(), params));
        QTRY_COMPARE_WITH_TIMEOUT(proxy.rowCount(), 2, 10000);

        QCOMPARE(inserted.size(), 1);
        const Torrent *second = Session::instance()->getTorrent(other.value().infoHash().toTorrentID());
        QVERIFY(second);
        QTRY_VERIFY_WITH_TIMEOUT(second->isStopped(), 10000);

        proxy.sort(Model::TR_NAME, Qt::DescendingOrder);
        QCOMPARE(selection.selectedRows().size(), 1);
        QCOMPARE(selection.selectedRows().first().row(), 1);
        QCOMPARE(model.torrentHandle(proxy.mapToSource(selection.selectedRows().first())), torrent);

        proxy.setCategoryFilter(CATEGORY);
        QCOMPARE(proxy.rowCount(), 1);
        proxy.disableCategoryFilter();
        QCOMPARE(proxy.rowCount(), 2);
        proxy.setTagFilter(TAG);
        QCOMPARE(proxy.rowCount(), 1);
        proxy.disableTagFilter();
        QCOMPARE(proxy.rowCount(), 2);
        proxy.setTrackerFilter(QString());
        QCOMPARE(proxy.rowCount(), 2);
        proxy.setTrackerFilter(TorrentFilter::AnyTrackerHost);
        proxy.setStatusFilter(TorrentFilter::Stopped);
        QCOMPARE(proxy.rowCount(), 2);
        proxy.setStatusFilter(TorrentFilter::All);
        QVERIFY(selection.hasSelection());
    }
#endif
};

QTEST_MAIN(TestLocalSession)
#include "testlocalsession.moc"
