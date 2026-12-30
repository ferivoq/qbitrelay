/*
 * qBitRelay remote connections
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

#include "connection.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include <QDateTime>
#include <QIODevice>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSslConfiguration>
#include <QThread>
#include <QTimer>

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr int MAX_BODY = 4096;
    constexpr int MAX_FILE_LIST = 8 * 1024 * 1024;
    constexpr int MAX_BACKOFF_MS = 60000;

    // A non-rewindable upload prevents transparent retries on a dropped persistent connection.
    class SingleUseBody final : public QIODevice
    {
    public:
        explicit SingleUseBody(QByteArray bytes)
            : m_bytes {std::move(bytes)}
        {
            open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        }

        bool isSequential() const override { return true; }
        bool reset() override { return false; }
        qint64 bytesAvailable() const override { return m_bytes.size() - m_offset; }

    private:
        qint64 readData(char *data, const qint64 maxSize) override
        {
            const qint64 size = std::min(maxSize, bytesAvailable());
            if (!size)
                return -1;
            std::memcpy(data, m_bytes.constData() + m_offset, size);
            m_offset += size;
            return size;
        }

        qint64 writeData(const char *, qint64) override { return -1; }

        QByteArray m_bytes;
        qint64 m_offset = 0;
    };

    enum class Request
    {
        Login,
        ApiVersion,
        AppVersion,
        MainData,
        Logout
    };

    QString path(const Request request)
    {
        switch (request)
        {
        case Request::Login: return u"api/v2/auth/login"_s;
        case Request::ApiVersion: return u"api/v2/app/webapiVersion"_s;
        case Request::AppVersion: return u"api/v2/app/version"_s;
        case Request::MainData: return u"api/v2/sync/maindata"_s;
        case Request::Logout: return u"api/v2/auth/logout"_s;
        }
        Q_UNREACHABLE();
    }

    qint64 retryDelay(const QByteArray &header)
    {
        bool ok = false;
        const auto seconds = header.toLongLong(&ok);
        if (ok && (seconds >= 0))
            return std::min<qint64>(seconds, 86400) * 1000;

        const auto date = QDateTime::fromString(QString::fromLatin1(header), Qt::RFC2822Date);
        return date.isValid() ? std::max<qint64>(0, QDateTime::currentDateTimeUtc().msecsTo(date)) : 0;
    }

    Failure secretFailure(const SecretStatus status)
    {
        switch (status)
        {
        case SecretStatus::Locked: return Failure::VaultLocked;
        case SecretStatus::Denied: return Failure::VaultDenied;
        default: return Failure::MissingPassword;
        }
    }
}

namespace Remote
{
    class ConnectionWorker final : public QObject
    {
        Q_OBJECT

    public:
        explicit ConnectionWorker(ConnectionOptions options)
            : m_options {options}
            , m_retry {new QTimer(this)}
            , m_poll {new QTimer(this)}
        {
            m_options.timeoutMs = std::clamp(options.timeoutMs, 1, 120000);
            m_options.initialBackoffMs = std::clamp(options.initialBackoffMs, 1, MAX_BACKOFF_MS);
            m_options.maxRetries = std::clamp(options.maxRetries, 0, 8);
            m_options.maxSnapshotAgeMs = std::clamp(options.maxSnapshotAgeMs, 500, 300000);
            m_retry->setSingleShot(true);
            m_retry->setTimerType(Qt::PreciseTimer);
            connect(m_retry, &QTimer::timeout, this, &ConnectionWorker::beginAttempt);
            m_poll->setSingleShot(true);
            connect(m_poll, &QTimer::timeout, this, &ConnectionWorker::poll);
        }

        void open(const quint64 generation, const ServerProfile &profile, const QString &password)
        {
            reset();
            m_generation = generation;
            m_profile = profile;
            m_password = password;
            m_retries = 0;
            m_attempt = 0;
            m_reauthenticated = false;
            beginAttempt();
        }

        void refresh()
        {
            if (m_poll->isActive())
            {
                m_poll->stop();
                poll();
            }
            else if (!m_sync && m_negotiated && !m_reply)
                request(Request::ApiVersion);
        }

        void startSync()
        {
            if (m_sync || !m_negotiated || !m_info.canReadMainData)
                return;
            m_sync = true;
            publish(State::Synchronizing);
            poll();
        }

        void setBackground(const bool background)
        {
            if (m_background == background)
                return;
            m_background = background;
            if (!m_poll->isActive())
                return; // A read or a GUI acknowledgement is still outstanding.
            if (background)
                schedulePoll();
            else
                refresh();
        }

        void acknowledge(const SyncToken &token, const bool applied)
        {
            if (!m_sync || !m_data.pending() || (token != currentToken()))
                return;
            if (!applied || expired(m_snapshotTime))
                return recover();

            const bool first = !m_data.snapshot().rid || m_recovering;
            if (m_data.pending()->full || m_data.pending()->removedTorrents.contains(m_detailId))
                cancelDetail();
            m_data.commit();
            m_committed = token;
            reconcile();
            m_recovering = false;
            m_retries = 0;
            m_reauthenticated = false;
            if (first)
                publish(State::Ready);
            schedulePoll();
            readDetail();
        }

        void selectDetail(const SyncToken &token, const quint64 selection, const QString &id, const Detail tab)
        {
            cancelDetail();
            if ((token.generation != m_generation) || (token.attempt != m_attempt) || !m_sync)
                return;
            m_selection = selection;
            m_detailId = id;
            m_tab = tab;
            readDetail();
        }

        void submit(const SyncToken &token, const Command &command, const QUuid &id, const quint64 selection,
                const std::shared_ptr<std::atomic_bool> &permission, const std::shared_ptr<std::atomic_bool> &review)
        {
            CommandResult result {id, command.action, Outcome::Invalid,
                    std::max(1, static_cast<int>(command.targets.size()))};
            const auto &snapshot = m_data.snapshot();
            if (!*permission || m_operation || !m_sync || m_recovering || !m_negotiated || m_data.pending() || expired(m_snapshotTime)
                    || (!command.add.priorities.isEmpty() && !supportsFileSelection(m_info.apiVersion))
                    || (token != m_committed) || !supportsCommand(command.action, m_info.apiVersion, snapshot.serverState))
            {
                emit commandFinished(result);
                return;
            }

            if (isContentRename(command.action) && ((selection != m_selection) || (m_tab != Detail::Files)
                    || (command.targets.size() != 1) || (command.targets.first().id != m_detailId)
                    || (command.fileLayout != m_detailReader.files())))
            {
                emit commandFinished(result);
                return;
            }
            if (isTrackerAction(command.action) && ((selection != m_selection) || (m_tab != Detail::Trackers)
                    || (command.targets.size() != 1) || (command.targets.first().id != m_detailId)
                    || (command.trackerRevision != m_detailReader.trackers().revision)))
            {
                emit commandFinished(result);
                return;
            }
            if (command.action == Action::SetPreferences)
                result.total = static_cast<int>(command.limits.changes.size());
            QSet<int> files;
            if ((command.action == Action::FilePriority) && (selection == m_selection) && (m_tab == Detail::Files)
                    && (command.targets.size() == 1) && (command.targets.first().id == m_detailId))
                files = m_fileIds;

            Submission submission;
            result.outcome = prepare(command, snapshot, files, submission);
            if (!*permission)
                result.outcome = Outcome::Invalid;
            if (result.outcome != Outcome::Sending)
            {
                emit commandFinished(result);
                return;
            }

            m_operation.emplace(Operation {command, std::move(submission), result, nullptr, token, permission});
            if (!m_operation->submission.cachedAdd.isEmpty())
                m_operation->checking = true;
            const auto &check = m_operation->submission.preflight;
            if (check.isEmpty())
            {
                postCommand();
                return;
            }

            m_operation->checking = true;
            const auto allowed = [this, token, permission, review, selection]
            {
                const auto &command = m_operation->command;
                return *permission && (!review || *review) && (token == m_committed) && !m_data.pending()
                        && m_sync && !m_recovering && m_negotiated
                        && supportsCommand(command.action, m_info.apiVersion, m_data.snapshot().serverState)
                        && (!isContentRename(command.action) || ((selection == m_selection) && (m_tab == Detail::Files)
                            && (command.targets.first().id == m_detailId) && (command.fileLayout == m_detailReader.files())));
            };
            const auto checkBaseline = [this, allowed, selection](const QByteArray &body)
            {
                m_operation->reply = nullptr;
                const auto &command = m_operation->command;
                if (body.isEmpty())
                    return finishCommand(Outcome::Unavailable);
                if (isTrackerAction(command.action))
                {
                    if ((selection != m_selection) || (command.trackerRevision != m_detailReader.trackers().revision))
                        return finishCommand(Outcome::Invalid);
                    const auto trackers = TrackerList::parse(QJsonDocument::fromJson(body).array());
                    if (!trackers.prepare(command, m_info.apiVersion, m_operation->submission))
                        return finishCommand(Outcome::Conflict);
                }
                else if (!matchesReview(command, body))
                    return finishCommand(Outcome::Conflict);

                // Recheck the grant and the committed view after the asynchronous preflight.
                if (!allowed())
                    return finishCommand(Outcome::Invalid);
                if (isContentRename(command.action))
                {
                    // A matching transfer record alone cannot detect another client's content rename.
                    const QString resource = u"torrents/files?hash="_s + command.targets.first().id;
                    m_operation->reply = readJson(resource, [this, allowed](const QByteArray &files)
                    {
                        m_operation->reply = nullptr;
                        DetailReader reader;
                        if (!reader.parse(Detail::Files, files).available)
                            return finishCommand(Outcome::Unavailable);
                        if (reader.files() != m_operation->command.fileLayout)
                            return finishCommand(Outcome::Conflict);
                        if (!allowed())
                            return finishCommand(Outcome::Invalid);
                        m_operation->checking = false;
                        postCommand();
                    }, MAX_FILE_LIST);
                    return;
                }
                m_operation->checking = false;
                postCommand();
            };
            const auto &usage = m_operation->submission.usageCheck;
            if (usage.isEmpty())
                m_operation->reply = readJson(check, checkBaseline);
            else
            {
                m_operation->reply = readJson(usage, [this, check, checkBaseline](const QByteArray &body)
                {
                    m_operation->reply = nullptr;
                    const auto rows = QJsonDocument::fromJson(body);
                    if (!rows.isArray())
                        return finishCommand(Outcome::Unavailable);
                    if (!rows.array().isEmpty())
                        return finishCommand(Outcome::Conflict);
                    m_operation->reply = readJson(check, checkBaseline);
                });
            }
        }

        void cancelInspection()
        {
            if (auto *reply = std::exchange(m_inspection, nullptr))
            {
                reply->disconnect(this);
                reply->abort();
                reply->deleteLater();
            }
        }

        void inspect(const SyncToken &token, const QUuid &id, const Query query, const ServerPath &path,
                const std::shared_ptr<std::atomic_bool> &permission)
        {
            cancelInspection();
            if (!*permission || !m_sync || !m_negotiated || m_recovering || !supportsControls(m_info.apiVersion)
                    || !isEnabled((query == Query::Limits) ? Feature::Preferences : Feature::Browsing)
                    || (token.profileId != m_profile.id) || (token.generation != m_generation) || (token.attempt != m_attempt)
                    || ((query == Query::Directories) && !path.valid()))
            {
                emit inspected(id, {});
                return;
            }

            const auto resource = (query == Query::Limits) ? u"app/preferences"_s
                    : u"app/getDirectoryContent?mode=dirs&dirPath=" + QString::fromLatin1(QUrl::toPercentEncoding(path.text));
            m_inspection = readJson(resource, [this, id, query, path](const QByteArray &body)
            {
                m_inspection = nullptr;
                emit inspected(id, inspectResponse(query, body, path));
            });
        }

        void close(const bool shutdown = false)
        {
            finishCommand(Outcome::Unknown);
            cancelInspection();
            cancelDetail();
            m_shutdown = shutdown;
            m_sync = false;
            m_poll->stop();
            m_retry->stop();
            m_password.clear();
            if (m_reply && (m_request == Request::Logout))
                return;
            if (m_loggedIn && !m_reply)
            {
                request(Request::Logout);
                return;
            }

            reset();
        }

    signals:
        void inspected(const QUuid &id, const Remote::Inspection &result);
        void commandFinished(const Remote::CommandResult &result);
        void detailReceived(const Remote::SyncToken &token, quint64 selection, const Remote::DetailRows &result);
        void changed(const Remote::ConnectionStatus &status);
        void mainDataReceived(const Remote::SyncToken &token, const Remote::MainDataUpdate &update);

    private:
        struct Operation
        {
            Command command;
            Submission submission;
            CommandResult result;
            QNetworkReply *reply;
            SyncToken token;
            std::shared_ptr<std::atomic_bool> permission;
            quint64 afterSequence = 0;
            bool checking = false;
        };

        // One cancellable dialog read and one command read can coexist with the main poll.
        // Bound the decoded body even when the server omits Content-Length.
        template <typename Callback>
        QNetworkReply *readJson(const QString &resource, Callback callback, const int limit = 2 * 1024 * 1024)
        {
            auto request = makeRequest(m_profile.endpoint.resolved(QUrl(u"api/v2/" + resource)), true);
            request.setTransferTimeout(m_options.timeoutMs);
            auto *reply = m_manager->get(request);
            reply->setReadBufferSize(limit + 1);
            connect(reply, &QNetworkReply::readyRead, this, [reply, limit]
            {
                if (reply->bytesAvailable() > limit)
                    reply->abort();
            });
            QTimer::singleShot(m_options.timeoutMs, reply, &QNetworkReply::abort);
            connect(reply, &QNetworkReply::finished, this, [reply, callback, limit]
            {
                reply->deleteLater();
                if ((reply->error() != QNetworkReply::NoError) || (reply->bytesAvailable() > limit)
                        || (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
                        || reply->rawHeader("Content-Type").toLower().contains("html"))
                    callback({});
                else
                    callback(reply->readAll());
            });
            return reply;
        }

        QNetworkReply *postOnce(QNetworkRequest request, QByteArray body)
        {
            request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
            request.setAttribute(QNetworkRequest::DoNotBufferUploadDataAttribute, true);
            request.setHeader(QNetworkRequest::ContentLengthHeader, body.size());
            auto *upload = new SingleUseBody(std::move(body));
            auto *reply = m_manager->post(request, upload);
            upload->setParent(reply);
            return reply;
        }

        void postCommand()
        {
            // The desktop may have slept during a review, metadata parse or preflight.
            if (expired(m_snapshotTime) || !*m_operation->permission)
                return finishCommand(Outcome::Invalid);
            auto &submission = m_operation->submission;
            auto request = makeRequest(m_profile.endpoint.resolved(QUrl(u"api/v2/" + submission.resource)), false);
            request.setTransferTimeout(m_options.timeoutMs);
            request.setHeader(QNetworkRequest::ContentTypeHeader, submission.contentType);
            auto *reply = postOnce(std::move(request), std::move(submission.body));
            m_operation->reply = reply;
            const int limit = submission.cachedAdd.isEmpty() ? MAX_BODY : MAX_FILE_LIST;
            reply->setReadBufferSize(limit + 1);
            connect(reply, &QNetworkReply::readyRead, this, [this, reply, limit]
            {
                if (reply->bytesAvailable() > limit)
                    finishCommand(Outcome::Unknown);
            });
            connect(reply, &QNetworkReply::finished, this, &ConnectionWorker::commandReply);
            QTimer::singleShot(m_options.timeoutMs, reply, [this, reply]
            {
                if (m_operation && (m_operation->reply == reply))
                    finishCommand(Outcome::Unknown);
            });
        }

        void finishCommand(const Outcome outcome)
        {
            if (!m_operation)
                return;
            if (auto *reply = m_operation->reply)
            {
                reply->disconnect(this);
                reply->abort();
                reply->deleteLater();
            }
            auto result = m_operation->result;
            result.outcome = (m_operation->checking && (outcome == Outcome::Unknown)) ? Outcome::Invalid : outcome;
            m_operation.reset();
            emit commandFinished(result);
        }

        void addCachedTorrent(const QByteArray &body)
        {
            auto &operation = *m_operation;
            auto &submission = operation.submission;
            if (!submission.metadata.matches(body))
                return finishCommand(Outcome::Conflict);

            // A slow upload may span a poll. Revalidate against the newest acknowledged snapshot
            // of this same connection before consuming the server's one-use cache.
            const auto &snapshot = m_data.snapshot();
            if (!*operation.permission || !m_sync || m_recovering || !m_negotiated || m_data.pending()
                    || (operation.token.profileId != m_committed.profileId) || (operation.token.generation != m_committed.generation)
                    || (operation.token.attempt != m_committed.attempt) || !supportsFileSelection(m_info.apiVersion)
                    || !supportsCommand(Action::UploadTorrent, m_info.apiVersion, snapshot.serverState))
                return finishCommand(Outcome::Invalid);
            const auto target = checkAddTarget(operation.command.add, submission.metadata.ids(), snapshot);
            if (target != Outcome::Sending)
                return finishCommand(target);
            submission.resource = u"torrents/add"_s;
            submission.contentType = "application/x-www-form-urlencoded";
            submission.body = std::exchange(submission.cachedAdd, {});
            operation.checking = false;
            postCommand();
        }

        void verifyFiles(const quint64 incarnation)
        {
            const QString id = m_operation->submission.addedId;
            m_operation->reply = readJson(u"torrents/files?hash="_s + id, [this, id, incarnation](const QByteArray &body)
            {
                auto &operation = *m_operation;
                operation.reply = nullptr;
                const auto &rows = m_data.snapshot().torrents;
                const auto row = rows.constFind(id);
                const bool verified = (row != rows.cend()) && (row->incarnation == incarnation)
                        && ((row->state == u"stoppedDL") || (row->state == u"stoppedUP"))
                        && operation.submission.metadata.prioritiesMatch(body, operation.command.add.priorities);
                finishCommand(verified ? Outcome::FilesVerified : Outcome::FilesUnverified);
            }, MAX_FILE_LIST);
        }

        void commandReply()
        {
            auto &operation = *m_operation;
            auto *reply = std::exchange(operation.reply, nullptr);
            reply->deleteLater();
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (!operation.submission.cachedAdd.isEmpty())
            {
                if ((code != 200) || (reply->error() != QNetworkReply::NoError)
                        || (reply->bytesAvailable() > MAX_FILE_LIST) || reply->rawHeader("Content-Type").toLower().contains("html"))
                    return finishCommand(Outcome::Unavailable);
                return addCachedTorrent(reply->readAll());
            }
            if ((reply->bytesAvailable() > MAX_BODY) || ((code < 400) && ((reply->error() != QNetworkReply::NoError)
                    || reply->rawHeader("Content-Type").toLower().contains("html"))))
                return finishCommand(Outcome::Unknown);

            const auto outcome = interpretReply(code, reply->readAll(), operation.submission.addedId, m_info.apiVersion);
            if ((outcome != Outcome::Accepted) && (outcome != Outcome::Pending))
                return finishCommand(outcome);

            const auto action = operation.command.action;
            if (action == Action::SetPreferences)
            {
                operation.reply = readJson(u"app/preferences"_s, [this](const QByteArray &body)
                {
                    m_operation->reply = nullptr;
                    const auto readback = inspectResponse(Query::Limits, body);
                    if (!readback.available)
                        return finishCommand(Outcome::Unknown);

                    const auto &changes = m_operation->command.limits.changes;
                    for (auto it = changes.cbegin(); it != changes.cend(); ++it)
                    {
                        if (!readback.limits.contains(it.key()) || (readback.limits.value(it.key()) != it.value()))
                            m_operation->result.unconfirmed.append(it.key());
                    }
                    const auto missing = m_operation->result.unconfirmed.size();
                    if (missing == 0)
                        return finishCommand(Outcome::Confirmed);
                    finishCommand((missing < changes.size()) ? Outcome::Partial : Outcome::Unknown);
                });
                return;
            }
            if ((action == Action::Reannounce) || (action == Action::Recheck))
                return finishCommand(Outcome::Accepted);

            // Never use a poll already in flight as evidence of a write.
            operation.afterSequence = m_sequence;
            QTimer::singleShot(std::min(m_options.timeoutMs, 8000), this, [this, id = operation.result.id]
            {
                if (!m_operation || (m_operation->result.id != id))
                    return;
                const auto &result = m_operation->result;
                if (!result.unconfirmed.isEmpty() && (result.unconfirmed.size() < result.total))
                    return finishCommand(Outcome::Partial);
                finishCommand(m_operation->submission.addedId.isEmpty() ? Outcome::Accepted : Outcome::Pending);
            });
            refresh();
        }

        void reconcile()
        {
            if (!m_operation || m_operation->reply || (m_sequence <= m_operation->afterSequence))
                return;
            auto &operation = *m_operation;
            const auto &snapshot = m_data.snapshot();
            const auto &command = operation.command;
            if (!operation.submission.addedId.isEmpty())
            {
                const auto row = snapshot.torrents.constFind(operation.submission.addedId);
                if ((row != snapshot.torrents.cend()) && (!command.stopped
                        || (row->state == u"stoppedDL") || (row->state == u"stoppedUP")))
                {
                    if (!command.add.priorities.isEmpty())
                        return verifyFiles(row->incarnation);
                    finishCommand(Outcome::Confirmed);
                }
            }
            else if (isLabelAction(command.action))
            {
                if (labelConfirmed(command, snapshot))
                    finishCommand(Outcome::Confirmed);
            }
            else if ((command.action == Action::PauseSession) || (command.action == Action::ResumeSession))
            {
                if (snapshot.serverState.paused == (command.action == Action::PauseSession))
                    finishCommand(Outcome::Confirmed);
            }
            else if ((command.action != Action::FilePriority) && !isTrackerAction(command.action) && !isContentRename(command.action))
            {
                operation.result.unconfirmed = unconfirmedTargets(command, operation.submission, snapshot);
                if (operation.result.unconfirmed.isEmpty())
                    finishCommand(Outcome::Confirmed);
            }
        }

        void observeTrackers(const quint64 sequence)
        {
            if (!m_operation || m_operation->reply || (sequence <= m_operation->afterSequence)
                    || !isTrackerAction(m_operation->command.action))
                return;

            const auto &target = m_operation->command.targets.first();
            const auto &trackers = m_detailReader.trackers();
            if ((target.id == m_detailId) && (target.incarnation == m_data.snapshot().torrents.value(target.id).incarnation)
                    && !trackers.revision.isEmpty() && (trackers.urls == m_operation->submission.expectedTrackers))
                finishCommand(Outcome::Confirmed);
        }

        void observeFiles(const DetailRows &data, const quint64 sequence)
        {
            m_fileIds = QSet<int>(data.fileIds.cbegin(), data.fileIds.cend());
            if (!m_operation || m_operation->reply || (sequence <= m_operation->afterSequence)
                    || ((m_operation->command.action != Action::FilePriority) && !isContentRename(m_operation->command.action)))
                return;
            const auto &command = m_operation->command;
            const auto &target = command.targets.first();
            if ((target.id != m_detailId) || (target.incarnation != m_data.snapshot().torrents.value(target.id).incarnation))
                return;
            if (isContentRename(command.action))
            {
                if (m_detailReader.files() == m_operation->submission.expectedFiles)
                    finishCommand(Outcome::Confirmed);
                return;
            }
            for (const int index : command.files)
            {
                if (!m_fileIds.contains(index) || (data.rows.at(index).at(3).toInt() != command.value))
                    return;
            }
            finishCommand(Outcome::Confirmed);
        }

        SyncToken currentToken() const
        {
            return {m_profile.id, m_generation, m_attempt, m_sequence};
        }

        void schedulePoll()
        {
            if (m_operation && !m_operation->reply)
            {
                m_poll->start(500);
                return;
            }
            const auto hint = m_data.snapshot().serverState.refreshInterval.value_or(1500);
            m_poll->start(m_background ? 10000 : static_cast<int>(std::clamp<qint64>(hint, 500, 5000)));
        }

        bool expired(const qint64 started) const
        {
            // Wall time includes suspend on platforms where monotonic clocks pause.
            const qint64 age = QDateTime::currentMSecsSinceEpoch() - started;
            return (age < 0) || (age > m_options.maxSnapshotAgeMs);
        }

        void poll()
        {
            Q_ASSERT(m_sync && !m_reply && !m_data.pending());
            if (!m_recovering && m_data.snapshot().rid && expired(m_snapshotTime))
                return recover(Failure::Timeout);
            m_pollTime = QDateTime::currentMSecsSinceEpoch();
            ++m_sequence;
            request(Request::MainData);
        }

        void recover(const Failure reason = Failure::UnexpectedResponse)
        {
            finishCommand(Outcome::Unknown);
            cancelInspection();
            cancelDetail();
            m_data.discard();
            if (m_recovering)
                return fail(Failure::UnexpectedResponse);

            // Keep the committed state until the replacement is acknowledged.
            m_recovering = true;
            publish(State::Synchronizing, reason);
            poll();
        }

        void publish(const State state, const Failure failure = Failure::None, const int delay = 0)
        {
            const bool connected = (state == State::Negotiated) || (state == State::Synchronizing) || (state == State::Ready);
            emit changed({m_profile.id, m_generation, state, failure, delay, connected ? m_info : ServerInfo {}, m_attempt});
        }

        void clearTransport()
        {
            finishCommand(Outcome::Unknown);
            cancelInspection();
            m_committed = {};
            m_poll->stop();
            cancelDetail();
            m_data = {};
            m_recovering = false;
            if (auto *reply = std::exchange(m_reply, nullptr))
            {
                reply->disconnect(this);
                reply->abort();
                reply->deleteLater();
            }
            if (auto *manager = std::exchange(m_manager, nullptr))
                manager->deleteLater();
            m_body.clear();
            m_info = {};
            m_loggedIn = false;
            m_negotiated = false;
        }

        void reset()
        {
            m_sync = false;
            m_retry->stop();
            clearTransport();
            m_password.clear();
            m_profile = {};
            if (m_shutdown)
                QThread::currentThread()->quit();
        }

        void beginAttempt()
        {
            clearTransport();
            ++m_attempt;
            // The default jar is private to this manager and dies with it.
            m_manager = new QNetworkAccessManager(this);
            request((m_profile.authentication == Authentication::Password) ? Request::Login : Request::ApiVersion);
        }

        void fail(const Failure reason)
        {
            if (m_request != Request::Logout)
                publish(State::Failed, reason);
            reset();
        }

        void transient(const Failure reason, const qint64 retryAfter = 0, const bool beforeDispatch = false)
        {
            // A lost login reply may already have created a server session.
            // Never replay it automatically. A rate limit is an explicit rejection.
            if ((m_request == Request::Logout) || ((m_request == Request::Login) && !beforeDispatch && (reason != Failure::RateLimited))
                    || (m_retries >= m_options.maxRetries) || (retryAfter > MAX_BACKOFF_MS))
            {
                fail(reason);
                return;
            }

            const int base = std::min(MAX_BACKOFF_MS, m_options.initialBackoffMs * (1 << m_retries));
            ++m_retries;
            const int jitter = QRandomGenerator::global()->bounded(1 + (base / 4));
            const int delay = std::max(static_cast<int>(retryAfter), std::min(MAX_BACKOFF_MS, base + jitter));
            clearTransport();
            publish(State::Backoff, reason, delay);
            m_retry->start(delay);
        }

        static QNetworkRequest makeRequest(const QUrl &url, const bool json)
        {
            QNetworkRequest req {url};
            req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
            req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
            req.setRawHeader("Accept", json ? "application/json" : "text/plain");
            req.setRawHeader("Origin", url.adjusted(QUrl::RemovePath).toEncoded());
            if (url.scheme() == u"https")
            {
                auto ssl = req.sslConfiguration();
                ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);
                req.setSslConfiguration(ssl);
            }

            return req;
        }

        void cancelDetail()
        {
            if (auto *reply = std::exchange(m_detailReply, nullptr))
            {
                reply->disconnect(this);
                reply->abort();
                reply->deleteLater();
            }
            m_detailBody.clear();
            m_fileIds.clear();
            m_detailReader = {};
            m_detailId.clear();
        }

        void unavailable()
        {
            cancelDetail();
            emit detailReceived(currentToken(), m_selection, {});
        }

        void readDetail()
        {
            if ((m_background && !m_operation) || m_detailId.isEmpty() || m_detailReply || !m_sync || m_recovering || m_data.pending())
                return;
            if (!m_data.snapshot().torrents.contains(m_detailId))
                return unavailable();

            const auto url = m_profile.endpoint.resolved(QUrl(m_detailReader.resource(m_tab, m_detailId)));
            auto request = makeRequest(url, true);
            request.setTransferTimeout(m_options.timeoutMs);
            auto *reply = m_manager->get(request);
            m_detailReply = reply;
            reply->setReadBufferSize(64 * 1024);
            QTimer::singleShot(m_options.timeoutMs, reply, [this, reply]
            {
                if (m_detailReply == reply)
                    unavailable();
            });
            connect(reply, &QNetworkReply::readyRead, this, &ConnectionWorker::consumeDetail);
            connect(reply, &QNetworkReply::finished, this, [this, reply, sequence = m_sequence]
            {
                if ((reply->error() != QNetworkReply::NoError)
                        || (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200))
                    return unavailable();
                consumeDetail();
                if (m_detailReply != reply)
                    return;
                m_detailReply = nullptr;
                reply->deleteLater();
                auto result = m_detailReader.parse(m_tab, std::exchange(m_detailBody, {}));
                if (!result.available)
                    return unavailable();
                if (m_tab == Detail::Files)
                    observeFiles(result, sequence);
                else if (m_tab == Detail::Trackers)
                    observeTrackers(sequence);
                emit detailReceived(currentToken(), m_selection, result);
            });
        }

        void consumeDetail()
        {
            constexpr int limit = 16 * 1024 * 1024;
            if (m_detailReply->bytesAvailable() > (limit - m_detailBody.size()))
                return unavailable();
            m_detailBody += m_detailReply->readAll();
        }

        void request(const Request type)
        {
            Q_ASSERT(!m_reply);
            m_request = type;
            m_body.clear();
            if (type != Request::MainData)
                m_negotiated = false;
            QUrl url = m_profile.endpoint.resolved(QUrl(path(type)));
            if (type == Request::MainData)
                url.setQuery(u"rid=%1"_s.arg(m_recovering ? 0 : m_data.snapshot().rid));
            auto req = makeRequest(url, type == Request::MainData);
            const int timeout = (type == Request::Logout) ? std::min(1000, m_options.timeoutMs) : m_options.timeoutMs;
            req.setTransferTimeout(timeout);
            if ((type == Request::Login) || (type == Request::Logout))
            {
                QByteArray form;
                if (type == Request::Login)
                {
                    publish(State::Authenticating);
                    form = "username=" + QUrl::toPercentEncoding(m_profile.username)
                            + "&password=" + QUrl::toPercentEncoding(m_password);
                }
                req.setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-www-form-urlencoded"_s);
                m_reply = postOnce(std::move(req), std::move(form));
            }
            else
            {
                if (type == Request::ApiVersion)
                    publish(State::Negotiating);
                m_reply = m_manager->get(req);
            }

            auto *reply = m_reply;
            reply->setReadBufferSize((type == Request::MainData) ? (64 * 1024) : (MAX_BODY + 1));
            // The transfer timeout only covers inactivity. Bound trickle responses too.
            QTimer::singleShot(timeout, reply, [this, reply]
            {
                if (m_reply == reply)
                    transient(Failure::Timeout);
            });
            connect(reply, &QNetworkReply::sslErrors, this, [this]
            {
                fail(Failure::Certificate);
            });
            connect(reply, &QNetworkReply::readyRead, this, &ConnectionWorker::consume);
            connect(reply, &QNetworkReply::finished, this, &ConnectionWorker::finished);
        }

        void consume()
        {
            const int limit = (m_request == Request::MainData) ? MainData::MAX_BYTES : MAX_BODY;
            if (m_reply->bytesAvailable() > (limit - m_body.size()))
            {
                fail(Failure::ResponseTooLarge);
                return;
            }
            m_body += m_reply->readAll();
        }

        void finished()
        {
            if (m_request == Request::Logout)
            {
                reset();
                return;
            }

            if (m_reply->bytesAvailable())
                consume();
            if (!m_reply)
                return;

            auto *reply = std::exchange(m_reply, nullptr);
            reply->deleteLater();
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto error = reply->error();
            if (error == QNetworkReply::SslHandshakeFailedError)
                return fail(Failure::Certificate);
            if ((code >= 300) && (code < 400))
                return fail(Failure::Redirect);
            if (code == 429)
                return transient(Failure::RateLimited, retryDelay(reply->rawHeader("Retry-After")));
            if (code >= 500)
                return transient(Failure::Server, retryDelay(reply->rawHeader("Retry-After")));
            if ((code == 401) || (code == 403))
            {
                if (m_loggedIn && !m_reauthenticated && ((code == 401)
                        || ((code == 403) && m_body.trimmed().isEmpty())))
                {
                    m_reauthenticated = true;
                    beginAttempt();
                    return;
                }
                return fail((code == 401) ? Failure::InvalidCredentials : Failure::AccessDenied);
            }
            if (code >= 400)
                return fail(Failure::UnexpectedResponse);
            if ((error == QNetworkReply::TimeoutError) || (error == QNetworkReply::OperationCanceledError))
                return transient(Failure::Timeout);
            if (error != QNetworkReply::NoError)
            {
                const bool beforeDispatch = (error == QNetworkReply::ConnectionRefusedError)
                        || (error == QNetworkReply::HostNotFoundError);
                return transient(Failure::Network, 0, beforeDispatch);
            }

            const auto contentType = reply->rawHeader("Content-Type").toLower();
            if (contentType.contains("html"))
                return fail(Failure::UnexpectedResponse);

            if (m_request == Request::Login)
            {
                if ((code == 200) && (m_body.trimmed() == "Fails."))
                    return fail(Failure::InvalidCredentials);
                if (!(((code == 204) && m_body.isEmpty()) || ((code == 200) && (m_body.trimmed() == "Ok."))))
                    return fail(Failure::UnexpectedResponse);

                const QUrl probe = m_profile.endpoint.resolved(QUrl(path(Request::ApiVersion)));
                if (m_manager->cookieJar()->cookiesForUrl(probe).isEmpty())
                    return fail(Failure::InvalidCredentials);
                m_loggedIn = true;
                request(Request::ApiVersion);
                return;
            }

            if (code != 200)
                return fail(Failure::UnexpectedResponse);

            if (m_request == Request::MainData)
            {
                if (expired(m_pollTime))
                    return recover(Failure::Timeout);
                const bool valid = m_data.stage(m_body, m_recovering);
                m_body.clear();
                if (!valid)
                    return recover();
                m_snapshotTime = m_pollTime;
                emit mainDataReceived(currentToken(), *m_data.pending());
                return;
            }

            const QString text = QString::fromLatin1(m_body.trimmed());
            if (m_request == Request::ApiVersion)
            {
                static const QRegularExpression version {uR"(\A[0-9]{1,5}\.[0-9]{1,5}(?:\.[0-9]{1,5})?\z)"_s};
                if (!version.match(text).hasMatch())
                    return fail(Failure::UnexpectedResponse);

                const auto api = QVersionNumber::fromString(text);
                if ((api.majorVersion() != 2) || (api < QVersionNumber(2, 11, 2)))
                    return fail(Failure::UnsupportedVersion);
                m_info.apiVersion = api;
                m_info.newerThanTested = api > QVersionNumber(2, 16, 2);
                m_info.hasSessionState = api == QVersionNumber(2, 16, 2);
                request(Request::AppVersion);
                return;
            }

            static const QRegularExpression app {uR"(\Av?[0-9]{1,5}(?:\.[0-9]{1,5}){1,3}(?:[-+.]?[A-Za-z][A-Za-z0-9.+-]{0,40})?\z)"_s};
            if (!app.match(text).hasMatch())
                return fail(Failure::UnexpectedResponse);

            m_info.applicationVersion = text;
            m_info.canReadMainData = true;
            m_negotiated = true;
            if (m_sync)
            {
                // Reconnecting during sync. Only a committed snapshot resets the retry budget.
                publish(State::Synchronizing);
                poll();
                return;
            }
            m_retries = 0;
            m_reauthenticated = false;
            publish(State::Negotiated);
        }

        ConnectionOptions m_options;
        QTimer *const m_retry;
        QTimer *const m_poll;
        MainData m_data;
        qint64 m_snapshotTime = 0;
        qint64 m_pollTime = 0;
        SyncToken m_committed;
        std::optional<Operation> m_operation;
        QNetworkReply *m_inspection = nullptr;
        QSet<int> m_fileIds;
        DetailReader m_detailReader;
        Detail m_tab = Detail::General;
        QNetworkReply *m_detailReply = nullptr;
        QByteArray m_detailBody;
        QString m_detailId;
        quint64 m_selection = 0;
        quint64 m_sequence = 0;
        bool m_sync = false;
        bool m_recovering = false;
        bool m_background = false;
        QNetworkAccessManager *m_manager = nullptr;
        QNetworkReply *m_reply = nullptr;
        Request m_request = Request::Login;
        ServerProfile m_profile;
        quint64 m_generation = 0;
        quint64 m_attempt = 0;
        QString m_password;
        QByteArray m_body;
        ServerInfo m_info;
        int m_retries = 0;
        bool m_loggedIn = false;
        bool m_reauthenticated = false;
        bool m_negotiated = false;
        bool m_shutdown = false;
    };
}

Connection::Connection(ProfileStore &profiles, QObject *parent, ConnectionOptions options)
    : QObject {parent}
    , m_profiles {profiles}
    , m_worker {new ConnectionWorker(options)}
{
    auto *thread = new QThread;
    m_worker->moveToThread(thread);
    connect(thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, &Connection::drained, Qt::QueuedConnection);
    connect(m_worker, &ConnectionWorker::changed, this, [this](const ConnectionStatus &status)
    {
        if (status.generation == m_generation)
            publish(status);
    });
    connect(m_worker, &ConnectionWorker::mainDataReceived, this, [this](const SyncToken &token, const MainDataUpdate &update)
    {
        if ((token.generation == m_generation) && (token.attempt == m_status.attempt) && (token.profileId == m_status.profileId))
            emit mainDataReceived(token, update);
    });
    connect(m_worker, &ConnectionWorker::detailReceived, this
            , [this](const SyncToken &token, const quint64 selection, const DetailRows &result)
    {
        if ((selection == m_selection) && (m_status.state == State::Ready)
                && (token.generation == m_generation) && (token.attempt == m_status.attempt))
            emit detailReceived(result);
    });
    connect(m_worker, &ConnectionWorker::inspected, this, [this](const QUuid &id, const Inspection &result)
    {
        if ((id == m_inspectionId) && controlsEnabled() && (m_status.state == State::Ready))
        {
            m_inspectionId = {};
            emit inspected(id, result);
        }
    });
    connect(m_worker, &ConnectionWorker::commandFinished, this, [this](const CommandResult &result)
    {
        if (m_commandId == result.id)
            m_commandId = {};
        emit commandChanged(result);
    });
    connect(&profiles, &ProfileStore::invalidated, this, [this](const QUuid &id)
    {
        if (m_status.profileId == id)
            close();
    });
    thread->start();
}

Connection::~Connection()
{
    setControlsEnabled(false);
    if (m_worker)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->close(true); }, Qt::QueuedConnection);
}

const ConnectionStatus &Connection::status() const
{
    return m_status;
}

void Connection::open(const QUuid &id, std::optional<QString> password)
{
    if (!m_worker)
        return;

    const quint64 generation = ++m_generation;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->close(); }, Qt::QueuedConnection);
    if (!isEnabled(Feature::Sessions))
    {
        publish({id, generation, State::Failed, Failure::Disabled});
        return;
    }
    const auto profile = m_profiles.find(id);
    if (!profile)
    {
        publish({id, generation, State::Failed, Failure::UnknownProfile});
        return;
    }
    if (profile->authentication == Authentication::Anonymous)
    {
        start(*profile, {});
        return;
    }
    if (password && !password->isEmpty())
    {
        start(*profile, *password);
        return;
    }
    if (profile->endpoint.scheme() == u"http")
    {
        publish({id, generation, State::PasswordRequired, Failure::MissingPassword});
        return;
    }

    m_profiles.secrets().lookup(*profile, this, [this, generation, profile = *profile]
            (const SecretStatus status, const QString &secret)
    {
        if (generation != m_generation)
            return;
        if ((status != SecretStatus::Available) || secret.isEmpty())
            publish({profile.id, generation, State::PasswordRequired, secretFailure(status)});
        else
            start(profile, secret);
    });
    publish({id, generation, State::LookingUpPassword});
}

void Connection::start(const ServerProfile &profile, const QString &password)
{
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, generation = m_generation, profile, password]
    {
        worker->open(generation, profile, password);
    }, Qt::QueuedConnection);
    publish({profile.id, m_generation, State::Connecting});
}

void Connection::close()
{
    if (!m_worker)
        return;

    ++m_generation;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->close(); }, Qt::QueuedConnection);
    publish({{}, m_generation, State::Idle});
}

void Connection::refresh()
{
    if (!m_worker || ((m_status.state != State::Negotiated) && (m_status.state != State::Ready)))
        return;

    QMetaObject::invokeMethod(m_worker, &ConnectionWorker::refresh, Qt::QueuedConnection);
    if (m_status.state == State::Negotiated)
        publish({m_status.profileId, m_generation, State::Negotiating, Failure::None, 0, {}, m_status.attempt});
}

void Connection::startSync()
{
    if (!m_worker || (m_status.state != State::Negotiated))
        return;

    QMetaObject::invokeMethod(m_worker, &ConnectionWorker::startSync, Qt::QueuedConnection);
}

void Connection::setBackground(const bool background)
{
    if (m_worker)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, background] { worker->setBackground(background); }, Qt::QueuedConnection);
}

void Connection::acknowledge(const SyncToken &token, const bool applied)
{
    if (!m_worker || (token.generation != m_generation) || (token.attempt != m_status.attempt)
            || (token.profileId != m_status.profileId))
        return;

    if (applied)
        m_committed = token;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, token, applied]
    {
        worker->acknowledge(token, applied);
    }, Qt::QueuedConnection);
}

void Connection::selectDetail(const QString &id, const Detail tab)
{
    invalidateDetailReview();
    ++m_selection;
    if (!isEnabled(Feature::Details) || !m_worker || (m_status.state != State::Ready))
        return;

    const SyncToken token {m_status.profileId, m_generation, m_status.attempt};
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, token, selection = m_selection, id, tab]
    {
        worker->selectDetail(token, selection, id, tab);
    }, Qt::QueuedConnection);
}

QString Connection::serverLabel() const
{
    const auto profile = m_profiles.find(m_status.profileId);
    return profile ? (profile->label + u" — " + profile->endpoint.toDisplayString()) : QString();
}

void Connection::setControlsEnabled(const bool enabled)
{
    cancelInspection(m_inspectionId);
    invalidateReview();
    if (m_permission)
    {
        *m_permission = false;
        m_permission.reset();
        emit controlsRevoked();
    }
    if (enabled && (m_status.state == State::Ready) && supportsControls(m_status.server.apiVersion))
        m_permission = std::make_shared<std::atomic_bool>(true);
}

bool Connection::submit(const SyncToken &token, const Command &command)
{
    if (!m_worker || !controlsEnabled() || commandPending() || (token != m_committed)
            || (!command.add.priorities.isEmpty() && !supportsFileSelection(m_status.server.apiVersion))
            || (m_status.state != State::Ready) || (token.profileId != m_status.profileId)
            || (token.generation != m_generation) || (token.attempt != m_status.attempt))
        return false;

    invalidateReview();
    m_detailReview = isTrackerAction(command.action) || isContentRename(command.action);
    if (needsReview(command.action) || m_detailReview || isRateAction(command.action))
        m_review = std::make_shared<std::atomic_bool>(true);
    m_commandId = QUuid::createUuid();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, token, command, id = m_commandId,
            selection = m_selection, permission = m_permission, review = m_review]
    {
        worker->submit(token, command, id, selection, permission, review);
    }, Qt::QueuedConnection);
    emit commandChanged({m_commandId, command.action, Outcome::Sending, std::max(1, static_cast<int>(command.targets.size()))});
    return true;
}

void Connection::invalidateDetailReview()
{
    if (m_detailReview)
        invalidateReview();
}

void Connection::invalidateReview()
{
    if (m_review)
        *m_review = false;
    m_review.reset();
    m_detailReview = false;
}

QUuid Connection::inspect(const Query query, const ServerPath &path)
{
    if (!m_worker || !controlsEnabled() || (m_status.state != State::Ready)
            || !isEnabled((query == Query::Limits) ? Feature::Preferences : Feature::Browsing)
            || ((query == Query::Directories) && !path.valid()))
        return {};

    m_inspectionId = QUuid::createUuid();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, token = m_committed, id = m_inspectionId,
            query, path, permission = m_permission]
    {
        worker->inspect(token, id, query, path, permission);
    }, Qt::QueuedConnection);
    return m_inspectionId;
}

void Connection::cancelInspection(const QUuid &id)
{
    if (!id.isNull() && (id == m_inspectionId))
    {
        m_inspectionId = {};
        if (m_worker)
            QMetaObject::invokeMethod(m_worker, &ConnectionWorker::cancelInspection, Qt::QueuedConnection);
    }
}

void Connection::shutdown()
{
    auto *worker = std::exchange(m_worker, nullptr);
    if (!worker)
        return;

    ++m_generation;
    QMetaObject::invokeMethod(worker, [worker] { worker->close(true); }, Qt::QueuedConnection);
    publish({{}, m_generation, State::Idle});
}

void Connection::publish(ConnectionStatus status)
{
    if (status.state != State::Ready)
        setControlsEnabled(false);
    m_status = status;
    emit changed(status);
}

#include "connection.moc"
