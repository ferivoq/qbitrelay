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

#pragma once

#include <functional>
#include <memory>
#include <utility>

#include <openssl/pem.h>
#include <openssl/rsa.h>

#include <QHash>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslSocket>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>

class RemoteHttpServer final : public QTcpServer
{
public:
    struct Request
    {
        QByteArray line;
        QHash<QByteArray, QByteArray> headers;
        QByteArray body;
    };

    struct Response
    {
        int code;
        QByteArray body {};
        QByteArray headers {};
        int delayMs = 0;
        bool truncate = false;
    };

    QList<Response> responses;
    QList<Request> requests;
    std::function<void ()> beforeReply;

    QUrl endpoint(const QString &prefix = {}) const
    {
        using namespace Qt::Literals::StringLiterals;
        return QUrl {u"%1://127.0.0.1:%2/%3"_s.arg(m_key.isNull() ? u"http"_s : u"https"_s,
                QString::number(serverPort()), prefix)};
    }

    // Generate a disposable self-signed certificate. Neither key nor certificate goes to disk.
    bool enableTls()
    {
        const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key {EVP_RSA_gen(2048), EVP_PKEY_free};
        const std::unique_ptr<X509, decltype(&X509_free)> cert {X509_new(), X509_free};
        const std::unique_ptr<BIO, decltype(&BIO_free)> pem {BIO_new(BIO_s_mem()), BIO_free};
        if (!key || !cert || !pem)
            return false;

        X509_NAME *name = X509_get_subject_name(cert.get());
        if (!X509_set_pubkey(cert.get(), key.get())
                || !X509_gmtime_adj(X509_getm_notBefore(cert.get()), -60)
                || !X509_gmtime_adj(X509_getm_notAfter(cert.get()), 3600)
                || !X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC
                        , reinterpret_cast<const unsigned char *>("localhost"), -1, -1, 0)
                || !X509_set_issuer_name(cert.get(), name)
                || !X509_sign(cert.get(), key.get(), EVP_sha256())
                || !PEM_write_bio_X509(pem.get(), cert.get()))
            return false;

        char *data = nullptr;
        const auto size = BIO_get_mem_data(pem.get(), &data);
        m_certificate = QSslCertificate(QByteArray(data, size));
        if (!BIO_reset(pem.get()) || !PEM_write_bio_PrivateKey(pem.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr))
            return false;
        const auto keySize = BIO_get_mem_data(pem.get(), &data);
        m_key = QSslKey(QByteArray(data, keySize), QSsl::Rsa);
        return !m_key.isNull() && !m_certificate.isNull();
    }

private:
    void incomingConnection(const qintptr descriptor) override
    {
        auto *socket = new QSslSocket(this);
        if (!socket->setSocketDescriptor(descriptor))
        {
            socket->deleteLater();
            return;
        }
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]
        {
            const QByteArray bytes = socket->peek(65536);
            const auto offset = bytes.indexOf("\r\n\r\n");
            if (offset < 0)
                return;
            auto lines = bytes.left(offset).split('\n');
            Request request;
            request.line = lines.takeFirst().trimmed();
            for (const auto &line : std::as_const(lines))
            {
                const auto colon = line.indexOf(':');
                if (colon > 0)
                    request.headers.insert(line.first(colon).trimmed().toLower(), line.sliced(colon + 1).trimmed());
            }
            const auto length = request.headers.value("content-length").toInt();
            if (bytes.size() < (offset + 4 + length))
                return;
            request.body = socket->read(offset + 4 + length).sliced(offset + 4);
            requests.append(request);
            const auto response = responses.isEmpty() ? Response {404} : responses.takeFirst();
            if (response.code == 0)
            {
                socket->abort();
                return;
            }
            QTimer::singleShot(response.delayMs, socket, [this, socket, response]
            {
                if (beforeReply)
                    beforeReply();
                socket->write("HTTP/1.1 " + QByteArray::number(response.code) + " Test\r\n"
                        + response.headers + "Content-Length: " + QByteArray::number(response.body.size())
                        + "\r\nConnection: close\r\n\r\n" + (response.truncate ? response.body.chopped(1) : response.body));
                socket->disconnectFromHost();
            });
        });
        if (!m_key.isNull())
        {
            socket->setLocalCertificate(m_certificate);
            socket->setPrivateKey(m_key);
            socket->startServerEncryption();
        }
    }

    QSslCertificate m_certificate;
    QSslKey m_key;
};
