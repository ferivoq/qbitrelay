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

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTest>

#include "desktop/maindata.h"

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    const QString A {40, u'a'};
    const QString B {40, u'b'};
    const QString TRACKER = u"https://tracker.invalid/announce"_s;

    QByteArray encode(const QJsonObject &object)
    {
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }

    QJsonObject torrent(const QString &name)
    {
        return {{u"name"_s, name}, {u"state"_s, u"downloading"_s}};
    }

    const QByteArray FIRST = R"({"rid":1000000,"full_update":true,"server_state":{"queueing":false,"dl_info_speed":1048576}})";
}

class TestMainData final : public QObject
{
    Q_OBJECT

private slots:
    void snapshotAndDeltas()
    {
        MainData data;
        QVERIFY(!data.stage(R"({"rid":9})"));
        QVERIFY(data.stage(FIRST));
        QCOMPARE(data.snapshot().rid, 0);
        QVERIFY(!data.stage(FIRST));
        data.commit();
        QCOMPARE(data.snapshot().rid, 1000000);
        QVERIFY(data.snapshot().torrents.isEmpty());

        QJsonObject row = torrent(u"synthetic"_s);
        row.insert(u"state"_s, u"futureState"_s);
        row.insert(u"infohash_v1"_s, B);
        row.insert(u"infohash_v2"_s, QString(64, u'c'));
        row.insert(u"size"_s, 9007199254740993LL);
        row.insert(u"total_size"_s, 9007199254740999LL);
        row.insert(u"private"_s, QJsonValue::Null);
        row.insert(u"tags"_s, u"alpha, beta"_s);
        row.insert(u"save_path"_s, u"Z:\\opaque\\file"_s);
        row.insert(u"future"_s, QJsonArray {3, 5});
        const QJsonObject category {{u"name"_s, u"one"_s}, {u"savePath"_s, u"/library"_s}, {u"download_path"_s, false}};
        QVERIFY(data.stage(encode({
            {u"rid"_s, 1}, {u"torrents"_s, QJsonObject {{A, row}, {B, torrent(u"second"_s)}}},
            {u"tags"_s, QJsonArray {u"old"_s}}, {u"categories"_s, QJsonObject {{u"one"_s, category}}},
            {u"trackers"_s, QJsonObject {{TRACKER, QJsonArray {A, B}}}},
            {u"future"_s, true}
        })));
        QCOMPARE(data.snapshot().rid, 1000000);
        data.commit();
        const auto &snapshot = data.snapshot();
        const auto first = snapshot.torrents.value(A);
        QCOMPARE(first.size.value(), 9007199254740993LL);
        QCOMPARE(first.totalSize.value(), 9007199254740999LL);
        QCOMPARE(first.state.value(), u"futureState"_s);
        QCOMPARE(first.savePath.value(), u"Z:\\opaque\\file"_s);
        QCOMPARE(first.infoHashV1.value(), B);
        QCOMPARE(first.infoHashV2.value(), QString(64, u'c'));
        QVERIFY(!first.isPrivate && first.nullFields.contains(u"private"_s));
        QVERIFY(!first.hasMetadata && !first.nullFields.contains(u"has_metadata"_s));
        QCOMPARE(first.tags.value(), (QSet<QString> {u"alpha"_s, u"beta"_s}));
        QVERIFY(!std::get<bool>(snapshot.categories.value(u"one"_s).downloadPath.value()));
        QVERIFY(!snapshot.serverState.queueing.value());

        QVERIFY(data.stage(encode({
            {u"rid"_s, 42}, {u"full_update"_s, false},
            {u"torrents"_s, QJsonObject {{A, QJsonObject {{u"dlspeed"_s, 0}, {u"private"_s, false}, {u"tags"_s, u""_s}}}}},
            {u"categories"_s, QJsonObject {{u"one"_s, QJsonObject {{u"download_path"_s, u"/partial"_s}}}}},
            {u"tags"_s, QJsonArray {u"new"_s}}, {u"trackers"_s, QJsonObject {{TRACKER, QJsonArray {A}}}},
            {u"server_state"_s, QJsonObject {{u"dl_rate_limit"_s, -1}, {u"session_state"_s, true}}}
        })));
        QCOMPARE(data.pending()->torrents.size(), 1);
        QCOMPARE(data.pending()->torrents.value(A).name, first.name);
        data.commit();
        const auto patched = snapshot.torrents.value(A);
        QCOMPARE(patched.incarnation, first.incarnation);
        QCOMPARE(patched.downloadSpeed.value(), 0);
        QVERIFY(!patched.isPrivate.value() && patched.nullFields.isEmpty());
        QVERIFY(patched.tags.value().isEmpty());
        QCOMPARE(snapshot.trackers.value(TRACKER), QSet<QString> {A});
        QCOMPARE(snapshot.torrents.size(), 2);
        QCOMPARE(snapshot.tags.size(), 2);
        QCOMPARE(snapshot.categories.value(u"one"_s).savePath.value(), u"/library"_s);
        QCOMPARE(std::get<QString>(snapshot.categories.value(u"one"_s).downloadPath.value()), u"/partial"_s);
        QCOMPARE(snapshot.serverState.downloadLimit.value(), -1);
        QCOMPARE(snapshot.serverState.downloadSpeed.value(), 1048576);
        QVERIFY(snapshot.serverState.paused.value());

        QVERIFY(data.stage(R"({"rid":43})"));
        data.commit();
        QCOMPARE(snapshot.rid, 43);
        QCOMPARE(snapshot.torrents.value(A), patched);
        QVERIFY(data.stage(encode({
            {u"rid"_s, 44}, {u"torrents_removed"_s, QJsonArray {A}},
            {u"categories_removed"_s, QJsonArray {u"one"_s}}, {u"tags_removed"_s, QJsonArray {u"old"_s}}
        })));
        QVERIFY(data.pending()->trackers.contains(TRACKER));
        data.commit();
        QVERIFY(!snapshot.torrents.contains(A));
        QVERIFY(snapshot.categories.isEmpty());
        QCOMPARE(snapshot.tags, QSet<QString> {u"new"_s});
        QVERIFY(snapshot.trackers.value(TRACKER).isEmpty());

        // Rekey B to A. Neither the old row nor its optional fields may survive.
        QVERIFY(data.stage(encode({
            {u"rid"_s, 45}, {u"torrents_removed"_s, QJsonArray {B}}, {u"trackers_removed"_s, QJsonArray {TRACKER}},
            {u"torrents"_s, QJsonObject {{A, torrent(u"replacement"_s)}}}
        })));
        data.commit();
        QVERIFY(!snapshot.torrents.contains(B));
        QVERIFY(snapshot.trackers.isEmpty());
        QVERIFY(!snapshot.torrents.value(A).size);
        QVERIFY(snapshot.torrents.value(A).incarnation != first.incarnation);
        QVERIFY(data.stage(R"({"rid":1,"full_update":true})"));
        data.commit();
        QVERIFY(snapshot.torrents.isEmpty() && snapshot.tags.isEmpty());
        QCOMPARE(snapshot.serverState, ServerState {});
    }

    void repeatedFields()
    {
        MainData data;
        const QJsonObject rows {{A, torrent(u"same"_s)}};
        QVERIFY(data.stage(encode({{u"rid"_s, 1}, {u"full_update"_s, true}, {u"torrents"_s, rows}})));
        data.commit();
        const auto initial = data.snapshot().torrents.value(A);
        QVERIFY(!data.stage(encode({{u"rid"_s, 2}, {u"torrents"_s, rows}, {u"torrents_removed"_s, QJsonArray {A}}})));
        QVERIFY(data.stage(encode({{u"rid"_s, 3}, {u"torrents"_s, rows}})));
        QVERIFY(data.pending()->torrents.isEmpty());
        data.commit();
        QCOMPARE(data.snapshot().rid, 3);
        QVERIFY(data.snapshot().torrents.value(A) == initial);
        QVERIFY(data.stage(encode({{u"rid"_s, 4}, {u"full_update"_s, true}, {u"torrents"_s, rows}})));
        QVERIFY(data.pending()->torrents.contains(A));
    }

    void rejectWithoutMutation()
    {
        MainData data;
        QVERIFY(data.stage(FIRST));
        data.commit();
        const auto badRow = [](const QJsonObject &row)
        {
            return encode({{u"rid"_s, 17}, {u"torrents"_s, QJsonObject {{A, row}}}});
        };
        const QList<QByteArray> malformed {
            "", "[]", "{", "{}", R"({"rid":null})", R"({"rid":"2"})", R"({"rid":1.5})",
            R"({"rid":0})", R"({"rid":-1})", R"({"rid":2147483648})",
            R"({"rid":1,"full_update":1})", R"({"rid":1,"torrents":[]})",
            R"({"rid":1,"categories":{"test":null}})", R"({"rid":1,"tags":["dup","dup"]})",
            R"({"rid":1,"categories":{"test":{"name":"other"}}})",
            R"({"rid":1,"tags":["foo"],"tags_removed":["foo"]})",
            R"({"rid":1,"server_state":{"queueing":true,"dl_info_speed":0.1}})",
            R"({"rid":1,"trackers":{"test":"bad"}})", R"({"rid":1,"torrents_removed":["bad"]})",
            R"({"rid":1,"tags_removed":null})", R"({"rid":1,"torrents":{"bad":{"name":"test","state":"ok"}}})",
            badRow({{u"dlspeed"_s, 1}}),
            badRow(torrent(QString(8193, u'x'))),
            badRow({{u"name"_s, u"row"_s}, {u"state"_s, u"ok"_s}, {u"progress"_s, 1.1}}),
            badRow({{u"name"_s, u"row"_s}, {u"state"_s, u"ok"_s}, {u"size"_s, u"0"_s}}),
            badRow({{u"name"_s, u"row"_s}, {u"state"_s, u"ok"_s}, {u"hash"_s, B}}),
            encode({{u"rid"_s, 5}, {u"trackers"_s, QJsonObject {{TRACKER, QJsonArray {A}}}}}),
            encode({{u"rid"_s, 5}, {u"torrents"_s, QJsonObject {{A, torrent(A)}}}, {u"torrents_removed"_s, QJsonArray {A}}})
        };
        for (const auto &body : malformed)
        {
            QVERIFY(!data.stage(body));
            QVERIFY(!data.pending());
            QCOMPARE(data.snapshot().rid, 1000000);
            QVERIFY(data.snapshot().torrents.isEmpty());
            QVERIFY(!data.snapshot().serverState.queueing.value());
        }
        QVERIFY(!data.stage(R"({"rid":17})", true));
        QVERIFY(data.stage(R"({"rid":17,"full_update":true})", true));
        data.discard();
        data.commit();
        QCOMPARE(data.snapshot().rid, 1000000);
        QCOMPARE(data.snapshot().serverState.downloadSpeed.value(), 1048576);
    }

    void generatedStream()
    {
        // Mutate an independent complete reference state first, then encode sparse
        // changes. Compare all collections after every committed frame.
        QRandomGenerator random {0x4D34};
        MainData data;
        MainDataSnapshot expected;
        for (int step = 1; step <= 500; ++step)
        {
            const bool full = ((step % 79) == 1);
            if (full)
                expected = {};
            expected.rid = random.bounded(1, 1000001);
            QJsonObject root {{u"rid"_s, expected.rid}, {u"full_update"_s, full}};
            QJsonObject rows;
            QJsonArray removed;
            for (int i = 0; i < 7; ++i)
            {
                const auto key = QString::number(1 + (i * 13) + random.bounded(13), 16).rightJustified(40, u'0');
                if (expected.torrents.contains(key) && (random.bounded(4) == 0))
                {
                    expected.torrents.remove(key);
                    removed.append(key);
                    continue;
                }

                auto &row = expected.torrents[key];
                QJsonObject patch;
                if (!row.incarnation)
                {
                    row.incarnation = step;
                    row.name = u"test %1"_s.arg(step);
                    row.state = u"downloading"_s;
                    patch = torrent(row.name.value());
                }
                row.downloaded = 9007199254740993LL + random.generate();
                patch.insert(u"downloaded"_s, *row.downloaded);
                rows.insert(key, patch);
            }
            root.insert(u"torrents"_s, rows);
            root.insert(u"torrents_removed"_s, removed);

            const QString label = QString::number(random.bounded(12));
            if (expected.tags.contains(label))
            {
                expected.tags.remove(label);
                expected.categories.remove(label);
                root.insert(u"tags_removed"_s, QJsonArray {label});
                root.insert(u"categories_removed"_s, QJsonArray {label});
            }
            else
            {
                expected.tags.insert(label);
                expected.categories[label].savePath = label;
                root.insert(u"tags"_s, QJsonArray {label});
                root.insert(u"categories"_s, QJsonObject {{label, QJsonObject {{u"savePath"_s, label}}}});
            }
            QJsonArray members;
            expected.trackers[TRACKER].clear();
            for (auto it = expected.torrents.cbegin(); it != expected.torrents.cend(); ++it)
            {
                if (it.key().endsWith(u'a'))
                {
                    members.append(it.key());
                    expected.trackers[TRACKER].insert(it.key());
                }
            }
            root.insert(u"trackers"_s, QJsonObject {{TRACKER, members}});
            expected.serverState.downloadSpeed = step;
            root.insert(u"server_state"_s, QJsonObject {{u"dl_info_speed"_s, step}});
            QVERIFY(data.stage(encode(root)));
            data.commit();
            const auto &actual = data.snapshot();
            QCOMPARE(actual.rid, expected.rid);
            QCOMPARE(actual.torrents, expected.torrents);
            QCOMPARE(actual.categories, expected.categories);
            QCOMPARE(actual.tags, expected.tags);
            QCOMPARE(actual.trackers, expected.trackers);
            QCOMPARE(actual.serverState, expected.serverState);
        }
    }
};

QTEST_GUILESS_MAIN(TestMainData)
#include "testmaindata.moc"
