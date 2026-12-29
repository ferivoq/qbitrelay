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
#include <utility>

#include <QDateTime>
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
    constexpr int MAX_BACKOFF_MS = 60000;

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
            m_background = background;
            if (m_poll->isActive())
                schedulePoll();
        }

        void acknowledge(const SyncToken &token, const bool applied)
        {
            if (!m_sync || !m_data.pending() || (token != currentToken()))
                return;
            if (!applied)
                return recover();

            const bool first = !m_data.snapshot().rid || m_recovering;
            if (m_data.pending()->full || m_data.pending()->removedTorrents.contains(m_detailId))
                cancelDetail();
            m_data.commit();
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

        void close(const bool shutdown = false)
        {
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
        void detailReceived(const Remote::SyncToken &token, quint64 selection, const Remote::DetailRows &result);
        void changed(const Remote::ConnectionStatus &status);
        void mainDataReceived(const Remote::SyncToken &token, const Remote::MainDataUpdate &update);

    private:
        SyncToken currentToken() const
        {
            return {m_profile.id, m_generation, m_attempt, m_sequence};
        }

        void schedulePoll()
        {
            const auto hint = m_data.snapshot().serverState.refreshInterval.value_or(1500);
            m_poll->start(m_background ? 10000 : static_cast<int>(std::clamp<qint64>(hint, 500, 5000)));
        }

        void poll()
        {
            Q_ASSERT(m_sync && !m_reply && !m_data.pending());
            ++m_sequence;
            request(Request::MainData);
        }

        void recover()
        {
            cancelDetail();
            m_data.discard();
            if (m_recovering)
                return fail(Failure::UnexpectedResponse);

            // Keep the committed state until the replacement is acknowledged.
            m_recovering = true;
            publish(State::Synchronizing, Failure::UnexpectedResponse);
            poll();
        }

        void publish(const State state, const Failure failure = Failure::None, const int delay = 0)
        {
            const bool connected = (state == State::Negotiated) || (state == State::Synchronizing) || (state == State::Ready);
            emit changed({m_profile.id, m_generation, state, failure, delay, connected ? m_info : ServerInfo {}, m_attempt});
        }

        void clearTransport()
        {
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
            if (m_detailId.isEmpty() || m_detailReply || !m_sync || m_recovering || m_data.pending())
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
            connect(reply, &QNetworkReply::finished, this, [this, reply]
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
                m_reply = m_manager->post(req, form);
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
                const bool valid = m_data.stage(m_body, m_recovering);
                m_body.clear();
                if (!valid)
                    return recover();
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
    connect(&profiles, &ProfileStore::invalidated, this, [this](const QUuid &id)
    {
        if (m_status.profileId == id)
            close();
    });
    thread->start();
}

Connection::~Connection()
{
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

    QMetaObject::invokeMethod(m_worker, [worker = m_worker, token, applied]
    {
        worker->acknowledge(token, applied);
    }, Qt::QueuedConnection);
}

void Connection::selectDetail(const QString &id, const Detail tab)
{
    ++m_selection;
    if (!m_worker || (m_status.state != State::Ready))
        return;

    const SyncToken token {m_status.profileId, m_generation, m_status.attempt};
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, token, selection = m_selection, id, tab]
    {
        worker->selectDetail(token, selection, id, tab);
    }, Qt::QueuedConnection);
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
    m_status = status;
    emit changed(status);
}

#include "connection.moc"
