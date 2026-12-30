/*
 * qBitRelay remote desktop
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

#include <QElapsedTimer>

#include "desktop/connection.h"
#include "transferfeed.h"

class RemoteTransferFeed final : public TransferFeed
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(RemoteTransferFeed)

public:
    using TransferFeed::TransferFeed;

    QStringList categories() const override { return m_categories.keys(); }
    TagSet tags() const override;
    bool supports(TransferAction action) const override;
    void bind(Remote::Connection *connection, const Remote::SyncToken &token);
    Remote::Connection *connection() const { return m_connection; }
    QStringList serverCategories() const { return m_reportedCategories.keys(); }
    const QHash<QString, Remote::CategoryData> &categoryOptions() const { return m_reportedCategories; }
    bool unusedLabel(const QString &name, bool tag) const;
    QList<Remote::Target> review(const QList<TransferTarget> &targets) const;
    QMap<QString, int> rates(Remote::Action action, const QList<TransferTarget> &targets) const;
    bool canSubmit(Remote::Action action) const;
    bool submit(Remote::Command command, const QList<TransferTarget> &targets = {});
    void apply(const Remote::MainDataUpdate &update);
    void requestAddDefaults();

    const Remote::ServerState &statistics() const { return m_statistics; }

signals:
    void addDefaultsReady(const Remote::Inspection &defaults);
    void applied();
    void retired();

private:
    bool execute(TransferAction action, const QList<TransferTarget> &targets, const QString &value) override;
    void categoryRef(const QString &category, int delta);
    void tagRef(const Tag &tag, int delta);
    void changeRefs(const TransferRow &row, int delta);
    void updateTrackers(const QString &url, const QSet<QString> &members, QSet<QString> &changed);
    void applySlice();

    Remote::Connection *m_connection = nullptr;
    Remote::SyncToken m_token;
    Remote::Inspection m_addDefaults;
    QElapsedTimer m_defaultAge;
    QHash<QString, quint64> m_incarnations;
    QHash<QString, Remote::TorrentReview> m_reviews;
    Remote::MainDataUpdate m_pending;
    Remote::ServerState m_statistics;
    QStringList m_changed;
    QHash<QString, QSet<QString>> m_members;
    QHash<QString, QSet<QString>> m_trackers;
    QHash<QString, Remote::CategoryData> m_reportedCategories;
    QSet<QString> m_reportedTags;
    QHash<QString, int> m_categories;
    QHash<QString, int> m_tags;
    QSet<QString> m_unusedCategories;
    QSet<QString> m_unusedTags;
};
