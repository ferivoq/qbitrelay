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

#include <QWidget>

#include "transferfeed.h"

class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QTabBar;
class QTableView;
class QTreeView;
class RemoteFileTree;
class RemoteGeneral;
class TransferListWidget;
class RemoteDetailsModel;

namespace Remote
{
    class Connection;
    enum class Action;
}

class RemoteDetails final : public QWidget
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(RemoteDetails)

public:
    RemoteDetails(Remote::Connection &connection, TransferListWidget &list, QWidget *parent);
    void setOnline(bool online);
    void showFiles();
    bool focusFileFilter();

private:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void select();
    void populateTrackers(QMenu *menu);
    void editTracker(Remote::Action action, int row);
    void renameContent();
    void clear(const QString &message);

    Remote::Connection &m_connection;
    TransferListWidget &m_list;
    QTabBar *m_tabs;
    QPushButton *m_trackers;
    QTableView *m_table;
    RemoteDetailsModel *m_model;
    QLineEdit *m_fileFilter;
    QTreeView *m_files;
    RemoteFileTree *m_tree;
    QLabel *m_message;
    RemoteGeneral *m_general;
    TransferTarget m_target;
    int m_tab = -1;
    bool m_online = false;
};
