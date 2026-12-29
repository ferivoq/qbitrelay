/*
 * qBitRelay remote synchronization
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
#include <limits>
#include <memory>

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "base/bittorrent/infohash.h"
#include "base/logger.h"
#include "base/preferences.h"
#include "base/profile.h"
#include "base/settingsstorage.h"
#include "desktop/connection.h"
#include "gui/transferfeed.h"
#include "gui/transferlistmodel.h"
#include "gui/transferlistsortmodel.h"
#include "gui/transferlistwidget.h"
#include "gui/uithememanager.h"
#include "remotehttpserver.h"

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    const QString CATEGORY = u"active"_s;

    QString id(const int i)
    {
        return QString::number(i + 1, 16).rightJustified(40, u'0');
    }

    // The full replacement deliberately omits the rows retired by the removal frame.
    QByteArray frame(const int step, const int steps, const int rows, const int interval)
    {
        const bool full = (step == 0) || (step == steps + 3);
        const int removed = std::min(rows / 10, 100);
        QJsonObject data {{u"rid"_s, step + 1}};
        if (step == steps + 2)
        {
            QJsonArray ids;
            for (int i = 0; i < removed; ++i)
                ids.append(id(i));
            data.insert(u"torrents_removed"_s, ids);
        }
        else
        {
            QJsonObject torrents;
            if (full)
            {
                data.insert(u"full_update"_s, true);
                data.insert(u"server_state"_s, QJsonObject {{u"refresh_interval"_s, interval}});
                data.insert(u"categories"_s, QJsonObject {{CATEGORY, QJsonObject {{u"name"_s, CATEGORY}}}});
                for (int i = (step ? removed : 0); i < rows; ++i)
                {
                    torrents.insert(id(i), QJsonObject {
                        {u"name"_s, u"Test %1"_s.arg(i)}, {u"state"_s, u"downloading"_s},
                        {u"category"_s, ((i % 2) ? CATEGORY : QString())},
                        {u"dlspeed"_s, i}, {u"upspeed"_s, 123}, {u"progress"_s, 0.25},
                        {u"size"_s, 8000000000LL}, {u"total_size"_s, 9000000000LL},
                        {u"save_path"_s, u"/remote/test"_s}, {u"added_on"_s, 1700000000}
                    });
                }
            }
            else
            {
                const int count = (step > steps) ? std::min(rows, 5000) : 100;
                for (int i = 0; i < count; ++i)
                {
                    const int index = ((step * 101) + (i * 317)) % rows;
                    torrents.insert(id(index), QJsonObject {{u"dlspeed"_s, (step * rows) + index}});
                }
            }
            data.insert(u"torrents"_s, torrents);
        }
        return QJsonDocument(data).toJson(QJsonDocument::Compact);
    }

    // Test only the columns exercised by the workload. Production binding belongs to M5.
    class ScaleFeed final : public TransferFeed
    {
    public:
        QStringList categories() const override { return {CATEGORY}; }
        TagSet tags() const override { return {}; }
        bool supports(TransferAction) const override { return false; }

        void apply(const MainDataUpdate &change)
        {
            QSet<BitTorrent::TorrentID> removed;
            for (const QString &key : change.removedTorrents)
                removed.insert(BitTorrent::TorrentID::fromString(key));
            removeBatch(removed);
            QList<TransferRow> rows;
            rows.reserve(change.torrents.size());
            for (const auto &[key, data] : change.torrents.asKeyValueRange())
            {
                TransferRow row;
                row.id = BitTorrent::TorrentID::fromString(key);
                row.name = data.name.value();
                row.state = BitTorrent::TorrentState::Downloading;
                row.statuses.set(TorrentFilter::All);
                row.category = data.category.value();
                row.downloadPayloadRate = static_cast<int>(data.downloadSpeed.value());
                row.wantedSize = data.size.value();
                row.totalSize = data.totalSize.value();
                row.progress = data.progress.value();
                rows.append(std::move(row));
            }
            upsert(std::move(rows));
        }

    private:
        bool execute(TransferAction, const QList<TransferTarget> &, const QString &) override { return false; }
    };

    struct Table
    {
        ScaleFeed feed;
        TransferListWidget view {nullptr, nullptr, feed};
        TransferListSortModel *proxy = qobject_cast<TransferListSortModel *>(view.model());

        Table()
        {
            proxy->setCategoryFilter(CATEGORY);
            view.sortByColumn(TransferListModel::TR_DLSPEED, Qt::DescendingOrder);
            view.resize(1050, 620);
            view.show();
        }
    };

    double millis(const QElapsedTimer &timer)
    {
        return timer.nsecsElapsed() / 1000000.0;
    }

    double p95(QList<double> samples)
    {
        std::ranges::sort(samples);
        return samples.at(((samples.size() * 95) - 1) / 100);
    }
}

class TestSyncScale final : public QObject
{
    Q_OBJECT

private slots:
    void sortedList()
    {
        const int rows = std::clamp(qEnvironmentVariableIntValue("QBITRELAY_SCALE_ROWS"), 1000, 50000);
        const int steps = std::clamp(qEnvironmentVariableIntValue("QBITRELAY_SCALE_STEPS"), 5, 600);
        const int delay = std::clamp(qEnvironmentVariableIntValue("QBITRELAY_SCALE_DELAY"), 0, 500);
        const bool paced = (steps == 600);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Logger::initInstance();
        Profile::initInstance(Path(root.path()), {}, false);
        SettingsStorage::initInstance();
        Preferences::initInstance();
        UIThemeManager::initInstance();
        const auto cleanup = qScopeGuard([]
        {
            UIThemeManager::freeInstance();
            Preferences::freeInstance();
            SettingsStorage::freeInstance();
            Profile::freeInstance();
            Logger::freeInstance();
        });

        RemoteHttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.responses = {{200, "2.16.2"}, {200, "v5.3.2"}};
        QList<double> parse;
        {
            MainData replay;
            for (int i = 0; i < steps + 4; ++i)
            {
                const QByteArray bytes = frame(i, steps, rows, 1000 - delay);
                QElapsedTimer timer;
                timer.start();
                QVERIFY(replay.stage(bytes));
                parse.append(millis(timer));
                replay.commit();
                server.responses.append({200, bytes, {}, delay});
            }
        }

        MemorySecrets secrets;
        ProfileStore profiles {root.path(), secrets};
        QVERIFY(profiles.load());
        const ServerProfile profile {QUuid::createUuid(), u"Scale"_s, server.endpoint(), {}, Authentication::Anonymous};
        QVERIFY(profiles.save(profile));
        std::unique_ptr<Table> table;
        int step = 0;
        int resets = 0;
        QList<double> batches;
        QList<double> eventLags;
        QList<double> delivery;
        QElapsedTimer sent;
        server.beforeReply = [&sent] { sent.start(); };
        Connection connection {profiles};
        connect(&connection, &Connection::changed, this, [&](const ConnectionStatus &status)
        {
            if (status.state == State::Negotiated)
                connection.startSync();
        });
        connect(&connection, &Connection::mainDataReceived, this, [&](const SyncToken &token, const MainDataUpdate &update)
        {
            QCOMPARE(update.rid, step + 1);
            QCOMPARE(update.full, ((step == 0) || (step == steps + 3)));
            QCOMPARE(server.requests.size(), step + 3);
            QCOMPARE(server.requests.last().line, "GET /api/v2/sync/maindata?rid=" + QByteArray::number(step) + " HTTP/1.1");
            QElapsedTimer timer;
            timer.start();
            QTimer::singleShot(0, &connection, [&, timer] { eventLags.append(millis(timer)); });
            if (update.full)
            {
                const QPointer<TransferListModel> previous = table ? table->view.getSourceModel() : nullptr;
                table = std::make_unique<Table>();
                QVERIFY(!previous);
                connect(table->view.getSourceModel(), &QAbstractItemModel::modelReset, this, [&resets] { ++resets; });
            }
            table->feed.apply(update);
            const int count = rows - ((step > steps + 1) ? std::min(rows / 10, 100) : 0);
            QCOMPARE(table->view.getSourceModel()->rowCount(), count);
            QCOMPARE(table->proxy->rowCount(), count / 2);
            batches.append(millis(timer));
            if (update.full)
                table->view.viewport()->repaint();
            delivery.append(millis(sent));
            if (step == steps + 2)
            {
                int previous = std::numeric_limits<int>::max();
                for (int i = 0; i < table->proxy->rowCount(); ++i)
                {
                    const auto index = table->proxy->index(i, TransferListModel::TR_DLSPEED);
                    const int speed = index.data(TransferListModel::UnderlyingDataRole).toInt();
                    QVERIFY(speed < previous);
                    previous = speed;
                }
            }
            ++step;
            connection.acknowledge(token, true);
            if ((step < steps + 4) && (!paced || (step > steps)))
                connection.refresh();
        });

        QElapsedTimer duration;
        duration.start();
        connection.open(profile.id);
        QTRY_VERIFY_WITH_TIMEOUT((step == steps + 4) || (connection.status().state == State::Failed), paced ? 900000 : 30000);
        QCOMPARE(step, steps + 4);
        QTRY_COMPARE(eventLags.size(), step);
        QCOMPARE(resets, 0);
        QSignalSpy drained {&connection, &Connection::drained};
        connection.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QCOMPARE(server.requests.size(), steps + 6);
        QCOMPARE(server.responses.size(), 0);

        QElapsedTimer sort;
        sort.start();
        table->proxy->sort(TransferListModel::TR_DLSPEED, Qt::AscendingOrder);
        const double sortMs = millis(sort);
        int last = -1;
        for (int i = 0; i < table->proxy->rowCount(); ++i)
        {
            const int speed = table->proxy->index(i, TransferListModel::TR_DLSPEED).data(TransferListModel::UnderlyingDataRole).toInt();
            QVERIFY(speed > last);
            last = speed;
        }
        qInfo() << "Rows, ordinary frames, delay ms, requests, elapsed ms" << rows << steps << delay << server.requests.size() << duration.elapsed();
        qInfo() << "Full parse, first delivery + apply, resort ms" << parse.first() << delivery.first() << sortMs;
        qInfo() << "Ordinary p95 parse, GUI, event delay ms" << p95(parse.sliced(1, steps))
                << p95(batches.sliced(1, steps)) << p95(eventLags.sliced(1, steps));
        qInfo() << "Burst, removal, replacement GUI ms" << batches.at(steps + 1) << batches.at(steps + 2) << batches.last();
    }
};

QTEST_MAIN(TestSyncScale)
#include "testsyncscale.moc"
