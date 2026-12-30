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

#include <QPointer>
#include <QSet>
#include <QWidget>

#include "desktop/connection.h"
#include "remotecontrols.h"

class QLabel;
class QTreeWidget;

// One review, one server, one outstanding command. No queued writes survive the dialog.
class RemoteBatch final : public QWidget
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(RemoteBatch)

public:
    static constexpr int MAX_INPUTS = Remote::Command::MAX_TARGETS;

    RemoteBatch(RemoteTransferFeed &feed, const QList<RemoteControls::AddPreview> &inputs, QWidget *parent);

    bool ready() const;
    bool started() const;
    bool start(const Remote::Command &options);
    void cancel();

signals:
    void changed();
    void finished();

private:
    struct Entry
    {
        RemoteControls::AddPreview input;
        QByteArray fingerprint;
        bool selected = false;
    };

    void inspectNext();
    void markEntry(const QStringList &ids);
    void updateSelection();
    bool submitNext();
    void commandChanged(const Remote::CommandResult &result);
    void stop(const QString &reason);

    QPointer<RemoteTransferFeed> m_feed;
    QPointer<Remote::Connection> m_connection;
    const Remote::ConnectionStatus m_target;
    QTreeWidget *const m_list;
    QLabel *const m_summary;
    QWidget *const m_toolbar;
    QList<Entry> m_entries;
    QSet<QString> m_seen;
    int m_inspected = 0;
    int m_selected = 0;
    int m_current = -1;
    int m_confirmed = 0;
    int m_processed = 0;
    bool m_submitting = false;
    bool m_closed = false;
    QUuid m_commandId;
    Remote::Command m_options {Remote::Action::UploadTorrent};
};
