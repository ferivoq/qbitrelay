/*
 * qBitRelay remote commands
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

#include <QFlags>
#include <QUrl>
#include <QUuid>
#include <QVersionNumber>

#include "management.h"
#include "uploadmetadata.h"

namespace Remote
{
    enum class Feature
    {
        Sessions = 1, Details = 2, Controls = 4, Adds = 8, Management = 16, Preferences = 32, Browsing = 64
    };
    Q_DECLARE_FLAGS(Features, Feature)
    Q_DECLARE_OPERATORS_FOR_FLAGS(Features)

    Features enabledFeatures(QStringView disabled);
    bool isEnabled(Feature feature);

    enum class Action
    {
        Start, Stop, QueueUp, QueueDown, QueueTop, QueueBottom, Recheck, Reannounce,
        DownloadLimit, UploadLimit, AddTag, RemoveTag, FilePriority, AddMagnet, UploadTorrent,
        PauseSession, ResumeSession, Remove, DeleteFiles, Move, SetCategory, SetAutomatic, SetPreferences,
        AddTracker, EditTracker, RemoveTracker, Rename, CreateCategory, EditCategory, DeleteCategory, CreateTag, DeleteTag,
        ForceStart, Sequential, FirstLast, RenameFile, RenameFolder
    };

    struct Target
    {
        QString id;
        quint64 incarnation = 0;
        std::optional<TorrentReview> review {};
        friend bool operator==(const Target &, const Target &) = default;
    };

    struct AddOptions
    {
        QString name;
        QString category;
        QStringList tags;
        QString layout;
        bool automatic = false;
        bool sequential = false;
        bool firstLast = false;
        std::optional<bool> top {};
        QString previewId {};
        QByteArray fingerprint {};
        QList<int> priorities {};
    };

    struct Command
    {
        static constexpr int MAX_TARGETS = 100;

        Action action;
        QList<Target> targets {};
        int value = 0;
        QString text {}; // One name, tag, tracker URL, magnet or explicitly selected local input file.
        QList<int> files {};
        QString serverPath {};
        bool stopped = true;
        bool reviewed = false;
        bool confirmedDeletion = false;
        LimitChanges limits {};
        AddOptions add {};
        QByteArray trackerRevision {};
        QMap<QString, int> previousRates {};
        std::optional<CategoryData> categoryBefore {};
        QList<UploadFile> fileLayout {}; // Indexed relative paths and sizes at review time.
    };

    enum class Outcome
    {
        Sending, Invalid, Duplicate, Rejected, Accepted, Pending, Confirmed, FilesVerified, FilesUnverified, Partial, Unknown, Conflict, Unavailable
    };

    struct CommandResult
    {
        QUuid id;
        Action action;
        Outcome outcome;
        int total = 0;
        QStringList unconfirmed {};
    };

    struct Submission
    {
        QString resource;
        QByteArray contentType = "application/x-www-form-urlencoded";
        QByteArray body;
        QString addedId;
        QString preflight;
        QString usageCheck;
        QHash<QString, qint64> positions;
        UploadMetadata metadata;
        QByteArray cachedAdd;
        QSet<QUrl> expectedTrackers;
        QList<UploadFile> expectedFiles;
    };

    Outcome checkAddTarget(const AddOptions &options, const QStringList &ids, const MainDataSnapshot &snapshot);
    bool isLabelAction(Action action);
    bool validName(const QString &name);
    bool validLabel(const QString &name, bool tag);
    Outcome prepareLabel(const Command &command, const MainDataSnapshot &snapshot, Submission &request);
    bool matchesLabel(const Command &command, const QByteArray &body);
    bool labelConfirmed(const Command &command, const MainDataSnapshot &snapshot);
    bool needsReview(Action action);
    bool isTransferOption(Action action);
    std::optional<bool> transferOption(Action action, const TorrentReview &review);
    bool isContentRename(Action action);
    bool validContentName(const QString &name);
    bool isTrackerAction(Action action);
    bool isRateAction(Action action);
    bool matchesReview(const Command &command, const QByteArray &body);
    bool supportsControls(const QVersionNumber &api);
    bool supportsCommand(Action action, const QVersionNumber &api, const ServerState &state);
    Outcome prepare(const Command &command, const MainDataSnapshot &snapshot, const QSet<int> &fileIds, Submission &request);
    Outcome interpretReply(int status, const QByteArray &body, const QString &addedId, const QVersionNumber &api);
    QStringList unconfirmedTargets(const Command &command, const Submission &request, const MainDataSnapshot &snapshot);
}

Q_DECLARE_METATYPE(Remote::CommandResult)
