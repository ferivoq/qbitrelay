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

#include "trackersfilterwidget.h"

#include <QCheckBox>
#include <QIcon>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QUrl>

#include "base/bittorrent/session.h"
#include "base/bittorrent/trackerentry.h"
#include "base/bittorrent/trackerentrystatus.h"
#include "base/global.h"
#include "base/net/downloadmanager.h"
#include "base/preferences.h"
#include "base/torrentfilter.h"
#include "base/utils/compare.h"
#include "base/utils/fs.h"
#include "gui/transferlistwidget.h"
#include "gui/uithememanager.h"

namespace
{
    enum TRACKER_FILTER_ROW
    {
        ALL_ROW,
        TRACKERLESS_ROW,
        TRACKERERROR_ROW,
        OTHERERROR_ROW,
        WARNING_ROW,

        NUM_SPECIAL_ROWS
    };

    const QString NULL_HOST = u""_s;

    QString getScheme(const QString &tracker)
    {
        const QString scheme = QUrl(tracker).scheme();
        return !scheme.isEmpty() ? scheme : u"http"_s;
    }

    QSet<QString> extractTrackerHosts(const TransferRow &row)
    {
        if (row.trackers.isEmpty())
            return {NULL_HOST};

        QSet<QString> hosts;
        for (const auto &tracker : row.trackers)
            hosts.insert(getTrackerHost(tracker.url));
        return hosts;
    }

    QString getFaviconHost(const QString &trackerHost)
    {
        if (!QHostAddress(trackerHost).isNull())
            return trackerHost;

        return trackerHost.section(u'.', -2, -1);
    }

    QString getFormatStringForRow(const int row)
    {
        switch (row)
        {
        case ALL_ROW:
            return TrackersFilterWidget::tr("All (%1)", "this is for the tracker filter");
        case TRACKERLESS_ROW:
            return TrackersFilterWidget::tr("Trackerless (%1)");
        case TRACKERERROR_ROW:
            return TrackersFilterWidget::tr("Tracker error (%1)");
        case OTHERERROR_ROW:
            return TrackersFilterWidget::tr("Other error (%1)");
        case WARNING_ROW:
            return TrackersFilterWidget::tr("Warning (%1)");
        default:
            return {};
        }
    }

    QString formatItemText(const int row, const int torrentsCount)
    {
        return getFormatStringForRow(row).arg(torrentsCount);
    }

    QString formatItemText(const QString &host, const int torrentsCount)
    {
        return (host == NULL_HOST)
            ? formatItemText(TRACKERLESS_ROW, torrentsCount)
            : u"%1 (%2)"_s.arg(host, QString::number(torrentsCount));
    }
}

TrackersFilterWidget::TrackersFilterWidget(QWidget *parent, TransferListWidget *transferList, const bool downloadFavicon)
    : BaseFilterWidget(parent, transferList)
    , m_downloadTrackerFavicon {transferList->isLocal() && downloadFavicon}
{
    auto *allTrackersItem = new QListWidgetItem(this);
    allTrackersItem->setData(Qt::DisplayRole, formatItemText(ALL_ROW, 0));
    allTrackersItem->setData(Qt::DecorationRole, UIThemeManager::instance()->getIcon(u"trackers"_s, u"network-server"_s));
    auto *trackerlessItem = new QListWidgetItem(this);
    trackerlessItem->setData(Qt::DisplayRole, formatItemText(TRACKERLESS_ROW, 0));
    trackerlessItem->setData(Qt::DecorationRole, UIThemeManager::instance()->getIcon(u"trackerless"_s, u"network-server"_s));

    m_trackers[NULL_HOST] = {0, trackerlessItem};

    const auto *pref = Preferences::instance();
    const bool useSeparateTrackerStatusFilter = pref->useSeparateTrackerStatusFilter();
    if (useSeparateTrackerStatusFilter == m_handleTrackerStatuses)
        enableTrackerStatusItems(!useSeparateTrackerStatusFilter);
    connect(pref, &Preferences::changed, this, [this, pref]
    {
        const bool useSeparateTrackerStatusFilter = pref->useSeparateTrackerStatusFilter();
        if (useSeparateTrackerStatusFilter == m_handleTrackerStatuses)
        {
            enableTrackerStatusItems(!useSeparateTrackerStatusFilter);
            updateGeometry();
            if (m_handleTrackerStatuses)
                applyFilter(currentRow());
        }
    });

    auto &feed = transferList->feed();
    connect(&feed, &TransferFeed::rowsAdded, this, &TrackersFilterWidget::rowsAdded);
    connect(&feed, &TransferFeed::rowRemoved, this, &TrackersFilterWidget::rowRemoved);
    connect(&feed, &TransferFeed::rowUpdated, this, &TrackersFilterWidget::rowUpdated);
    connect(&feed, &TransferFeed::batchFinished, this, &TrackersFilterWidget::refreshStatusItems);
    rowsAdded(feed.rows());
    refreshStatusItems();

    setCurrentRow(0, QItemSelectionModel::SelectCurrent);
}

TrackersFilterWidget::~TrackersFilterWidget()
{
    for (const Path &iconPath : asConst(m_iconPaths))
        std::ignore = Utils::Fs::removeFile(iconPath);
}

void TrackersFilterWidget::rowUpdated(const TransferRow &before, const TransferRow &after)
{
    if (before.trackers == after.trackers)
        return;

    const auto previous = extractTrackerHosts(before);
    const auto current = extractTrackerHosts(after);
    for (const auto &host : previous)
    {
        if (!current.contains(host))
            decreaseTorrentsCount(host);
    }
    for (const auto &host : current)
    {
        if (!previous.contains(host))
            increaseTorrentsCount(host, 1);
    }
}

void TrackersFilterWidget::increaseTorrentsCount(const QString &trackerHost, const qsizetype torrentsCount)
{
    auto trackersIt = m_trackers.find(trackerHost);
    const bool exists = (trackersIt != m_trackers.end());
    QListWidgetItem *trackerItem = nullptr;

    if (exists)
    {
        trackerItem = trackersIt->item;
    }
    else
    {
        trackerItem = new QListWidgetItem();
        trackerItem->setData(Qt::DecorationRole, UIThemeManager::instance()->getIcon(u"trackers"_s, u"network-server"_s));

        const TrackerData trackerData {0, trackerItem};
        trackersIt = m_trackers.insert(trackerHost, trackerData);

        const QString scheme = getScheme(trackerHost);
        downloadFavicon(trackerHost, u"%1://%2/favicon.ico"_s.arg((scheme.startsWith(u"http") ? scheme : u"http"_s), getFaviconHost(trackerHost)));
    }

    Q_ASSERT(trackerItem);

    trackersIt->torrentsCount += torrentsCount;

    trackerItem->setText(formatItemText(trackerHost, trackersIt->torrentsCount));
    if (exists)
        return;

    Q_ASSERT(count() >= numSpecialRows());
    const Utils::Compare::NaturalLessThan<Qt::CaseSensitive> naturalLessThan {};
    int insPos = count();
    for (int i = numSpecialRows(); i < count(); ++i)
    {
        if (naturalLessThan(trackerHost, item(i)->text()))
        {
            insPos = i;
            break;
        }
    }
    QListWidget::insertItem(insPos, trackerItem);
    updateGeometry();
}

void TrackersFilterWidget::decreaseTorrentsCount(const QString &trackerHost)
{
    const auto iter = m_trackers.find(trackerHost);
    Q_ASSERT(iter != m_trackers.end());
    if (iter == m_trackers.end()) [[unlikely]]
        return;

    TrackerData &trackerData = iter.value();
    Q_ASSERT(trackerData.torrentsCount > 0);
    if (trackerData.torrentsCount <= 0) [[unlikely]]
        return;

    --trackerData.torrentsCount;

    if ((trackerData.torrentsCount == 0) && (trackerHost != NULL_HOST))
    {
        if (currentItem() == trackerData.item)
            setCurrentRow(0, QItemSelectionModel::SelectCurrent);
#ifdef Q_OS_MACOS
        // Use takeItem() to detach the item from the widget before deleting.
        // Directly deleting a QListWidgetItem triggers model's endRemoveRows()
        // during destruction, causing QAccessibleTable::modelChange() to crash
        // on macOS due to stale accessible interface references.
        // https://github.com/qbittorrent/qBittorrent/issues/22657
        delete takeItem(row(trackerData.item));
#else
        delete trackerData.item;
#endif
        m_trackers.erase(iter);
        updateGeometry();
    }
    else
    {
        trackerData.item->setText(formatItemText(trackerHost, trackerData.torrentsCount));
    }
}

void TrackersFilterWidget::refreshStatusItems()
{
    const auto &feed = transferList()->feed();
    item(ALL_ROW)->setText(formatItemText(ALL_ROW, feed.rows().size()));
    if (m_handleTrackerStatuses)
    {
        const auto &counts = feed.counts();
        item(WARNING_ROW)->setText(formatItemText(WARNING_ROW, counts.warnings));
        item(TRACKERERROR_ROW)->setText(formatItemText(TRACKERERROR_ROW, counts.trackerErrors));
        item(OTHERERROR_ROW)->setText(formatItemText(OTHERERROR_ROW, counts.otherErrors));
    }
}

void TrackersFilterWidget::setDownloadTrackerFavicon(const bool value)
{
    if (!transferList()->isLocal() || (value == m_downloadTrackerFavicon)) return;
    m_downloadTrackerFavicon = value;

    if (m_downloadTrackerFavicon)
    {
        for (auto i = m_trackers.cbegin(); i != m_trackers.cend(); ++i)
        {
            const QString &tracker = i.key();
            if (!tracker.isEmpty())
            {
                const QString scheme = getScheme(tracker);
                downloadFavicon(tracker, u"%1://%2/favicon.ico"_s
                        .arg((scheme.startsWith(u"http") ? scheme : u"http"_s), getFaviconHost(tracker)));
             }
        }
    }
}

void TrackersFilterWidget::downloadFavicon(const QString &trackerHost, const QString &faviconURL)
{
    if (!m_downloadTrackerFavicon)
        return;

    QSet<QString> &downloadingFaviconNode = m_downloadingFavicons[faviconURL];
    if (downloadingFaviconNode.isEmpty())
    {
        Net::DownloadManager::instance()->download(
                Net::DownloadRequest(faviconURL).saveToFile(true), Preferences::instance()->useProxyForGeneralPurposes()
                , this, &TrackersFilterWidget::handleFavicoDownloadFinished);
    }

    downloadingFaviconNode.insert(trackerHost);
}

void TrackersFilterWidget::removeTracker(const QString &trackerHost)
{
    if (!transferList()->isLocal())
        return;

    for (BitTorrent::Torrent *torrent : asConst(BitTorrent::Session::instance()->torrents()))
    {
        QStringList trackersToRemove;
        for (const BitTorrent::TrackerEntryStatus &trackerEntryStatus : asConst(torrent->trackers()))
        {
            if (getTrackerHost(trackerEntryStatus.url) == trackerHost)
                trackersToRemove.append(trackerEntryStatus.url);
        }

        torrent->removeTrackers({trackersToRemove});
    }

    updateGeometry();
}

void TrackersFilterWidget::enableTrackerStatusItems(const bool value)
{
    m_handleTrackerStatuses = value;
    if (m_handleTrackerStatuses)
    {
        auto *trackerErrorItem = new QListWidgetItem;
        trackerErrorItem->setData(Qt::DisplayRole, formatItemText(TRACKERERROR_ROW, 0));
        trackerErrorItem->setData(Qt::DecorationRole, UIThemeManager::instance()->getIcon(u"tracker-error"_s, u"dialog-error"_s));
        insertItem(TRACKERERROR_ROW, trackerErrorItem);

        auto *otherErrorItem = new QListWidgetItem;
        otherErrorItem->setData(Qt::DisplayRole, formatItemText(OTHERERROR_ROW, 0));
        otherErrorItem->setData(Qt::DecorationRole, UIThemeManager::instance()->getIcon(u"tracker-error"_s, u"dialog-error"_s));
        insertItem(OTHERERROR_ROW, otherErrorItem);

        auto *warningItem = new QListWidgetItem;
        warningItem->setData(Qt::DisplayRole, formatItemText(WARNING_ROW, 0));
        warningItem->setData(Qt::DecorationRole, UIThemeManager::instance()->getIcon(u"tracker-warning"_s, u"dialog-warning"_s));
        insertItem(WARNING_ROW, warningItem);

        refreshStatusItems();
    }
    else
    {
        if (const int row = currentRow();
                (row == WARNING_ROW) || (row == TRACKERERROR_ROW) || (row == OTHERERROR_ROW))
        {
            setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
        }

        // Need to be removed in reversed order
        delete takeItem(WARNING_ROW);
        delete takeItem(OTHERERROR_ROW);
        delete takeItem(TRACKERERROR_ROW);
    }
}

qsizetype TrackersFilterWidget::numSpecialRows() const
{
    if (m_handleTrackerStatuses)
        return NUM_SPECIAL_ROWS;

    return NUM_SPECIAL_ROWS - 3;
}

void TrackersFilterWidget::handleFavicoDownloadFinished(const Net::DownloadResult &result)
{
    const QSet<QString> trackerHosts = m_downloadingFavicons.take(result.url);
    Q_ASSERT(!trackerHosts.isEmpty());
    if (trackerHosts.isEmpty()) [[unlikely]]
        return;

    QIcon icon;
    bool failed = false;
    if (result.status != Net::DownloadStatus::Success)
    {
        failed = true;
    }
    else
    {
        icon = QIcon(result.filePath.data());
        //Detect a non-decodable icon
        QList<QSize> sizes = icon.availableSizes();
        const bool invalid = (sizes.isEmpty() || icon.pixmap(sizes.first()).isNull());
        if (invalid)
        {
            std::ignore = Utils::Fs::removeFile(result.filePath);
            failed = true;
        }
    }

    if (failed)
    {
        if (result.url.endsWith(u".ico", Qt::CaseInsensitive))
        {
            const QString faviconURL = QStringView(result.url).chopped(4) + u".png";
            for (const auto &trackerHost : trackerHosts)
            {
                if (m_trackers.contains(trackerHost))
                    downloadFavicon(trackerHost, faviconURL);
            }
        }

        return;
    }

    bool matchedTrackerFound = false;
    for (const auto &trackerHost : trackerHosts)
    {
        if (!m_trackers.contains(trackerHost))
            continue;

        matchedTrackerFound = true;

        QListWidgetItem *trackerItem = item(rowFromTracker(trackerHost));
        Q_ASSERT(trackerItem);
        if (!trackerItem) [[unlikely]]
            continue;

        trackerItem->setData(Qt::DecorationRole, icon);
    }

    if (matchedTrackerFound)
        m_iconPaths.append(result.filePath);
    else
        std::ignore = Utils::Fs::removeFile(result.filePath);
}

void TrackersFilterWidget::showMenu()
{
    QMenu *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    if (transferList()->isLocal() && (currentRow() >= numSpecialRows()))
    {
        menu->addAction(UIThemeManager::instance()->getIcon(u"edit-clear"_s, u"list-remove"_s), tr("Remove tracker")
            , this, &TrackersFilterWidget::onRemoveTrackerTriggered);
        menu->addSeparator();
    }

    menu->addAction(UIThemeManager::instance()->getIcon(u"torrent-start"_s, u"media-playback-start"_s), tr("Start torrents")
        , transferList(), &TransferListWidget::startVisibleTorrents);
    menu->addAction(UIThemeManager::instance()->getIcon(u"torrent-start-forced"_s, u"media-playback-start"_s), tr("Force start torrents")
        , transferList(), &TransferListWidget::forceStartVisibleTorrents);
    menu->addAction(UIThemeManager::instance()->getIcon(u"torrent-stop"_s, u"media-playback-pause"_s), tr("Stop torrents")
        , transferList(), &TransferListWidget::stopVisibleTorrents);
    menu->addAction(UIThemeManager::instance()->getIcon(u"list-remove"_s), tr("Remove torrents")
        , transferList(), &TransferListWidget::deleteVisibleTorrents);

    menu->popup(QCursor::pos());
}

void TrackersFilterWidget::applyFilter(const int row)
{
    if (m_handleTrackerStatuses)
    {
        switch (row)
        {
        case ALL_ROW:
            transferList()->applyTrackerFilter(std::nullopt);
            transferList()->applyAnnounceStatusFilter(std::nullopt);
            break;

        case TRACKERLESS_ROW:
            transferList()->applyTrackerFilter(NULL_HOST);
            transferList()->applyAnnounceStatusFilter(std::nullopt);
            break;

        case OTHERERROR_ROW:
            transferList()->applyAnnounceStatusFilter(BitTorrent::TorrentAnnounceStatusFlag::HasOtherError);
            transferList()->applyTrackerFilter(std::nullopt);
            break;

        case TRACKERERROR_ROW:
            transferList()->applyAnnounceStatusFilter(BitTorrent::TorrentAnnounceStatusFlag::HasTrackerError);
            transferList()->applyTrackerFilter(std::nullopt);
            break;

        case WARNING_ROW:
            transferList()->applyAnnounceStatusFilter(BitTorrent::TorrentAnnounceStatusFlag::HasWarning);
            transferList()->applyTrackerFilter(std::nullopt);
            break;

        default:
            transferList()->applyTrackerFilter(trackerFromRow(row));
            transferList()->applyAnnounceStatusFilter(std::nullopt);
            break;
        }
    }
    else
    {
        switch (row)
        {
        case ALL_ROW:
            transferList()->applyTrackerFilter(std::nullopt);
            break;

        case TRACKERLESS_ROW:
            transferList()->applyTrackerFilter(NULL_HOST);
            break;

        default:
            transferList()->applyTrackerFilter(trackerFromRow(row));
            break;
        }
    }
}

void TrackersFilterWidget::rowsAdded(const QList<TransferRow> &rows)
{
    QHash<QString, qsizetype> counts;
    for (const auto &row : rows)
    {
        for (const auto &host : asConst(extractTrackerHosts(row)))
            ++counts[host];
    }
    for (const auto &[host, count] : asConst(counts).asKeyValueRange())
        increaseTorrentsCount(host, count);
}

void TrackersFilterWidget::rowRemoved(const TransferRow &row)
{
    for (const auto &host : asConst(extractTrackerHosts(row)))
        decreaseTorrentsCount(host);
}

void TrackersFilterWidget::onRemoveTrackerTriggered()
{
    if (!transferList()->isLocal())
        return;

    const int row = currentRow();
    if (row < numSpecialRows())
        return;

    const QString &tracker = trackerFromRow(row);
    if (!Preferences::instance()->confirmRemoveTrackerFromAllTorrents())
    {
        removeTracker(tracker);
        return;
    }

    auto *confirmBox = new QMessageBox(QMessageBox::Question, tr("Removal confirmation")
        , tr("Are you sure you want to remove tracker \"%1\" from all torrents?").arg(tracker)
        , (QMessageBox::Yes | QMessageBox::No), this);
    confirmBox->setCheckBox(new QCheckBox(tr("Don't ask me again.")));
    confirmBox->setAttribute(Qt::WA_DeleteOnClose);
    connect(confirmBox, &QDialog::accepted, this, [this, confirmBox, tracker]
    {
        removeTracker(tracker);

        if (confirmBox->checkBox()->isChecked())
            Preferences::instance()->setConfirmRemoveTrackerFromAllTorrents(false);
    });
    confirmBox->open();
}

QString TrackersFilterWidget::trackerFromRow(int row) const
{
    Q_ASSERT(row > 1);
    const QString tracker = item(row)->text();
    QStringList parts = tracker.split(u' ');
    Q_ASSERT(parts.size() >= 2);
    parts.removeLast(); // Remove trailing number
    return parts.join(u' ');
}

int TrackersFilterWidget::rowFromTracker(const QString &tracker) const
{
    Q_ASSERT(!tracker.isEmpty());
    for (int i = numSpecialRows(); i < count(); ++i)
    {
        if (tracker == trackerFromRow(i))
            return i;
    }
    return -1;
}
