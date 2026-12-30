/*
 * qBitRelay remote management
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

#include "management.h"

#include <algorithm>
#include <limits>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    bool drive(const QString &path)
    {
        return (path.size() >= 3) && (path[0].toUpper() >= u'A') && (path[0].toUpper() <= u'Z')
                && (path[1] == u':') && ((path[2] == u'/') || (path[2] == u'\\'));
    }

    bool networkShare(const QString &path)
    {
        return path.startsWith(u"\\\\") || path.startsWith(u"//");
    }

    bool safeText(const QString &text)
    {
        return std::ranges::none_of(text, [](const QChar ch)
        {
            return (ch.category() == QChar::Other_Control) || (ch.category() == QChar::Separator_Line)
                    || (ch.category() == QChar::Separator_Paragraph) || ((ch >= u'\u202a') && (ch <= u'\u202e'))
                    || ((ch >= u'\u2066') && (ch <= u'\u2069'));
        });
    }
}

const QList<LimitField> &Remote::limitFields()
{
    constexpr int maxRate = std::numeric_limits<int>::max() / 1024;
    static const QList<LimitField> fields {
        {u"dl_limit", LimitUnit::Bytes, 0, maxRate * 1024},
        {u"up_limit", LimitUnit::Bytes, 0, maxRate * 1024},
        {u"alt_dl_limit", LimitUnit::Bytes, 0, maxRate * 1024},
        {u"alt_up_limit", LimitUnit::Bytes, 0, maxRate * 1024},
        {u"limit_utp_rate", LimitUnit::Toggle, 0, 1},
        {u"limit_tcp_overhead", LimitUnit::Toggle, 0, 1},
        {u"limit_lan_peers", LimitUnit::Toggle, 0, 1},
        {u"queueing_enabled", LimitUnit::Toggle, 0, 1},
        {u"max_active_downloads", LimitUnit::Count, -1, 99999},
        {u"max_active_uploads", LimitUnit::Count, -1, 99999},
        {u"max_active_torrents", LimitUnit::Count, -1, 99999},
        {u"dont_count_slow_torrents", LimitUnit::Toggle, 0, 1},
        {u"slow_torrent_dl_rate_threshold", LimitUnit::KiB, 0, maxRate},
        {u"slow_torrent_ul_rate_threshold", LimitUnit::KiB, 0, maxRate},
        {u"slow_torrent_inactive_timer", LimitUnit::Seconds, 0, 86400}
    };
    return fields;
}

bool LimitField::accepts(const int value) const
{
    return (value >= minimum) && (value <= maximum) && ((unit != LimitUnit::Bytes) || ((value % 1024) == 0));
}

bool ServerPath::valid() const
{
    if (text.isEmpty() || (text.size() > 4096) || (text != text.trimmed()) || !safeText(text))
        return false;

    const bool share = networkShare(text);
    const bool windows = drive(text) || share;
    if (!windows && !text.startsWith(u'/'))
        return false;

    const auto path = comparable();
    const int prefix = share ? 2 : (windows ? 3 : 1);
    if (path.size() < prefix)
        return false;
    if (!share && (path.size() == prefix))
        return true;
    const auto parts = QStringView(path).sliced(prefix).split(u'/');
    if (share && (parts.size() < 2))
        return false;
    for (const auto part : parts)
    {
        if (part.isEmpty() || (part == u".") || (part == u".."))
            return false;
        if (windows && (part.endsWith(u'.') || part.endsWith(u' ') || std::ranges::any_of(part, [](const QChar ch)
                { return QStringView(u"<>:\"|?*").contains(ch); })))
            return false;
    }
    return true;
}

QString ServerPath::comparable() const
{
    QString path = text;
    if (drive(path) || networkShare(path))
        path.replace(u'\\', u'/');
    if ((path.size() > (drive(path) ? 3 : 1)) && path.endsWith(u'/'))
        path.chop(1);
    return path;
}

QString ServerPath::parent() const
{
    if (!valid())
        return {};
    const auto path = comparable();
    const auto last = path.lastIndexOf(u'/');
    if ((networkShare(path) && (path.count(u'/') <= 3)) || (last == (path.size() - 1)))
        return {};
    const auto length = ((last == 0) || (drive(path) && (last == 2))) ? last + 1 : last;
    return text.first(length);
}

std::optional<TorrentReview> TorrentReview::from(const TorrentData &row)
{
    if (!row.name || !row.savePath || !row.downloadPath || !row.contentPath || !row.category
            || !row.addedOn || !row.automatic || (*row.addedOn <= 0) || row.name->isEmpty()
            || !safeText(*row.name) || !safeText(*row.category))
        return {};

    TorrentReview review {*row.name, {*row.savePath}, {*row.downloadPath}, {*row.contentPath},
            *row.category, *row.addedOn, *row.automatic, row.forceStart, row.sequential, row.firstLast};
    if (!review.save.valid() || (!review.download.text.isEmpty() && !review.download.valid())
            || (!review.content.text.isEmpty() && !review.content.valid()))
        return {};
    return review;
}

QByteArray LimitChanges::form() const
{
    if (changes.isEmpty() || (changes.size() > limitFields().size()))
        return {};

    QJsonObject patch;
    for (auto it = changes.cbegin(); it != changes.cend(); ++it)
    {
        const auto field = std::ranges::find(limitFields(), it.key(), &LimitField::key);
        const auto before = baseline.constFind(it.key());
        if ((field == limitFields().cend()) || (before == baseline.cend())
                || !field->accepts(*before) || !field->accepts(it.value()) || (it.value() == *before))
            return {};
        patch.insert(it.key(), (field->unit == LimitUnit::Toggle) ? QJsonValue(it.value() != 0) : QJsonValue(it.value()));
    }
    return "json=" + QUrl::toPercentEncoding(QString::fromUtf8(QJsonDocument(patch).toJson(QJsonDocument::Compact)));
}

bool LimitChanges::matches(const Limits &current) const
{
    for (auto it = changes.cbegin(); it != changes.cend(); ++it)
    {
        if (!baseline.contains(it.key()) || !current.contains(it.key()) || (current.value(it.key()) != baseline.value(it.key())))
            return false;
    }
    return true;
}

Inspection Remote::inspectResponse(const Query query, const QByteArray &body, const ServerPath &parent)
{
    Inspection result;
    const auto document = QJsonDocument::fromJson(body);
    if (query == Query::Limits)
    {
        // app/preferences also includes private configuration. Only the allowlisted fields leave the worker.
        const auto object = document.object();
        for (const auto &field : limitFields())
        {
            const auto value = object.value(field.key);
            if (field.unit == LimitUnit::Toggle)
            {
                if (value.isBool())
                    result.limits.insert(field.key.toString(), value.toBool());
            }
            else if (field.accepts(value.toInt(-2)))
                result.limits.insert(field.key.toString(), value.toInt());
        }
        result.available = !result.limits.isEmpty();
    }
    else if (parent.valid() && document.isArray())
    {
        const auto entries = document.array();
        if (entries.size() > 10000)
            return {};
        const auto root = parent.comparable();
        for (const auto &entry : entries)
        {
            const ServerPath child {entry.toString()};
            if (!child.valid() || (ServerPath {child.parent()}.comparable() != root))
                return {};
            result.directories.append(child.text);
        }
        result.directories.sort(Qt::CaseInsensitive);
        result.available = true;
    }
    return result;
}
