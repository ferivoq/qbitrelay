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

#include "commands.h"

#include <algorithm>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

using namespace Remote;
using namespace Qt::Literals::StringLiterals;

namespace
{
    bool tagAction(const Action action)
    {
        return (action == Action::CreateTag) || (action == Action::DeleteTag);
    }

    bool creating(const Action action)
    {
        return (action == Action::CreateTag) || (action == Action::CreateCategory);
    }

    bool samePath(const QString &left, const QString &right)
    {
        return ServerPath {left}.comparable() == ServerPath {right}.comparable();
    }
}

bool Remote::isLabelAction(const Action action)
{
    return tagAction(action) || (action == Action::CreateCategory) || (action == Action::EditCategory)
            || (action == Action::DeleteCategory);
}

bool Remote::validName(const QString &name)
{
    return !name.isEmpty() && (name.size() <= 255) && (name == name.trimmed())
            && std::ranges::all_of(name, [](const QChar ch)
            {
                return (ch.category() != QChar::Other_Control) && (ch.category() != QChar::Separator_Line)
                        && (ch.category() != QChar::Separator_Paragraph) && !((ch >= u'\u202a') && (ch <= u'\u202e'))
                        && !((ch >= u'\u2066') && (ch <= u'\u2069'));
            });
}

bool Remote::validLabel(const QString &name, const bool tag)
{
    if (!validName(name))
        return false;
    if (tag)
        return !name.contains(u',');
    if (name.contains(u'\\') || (name.count(u'/') > 64))
        return false;
    for (const auto part : QStringView(name).split(u'/'))
    {
        if (part.isEmpty() || (part == u".") || (part == u"..") || (part != part.trimmed()))
            return false;
    }
    return true;
}

Outcome Remote::prepareLabel(const Command &command, const MainDataSnapshot &snapshot, Submission &request)
{
    const auto action = command.action;
    const auto &name = command.text;
    const bool tag = tagAction(action);
    if (!isLabelAction(action) || !command.targets.isEmpty() || !command.reviewed || !validLabel(name, tag))
        return Outcome::Invalid;
    if ((tag ? snapshot.tags.contains(name) : snapshot.categories.contains(name)) == creating(action))
        return Outcome::Conflict;
    if (!creating(action))
    {
        if (!tag)
        {
            if (!command.categoryBefore || (snapshot.categories.value(name) != command.categoryBefore))
                return Outcome::Conflict;
            // Stock recursively removes children and can move automatically managed data.
            for (auto it = snapshot.categories.cbegin(); it != snapshot.categories.cend(); ++it)
            {
                if (it.key().startsWith(name + u'/'))
                    return Outcome::Conflict;
            }
        }
        for (const auto &row : snapshot.torrents)
        {
            if (tag ? (!row.tags || row.tags->contains(name))
                    : (!row.category || (*row.category == name) || row.category->startsWith(name + u'/')))
                return Outcome::Conflict;
        }
        request.usageCheck = (tag ? u"torrents/info?limit=1&tag="_s : u"torrents/info?limit=1&category="_s)
                + QString::fromLatin1(QUrl::toPercentEncoding(name));
    }

    const auto encoded = QUrl::toPercentEncoding(name);
    request.preflight = tag ? u"torrents/tags"_s : u"torrents/categories"_s;
    if (tag)
        request.body = "tags=" + encoded;
    else if (action == Action::DeleteCategory)
        request.body = "categories=" + encoded;
    else
    {
        const auto &path = command.serverPath;
        if (!path.isEmpty() && !ServerPath {path}.valid())
            return Outcome::Invalid;
        request.body = "category=" + encoded + "&savePath=" + QUrl::toPercentEncoding(path);
        if (action == Action::EditCategory)
        {
            const auto &before = *command.categoryBefore;
            if (!before.savePath || samePath(*before.savePath, path))
                return Outcome::Invalid;
            // On 5.0–5.2 omitting this option resets the incomplete-download override.
            if (before.downloadPath)
            {
                if (const auto *folder = std::get_if<QString>(&*before.downloadPath))
                    request.body += "&downloadPathEnabled=true&downloadPath=" + QUrl::toPercentEncoding(*folder);
                else if (!std::get<bool>(*before.downloadPath))
                    request.body += "&downloadPathEnabled=false";
                else
                    return Outcome::Invalid;
            }
        }
    }
    return Outcome::Sending;
}

bool Remote::matchesLabel(const Command &command, const QByteArray &body)
{
    const auto document = QJsonDocument::fromJson(body);
    const auto &name = command.text;
    if (tagAction(command.action))
    {
        if (!document.isArray())
            return false;
        int matches = 0;
        for (const auto &tag : document.array())
        {
            if (!tag.isString())
                return false;
            matches += (tag.toString() == name);
        }
        return matches == (creating(command.action) ? 0 : 1);
    }
    if (!document.isObject())
        return false;
    const auto categories = document.object();
    if (creating(command.action))
        return !categories.contains(name);
    for (auto it = categories.constBegin(); it != categories.constEnd(); ++it)
    {
        if (it.key().startsWith(name + u'/'))
            return false;
    }
    const auto row = categories.value(name).toObject();
    if (!command.categoryBefore || !command.categoryBefore->savePath || (row.value(u"name") != name)
            || (row.value(u"savePath") != *command.categoryBefore->savePath))
        return false;
    const auto download = row.value(u"download_path");
    const auto &original = command.categoryBefore->downloadPath;
    return original ? std::visit([&download](const auto &value) { return download == value; }, *original)
                    : (download.isNull() || download.isUndefined());
}

bool Remote::labelConfirmed(const Command &command, const MainDataSnapshot &snapshot)
{
    if (tagAction(command.action))
        return snapshot.tags.contains(command.text) == creating(command.action);
    const auto it = snapshot.categories.constFind(command.text);
    if (command.action == Action::DeleteCategory)
        return it == snapshot.categories.cend();
    return (it != snapshot.categories.cend()) && it->savePath && samePath(*it->savePath, command.serverPath)
            && (!command.categoryBefore || (it->downloadPath == command.categoryBefore->downloadPath));
}
