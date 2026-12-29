/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2023-2025  Vladimir Golovnev <glassez@yandex.ru>
 * Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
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

#include <QtContainerFwd>
#include <QHash>

#include "base/path.h"
#include "basefilterwidget.h"

class TransferListWidget;

struct TransferRow;

namespace Net
{
    struct DownloadResult;
}

class TrackersFilterWidget final : public BaseFilterWidget
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TrackersFilterWidget)

public:
    TrackersFilterWidget(QWidget *parent, TransferListWidget *transferList, bool downloadFavicon);
    ~TrackersFilterWidget() override;

    void setDownloadTrackerFavicon(bool value);

private slots:
    void handleFavicoDownloadFinished(const Net::DownloadResult &result);

private:
    void showMenu() override;
    void applyFilter(int row) override;

    void rowsAdded(const QList<TransferRow> &rows);
    void rowRemoved(const TransferRow &row);
    void rowUpdated(const TransferRow &before, const TransferRow &after);

    void onRemoveTrackerTriggered();

    void increaseTorrentsCount(const QString &trackerHost, qsizetype torrentsCount);
    void decreaseTorrentsCount(const QString &trackerHost);
    void refreshStatusItems();
    QString trackerFromRow(int row) const;
    int rowFromTracker(const QString &tracker) const;
    void downloadFavicon(const QString &trackerHost, const QString &faviconURL);
    void removeTracker(const QString &trackerHost);

    void enableTrackerStatusItems(bool value);

    qsizetype numSpecialRows() const;

    struct TrackerData
    {
        qsizetype torrentsCount = 0;
        QListWidgetItem *item = nullptr;
    };

    QHash<QString, TrackerData> m_trackers;   // <tracker host, tracker data>
    PathList m_iconPaths;
    bool m_downloadTrackerFavicon = false;
    bool m_handleTrackerStatuses = false;
    QHash<QString, QSet<QString>> m_downloadingFavicons;   // <favicon URL, tracker hosts>
};
