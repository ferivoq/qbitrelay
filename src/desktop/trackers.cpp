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

#include "trackers.h"

#include <algorithm>
#include <utility>

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>

#include "commands.h"

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

bool Remote::validTracker(const QString &text)
{
    if (text.isEmpty() || (text.size() > 4096) || std::ranges::any_of(text, [](const QChar ch)
            { return !ch.isPrint() || ch.isSpace() || (ch == u'|'); }))
        return false;
    const QUrl url(text, QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty() && !url.authority().contains(u'@') && !url.hasFragment()
            && (url.port(1) > 0) && ((url.scheme() == u"https") || (url.scheme() == u"http")
            || ((url.scheme() == u"udp") && (url.port() > 0)));
}

TrackerList TrackerList::parse(const QJsonArray &entries)
{
    if (entries.isEmpty() || (entries.size() > 2048))
        return {};

    TrackerList result;
    QJsonArray identity;
    for (const auto &entry : entries)
    {
        const auto row = entry.toObject();
        const auto text = row.value(u"url").toString();
        const int tier = row.value(u"tier").toInt(-2);
        if ((text == u"** [DHT] **") || (text == u"** [PeX] **") || (text == u"** [LSD] **"))
        {
            if (tier != -1)
                return {};
            result.rows.append(QString());
        }
        else
        {
            const QUrl url(text, QUrl::StrictMode);
            if ((tier < 0) || (tier > 255) || !validTracker(text) || result.urls.contains(url))
                return {};
            result.urls.insert(url);
            result.rows.append(text);
        }
        identity.append(QJsonArray {text, tier});
    }
    result.revision = QCryptographicHash::hash(QJsonDocument(identity).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
    return result;
}

bool TrackerList::prepare(const Command &command, const QVersionNumber &api, Submission &submission) const
{
    if (revision.isEmpty() || (revision != command.trackerRevision) || (command.targets.size() != 1))
        return false;

    const bool adding = command.action == Action::AddTracker;
    const bool removing = command.action == Action::RemoveTracker;
    const auto original = rows.value(command.value);
    if (!isTrackerAction(command.action) || (!adding && original.isEmpty()) || (removing && !command.text.isEmpty()))
        return false;

    auto expected = urls;
    if (!removing)
    {
        const QUrl url(command.text, QUrl::StrictMode);
        if (!validTracker(command.text) || expected.contains(url))
            return false;
        expected.insert(url);
    }
    if (!adding)
        expected.remove(QUrl(original));

    QByteArray form = "hash=" + command.targets.first().id.toLatin1();
    if (adding)
        form += "&urls=" + QUrl::toPercentEncoding(command.text);
    else if (removing)
    {
        // Stock splits the decoded form on '|' and then percent-decodes each URL once more.
        form += "&urls=" + QUrl::toPercentEncoding(QString::fromLatin1(QUrl::toPercentEncoding(original)));
    }
    else
    {
        form += (api < QVersionNumber(2, 15)) ? "&origUrl=" : "&url=";
        form += QUrl::toPercentEncoding(original) + "&newUrl=" + QUrl::toPercentEncoding(command.text);
    }
    submission.body = std::move(form);
    submission.expectedTrackers = std::move(expected);
    return true;
}
