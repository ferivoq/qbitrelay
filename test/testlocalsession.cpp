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

#include <algorithm>
#include <optional>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#ifndef DISABLE_GUI
#include <QAbstractItemModelTester>
#include <QApplication>
#include <QTimer>
#include <QTreeView>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPoint>
#include <QPointF>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTableView>
#include <QToolButton>
#include <QItemSelectionModel>
#include <QScopeGuard>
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
#include "desktop/connection.h"
#include "gui/addnewtorrentdialog.h"
#include "gui/localtransferfeed.h"
#include "gui/remotecontrols.h"
#include "gui/remotedetails.h"
#include "gui/remotefiletree.h"
#include "gui/remoteupload.h"
#include "gui/sessionpanel.h"
#include "gui/torrenttagsdialog.h"
#include "gui/transferlistfilters/categoryfiltermodel.h"
#include "gui/transferlistfilters/categoryfilterwidget.h"
#include "gui/transferlistfilters/tagfilterwidget.h"
#include "gui/transferlistfilters/statusfilterwidget.h"
#include "gui/transferlistfilters/tagfiltermodel.h"
#include "gui/transferlistfilters/trackersfilterwidget.h"
#include "gui/transferlistfilters/trackerstatusfilterwidget.h"
#include "gui/transferlistfilterswidget.h"
#include "gui/transferlistmodel.h"
#include "gui/transferlistsortmodel.h"
#include "gui/transferlistwidget.h"
#include "gui/uithememanager.h"
#include "remotehttpserver.h"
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

#ifdef Q_OS_LINUX
    // A loopback RSS publisher and a one-piece HTTP seed. No peers, DNS or public URLs.
    class FixtureServer final : public QTcpServer
    {
    public:
        FixtureServer()
        {
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                QTcpSocket *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]
                {
                    if (!socket->peek(8192).contains("\r\n\r\n"))
                        return;

                    const auto request = socket->readAll();
                    QByteArray body;
                    QByteArray status = "200 OK";
                    QByteArray headers;
                    if (request.startsWith("GET /feed "))
                    {
                        headers = "Content-Type: application/rss+xml\r\n";
                        body = "<rss version=\"2.0\"><channel><title>Offline</title>"
                            "<item><title>Fixture</title><guid>fixture</guid><enclosure type=\"application/x-bittorrent\" url=\""
                            + url("/rss.torrent") + "\"/></item></channel></rss>";
                    }
                    else if (request.startsWith("GET /rss.torrent "))
                    {
                        headers = "Content-Type: application/x-bittorrent\r\n";
                        body = makeTorrent("rss.bin");
                    }
                    else if (request.startsWith("GET /watched.bin "))
                    {
                        body = PAYLOAD;
                        if (request.toLower().contains("range: bytes=0-"))
                        {
                            status = "206 Partial Content";
                            headers = "Content-Range: bytes 0-" + QByteArray::number(body.size() - 1)
                                + "/" + QByteArray::number(body.size()) + "\r\n";
                        }
                    }
                    else
                    {
                        status = "404 Not Found";
                    }

                    socket->write("HTTP/1.1 " + status + "\r\n" + headers + "Content-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            });
        }

        QByteArray url(const QByteArray &path) const
        {
            return "http://127.0.0.1:" + QByteArray::number(serverPort()) + path;
        }
    };

    bool writeFixture(const QString &path, const QByteArray &data)
    {
        QFile file {path};
        return file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
                && (file.write(data) == data.size()) && file.flush();
    }
#endif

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

#ifndef DISABLE_GUI
    class FakeFeed final : public TransferFeed
    {
    public:
        using TransferFeed::rekey;
        using TransferFeed::remove;
        using TransferFeed::removeBatch;
        using TransferFeed::upsert;

        QStringList categories() const override { return {CATEGORY, CATEGORY + u"/child"_s}; }
        TagSet tags() const override { return {TAG}; }
        bool supports(const TransferAction action) const override
        {
            return (action == TransferAction::Start) || (action == TransferAction::Rename);
        }

        QList<TransferTarget> received;
        QString name;
        int calls = 0;

    private:
        bool execute(const TransferAction action, const QList<TransferTarget> &targets, const QString &value) override
        {
            received = targets;
            if (action == TransferAction::Rename)
                name = value;
            ++calls;
            return true;
        }
    };

    TransferRow makeRow(const int number)
    {
        TransferRow row;
        row.id = TorrentID::fromString(QString::number(number, 16).rightJustified(40, u'0'));
        row.name = QString::number(number);
        row.statuses.set(TorrentFilter::All);
        row.statuses.set(TorrentFilter::Stopped);
        row.state = TorrentState::StoppedDownloading;
        return row;
    }
#endif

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

#ifndef DISABLE_GUI
    void checkSwitching(LocalTransferFeed &feed, Torrent *torrent)
    {
        const auto localCount = feed.rows().size();
        RemoteHttpServer a;
        RemoteHttpServer b;
        RemoteHttpServer rejected;
        RemoteHttpServer late;
        QVERIFY(a.listen(QHostAddress::LocalHost));
        QVERIFY(b.listen(QHostAddress::LocalHost));
        QVERIFY(rejected.listen(QHostAddress::LocalHost));
        QVERIFY(late.listen(QHostAddress::LocalHost));
        const auto key = torrent->id().toString().toLatin1();
        const auto frame = [&key](const QByteArray &name) -> QByteArray
        {
            return "{\"rid\":17,\"full_update\":true,\"server_state\":{\"refresh_interval\":5000},\"torrents\":{\"" + key
                    + "\":{\"name\":\"" + name + "\",\"state\":\"stoppedDL\",\"category\":\"Media/Film\",\"tags\":\"preview\","
                    + "\"force_start\":false,\"seq_dl\":true,"
                    + "\"added_on\":42,\"dl_limit\":8192,\"up_limit\":-1,\"download_path\":\"\",\"content_path\":\"Z:/remote/file.bin\",\"auto_tmm\":false,"
                    + "\"save_path\":\"Z:/remote\",\"progress\":0.5}},\"trackers\":{\"https://tracker.invalid/path\":[\"" + key + "\"]}}";
        };
        a.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("First")},
                {200, "{\"save_path\":\"old\"}", {}, 750}};
        b.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("Second")},
                {200, "{\"save_path\":\"new\"}"},
                {200, R"([{"index":0,"priority":1,"name":"file.bin","size":10},{"index":1,"priority":1,"name":"folder/b","size":1}])"},
                {200, "[{\"url\":\"https://tracker.invalid/path\",\"status\":2}]"},
                {200, "{\"full_update\":true,\"rid\":88,\"peers\":{\"one\":{\"ip\":\"127.0.0.1\",\"client\":\"sample\"}}}"},
                {200, "[{\"url\":\"https://seed.invalid/path\"}]"}, {200, "[0,0,1,2]"},
                {404}, {200, "{\"rid\":18,\"torrents_removed\":[\"" + key + "\"]}"}, {403}};
        rejected.responses = {{200, "Fails."}};

        Remote::MemorySecrets secrets;
        Remote::ProfileStore profiles {specialFolderLocation(SpecialFolder::Config).data(), secrets};
        QVERIFY(profiles.load());
        for (const auto *server : {&a, &b, &rejected, &late})
        {
            Remote::ServerProfile profile;
            profile.id = QUuid::createUuid();
            profile.label = QString::number(server->serverPort());
            profile.endpoint = server->endpoint(u"prefix/"_s);
            if (server == &rejected)
                profile.username = u"fixture"_s;
            else
                profile.authentication = Remote::Authentication::Anonymous;
            QVERIFY(profiles.save(profile));
        }

        auto *local = new TransferListWidget(nullptr, nullptr, feed);
        SessionPanel panel {nullptr, local, nullptr};
        panel.resize(1100, 700);
        panel.show();
        auto *selector = panel.findChild<QComboBox *>(u"sessionSelector"_s);
        auto *status = panel.findChild<QLabel *>(u"sessionStatus"_s);
        auto *notice = panel.findChild<QLabel *>(u"sessionNotice"_s);
        QVERIFY(selector && status && notice);
        QSignalSpy switches {&panel, &SessionPanel::bindingChanged};
        QCOMPARE(selector->count(), 5);
        QCOMPARE(selector->currentIndex(), 0);
        QVERIFY(local->isVisible());
        QDialog dialog;
        dialog.show();
        selector->activated(1);
        QCOMPARE(a.requests.size(), 0);
        QVERIFY(notice->isVisible());
        dialog.hide();
        selector->activated(1);
        QTRY_COMPARE(switches.size(), 1);
        QVERIFY(!local->isVisible());
        QVERIFY(!local->isEnabled());
        auto *first = panel.remoteList();
        QVERIFY(first && first->isVisible() && !first->isLocal());
        const auto localHeader = Preferences::instance()->getTransHeaderState();
        const int serverWidth = first->columnWidth(TransferListModel::TR_NAME) + 35;
        first->setColumnWidth(TransferListModel::TR_NAME, serverWidth);
        QCOMPARE(Preferences::instance()->getTransHeaderState(), localHeader);
        QCOMPARE(first->feed().rows().first().name, u"First"_s);
        QCOMPARE(first->model()->index(0, TransferListModel::TR_PRIVATE).data().toString(), u"Unavailable"_s);
        QCOMPARE(first->feed().counts().statuses[TorrentFilter::Stopped], 1);
        QCOMPARE(first->feed().counts().statuses[TorrentFilter::Downloading], 1);
        QCOMPARE(first->feed().rows().first().savePathDisplay, u"Z:/remote"_s);
        QVERIFY(first->feed().categories().contains(u"Media"_s));
        QVERIFY(first->feed().tags().contains(Tag(u"preview"_s)));
        QCOMPARE(first->feed().rows().first().trackers.size(), 1);
        QVERIFY(status->text().contains(u"Read only"));
        QVERIFY(status->toolTip().contains(u"Updated"));
        QVERIFY(!panel.remoteTitle().contains(u"Updated"));
        auto *filter = panel.findChild<QLineEdit *>(u"remoteFilter"_s);
        auto *count = panel.findChild<QLabel *>(u"remoteResultCount"_s);
        QVERIFY(filter && count);
        filter->setText(u"missing"_s);
        QTRY_COMPARE(first->model()->rowCount(), 0);
        QCOMPARE(count->text(), u"0 of 1"_s);
        filter->clear();
        QTRY_COMPARE(first->model()->rowCount(), 1);
        QCOMPARE(count->text(), u"Torrents 1"_s);
        QVERIFY(!notice->isVisible());
        const auto target = first->feed().target(0);
        QCOMPARE(target.id, torrent->id());
        QVERIFY(!feed.contains(target));
        QVERIFY(!first->feed().dispatch(TransferAction::RemoveWithContent, {target}));
        selector->activated(3);
        QTRY_VERIFY(panel.findChild<QDialog *>());
        auto *password = panel.findChild<QDialog *>();
        password->findChild<QLineEdit *>()->setText(u"invalid"_s);
        password->accept();
        QTRY_VERIFY(notice->text().contains(u"Login failed"));
        QCOMPARE(panel.remoteList(), first);
        QCOMPARE(selector->currentIndex(), 1);
        first->setCurrentIndex(first->model()->index(0, TransferListModel::TR_NAME));
        first->selectAll();
        QTRY_VERIFY(a.requests.size() >= 4);
        QVERIFY(a.requests.last().line.startsWith("GET /prefix/api/v2/torrents/properties?"));
        first->stopSelectedTorrents();
        first->pauseSession();
        first->openSelectedTorrentsFolder();
        QTest::keyClick(first, Qt::Key_Delete);
        QTest::keyClick(first, Qt::Key_Return);
        QVERIFY(torrent->isRunning());
        QVERIFY(!Session::instance()->isPaused());
        selector->activated(2);
        QTRY_COMPARE(switches.size(), 2);
        auto *second = panel.remoteList();
        QVERIFY(second);
        QCOMPARE(second->columnWidth(TransferListModel::TR_NAME), serverWidth);
        QCOMPARE(Preferences::instance()->getTransHeaderState(), localHeader);
        QCOMPARE(second->feed().rows().first().name, u"Second"_s);
        QVERIFY(!second->feed().contains(target));
        second->setCurrentIndex(second->model()->index(0, TransferListModel::TR_NAME));
        second->selectAll();
        auto *details = panel.findChild<RemoteDetails *>();
        QVERIFY(details);
        auto *tabs = details->findChild<QTabBar *>();
        auto *table = details->findChild<QTableView *>();
        QVERIFY(tabs && table);
        const auto cell = [table](const int col = 0) { return table->model()->index(0, col).data().toString(); };
        auto *serverPath = details->findChild<QLabel *>(u"remoteProperty_save_path"_s);
        QVERIFY(serverPath);
        QTRY_COMPARE(serverPath->text(), u"new"_s);
        QVERIFY(serverPath->isVisible());
        QVERIFY(!table->isVisible());
        for (const auto &field : Remote::generalFields())
        {
            const auto *value = details->findChild<QLabel *>(u"remoteProperty_%1"_s.arg(field.key));
            QVERIFY(value && value->isVisible());
            QCOMPARE(value->textFormat(), Qt::PlainText);
            QVERIFY(value->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
        }
        QTest::qWait(800);
        QCOMPARE(serverPath->text(), u"new"_s);
        tabs->setCurrentIndex(1);
        QVERIFY(serverPath->text().isEmpty() && !serverPath->isVisible());
        auto *files = details->findChild<QTreeView *>(u"remoteFiles"_s);
        QVERIFY(files);
        QTRY_COMPARE(files->model()->index(0, 0).data().toString(), u"file.bin"_s);
        const auto openRename = [files, details](const int row)
        {
            files->selectionModel()->select(files->model()->index(row, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            for (auto *shortcut : files->findChildren<QShortcut *>(Qt::FindDirectChildrenOnly))
            {
                if (shortcut->key() == QKeySequence(Qt::Key_F2))
                    shortcut->activated();
            }
            return details->findChild<QDialog *>(u"remoteContentRename"_s);
        };
        QVERIFY(!openRename(0));
        auto *fileControls = panel.findChild<QCheckBox *>(u"remoteControls"_s);
        QVERIFY(fileControls && !fileControls->isChecked());
        fileControls->click();
        auto *fileRename = openRename(0);
        QVERIFY(fileRename && fileRename->isVisible());
        auto *contentName = fileRename->findChild<QLineEdit *>(u"contentName"_s);
        auto *renameButton = fileRename->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        QVERIFY(contentName && renameButton && !renameButton->isEnabled());
        QCOMPARE(contentName->text(), u"file.bin"_s);
        contentName->setText(u"folder"_s);
        QVERIFY(!renameButton->isEnabled());
        contentName->setText(u"../other"_s);
        QVERIFY(!renameButton->isEnabled());
        contentName->setText(u"other.bin"_s);
        QVERIFY(renameButton->isEnabled());
        files->clearSelection();
        QTRY_VERIFY(!details->findChild<QDialog *>(u"remoteContentRename"_s));
        const QPointer<QDialog> folderRename = openRename(1);
        QVERIFY(folderRename && folderRename->isVisible());
        QCOMPARE(folderRename->findChild<QLineEdit *>(u"contentName"_s)->text(), u"folder"_s);
        tabs->setCurrentIndex(2);
        QVERIFY(!folderRename || !folderRename->isVisible());
        fileControls->click();
        QTRY_COMPARE(cell(), u"tracker.invalid"_s);
        tabs->setCurrentIndex(3);
        QTRY_COMPARE(cell(), u"127.0.0.1"_s);
        QVERIFY(b.requests.last().line.contains("&rid=0 "));
        tabs->setCurrentIndex(4);
        QTRY_COMPARE(cell(), u"seed.invalid"_s);
        tabs->setCurrentIndex(5);
        QTRY_COMPARE(table->model()->rowCount(), 3);
        tabs->setCurrentIndex(3);
        QTRY_COMPARE(b.requests.size(), 10);
        QVERIFY(b.requests.last().line.contains("&rid=0 "));
        QTRY_COMPARE(details->findChild<QLabel *>(u"detailStatus"_s)->text(), u"Unavailable"_s);

        auto *connection = panel.findChild<Remote::Connection *>();
        QVERIFY(connection);
        connection->refresh();
        QTRY_COMPARE(second->feed().rows().size(), 0);
        QCOMPARE(second->feed().counts().statuses[TorrentFilter::All], 0);
        QTRY_VERIFY(!table->isVisible());
        connection->refresh();
        QTRY_VERIFY(status->text().startsWith(u"Stale · "));
        QVERIFY(QTime::fromString(status->text().sliced(QStringView(u"Stale · ").size()), Qt::ISODate).isValid());
        QVERIFY(status->toolTip().contains(u"Changes are disabled"));
        QVERIFY(!second->isEnabled());
        selector->activated(0);
        QCOMPARE(switches.size(), 3);
        QVERIFY(local->isEnabled() && local->isVisible());
        QVERIFY(!panel.remoteList());
        QCOMPARE(feed.rows().size(), localCount);
        QVERIFY(torrent->isRunning());
        QCOMPARE(rejected.requests.size(), 1);
        QVERIFY(rejected.requests.first().line.startsWith("POST /prefix/api/v2/auth/login "));
        for (const auto *server : {&a, &b})
        {
            for (const auto &request : server->requests)
            {
                QVERIFY(request.line.startsWith("GET /prefix/api/v2/"));
                QVERIFY(request.body.isEmpty());
            }
        }

        // A new connection always starts read-only, even for an already known server.
        // Filtering can select the same row again and schedule another read on the old page.
        const auto controlsIndex = a.requests.size();
        a.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("Controls")},
                {200, "{\"save_path\":\"remote\"}"}, {204},
                {200, "{\"rid\":18,\"torrents\":{\"" + key + "\":{\"state\":\"stalledDL\"}}}"},
                {200, "{\"save_path\":\"remote\"}"}, {204, {}, {}, 1500}};
        selector->activated(1);
        QTRY_COMPARE(switches.size(), 4);
        auto *controls = panel.findChild<QCheckBox *>(u"remoteControls"_s);
        auto *history = panel.findChild<QMenu *>(u"commandHistory"_s);
        QVERIFY(controls && history);
        QVERIFY(!controls->isChecked());
        auto *list = panel.remoteList();
        QVERIFY(list);
        list->setCurrentIndex(list->model()->index(0, TransferListModel::TR_NAME));
        list->selectAll();
        QTRY_COMPARE(a.requests.size(), controlsIndex + 4);
        controls->click();
        QVERIFY(list->feed().supports(TransferAction::Start));
        list->startVisibleTorrents();
        list->stopVisibleTorrents();
        QVERIFY(!history->isVisible());
        QVERIFY(!list->feed().supports(TransferAction::QueueTop));
        QVERIFY(!list->feed().dispatch(TransferAction::Stop, {target}));
        QVERIFY(!list->feed().dispatch(TransferAction::Remove, {list->feed().target(0)}));
        QVERIFY(!status->text().contains(u"Read only"));
        list->permDeleteSelectedTorrents();
        auto *review = list->findChild<QDialog *>(u"remoteReview"_s);
        QVERIFY(review && review->isVisible());
        auto *removeFiles = review->findChild<QCheckBox *>(u"deleteServerFiles"_s);
        QVERIFY(removeFiles && removeFiles->isEnabled() && !removeFiles->isChecked());
        auto *buttons = review->findChild<QDialogButtonBox *>();
        QVERIFY(buttons->button(QDialogButtonBox::Cancel)->isDefault());
        removeFiles->click();
        buttons->button(QDialogButtonBox::Ok)->click();
        auto *warning = review->findChild<QMessageBox *>(u"confirmRemoteDeletion"_s);
        QVERIFY(warning && warning->isVisible());
        QCOMPARE(warning->defaultButton(), warning->button(QMessageBox::Cancel));
        warning->button(QMessageBox::Cancel)->click();
        QVERIFY(!removeFiles->isChecked());
        review->reject();
        QTRY_VERIFY(!list->findChild<QDialog *>(u"remoteReview"_s));
        list->softDeleteSelectedTorrents();
        review = list->findChild<QDialog *>(u"remoteReview"_s);
        QVERIFY(review && review->isVisible());
        list->clearSelection();
        QVERIFY(!review->isVisible());
        a.responses.prepend({200, R"({"save_path":"remote"})"});
        list->selectAll();
        QVERIFY(!history->isVisible());
        QTRY_COMPARE(a.requests.size(), controlsIndex + 5);
        QVERIFY(a.requests.last().line.startsWith("GET /prefix/api/v2/torrents/properties?"));
        a.responses.prepend({200, R"({"save_path":"/downloads","auto_tmm_enabled":true,"torrent_content_layout":"Subfolder","add_stopped_enabled":false})"});
        panel.addRemote(false);
        auto *input = panel.findChild<QLineEdit *>(u"remoteSource"_s);
        QVERIFY(input);
        input->setText(u"https://example.invalid/local"_s);
        auto *add = qobject_cast<QDialog *>(input->window());
        QVERIFY(add);
        QVERIFY(!add->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->isEnabled());
        auto *path = add->findChild<QLineEdit *>(u"serverPath"_s);
        auto *browse = add->findChild<QPushButton *>(u"browseServer"_s);
        auto *mode = add->findChild<QComboBox *>(u"remoteManagementMode"_s);
        auto *folderSummary = add->findChild<QLineEdit *>(u"remoteAddFolderSummary"_s);
        auto *queueTop = add->findChild<QCheckBox *>(u"remoteQueueTop"_s);
        auto *submit = add->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        QVERIFY(path && browse && mode && (mode->currentIndex() == 0));
        QVERIFY(folderSummary && folderSummary->isReadOnly() && folderSummary->isVisible());
        QVERIFY(queueTop && !queueTop->isEnabled() && queueTop->text().contains(u"unavailable"));
        QTRY_COMPARE(path->placeholderText(), u"/downloads"_s);
        QVERIFY(path->text().isEmpty() && mode->currentText().contains(u"Automatic"));
        QVERIFY(folderSummary->text().contains(u"automatic management"));
        auto *contentLayout = add->findChild<QComboBox *>(u"remoteLayout"_s);
        QVERIFY(contentLayout && contentLayout->currentText().contains(u"subfolder"));
        QVERIFY(!add->findChild<QCheckBox *>(u"remoteStartTorrent"_s)->isChecked());
        input->setText(QString(40, u'c'));
        QVERIFY(submit->isEnabled());
        mode->setCurrentIndex(1);
        QVERIFY(!submit->isEnabled());
        QCOMPARE(folderSummary->text(), u"Choose a folder on the server"_s);
        mode->setCurrentIndex(2);
        QVERIFY(!path->isEnabled() && !browse->isEnabled() && submit->isEnabled());
        mode->setCurrentIndex(0);
        QVERIFY(path->isEnabled() && browse->isEnabled());
        a.responses.prepend({200, R"(["/media"])"});
        browse->click();
        auto *folderPicker = add->findChild<QDialog *>(u"serverFolderPicker"_s);
        QVERIFY(folderPicker && folderPicker->isVisible());
        const QPointer<QListWidget> directories = folderPicker->findChild<QListWidget *>(u"serverFolders"_s);
        QTRY_VERIFY(!directories || (directories->count() == 1));
        QVERIFY(directories);
        QVERIFY(path->text().isEmpty());
        QVERIFY(a.requests.last().line.startsWith("GET /prefix/api/v2/app/getDirectoryContent?mode=dirs&dirPath="));
        a.responses.prepend({200, "[]"});
        directories->itemActivated(directories->item(0));
        QTRY_COMPARE(a.requests.size(), controlsIndex + 8);
        auto *select = folderPicker->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        QTRY_VERIFY(select->isEnabled());
        QVERIFY(path->text().isEmpty());
        select->click();
        QCOMPARE(path->text(), u"/media"_s);
        QCOMPARE(mode->currentIndex(), 1);
        QCOMPARE(folderSummary->text(), u"/media"_s);
        QTRY_VERIFY(!directories);
        a.responses.prepend({200, "[]"});
        browse->click();
        QTRY_COMPARE(a.requests.size(), controlsIndex + 9);
        folderPicker = add->findChild<QDialog *>(u"serverFolderPicker"_s);
        QVERIFY(folderPicker);
        folderPicker->findChild<QLineEdit *>(u"serverFolderPath"_s)->setText(u"/other"_s);
        folderPicker->reject();
        QCOMPARE(path->text(), u"/media"_s);
        mode->setCurrentIndex(0);
        QVERIFY(path->text().isEmpty());
        add->reject();
        const auto startIndex = a.requests.size();
        list->startSelectedTorrents();
        QVERIFY(!list->feed().supports(TransferAction::Stop));
        QTRY_COMPARE(a.requests.size(), startIndex + 3);
        QTRY_VERIFY(!history->actions().isEmpty() && history->actions().first()->text().contains(u"Confirmed"));
        QCOMPARE(a.requests.at(startIndex).line, "POST /prefix/api/v2/torrents/start HTTP/1.1");
        QCOMPARE(a.requests.at(startIndex).body, "hashes=" + key);
        auto *toggle = panel.findChild<QToolButton *>(u"toggleHistory"_s);
        QVERIFY(toggle && toggle->isVisible() && (toggle->menu() == history));
        QVERIFY(!history->isVisible());
        QVERIFY(panel.findChild<QLabel *>(u"remoteActivity"_s)->isVisible());
        QCOMPARE(history->actions().size(), 1);
        QCOMPARE(list->feed().counts().statuses[TorrentFilter::Stopped], 0);
        const auto editorIndex = a.requests.size();
        const auto localLimit = Session::instance()->globalUploadSpeedLimit();
        const QByteArray baseline = R"({"up_limit":0,"dl_limit":0,"queueing_enabled":false,"max_active_downloads":-1})";
        a.responses.prepend({200, R"({"up_limit":1024,"dl_limit":0,"queueing_enabled":true,"max_active_downloads":5})"});
        a.responses.prepend({204});
        a.responses.prepend({200, baseline});
        a.responses.prepend({200, baseline});
        panel.showServerPreferences();
        auto *editor = panel.findChild<QDialog *>(u"remotePreferences"_s);
        QVERIFY(editor && editor->isVisible());
        auto *upload = editor->findChild<QSpinBox *>(u"up_limit"_s);
        auto *save = editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
        QTRY_VERIFY(upload->isEnabled());
        QVERIFY(!save->isEnabled());
        QVERIFY(!editor->findChild<QSpinBox *>(u"alt_up_limit"_s)->isEnabled());
        auto *sections = editor->findChild<QListWidget *>(u"serverPreferenceSections"_s);
        QVERIFY(sections && (sections->count() == 5));
        QVERIFY(!editor->findChild<QCheckBox *>(u"preallocate_all"_s)->isEnabled());
        auto *queue = editor->findChild<QCheckBox *>(u"queueing_enabled"_s);
        auto *activeDownloads = editor->findChild<QSpinBox *>(u"max_active_downloads"_s);
        QVERIFY(queue && activeDownloads && queue->isEnabled() && !queue->isChecked());
        QCOMPARE(activeDownloads->value(), -1);
        upload->setValue(1);
        sections->setCurrentRow(4);
        queue->click();
        activeDownloads->setValue(5);
        QVERIFY(save->isEnabled());
        save->click();
        QTRY_COMPARE(a.requests.size(), editorIndex + 4);
        QTRY_VERIFY(!history->actions().isEmpty() && history->actions().first()->text().contains(u"Confirmed"));
        QCOMPARE(a.requests.at(editorIndex + 2).line, "POST /prefix/api/v2/app/setPreferences HTTP/1.1");
        const auto patch = QJsonDocument::fromJson(QByteArray::fromPercentEncoding(a.requests.at(editorIndex + 2).body.sliced(5)));
        QCOMPARE(patch.object().size(), 3);
        QCOMPARE(patch.object().value(u"queueing_enabled"), QJsonValue(true));
        QCOMPARE(patch.object().value(u"max_active_downloads").toInt(), 5);
        QCOMPARE(patch.object().value(u"up_limit").toInt(), 1024);
        QCOMPARE(Session::instance()->globalUploadSpeedLimit(), localLimit);

        const auto requestsBeforeDialogs = a.requests.size();
        // The offscreen plugin need not return focus after dismissing the modal editor.
        for (auto *shortcut : list->findChildren<QShortcut *>(Qt::FindDirectChildrenOnly))
        {
            if (shortcut->isEnabled() && (shortcut->key() == QKeySequence(Qt::Key_F2)))
                shortcut->activated();
        }
        auto *name = list->findChild<QLineEdit *>(u"remoteRename"_s);
        QVERIFY(name && name->isVisible());
        QCOMPARE(name->text(), u"Controls"_s);
        auto *renameDialog = qobject_cast<QDialog *>(name->parentWidget());
        QVERIFY(renameDialog);
        auto *applyName = renameDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        QVERIFY(!applyName->isEnabled());
        name->setText(u"New display name"_s);
        QVERIFY(applyName->isEnabled());
        renameDialog->reject();
        QTRY_VERIFY(!list->findChild<QDialog *>(u"remoteReview"_s));

        CategoryFilterWidget categoryFilter {list, nullptr};
        TagFilterWidget tagFilter {list, nullptr};
        for (auto *filter : QList<QTreeView *> {&categoryFilter, &tagFilter})
        {
            filter->customContextMenuRequested({});
            auto *menu = filter->findChild<QMenu *>();
            QVERIFY(menu && !menu->actions().isEmpty());
            menu->hide();
            menu->actions().first()->trigger();
            auto *dialog = filter->findChild<QDialog *>(u"remoteLabel"_s);
            QVERIFY(dialog && dialog->isVisible());
            auto *label = dialog->findChild<QLineEdit *>(u"labelName"_s);
            auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            QVERIFY(label && !ok->isEnabled());
            label->setText((filter == &tagFilter) ? u"one,two"_s : u"A/../B"_s);
            QVERIFY(!ok->isEnabled());
            label->setText(u"New label"_s);
            QVERIFY(ok->isEnabled());
            dialog->reject();
        }
        QCOMPARE(a.requests.size(), requestsBeforeDialogs);
        list->customContextMenuRequested({});
        auto *rates = list->findChild<QMenu *>();
        QVERIFY(rates);
        auto *transfer = rates->findChild<QMenu *>(u"remoteTransferOptions"_s);
        QVERIFY(transfer && transfer->isEnabled());
        auto *force = transfer->findChild<QAction *>(u"remoteForceStart"_s);
        auto *sequential = transfer->findChild<QAction *>(u"remoteSequential"_s);
        auto *firstLast = transfer->findChild<QAction *>(u"remoteFirstLast"_s);
        QVERIFY(force && force->isEnabled() && force->isCheckable() && !force->isChecked());
        QVERIFY(sequential && sequential->isEnabled() && sequential->isChecked());
        QVERIFY(firstLast && !firstLast->isEnabled() && !firstLast->isCheckable());
        QAction *downloadAction = nullptr;
        for (auto *action : rates->actions())
        {
            if (action->text().contains(u"8 KiB/s"))
                downloadAction = action;
        }
        QVERIFY(downloadAction);
        rates->hide();
        downloadAction->trigger();
        auto *rateEditor = list->findChild<QDialog *>(u"remoteRateLimit"_s);
        QVERIFY(rateEditor && rateEditor->isVisible());
        auto *rateValue = rateEditor->findChild<QSpinBox *>(u"torrentRate"_s);
        QVERIFY(rateValue && (rateValue->value() == 8));
        auto *applyRate = rateEditor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        QVERIFY(!applyRate->isEnabled());
        rateValue->setValue(0);
        QVERIFY(applyRate->isEnabled());
        rateEditor->reject();
        QCOMPARE(a.requests.size(), requestsBeforeDialogs);

        a.responses.prepend({200, R"([{"url":"** [DHT] **","tier":-1},{"url":"https://tracker.invalid/hidden","tier":0}])"});
        auto *activeDetails = panel.findChild<RemoteDetails *>();
        QVERIFY(activeDetails);
        activeDetails->findChild<QTabBar *>()->setCurrentIndex(2);
        auto *manageTrackers = activeDetails->findChild<QPushButton *>(u"manageTrackers"_s);
        auto *trackerTable = activeDetails->findChild<QTableView *>();
        QVERIFY(manageTrackers && trackerTable);
        QTRY_VERIFY(manageTrackers->isVisible());
        trackerTable->selectRow(0);
        auto *trackerMenu = manageTrackers->menu();
        trackerMenu->aboutToShow();
        QCOMPARE(trackerMenu->actions().size(), 3);
        QVERIFY(!trackerMenu->actions().last()->isEnabled());
        trackerTable->selectRow(1);
        trackerMenu->aboutToShow();
        QVERIFY(trackerMenu->actions().last()->isEnabled());
        trackerMenu->actions().at(1)->trigger();
        auto *trackerDialog = activeDetails->findChild<QDialog *>(u"remoteTracker"_s);
        QVERIFY(trackerDialog && trackerDialog->isVisible());
        auto *address = trackerDialog->findChild<QLineEdit *>(u"trackerAddress"_s);
        QVERIFY(address && address->text().isEmpty() && (address->echoMode() == QLineEdit::Password));
        auto *trackerButtons = trackerDialog->findChild<QDialogButtonBox *>();
        QVERIFY(!trackerButtons->button(QDialogButtonBox::Ok)->isEnabled());
        address->setText(u"file:///tmp/invalid"_s);
        QVERIFY(!trackerButtons->button(QDialogButtonBox::Ok)->isEnabled());
        address->setText(u"https://example.invalid/announce"_s);
        QVERIFY(trackerButtons->button(QDialogButtonBox::Ok)->isEnabled());
        for (auto *label : trackerDialog->findChildren<QLabel *>())
            QVERIFY(!label->text().contains(u"hidden"));
        trackerTable->selectRow(0);
        QVERIFY(!trackerDialog->isVisible());
        QTRY_VERIFY(!activeDetails->findChild<QDialog *>(u"remoteTracker"_s));
        trackerTable->selectRow(1);
        trackerMenu->aboutToShow();
        trackerMenu->actions().last()->trigger();
        trackerDialog = activeDetails->findChild<QDialog *>(u"remoteTracker"_s);
        QVERIFY(trackerDialog && trackerDialog->isVisible());
        QVERIFY(trackerDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->isDefault());
        trackerDialog->reject();
        QCOMPARE(a.requests.size(), requestsBeforeDialogs + 1);
        // Confirm both steps against the mock. The server rejects the one write.
        auto info = QJsonDocument::fromJson(frame("Controls")).object().value(u"torrents").toObject()
                .value(QString::fromLatin1(key)).toObject();
        info.insert(u"hash"_s, QString::fromLatin1(key));
        a.responses.prepend({409});
        a.responses.prepend({200, QJsonDocument(QJsonArray {info}).toJson()});
        const auto removalIndex = a.requests.size();
        list->softDeleteSelectedTorrents();
        review = list->findChild<QDialog *>(u"remoteReview"_s);
        QVERIFY(review);
        review->findChild<QCheckBox *>(u"deleteServerFiles"_s)->click();
        review->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        warning = review->findChild<QMessageBox *>(u"confirmRemoteDeletion"_s);
        QVERIFY(warning);
        for (auto *button : warning->buttons())
        {
            if (warning->buttonRole(button) == QMessageBox::DestructiveRole)
                button->click();
        }
        QTRY_VERIFY(!history->actions().isEmpty() && history->actions().first()->text().contains(u"rejected"));
        QCOMPARE(a.requests.size(), removalIndex + 2);
        QCOMPARE(a.requests.at(removalIndex).line, "GET /prefix/api/v2/torrents/info?hashes=" + key + " HTTP/1.1");
        QCOMPARE(a.requests.last().body, "hashes=" + key + "&deleteFiles=true");
        QVERIFY(torrent->isRunning());
        const auto stopIndex = a.requests.size();
        list->stopSelectedTorrents();
        QTRY_COMPARE(a.requests.size(), stopIndex + 1);
        QCOMPARE(a.requests.last().line, "POST /prefix/api/v2/torrents/stop HTTP/1.1");
        QCOMPARE(a.requests.last().body, "hashes=" + key);
        selector->activated(0);
        QTRY_VERIFY(!history->actions().isEmpty() && history->actions().first()->text().contains(u"unknown"));
        QCOMPARE(history->actions().size(), 4);
        QCOMPARE(switches.size(), 5);
        QVERIFY(!controls->isChecked());
        QVERIFY(torrent->isRunning());
        QCOMPARE(a.requests.size(), stopIndex + 1);

        // Repeat real page replacement on demand, retaining only weak references.
        const int rounds = std::clamp(qEnvironmentVariableIntValue("QBITRELAY_SWITCHES"), 0, 100);
        for (int i = 0; i < rounds; ++i)
        {
            const bool useFirst = ((i % 2) == 0);
            auto &server = useFirst ? a : b;
            server.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("Rolling")}};
            const QPointer<TransferListWidget> previous = panel.remoteList();
            const QPointer<QAbstractItemModel> model = previous ? previous->model() : nullptr;
            selector->activated(useFirst ? 1 : 2);
            QTRY_COMPARE(switches.size(), 6 + i);
            QTRY_VERIFY(!previous && !model);
            QTRY_COMPARE(panel.findChildren<Remote::Connection *>().size(), 1);
            QVERIFY(!controls->isChecked());
            QVERIFY(panel.remoteList() && !panel.remoteList()->feed().contains(target));
            controls->click();
        }
        if (rounds)
        {
            selector->activated(0);
            QTRY_VERIFY(panel.findChildren<Remote::Connection *>().isEmpty());
            QVERIFY(local->isVisible() && torrent->isRunning());
        }
        // A file-manager open must never fall back to a local add on Enter, cancellation or a failed upload.
        QTemporaryDir external;
        QVERIFY(external.isValid());
        QFile file(external.filePath(u"external.torrent"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto metadata = makeTorrent("external.bin");
        QCOMPARE(file.write(metadata), metadata.size());
        file.close();
        const auto descriptor = TorrentDescriptor::load(metadata);
        QVERIFY(descriptor);
        a.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("Upload")},
                {200, "{}"}, {200, R"({"save_path":"/preview"})"}, {409}};
        const auto previousRequests = a.requests.size();
        AddNewTorrentDialog picker(descriptor.value(), {}, nullptr);
        picker.setDestinations(&panel, file.fileName());
        QSignalSpy localAdds(&picker, &AddNewTorrentDialog::torrentAccepted);
        QSignalSpy remoteChoice(&picker, &AddNewTorrentDialog::remoteDestinationSelected);
        picker.show();
        auto *destination = picker.findChild<QComboBox *>(u"addDestination"_s);
        QVERIFY(destination && (destination->count() == 5));
        QCOMPARE(destination->currentIndex(), 0);
        destination->setCurrentIndex(1);
        picker.accept();
        QVERIFY(picker.isVisible() && localAdds.isEmpty());
        QTRY_VERIFY(panel.uploadFeed(destination->currentData().toUuid()));
        QVERIFY(!controls->isChecked());
        // Resolve the initial selection read before the fixture serves the add dialog settings.
        panel.remoteList()->selectAll();
        QTRY_COMPARE(a.requests.size(), previousRequests + 4);
        QVERIFY(a.requests.last().line.startsWith("GET /prefix/api/v2/torrents/properties?hash="));
        QVERIFY(!picker.findChild<QLineEdit *>(u"remoteSource"_s));
        controls->click();
        auto *source = picker.findChild<QLineEdit *>(u"remoteSource"_s);
        QVERIFY(source && source->isReadOnly() && source->isVisible());
        QCOMPARE(source->text(), file.fileName());
        auto *manualFolder = picker.findChild<QLineEdit *>(u"serverPath"_s);
        QVERIFY(manualFolder);
        manualFolder->setText(u"/chosen"_s);
        QTRY_COMPARE(manualFolder->property("defaultFolder").toString(), u"/preview"_s);
        QCOMPARE(a.requests.size(), previousRequests + 5);
        QCOMPARE(a.requests.last().line, "GET /prefix/api/v2/app/preferences HTTP/1.1");
        QCOMPARE(manualFolder->text(), u"/chosen"_s);
        auto *preview = picker.findChild<QTreeView *>(u"uploadFiles"_s);
        QVERIFY(preview);
        QTRY_COMPARE(preview->model()->rowCount(), 1);
        auto *fileEditor = picker.findChild<RemoteUpload *>();
        QVERIFY(fileEditor && fileEditor->ready() && !fileEditor->selective());
        auto *split = picker.findChild<QSplitter *>(u"remoteAddSplit"_s);
        QVERIFY(split && (split->orientation() == Qt::Horizontal) && (split->count() == 2));
        QCOMPARE(split->widget(1), fileEditor);
        auto *start = picker.findChild<QCheckBox *>(u"remoteStartTorrent"_s);
        QVERIFY(start && !start->isChecked() && start->isEnabled());
        QVERIFY(split->widget(0)->isAncestorOf(start));
        auto *chooseTags = picker.findChild<QToolButton *>(u"remoteChooseTags"_s);
        auto *remoteTags = picker.findChild<QLineEdit *>(u"remoteTags"_s);
        QVERIFY(chooseTags && remoteTags);
        chooseTags->click();
        auto *tagsDialog = picker.findChild<TorrentTagsDialog *>();
        QVERIFY(tagsDialog && tagsDialog->isVisible());
        const auto available = tagsDialog->findChildren<QCheckBox *>();
        QCOMPARE(available.size(), 1);
        QCOMPARE(available.first()->text(), u"preview"_s);
        available.first()->click();
        tagsDialog->accept();
        QCOMPARE(remoteTags->text(), u"preview"_s);
        start->click();
        const auto firstFile = preview->model()->index(0, 0);
        QVERIFY(preview->model()->setData(firstFile, Qt::Unchecked, Qt::CheckStateRole));
        QVERIFY(!fileEditor->ready() && fileEditor->selective());
        QVERIFY(!start->isChecked() && !start->isEnabled());
        QVERIFY(preview->model()->setData(firstFile, Qt::Checked, Qt::CheckStateRole));
        QVERIFY(fileEditor->ready());
        preview->setCurrentIndex(firstFile);
        auto *priority = picker.findChild<QComboBox *>(u"uploadPriority"_s);
        QVERIFY(priority && priority->isEnabled());
        priority->activated(4);
        fileEditor->findChild<QPushButton *>(u"uploadSelectAll"_s)->click();
        Remote::AddOptions options;
        fileEditor->apply(options);
        QCOMPARE(options.priorities, QList<int> {7});
        QCOMPARE(preview->model()->index(0, 0).data().toString(), u"external.bin"_s);
        destination->setCurrentIndex(0);
        QVERIFY(picker.isVisible() && !picker.findChild<QLineEdit *>(u"remoteSource"_s));
        destination->setCurrentIndex(1);
        QCOMPARE(remoteChoice.size(), 2);
        manualFolder = picker.findChild<QLineEdit *>(u"serverPath"_s);
        QVERIFY(manualFolder && manualFolder->text().isEmpty());
        QCOMPARE(manualFolder->placeholderText(), u"/preview"_s);
        manualFolder->setText(u"/chosen"_s);
        auto *rename = picker.findChild<QLineEdit *>(u"remoteName"_s);
        QVERIFY(rename);
        rename->setText(u"Custom name"_s);
        auto *form = picker.findChild<QDialog *>(u"remoteAddTorrent"_s);
        QVERIFY(form);
        auto *uploadButton = form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        QTRY_VERIFY(uploadButton->isEnabled());
        QVERIFY(!picker.findChild<RemoteUpload *>()->selective());
        uploadButton->click();
        const auto uploadRequest = [&]
        {
            for (auto i = previousRequests; i < a.requests.size(); ++i)
            {
                if (a.requests.at(i).line == "POST /prefix/api/v2/torrents/add HTTP/1.1")
                    return a.requests.at(i).body;
            }
            return QByteArray();
        };
        QTRY_VERIFY(!uploadRequest().isEmpty());
        QVERIFY(uploadRequest().contains("Custom name"));
        QVERIFY(uploadRequest().contains("/chosen"));
        QVERIFY(uploadRequest().contains(metadata));
        QVERIFY(!uploadRequest().contains("external.torrent"));
        QVERIFY(!picker.isVisible() && localAdds.isEmpty() && file.exists());
        QTRY_VERIFY(history->actions().first()->text().contains(u"rejected"));

        // An external magnet stays private until the user chooses local discovery or submits to a server.
        const QString magnetId(40, u'c');
        const QString magnet = u"magnet:?xt=urn:btih:"_s + magnetId + u"&dn=Sample&tr=https%3A%2F%2Ftracker.invalid%2Fannounce";
        const auto parsed = TorrentDescriptor::parse(magnet);
        QVERIFY(parsed);
        AddNewTorrentDialog link(parsed.value(), {}, nullptr);
        link.setDestinations(&panel, parsed.value().source());
        QSignalSpy localLinks(&link, &AddNewTorrentDialog::torrentAccepted);
        link.show();
        auto *localPreview = link.findChild<QPushButton *>(u"localMagnetPreview"_s);
        auto *linkTarget = link.findChild<QComboBox *>(u"addDestination"_s);
        QVERIFY(localPreview && localPreview->isVisible() && linkTarget && (linkTarget->currentIndex() == 0));
        QVERIFY(!Session::instance()->isKnownTorrent(parsed.value().infoHash()));
        localPreview->click();
        QVERIFY(Session::instance()->isKnownTorrent(parsed.value().infoHash()));
        linkTarget->setCurrentIndex(1);
        QVERIFY(!Session::instance()->isKnownTorrent(parsed.value().infoHash()));
        link.accept();
        QVERIFY(link.isVisible() && localLinks.isEmpty());
        auto *identifier = link.findChild<QLineEdit *>(u"remoteSource"_s);
        QVERIFY(identifier && identifier->isReadOnly() && (identifier->text() == magnetId));
        QVERIFY(!link.findChild<RemoteUpload *>());
        auto *linkForm = link.findChild<QDialog *>(u"remoteAddTorrent"_s);
        QVERIFY(linkForm && !linkForm->findChild<QCheckBox *>(u"remoteStartTorrent"_s)->isChecked());
        auto *recentFolders = linkForm->findChild<QMenu *>(u"recentServerFolders"_s);
        QVERIFY(recentFolders && (recentFolders->actions().first()->text() == u"/chosen"));
        QVERIFY(linkForm->findChild<QLineEdit *>(u"serverPath"_s)->text().isEmpty());
        const auto beforeLink = a.requests.size();
        a.responses.prepend({409});
        linkForm->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        QTRY_COMPARE(a.requests.size(), beforeLink + 1);
        QCOMPARE(a.requests.last().line, "POST /prefix/api/v2/torrents/add HTTP/1.1");
        QVERIFY(a.requests.last().body.startsWith(QByteArray("urls=" + QUrl::toPercentEncoding(magnet) + "&stopped=true")));
        QTRY_VERIFY(history->actions().first()->text().contains(u"rejected"));
        QVERIFY(!history->actions().first()->text().contains(u"tracker.invalid"));
        QVERIFY(!link.isVisible() && localLinks.isEmpty());
        QVERIFY(!Session::instance()->isKnownTorrent(parsed.value().infoHash()));

        // Pasting one bare hash opens a review. HTTP URLs, repeated sources and cancellation send nothing.
        auto *uploadFeed = panel.uploadFeed(linkTarget->currentData().toUuid());
        QVERIFY(uploadFeed);
        QWidget pasteParent;
        QMimeData paste;
        paste.setText(u"https://example.invalid"_s);
        QVERIFY(!RemoteControls::reviewInput(&pasteParent, *uploadFeed, paste, true));
        paste.setText(magnet + u'\n' + magnet);
        QVERIFY(!RemoteControls::reviewInput(&pasteParent, *uploadFeed, paste, true));
        QVERIFY(!pasteParent.findChild<QDialog *>());
        paste.setText(magnetId);
        QVERIFY(RemoteControls::reviewInput(&pasteParent, *uploadFeed, paste, true));
        auto *pasteReview = pasteParent.findChild<QDialog *>();
        QVERIFY(pasteReview && pasteReview->isVisible());
        QCOMPARE(pasteReview->findChild<QLineEdit *>(u"remoteSource"_s)->text(), magnetId);
        pasteReview->reject();

        QMimeData drop;
        const auto url = QUrl::fromLocalFile(file.fileName());
        drop.setUrls({url, url});
        QVERIFY(!RemoteControls::reviewInput(&panel, *uploadFeed, drop, true));
        drop.setUrls({QUrl(u"file://example.invalid/file.torrent"_s)});
        QVERIFY(!RemoteControls::reviewInput(&panel, *uploadFeed, drop, true));
        drop.setUrls({QUrl(u"file:relative.torrent"_s)});
        QVERIFY(!RemoteControls::reviewInput(&panel, *uploadFeed, drop, true));
        drop.setUrls({url});
        auto *viewport = panel.remoteList()->viewport();
        const auto actions = Qt::CopyAction | Qt::MoveAction;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        const QPointF position;
#else
        const QPoint position;
#endif
        QDragEnterEvent enter(position, actions, &drop, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &enter);
        QVERIFY(enter.isAccepted() && (enter.dropAction() == Qt::CopyAction));
        QVERIFY(!panel.findChild<QDialog *>(u"remoteAddTorrent"_s));
        QDropEvent dropped(position, actions, &drop, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &dropped);
        QVERIFY(dropped.isAccepted() && (dropped.dropAction() == Qt::CopyAction));
        auto *dropReview = panel.findChild<QDialog *>(u"remoteAddTorrent"_s);
        QVERIFY(dropReview && dropReview->isVisible());
        QCOMPARE(dropReview->findChild<QLineEdit *>(u"remoteSource"_s)->text(), file.fileName());
        QTRY_VERIFY(dropReview->findChild<RemoteUpload *>()->ready());
        dropReview->reject();
        QVERIFY(file.exists());
        QCOMPARE(a.requests.size(), beforeLink + 1);

        QVERIFY(!RemoteControls::chooseBatch(&panel, {file.fileName(), u"https://example.invalid/files.torrent"_s}));
        const QPointer<QDialog> externalBatch = RemoteControls::chooseBatch(&panel, {file.fileName(), magnet});
        QVERIFY(externalBatch);
        QSignalSpy localBatch(externalBatch, &QDialog::accepted);
        externalBatch->open();
        auto *batchTarget = externalBatch->findChild<QComboBox *>(u"addDestination"_s);
        QVERIFY(batchTarget && (batchTarget->currentIndex() == 0));
        batchTarget->setCurrentIndex(1);
        QVERIFY(externalBatch->findChild<QTreeView *>(u"batchTorrents"_s));
        batchTarget->setCurrentIndex(0);
        QVERIFY(!externalBatch->findChild<QTreeView *>(u"batchTorrents"_s));
        externalBatch->reject();
        QTRY_VERIFY(!externalBatch);
        QVERIFY(localBatch.isEmpty() && file.exists());
        QCOMPARE(a.requests.size(), beforeLink + 1);

        // A mixed batch reviews each source, keeps a duplicate out, and stops on an uncertain POST.
        QWidget batchParent;
        const auto alsoFile = external.filePath(u"duplicate.torrent"_s);
        QVERIFY(QFile::copy(file.fileName(), alsoFile));
        const QString another = u"magnet:?xt=urn:btih:"_s + QString(40, u'd');
        drop.setUrls({url, QUrl(u"https://example.invalid/file.torrent"_s)});
        QVERIFY(!RemoteControls::reviewInput(&batchParent, *uploadFeed, drop, true));
        QStringList oversized;
        for (int i = 0; i <= Remote::Command::MAX_TARGETS; ++i)
            oversized << QString::number(1 + i).rightJustified(40, u'0');
        paste.setText(oversized.join(u'\n'));
        QVERIFY(!RemoteControls::reviewInput(&batchParent, *uploadFeed, paste, true));
        drop.setUrls({url, QUrl::fromLocalFile(alsoFile), QUrl(magnet), QUrl(another)});
        QVERIFY(RemoteControls::reviewInput(&batchParent, *uploadFeed, drop, false));
        QVERIFY(!batchParent.findChild<QDialog *>());
        QVERIFY(RemoteControls::reviewInput(&batchParent, *uploadFeed, drop, true));
        const QPointer<QDialog> batchDialog = batchParent.findChild<QDialog *>(u"remoteAddTorrent"_s);
        QVERIFY(batchDialog && batchDialog->isVisible());
        auto *batch = batchDialog->findChild<QTreeView *>(u"batchTorrents"_s);
        auto *summary = batchDialog->findChild<QLabel *>(u"batchSummary"_s);
        auto *batchSend = batchDialog->findChild<QDialogButtonBox *>(u"remoteAddButtons"_s)->button(QDialogButtonBox::Ok);
        QVERIFY(batch && summary && !batchDialog->findChild<QLineEdit *>(u"remoteName"_s)->isVisible());
        QTRY_VERIFY(batchSend->isEnabled());
        QCOMPARE(batch->model()->rowCount(), 4);
        QCOMPARE(batch->model()->index(1, 2).data().toString(), u"Duplicate"_s);
        QCOMPARE(batch->model()->index(2, 0).data().toString(), u"Sample"_s);
        QVERIFY(!batch->model()->index(2, 0).data(Qt::ToolTipRole).toString().contains(u"tracker.invalid"));
        QVERIFY(summary->text().contains(u"3 of 4"));
        QVERIFY(batch->model()->setData(batch->model()->index(3, 0), Qt::Unchecked, Qt::CheckStateRole));
        QVERIFY(summary->text().contains(u"2 of 4"));
        QVERIFY(batch->model()->setData(batch->model()->index(3, 0), Qt::Checked, Qt::CheckStateRole));
        batchDialog->findChild<QLineEdit *>(u"remoteTags"_s)->setText(u"batch"_s);
        const auto batchStart = a.requests.size();
        QCOMPARE(batchStart, beforeLink + 1);
        const auto success = [](const QByteArray &id) -> QByteArray
        {
            return "{\"success_count\":1,\"failure_count\":0,\"pending_count\":0,\"added_torrent_ids\":[\"" + id + "\"]}";
        };
        const auto delivered = [](const QByteArray &id, const int rid) -> QByteArray
        {
            return "{\"rid\":" + QByteArray::number(rid) + ",\"torrents\":{\"" + id + "\":{\"name\":\"new\",\"state\":\"stoppedDL\"}}}";
        };
        const auto addedId = descriptor.value().infoHash().toTorrentID().toString().toLatin1();
        a.responses = {{200, success(addedId)}, {200, delivered(addedId, 18)}, {500}};
        batchSend->click();
        QVERIFY(!batchSend->isEnabled());
        QTRY_VERIFY(summary->text().contains(u"unknown"));
        QCOMPARE(batch->model()->index(0, 2).data().toString(), u"Added"_s);
        QCOMPARE(batch->model()->index(3, 2).data().toString(), u"Not sent"_s);
        QCOMPARE(a.requests.size(), batchStart + 3);
        QVERIFY(a.requests.at(batchStart).body.contains(metadata));
        QVERIFY(a.requests.at(batchStart).body.contains("name=\"tags\"\r\n\r\nbatch"));
        QVERIFY(a.requests.at(batchStart).body.contains("name=\"stopped\"\r\n\r\ntrue"));
        QVERIFY(a.requests.at(batchStart + 1).line.startsWith("GET /prefix/api/v2/sync/maindata"));
        QVERIFY(a.requests.last().body.contains(magnetId.toLatin1()));
        QVERIFY(a.requests.last().body.contains("&stopped=true"));
        QVERIFY(a.requests.last().body.contains("&tags=batch"));
        batchDialog->reject();
        QTRY_VERIFY(!batchDialog);

        // Closing a running batch leaves an already sent request alone and cancels all remaining entries.
        paste.setText(magnet + u"\r\n" + another);
        QVERIFY(RemoteControls::reviewInput(&batchParent, *uploadFeed, paste, true));
        const QPointer<QDialog> cancelBatch = batchParent.findChild<QDialog *>(u"remoteAddTorrent"_s);
        QVERIFY(cancelBatch && cancelBatch->isVisible());
        a.responses = {{200, success(magnetId.toLatin1()), {}, 75}, {200, delivered(magnetId.toLatin1(), 19)}};
        auto *batchButtons = cancelBatch->findChild<QDialogButtonBox *>(u"remoteAddButtons"_s);
        batchButtons->button(QDialogButtonBox::Ok)->click();
        batchButtons->button(QDialogButtonBox::Cancel)->click();
        QTRY_VERIFY(history->actions().first()->text().contains(u"Confirmed"));
        QCOMPARE(a.requests.size(), batchStart + 5);
        QTRY_VERIFY(!cancelBatch);

        // A fresh user request skips an existing ID locally, then submits the remaining ID exactly once.
        QVERIFY(RemoteControls::reviewInput(&batchParent, *uploadFeed, paste, true));
        auto *doneBatch = batchParent.findChild<QDialog *>(u"remoteAddTorrent"_s);
        QVERIFY(doneBatch && doneBatch->isVisible());
        const QByteArray lastId(40, 'd');
        a.responses = {{200, success(lastId)}, {200, delivered(lastId, 20)}};
        auto *doneButtons = doneBatch->findChild<QDialogButtonBox *>(u"remoteAddButtons"_s);
        doneButtons->button(QDialogButtonBox::Ok)->click();
        QTRY_VERIFY(doneBatch->findChild<QLabel *>(u"batchSummary"_s)->text().contains(u"1 added, 1 already"));
        QCOMPARE(a.requests.size(), batchStart + 7);
        QVERIFY(a.requests.at(batchStart + 5).body.contains(lastId));
        doneButtons->button(QDialogButtonBox::Cancel)->click();
        QVERIFY(file.exists() && QFile::exists(alsoFile));
        QVERIFY(!Session::instance()->isKnownTorrent(parsed.value().infoHash()));
        selector->activated(0);
        QTRY_VERIFY(panel.findChildren<Remote::Connection *>().isEmpty());
        QVERIFY(local->isVisible() && torrent->isRunning());

        // The toolbar uses the same asynchronously loaded editor. Ignore obsolete file reads.
        RemoteUpload toolbar({2, 15, 1}, {}, nullptr);
        QFile other(external.filePath(u"other.torrent"_s));
        QVERIFY(other.open(QIODevice::WriteOnly));
        const QByteArray pair = "d4:infod5:filesld6:lengthi4e4:pathl5:a.bineed6:lengthi6e4:pathl5:b.bineee4:name4:pair"
                "12:piece lengthi16384e6:pieces20:" + QCryptographicHash::hash("local data", QCryptographicHash::Sha1) + "7:privatei1eee";
        QCOMPARE(other.write(pair), pair.size());
        other.close();
        toolbar.load(file.fileName());
        toolbar.load({});
        QVERIFY(!toolbar.ready());
        toolbar.load(other.fileName());
        QTRY_VERIFY(toolbar.ready());
        auto *fileFilter = toolbar.findChild<QLineEdit *>(u"uploadFilter"_s);
        auto *fileList = toolbar.findChild<QTreeView *>(u"uploadFiles"_s);
        QVERIFY(fileFilter && fileList);
        fileFilter->setText(u"missing"_s);
        QCOMPARE(fileList->model()->rowCount(), 0);
        fileFilter->setText(u"b.bin"_s);
        QCOMPARE(fileList->model()->rowCount(), 1);
        toolbar.findChild<QPushButton *>(u"uploadSelectNone"_s)->click();
        toolbar.apply(options);
        QCOMPARE(options.priorities, QList<int>({1, 0}));
        fileFilter->clear();
        QCOMPARE(fileList->model()->rowCount(), 1);
        const auto folder = fileList->model()->index(0, 0);
        QCOMPARE(fileList->model()->rowCount(folder), 2);
        QCOMPARE(folder.data(Qt::CheckStateRole).toInt(), Qt::PartiallyChecked);
        QVERIFY(fileList->model()->setData(folder, Qt::Checked, Qt::CheckStateRole));
        toolbar.apply(options);
        QCOMPARE(options.priorities, QList<int>({1, 1}));
        toolbar.findChild<QPushButton *>(u"uploadSelectNone"_s)->click();
        QVERIFY(!toolbar.ready());
        toolbar.findChild<QPushButton *>(u"uploadReset"_s)->click();
        QVERIFY(toolbar.ready() && !toolbar.selective());
        RemoteUpload oldServer({2, 11, 4}, {}, nullptr);
        oldServer.load(file.fileName());
        QTRY_VERIFY(oldServer.ready());
        auto *legacy = oldServer.findChild<QTreeView *>(u"uploadFiles"_s);
        QVERIFY(legacy && !(legacy->model()->index(0, 0).flags() & Qt::ItemIsUserCheckable));
        QVERIFY(!oldServer.selective());

        // Save and connect submits the password once, from the profile form.
        RemoteHttpServer login;
        QVERIFY(login.listen(QHostAddress::LocalHost));
        const QList<RemoteHttpServer::Response> signIn {{204, {}, "Set-Cookie: SID=fixture; Path=/; HttpOnly\r\n"},
                {200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("Connected")}};
        login.responses = signIn;
        auto *manage = panel.findChild<QPushButton *>(u"manageServers"_s);
        QVERIFY(manage && manage->menu());
        bool submitted = false;
        QTimer::singleShot(0, &panel, [&]
        {
            auto *editor = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(editor);
            QTimer::singleShot(3000, editor, &QDialog::reject);
            auto *password = editor->findChild<QLineEdit *>(u"serverPassword"_s);
            auto *storage = editor->findChild<QComboBox *>(u"passwordStorage"_s);
            auto *consent = editor->findChild<QCheckBox *>(u"controlsOnConnect"_s);
            auto *http = editor->findChild<QCheckBox *>(u"allowInsecureHttp"_s);
            auto *hint = editor->findChild<QLabel *>(u"serverTransportHint"_s);
            QVERIFY(password && storage && consent && http && hint);
            QCOMPARE(password->echoMode(), QLineEdit::Password);
            QVERIFY(!consent->isChecked());
            editor->findChild<QLineEdit *>(u"serverName"_s)->setText(u"New server"_s);
            auto *url = editor->findChild<QLineEdit *>(u"serverUrl"_s);
            url->setText(u"https://example.invalid"_s);
            QVERIFY(storage->isEnabled());
            storage->setCurrentIndex(1);
            url->setText(login.endpoint(u"prefix/"_s).toString());
            QCOMPARE(storage->currentIndex(), 0);
            QVERIFY(!storage->isEnabled() && http->isVisible());
            QTRY_VERIFY(hint->height() >= hint->heightForWidth(hint->width()));
            http->click();
            QVERIFY(storage->isEnabled());
            storage->setCurrentIndex(1);
            url->setFocus();
            QTest::keyClick(url, Qt::Key_End);
            QTest::keyClick(url, Qt::Key_A);
            QVERIFY(!http->isChecked());
            QVERIFY(!storage->isEnabled());
            QCOMPARE(storage->currentIndex(), 0);
            url->setText(login.endpoint(u"prefix/"_s).toString());
            http->click();
            QVERIFY(storage->isEnabled());
            QTRY_VERIFY(hint->height() >= hint->heightForWidth(hint->width()));
            editor->findChild<QLineEdit *>(u"serverUser"_s)->setText(u"fixture"_s);
            password->setText(QUuid::createUuid().toString());
            storage->setCurrentIndex(1);
            consent->click();
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            submitted = true;
        });
        manage->menu()->actions().first()->trigger();
        QVERIFY(submitted);
        QTRY_VERIFY(controls->isChecked());
        QCOMPARE(selector->currentText(), u"New server"_s);
        QCOMPARE(login.requests.first().line, "POST /prefix/api/v2/auth/login HTTP/1.1");
        Remote::DesktopSecrets access(specialFolderLocation(SpecialFolder::Config).data());
        QVERIFY(access.controlsOnConnect(panel.profiles().last()));
        controls->click();
        QVERIFY(!access.controlsOnConnect(panel.profiles().last()));
        selector->activated(0);
        QTRY_VERIFY(panel.findChildren<Remote::Connection *>().isEmpty());

        // An explicitly remembered HTTP password is reused only for this account.
        const int accountIndex = selector->count() - 1;
        const auto firstLogin = login.requests.first().body;
        login.requests.clear();
        login.responses = signIn;
        selector->activated(accountIndex);
        QTRY_COMPARE(selector->currentText(), u"New server"_s);
        QTRY_VERIFY(panel.remoteList());
        QVERIFY(!login.requests.isEmpty() && (login.requests.first().body == firstLogin));
        selector->activated(0);
        QTRY_VERIFY(panel.findChildren<Remote::Connection *>().isEmpty());

        // Return to prompting from Edit without retyping the saved password or connecting.
        bool cleared = false;
        QTimer::singleShot(0, &panel, [&]
        {
            auto *editor = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(editor);
            QTimer::singleShot(3000, editor, &QDialog::reject);
            auto *storage = editor->findChild<QComboBox *>(u"passwordStorage"_s);
            QVERIFY(storage && storage->isEnabled());
            QCOMPARE(storage->currentIndex(), 1);
            QVERIFY(editor->findChild<QLineEdit *>(u"serverPassword"_s)->text().isEmpty());
            QTest::keyClick(storage, Qt::Key_Home);
            QCOMPARE(storage->currentIndex(), 0);
            auto *saveOnly = editor->findChild<QPushButton *>(u"saveServerOnly"_s);
            QVERIFY(saveOnly && saveOnly->isEnabled());
            saveOnly->click();
            cleared = true;
        });
        manage->menu()->actions().last()->menu()->actions().first()->trigger();
        QVERIFY(cleared);
        const auto requestCount = login.requests.size();
        selector->activated(accountIndex);
        QTRY_VERIFY(panel.findChild<QComboBox *>(u"passwordStorage"_s));
        auto *choice = panel.findChild<QComboBox *>(u"passwordStorage"_s);
        QVERIFY(choice->isVisible() && choice->isEnabled());
        QCOMPARE(choice->currentIndex(), 0);
        QCOMPARE(login.requests.size(), requestCount);
        auto *prompt = qobject_cast<QDialog *>(choice->window());
        QVERIFY(prompt);
        prompt->reject();
        QTRY_VERIFY(panel.findChildren<Remote::Connection *>().isEmpty());

        const auto beforeClose = switches.size();
        late.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, frame("Late"), {}, 1500}};
        selector->activated(4);
        QTRY_COMPARE(late.requests.size(), 3);
        QVERIFY(late.requests.last().line.startsWith("GET /prefix/api/v2/sync/maindata?rid=0 "));
        QSignalSpy drained {&panel, &SessionPanel::drained};
        QVERIFY(!panel.shutdown());
        QTRY_COMPARE(drained.size(), 1);
        QCOMPARE(switches.size(), beforeClose);
    }
#endif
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
        // Both applications must find existing explicit profiles after a desktop rename.
#ifdef DISABLE_GUI
        QCoreApplication::setApplicationName(u"qBittorrent"_s);
#else
        QCoreApplication::setApplicationName(u"qBitRelay"_s);
#endif
    }

    void initTestCase_data() const
    {
        QTest::addColumn<ResumeDataStorageType>("storage");
        QTest::newRow("legacy") << ResumeDataStorageType::Legacy;
        QTest::newRow("sqlite") << ResumeDataStorageType::SQLite;
    }

#ifndef DISABLE_GUI
    void testRemoteBrowsing() const
    {
        QFETCH_GLOBAL(ResumeDataStorageType, storage);
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const LocalProfile profile {root, storage};
        Preferences::initInstance();
        UIThemeManager::initInstance();
        const auto cleanup = qScopeGuard([]
        {
            UIThemeManager::freeInstance();
            Preferences::freeInstance();
        });

        RemoteHttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray snapshot = R"({"rid":1,"full_update":true,"server_state":{"refresh_interval":5000},"torrents":{)"
                R"("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"Alpha","state":"stoppedDL","category":"Media/Film","tags":"preview, sample",)"
                R"("save_path":"Z:/Archive","download_path":"Z:/Incoming",)" "\"tracker\":\"https://tracker.invalid/hidden\","
                R"("infohash_v1":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",)"
                R"("infohash_v2":"cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"},)"
                R"("dddddddddddddddddddddddddddddddddddddddd":{"name":"Delta","state":"stoppedDL"}}})";
        server.responses = {{200, "2.16.2"}, {200, "v5.3.2"}, {200, snapshot}, {200, "{}"}};
        Remote::MemorySecrets secrets;
        Remote::ProfileStore profiles {specialFolderLocation(SpecialFolder::Config).data(), secrets};
        Remote::ServerProfile account;
        account.id = QUuid::createUuid();
        account.label = u"Browse"_s;
        account.endpoint = server.endpoint();
        account.authentication = Remote::Authentication::Anonymous;
        QVERIFY(profiles.load());
        QVERIFY(profiles.save(account));
        SessionPanel panel {nullptr, new QWidget, nullptr};
        panel.resize(1000, 680);
        panel.show();
        auto *selector = panel.findChild<QComboBox *>(u"sessionSelector"_s);
        QVERIFY(selector);
        selector->activated(1);
        QTRY_VERIFY(panel.remoteList());
        auto *list = panel.remoteList();
        auto *search = panel.findChild<QLineEdit *>(u"remoteFilter"_s);
        auto *field = panel.findChild<QComboBox *>(u"remoteFilterColumn"_s);
        auto *details = panel.findChild<RemoteDetails *>();
        auto *splitter = qobject_cast<QSplitter *>(list->parentWidget());
        QVERIFY(search && field && details && splitter);
        using Model = TransferListModel;
        QCOMPARE(field->currentData().value<Model::Column>(), Model::TR_NAME);
        const auto filter = [list, search, field](const Model::Column type, const QString &text)
        {
            search->setText(text);
            field->setCurrentIndex(field->findData(type));
            QCOMPARE(field->currentData().value<Model::Column>(), type);
            QCOMPARE(list->model()->rowCount(), 1);
            QCOMPARE(list->model()->index(0, Model::TR_NAME).data().toString(), u"Alpha"_s);
        };
        filter(Model::TR_CATEGORY, u"film"_s);
        filter(Model::TR_TAGS, u"PREVIEW"_s);
        filter(Model::TR_SAVE_PATH, u"archive"_s);
        filter(Model::TR_DOWNLOAD_PATH, u"incoming"_s);
        filter(Model::TR_INFOHASH_V1, u"bbbb"_s);
        filter(Model::TR_INFOHASH_V2, u"cccc"_s);
        filter(Model::TR_TRACKER, u"tracker.invalid"_s);
        search->setText(u"hidden"_s);
        QTRY_COMPARE(list->model()->rowCount(), 0);
        // Filtering can discard a current row that has already requested General.
        server.responses = {{200, R"({"save_path":"Z:/Archive"})"},
                {200, R"([{"index":0,"priority":1,"name":"sample.txt","size":10}])"}};
        filter(Model::TR_NAME, u"alpha"_s);
        search->setFocus();
        QTest::keyClick(search, Qt::Key_Return);
        auto *savePath = details->findChild<QLabel *>(u"remoteProperty_save_path"_s);
        QVERIFY(savePath);
        QTRY_COMPARE(savePath->text(), u"Z:/Archive"_s);
        const auto requests = server.requests.size();
        QCOMPARE(list->selectedTargets().size(), 1);
        list->customContextMenuRequested({});
        auto *copy = list->findChild<QMenu *>(u"remoteCopyMenu"_s);
        auto *show = list->findChild<QAction *>(u"remoteShowFiles"_s);
        QVERIFY(copy && show && show->isEnabled());
        auto *name = copy->findChild<QAction *>(u"remoteCopyName"_s);
        auto *path = copy->findChild<QAction *>(u"remoteCopySavePath"_s);
        auto *v1 = copy->findChild<QAction *>(u"remoteCopyHashV1"_s);
        auto *v2 = copy->findChild<QAction *>(u"remoteCopyHashV2"_s);
        QVERIFY(name && path && v1 && v2);
        QVERIFY(name->isEnabled() && path->isEnabled() && v1->isEnabled() && v2->isEnabled());
        // Only exercise the clipboard with the isolated platform plugin.
        if (QGuiApplication::platformName() == u"offscreen")
        {
            auto *clipboard = QGuiApplication::clipboard();
            name->trigger();
            QCOMPARE(clipboard->text(), u"Alpha"_s);
            path->trigger();
            QCOMPARE(clipboard->text(), u"Z:/Archive"_s);
            v1->trigger();
            QCOMPARE(clipboard->text(), QString(40, u'b'));
            v2->trigger();
            QCOMPARE(clipboard->text(), QString(64, u'c'));
        }
        QCOMPARE(server.requests.size(), requests);
        splitter->setSizes({500, 0});
        show->trigger();
        copy->parentWidget()->close();
        QVERIFY(splitter->sizes().last() > 0);
        auto *files = details->findChild<QTreeView *>(u"remoteFiles"_s);
        auto *fileFilter = details->findChild<QLineEdit *>(u"remoteFileFilter"_s);
        QVERIFY(files && fileFilter);
        QTRY_VERIFY(files->isVisible());
        QCOMPARE(files->model()->rowCount(), 1);
        QVERIFY(server.requests.last().line.startsWith("GET /api/v2/torrents/files?hash=aaaa"));
        QTRY_VERIFY(!list->findChild<QMenu *>(u"remoteCopyMenu"_s));
        splitter->setSizes({500, 0});
        list->doubleClicked(list->currentIndex());
        QVERIFY(splitter->sizes().last() > 0);
        splitter->setSizes({500, 0});
        // Offscreen popups need not return keyboard focus to the parent window.
        const auto activate = [](QWidget *widget, const QKeySequence &key)
        {
            for (auto *shortcut : widget->findChildren<QShortcut *>(QString(), Qt::FindDirectChildrenOnly))
            {
                if (shortcut->key() == key)
                {
                    shortcut->activated();
                    return true;
                }
            }
            return false;
        };
        QVERIFY(activate(list, Qt::Key_Return));
        QVERIFY(splitter->sizes().last() > 0);
        QCOMPARE(server.requests.size(), requests + 1);

        QVERIFY(activate(search, Qt::Key_Escape));
        QCOMPARE(list->model()->rowCount(), 2);
        list->selectAll();
        list->customContextMenuRequested({});
        copy = list->findChild<QMenu *>(u"remoteCopyMenu"_s);
        QVERIFY(copy && !list->findChild<QAction *>(u"remoteShowFiles"_s));
        name = copy->findChild<QAction *>(u"remoteCopyName"_s);
        path = copy->findChild<QAction *>(u"remoteCopySavePath"_s);
        v1 = copy->findChild<QAction *>(u"remoteCopyHashV1"_s);
        QVERIFY(name && path && v1);
        QVERIFY(name->isEnabled() && !path->isEnabled() && !v1->isEnabled());
        if (QGuiApplication::platformName() == u"offscreen")
        {
            name->trigger();
            auto names = QGuiApplication::clipboard()->text().split(u'\n');
            names.sort();
            QCOMPARE(names, QStringList({u"Alpha"_s, u"Delta"_s}));
        }
        list->clearSelection();
        QVERIFY(!copy->parentWidget()->isVisible());
        QSignalSpy drained {&panel, &SessionPanel::drained};
        QVERIFY(!panel.shutdown());
        QTRY_COMPARE(drained.size(), 1);
        for (const auto &request : server.requests)
            QVERIFY(request.line.startsWith("GET /api/v2/"));
    }

    void testRemoteFileTree() const
    {
        RemoteFileTree tree {nullptr};
        {
            const QAbstractItemModelTester tester {&tree, QAbstractItemModelTester::FailureReportingMode::QtTest};
            Remote::UploadMetadata metadata;
            metadata.files = {{u"Media/Film/a.bin"_s, 4}, {u"Book/b.bin"_s, 3}, {u"Media/Film/c.bin"_s, 6}, {u"Media/d.bin"_s, 7}};
            tree.reset(metadata, true);
            QCOMPARE(tree.rowCount(), 2);
            const auto media = tree.index(0, 0);
            const auto film = tree.index(0, 0, media);
            const auto first = tree.index(0, 0, film);
            QCOMPARE(first.parent(), film);
            QCOMPARE(tree.relativePath(media), u"Media"_s);
            QCOMPARE(tree.relativePath(film), u"Media/Film"_s);
            QCOMPARE(tree.relativePath(first), u"Media/Film/a.bin"_s);
            QCOMPARE(tree.selectedFiles({film, first}), QList<int>({0, 2}));
            QCOMPARE(tree.selectedFiles({film, media}), QList<int>({0, 2, 3}));
            tree.prioritize({first}, 7);
            tree.prioritize({film, first}, 0);
            QCOMPARE(tree.bytes(), 10);
            QCOMPARE(tree.count(), 2);
            QCOMPARE(media.data(Qt::CheckStateRole).toInt(), Qt::PartiallyChecked);
            tree.prioritize({first}, 6);
            QVERIFY(tree.setData(media, Qt::Checked, Qt::CheckStateRole));
            QCOMPARE(tree.priorities(), QList<int>({6, 1, 1, 1}));
            tree.setFilter(u"FILM/"_s);
            QCOMPARE(tree.rowCount(), 2);
            tree.prioritize({}, 0);
            tree.setFilter({});
            QCOMPARE(tree.priorities(), QList<int>({0, 1, 0, 1}));
            Remote::DetailReader reader;
            auto live = reader.parse(Remote::Detail::Files, R"([{"index":0,"name":"Media/a","size":10,"priority":1,"progress":1,"availability":0.75,"piece_range":[2,5]},)"
                    R"({"index":1,"name":"Media/b","size":30,"priority":0,"progress":0}])");
            tree.updateFiles(live);
            QVERIFY(tree.hasFileIds());
            QPersistentModelIndex folder {tree.index(0, 0)};
            QVERIFY(!(folder.flags() & Qt::ItemIsUserCheckable));
            QCOMPARE(tree.index(0, 2).data().toString(), u"25.0%"_s);
            QCOMPARE(tree.index(0, 4, folder).data().toString(), u"75.0%"_s);
            QCOMPARE(tree.index(0, 5, folder).data().toString(), u"2–5"_s);
            live.rows[0][4] = 1.0;
            live.rows[1][2] = 1;
            live.rows[1][3] = 6;
            tree.updateFiles(live);
            QVERIFY(folder.isValid());
            QCOMPARE(tree.index(0, 2).data().toString(), u"100.0%"_s);
            QCOMPARE(tree.index(0, 4, folder).data().toString(), u"100.0%"_s);
            tree.setFilter(u"Media/b"_s);
            QCOMPARE(tree.rowCount(), 1);
            QCOMPARE(tree.selectedFiles({tree.index(0, 0)}), QList<int> {1});
            QCOMPARE(tree.relativePath(tree.index(0, 0)), u"Media/b"_s);
            live.fileIds.clear();
            tree.updateFiles(live);
            QVERIFY(!tree.hasFileIds());
            folder = tree.index(0, 0);
            live.rows[1][0] = u"Elsewhere/b"_s;
            tree.updateFiles(live);
            QVERIFY(!folder.isValid());
            QCOMPARE(tree.rowCount(), 0);
            tree.setFilter({});
            QCOMPARE(tree.rowCount(), 2);
        }

        Remote::UploadMetadata many;
        for (int i = 0; i < Remote::UploadMetadata::MAX_SELECTION; ++i)
            many.files.append({u"Root/%1/%2"_s.arg(i % 100).arg(i), 100});
        tree.reset(many, true);
        const auto all = tree.index(0, 0);
        const auto subset = tree.index(0, 0, all);
        QCOMPARE(tree.selectedFiles({all, subset}).size(), Remote::UploadMetadata::MAX_SELECTION);
        tree.prioritize({subset}, 0);
        QCOMPARE(tree.count(), 19800);
        QCOMPARE(tree.bytes(), 1980000);
    }

    void testFeedWithoutSession() const
    {
        QFETCH_GLOBAL(ResumeDataStorageType, storage);
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const LocalProfile profile {root, storage};
        Preferences::initInstance();
        UIThemeManager::initInstance();
        const auto cleanup = qScopeGuard([]
        {
            UIThemeManager::freeInstance();
            Preferences::freeInstance();
        });

        FakeFeed feed;
        auto first = makeRow(1);
        first.category = CATEGORY + u"/child"_s;
        first.tags.insert(TAG);
        first.trackers.append(TrackerEntryStatus {.url = u"https://tracker.invalid/announce"_s});
        first.trackers.append(TrackerEntryStatus {.url = u"https://tracker.invalid/other"_s});
        first.announceStatus = TorrentAnnounceStatusFlag::HasWarning;
        feed.upsert({first});
        TransferListWidget list {nullptr, nullptr, feed};
        TransferListFiltersWidget filters {nullptr, &list, true};
        TrackerStatusFilterWidget announce {nullptr, &list};
        auto *status = filters.findChild<StatusFilterWidget *>();
        auto *categories = filters.findChild<CategoryFilterModel *>();
        auto *tags = filters.findChild<TagFilterModel *>();
        auto *trackers = filters.findChild<TrackersFilterWidget *>();
        QVERIFY(status && categories && tags && trackers);
        QVERIFY(!list.isLocal());
        QVERIFY(!list.acceptDrops());

        auto *model = list.getSourceModel();
        auto *proxy = qobject_cast<TransferListSortModel *>(list.model());
        QVERIFY(proxy);
        const QAbstractItemModelTester modelTester {model};
        const QAbstractItemModelTester proxyTester {proxy};
        QSignalSpy inserted {model, &QAbstractItemModel::rowsInserted};
        QSignalSpy reset {model, &QAbstractItemModel::modelReset};
        QSignalSpy changed {model, &QAbstractItemModel::dataChanged};
        QCOMPARE(model->rowCount(), 1);
        QCOMPARE(categories->index(2, 0).data(Qt::UserRole).toInt(), 1);
        QCOMPARE(tags->index(2, 0).data(Qt::UserRole).toInt(), 1);
        QCOMPARE(trackers->findItems(u"tracker.invalid (1)"_s, Qt::MatchExactly).size(), 1);
        QCOMPARE(feed.counts().warnings, 1);

        auto second = makeRow(2);
        const auto third = makeRow(3);
        feed.upsert({second, third, second});
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(model->rowCount(), 3);
        QCOMPARE(status->item(TorrentFilter::Stopped)->text(), u"Stopped (3)"_s);
        QCOMPARE(tags->index(1, 0).data(Qt::UserRole).toInt(), 2);
        QCOMPARE(categories->index(1, 0).data(Qt::UserRole).toInt(), 2);
        proxy->setCategoryFilter(CATEGORY);
        QCOMPARE(proxy->rowCount(), 1);
        proxy->disableCategoryFilter();
        proxy->setTrackerFilter(u"tracker.invalid"_s);
        QCOMPARE(proxy->rowCount(), 1);
        list.startVisibleTorrents();
        QCOMPARE(feed.received, QList<TransferTarget> {feed.target(0)});
        proxy->setTrackerFilter(TorrentFilter::AnyTrackerHost);
        proxy->sort(TransferListModel::TR_NAME, Qt::AscendingOrder);
        list.selectionModel()->select(proxy->index(1, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        const auto target = feed.target(1);
        const QPersistentModelIndex persistent {model->index(1, 0)};
        second.name = u"z"_s;
        second.category = CATEGORY;
        second.tags.insert(TAG);
        second.statuses.reset(TorrentFilter::Stopped);
        second.statuses.set(TorrentFilter::Running);
        second.state = TorrentState::Downloading;
        first.trackers.clear();
        first.announceStatus = {};
        changed.clear();
        feed.upsert({second, first});
        QCOMPARE(changed.size(), 1);
        QCOMPARE(status->item(TorrentFilter::Stopped)->text(), u"Stopped (2)"_s);
        QCOMPARE(categories->index(2, 0).data(Qt::UserRole).toInt(), 2);
        QCOMPARE(tags->index(2, 0).data(Qt::UserRole).toInt(), 2);
        QCOMPARE(trackers->findItems(u"tracker.invalid"_s, Qt::MatchStartsWith).size(), 0);
        QCOMPARE(feed.counts().warnings, 0);
        QCOMPARE(announce.item(0)->text().right(3), u"(3)"_s);
        list.startSelectedTorrents();
        QCOMPARE(feed.received, QList<TransferTarget> {target});
        QCOMPARE(feed.calls, 2);
        list.stopSelectedTorrents();
        list.deleteVisibleTorrents();
        list.pauseSession();
        list.resumeSession();
        list.openSelectedTorrentsFolder();
        list.setSelectedTorrentsLocation();
        QCOMPARE(feed.calls, 2);
        QVERIFY(model->setData(model->index(1, TransferListModel::TR_NAME), u"rename"_s, Qt::DisplayRole));
        QCOMPARE(feed.name, u"rename"_s);
        QCOMPARE(feed.received, QList<TransferTarget> {target});

        FakeFeed another;
        another.upsert({second});
        QVERIFY(!another.dispatch(TransferAction::Start, {target}));
        QVERIFY(!feed.dispatch(TransferAction::Start, {target, target}));
        second.id = makeRow(4).id;
        feed.rekey(target.id, second);
        QVERIFY(persistent.isValid());
        QCOMPARE(model->transfer(persistent)->id, second.id);
        QVERIFY(!feed.dispatch(TransferAction::Start, {target}));
        const auto replacement = feed.target(1);
        feed.remove(first.id);
        QCOMPARE(persistent.row(), 0);
        QVERIFY(feed.contains(replacement));
        feed.remove(second.id);
        QVERIFY(!persistent.isValid());
        QCOMPARE(categories->index(2, 0).data(Qt::UserRole).toInt(), 0);
        QCOMPARE(tags->index(2, 0).data(Qt::UserRole).toInt(), 0);
        feed.upsert({second});
        QVERIFY(!feed.dispatch(TransferAction::Start, {feed.target(0), replacement}));
        QCOMPARE(feed.calls, 3);
        QCOMPARE(reset.size(), 0);
    }

    void testScatteredRemovals() const
    {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const LocalProfile profile {root, {}};
        Preferences::initInstance();
        UIThemeManager::initInstance();
        const auto cleanup = qScopeGuard([]
        {
            UIThemeManager::freeInstance();
            Preferences::freeInstance();
        });

        FakeFeed feed;
        TransferListModel model {feed};
        TransferListSortModel proxy;
        proxy.setSourceModel(&model);
        proxy.sort(TransferListModel::TR_NAME, Qt::DescendingOrder);
        QAbstractItemModelTester sourceTester {&model};
        QAbstractItemModelTester proxyTester {&proxy};
        QItemSelectionModel selection {&proxy};
        QSignalSpy reset {&model, &QAbstractItemModel::modelReset};
        QSignalSpy removed {&model, &QAbstractItemModel::rowsRemoved};
        QSignalSpy finished {&feed, &TransferFeed::batchFinished};
        feed.upsert({makeRow(1), makeRow(2), makeRow(3), makeRow(4), makeRow(5)});
        const auto target = feed.target(3);
        const auto deleted = feed.target(0);
        const QPersistentModelIndex kept {model.index(3, TransferListModel::TR_NAME)};
        const QPersistentModelIndex gone {model.index(2, TransferListModel::TR_NAME)};
        selection.select(proxy.mapFromSource(kept), QItemSelectionModel::Select);
        selection.select(proxy.mapFromSource(gone), QItemSelectionModel::Select);
        finished.clear();
        feed.removeBatch({deleted.id, makeRow(3).id, makeRow(5).id, makeRow(99).id});
        QCOMPARE(finished.size(), 1);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(kept.row(), 1);
        QCOMPARE(feed.target(1), target);
        QVERIFY(!gone.isValid());
        QVERIFY(!feed.contains(deleted));
        QCOMPARE(selection.selectedIndexes(), QModelIndexList {proxy.mapFromSource(kept)});
        QCOMPARE(feed.counts().statuses[TorrentFilter::Stopped], 2);
        feed.removeBatch({makeRow(2).id, target.id});
        QVERIFY(!kept.isValid());
        QVERIFY(!selection.hasSelection());
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(reset.size(), 0);
    }

    void testLargeBatch() const
    {
        FakeFeed feed;
        QList<TransferRow> rows;
        for (int i = 1; i <= 5000; ++i)
            rows.append(makeRow(i));
        QSignalSpy inserted {&feed, &TransferFeed::inserted};
        QSignalSpy changed {&feed, &TransferFeed::rowsChanged};
        feed.upsert(rows);
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(feed.rows().size(), 5000);
        const auto last = feed.target(4999);
        feed.upsert({rows.at(4000), rows.at(1), rows.at(2)});
        QCOMPARE(changed.size(), 2);
        feed.upsert(rows);
        QCOMPARE(changed.size(), 3);
        QCOMPARE(feed.target(4999), last);
        QCOMPARE(feed.counts().statuses[TorrentFilter::Stopped], 5000);
    }
#endif

    void testCancelMetadata() const
    {
        QFETCH_GLOBAL(ResumeDataStorageType, storage);
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const LocalSession run {root, storage};
        auto *session = Session::instance();
        QTRY_VERIFY_WITH_TIMEOUT(session->isRestored(), 10000);

        const auto descriptor = TorrentDescriptor::load(makeTorrent("preview.bin"));
        QVERIFY(descriptor);
        const auto id = descriptor.value().infoHash().toTorrentID();
        const auto link = TorrentDescriptor::parse(id.toString());
        QVERIFY(link);
        // Switch destinations before libtorrent returns the temporary handle.
        QVERIFY(session->downloadMetadata(link.value()));
        QVERIFY(session->cancelDownloadMetadata(id));
        QVERIFY(!session->isKnownTorrent(descriptor.value().infoHash()));

        // Accepting locally during a second preview must wait for the temporary
        // handle. Its successful add also fences the earlier canceled request.
        const auto other = TorrentDescriptor::load(makeTorrent("other.bin"));
        QVERIFY(other);
        const auto second = TorrentDescriptor::parse(other.value().infoHash().toTorrentID().toString());
        QVERIFY(second);
        QVERIFY(session->downloadMetadata(second.value()));
        AddTorrentParams params;
        params.addStopped = true;
        params.savePath = Path(root.path());
        QSignalSpy failed {session, &Session::addTorrentFailed};
        QVERIFY(session->addTorrent(other.value(), params));
        QTRY_VERIFY_WITH_TIMEOUT(session->findTorrent(other.value().infoHash()) || !failed.isEmpty(), 10000);
        QVERIFY(failed.isEmpty());
        QVERIFY(session->findTorrent(other.value().infoHash()));
        QVERIFY(session->addTorrent(descriptor.value(), params));
        QTRY_VERIFY_WITH_TIMEOUT(session->getTorrent(id) || !failed.isEmpty(), 10000);
        QVERIFY(failed.isEmpty());
        QVERIFY(session->getTorrent(id));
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
            LocalTransferFeed feed {*session};
            TransferListWidget list {nullptr, nullptr, feed};
            TransferListFiltersWidget filters {nullptr, &list, false};
            auto &model = *list.getSourceModel();
            auto &proxy = *qobject_cast<TransferListSortModel *>(list.model());
            const QAbstractItemModelTester modelTester {&model};
            const QAbstractItemModelTester proxyTester {&proxy};
            auto &selection = *list.selectionModel();
            selection.clearCurrentIndex();
            QSignalSpy details {&list, &TransferListWidget::currentTorrentChanged};
            selection.setCurrentIndex(proxy.index(0, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            QVERIFY(!details.isEmpty());
            QCOMPARE(details.last().first().value<Torrent *>(), torrent);
            checkTransferList(model, proxy, selection, torrent);
            if (QTest::currentTestFailed())
                return;
#endif

            QSignalSpy started {session, &Session::torrentStarted};
            QSignalSpy stopped {session, &Session::torrentStopped};
#ifndef DISABLE_GUI
            const auto target = feed.target(0);
            QCOMPARE(feed.resolve(target), torrent);
            const Tag extra {u"second"_s};
            list.addSelectionTag(extra);
            QVERIFY(feed.rows().first().tags.contains(extra));
            list.removeSelectionTag(extra);
            QVERIFY(!feed.rows().first().tags.contains(extra));
            list.setSelectionCategory({});
            QVERIFY(feed.rows().first().category.isEmpty());
            list.setSelectionCategory(CATEGORY);
            QCOMPARE(feed.rows().first().category, CATEGORY);
            QVERIFY(feed.dispatch(TransferAction::Start, {target}));
#else
            torrent->start();
#endif
            QTRY_COMPARE(started.size(), 1);
            QVERIFY(torrent->isRunning());
            QTRY_COMPARE_WITH_TIMEOUT(torrent->state(), TorrentState::StalledUploading, 10000);
#ifndef DISABLE_GUI
            checkSwitching(feed, torrent);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(stopped.size(), 0);
            QVERIFY(torrent->isRunning());
            QCOMPARE(feed.resolve(target), torrent);
            proxy.setStatusFilter(TorrentFilter::Running);
            QCOMPARE(proxy.rowCount(), 1);
            QVERIFY(selection.hasSelection());
            proxy.setStatusFilter(TorrentFilter::All);
            QSignalSpy removed {&model, &QAbstractItemModel::rowsRemoved};
            QVERIFY(feed.dispatch(TransferAction::Stop, {target}));
#else
            torrent->stop();
#endif
            QTRY_COMPARE(stopped.size(), 1);
            QVERIFY(torrent->isStopped());
            QTRY_COMPARE_WITH_TIMEOUT(torrent->state(), TorrentState::StoppedUploading, 10000);

            QSignalSpy removing {session, &Session::torrentAboutToBeRemoved};
#ifndef DISABLE_GUI
            // The confirmation must keep its original target across a change of filter.
            Preferences::instance()->setConfirmTorrentDeletion(true);
            proxy.setCategoryFilter(CATEGORY);
            QCOMPARE(proxy.rowCount(), 1);
            list.deleteVisibleTorrents();
            auto *confirmation = list.findChild<QDialog *>(u"DeletionConfirmationDialog"_s);
            QVERIFY(confirmation);
            const auto *removeContent = confirmation->findChild<QCheckBox *>(u"checkRemoveContent"_s);
            QVERIFY(removeContent && !removeContent->isChecked());
            proxy.disableCategoryFilter();
            QCOMPARE(proxy.rowCount(), 2);
            confirmation->accept();
            QVERIFY(!feed.resolve(target));
#else
            QVERIFY(session->removeTorrent(id, TorrentRemoveOption::KeepContent));
#endif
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
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const auto watch = root.filePath(u"watch"_s);
        QVERIFY(QDir().mkpath(watch));
        const auto seed = server.url("/watched.bin");
        const QByteArray watched = makeTorrent("watched.bin").chopped(1)
                + "8:url-list" + QByteArray::number(seed.size()) + ':' + seed + 'e';
        QVERIFY(writeFixture(QDir(watch).filePath(u"watched.torrent"_s), watched));
        const auto marker = root.filePath(u"completed"_s);
        QString logPath;
        {
            const LocalProfile profile {root, storage};
            const QDir config {specialFolderLocation(SpecialFolder::Config).data()};
            QVERIFY(config.mkpath(u"rss"_s));
            const QJsonObject params {{u"save_path"_s, root.path()}, {u"stopped"_s, false}, {u"use_auto_tmm"_s, false}};
            const QJsonObject folders {{watch, QJsonObject {{u"add_torrent_params"_s, params}}}};
            QVERIFY(writeFixture(config.filePath(u"watched_folders.json"_s), QJsonDocument(folders).toJson()));

            const QString url = QString::fromLatin1(server.url("/feed"));
            const QJsonObject feeds {{u"Local"_s, QJsonObject {{u"url"_s, url}}}};
            const QJsonObject rule {{u"enabled"_s, true}, {u"affectedFeeds"_s, QJsonArray {url}},
                {u"mustContain"_s, u"Fixture"_s}, {u"savePath"_s, root.path()}, {u"addPaused"_s, true}};
            const QJsonObject rules {{u"Test"_s, rule}};
            QVERIFY(writeFixture(config.filePath(u"rss/feeds.json"_s), QJsonDocument(feeds).toJson()));
            QVERIFY(writeFixture(config.filePath(u"rss/download_rules.json"_s), QJsonDocument(rules).toJson()));
            auto *settings = SettingsStorage::instance();
            settings->storeValue(u"RSS/Session/EnableProcessing"_s, true);
            settings->storeValue(u"RSS/AutoDownloader/EnableProcessing"_s, true);
            settings->storeValue(u"AutoRun/enabled"_s, true);
            settings->storeValue(u"AutoRun/program"_s, u"/usr/bin/touch \"%1\""_s.arg(marker));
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
        // The isolated client must not contact the host's session or power manager.
        const QString privateBus = u"unix:path="_s + root.filePath(u"absent-bus"_s);
        env.insert(u"DBUS_SESSION_BUS_ADDRESS"_s, privateBus);
        env.insert(u"DBUS_SYSTEM_BUS_ADDRESS"_s, privateBus);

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
            if (!restart)
            {
                QTRY_VERIFY_WITH_TIMEOUT(readLog().contains("Added new torrent. Torrent: \"watched.bin\""), 15000);
                QTRY_VERIFY_WITH_TIMEOUT(readLog().contains("Added new torrent. Torrent: \"rss.bin\""), 15000);
                QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(marker), 15000);
                QVERIFY(readLog().contains("Torrent download finished. Torrent: \"watched.bin\""));
                QFile downloaded {root.filePath(u"watched.bin"_s)};
                // The completion hook can precede the final file rename on libtorrent 1.2.
                QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(downloaded).size(), PAYLOAD.size(), 15000);
                QVERIFY(downloaded.open(QIODevice::ReadOnly));
                QCOMPARE(downloaded.readAll(), PAYLOAD);
            }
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
            const QByteArray ready = QCoreApplication::applicationName().toUtf8() + " is now ready to exit";
            QVERIFY(log.contains(ready));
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
        // Follow the original column order and preserve the exact QVariant types used for sorting.
        const QList<QVariant> expected {
            torrent->queuePosition(), torrent->name(), torrent->wantedSize(), torrent->totalSize(),
            torrent->progress() * 100, QVariant::fromValue(torrent->state()), torrent->seedsCount(),
            torrent->leechsCount(), torrent->downloadPayloadRate(), torrent->uploadPayloadRate(),
            torrent->eta(), torrent->realRatio(), torrent->popularity(), torrent->category(),
            QVariant::fromValue(torrent->tags()), torrent->addedTime(), torrent->completedTime(),
            torrent->currentTracker(), torrent->downloadLimit(), torrent->uploadLimit(), torrent->totalDownload(),
            torrent->totalUpload(), torrent->totalPayloadDownload(), torrent->totalPayloadUpload(),
            torrent->remainingSize(), torrent->activeTime(), torrent->savePath().data(), torrent->completedSize(),
            torrent->effectiveShareLimits().ratioLimit, torrent->lastSeenComplete(), torrent->timeSinceActivity(),
            torrent->distributedCopies(), torrent->downloadPath().data(), QVariant::fromValue(torrent->infoHash().v1()),
            QVariant::fromValue(torrent->infoHash().v2()), torrent->nextAnnounce(), torrent->isPrivate(), torrent->creationDate()
        };
        QCOMPARE(expected.size(), static_cast<int>(Model::NB_COLUMNS));
        for (int i = 0; i < Model::NB_COLUMNS; ++i)
        {
            const auto actual = value(static_cast<Model::Column>(i));
            QCOMPARE(actual.metaType(), expected.at(i).metaType());
            QCOMPARE(actual, expected.at(i));
            QVERIFY(model.index(0, i).data(Qt::DisplayRole).isValid());
        }
        QCOMPARE(value(Model::TR_SEEDS, Model::AdditionalUnderlyingDataRole), QVariant(torrent->totalSeedsCount()));
        QCOMPARE(value(Model::TR_TIME_ELAPSED, Model::AdditionalUnderlyingDataRole), QVariant(torrent->finishedTime()));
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
        QCOMPARE(model.transfer(proxy.mapToSource(selection.selectedRows().first()))->id, torrent->id());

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
