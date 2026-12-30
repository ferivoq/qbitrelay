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

#include <QCoreApplication>

#include "desktop/commands.h"
#include "transferfeed.h"

class QDialog;
class QFormLayout;
class QLineEdit;
class QMenu;
class QMimeData;

class RemoteTransferFeed;
class SessionPanel;
class TransferListWidget;
class QWidget;

class RemoteControls
{
    Q_DECLARE_TR_FUNCTIONS(RemoteControls)

public:
    struct AddPreview
    {
        QString source;
        QString torrentId;
        QString name;
    };

    static QString actionName(Remote::Action action);
    static QString describe(const Remote::CommandResult &result);
    static void menu(TransferListWidget &list, RemoteTransferFeed &feed);
    static void add(QWidget *parent, RemoteTransferFeed &feed, const QString &server, bool upload);
    static QDialog *chooseBatch(SessionPanel *panel, const QStringList &sources);
    static bool reviewInput(QWidget *parent, RemoteTransferFeed &feed, const QMimeData &data, bool open);
    static QDialog *addForm(QWidget *parent, RemoteTransferFeed &feed, const QString &server, bool upload,
            const AddPreview &preview, bool embedded, const QList<AddPreview> &inputs = {});
    static void review(TransferListWidget &list, RemoteTransferFeed &feed, const QList<TransferTarget> &targets, Remote::Action action);
    static void labelMenu(QWidget *parent, RemoteTransferFeed &feed, bool tag, const QString &name);
    static void preferences(QWidget *parent, RemoteTransferFeed &feed);
    static void changeSession(QWidget *parent, RemoteTransferFeed &feed, const QString &server, bool pause);

private:
    static void readActions(QMenu *menu, TransferListWidget &list, RemoteTransferFeed &feed, const QList<TransferTarget> &targets);
    static void transferOptions(QMenu *menu, TransferListWidget &list, RemoteTransferFeed &feed, const QList<TransferTarget> &targets);
    static void editLabel(QWidget *parent, RemoteTransferFeed &feed, Remote::Action action, const QString &name);
    static QString rateSummary(const QMap<QString, int> &rates);
    static void rateLimit(TransferListWidget &list, RemoteTransferFeed &feed, const QList<TransferTarget> &targets, Remote::Action action);
    static QLineEdit *serverPath(QDialog *dialog, QFormLayout *form, RemoteTransferFeed &feed, bool showLabel = true);
};
