// SPDX-License-Identifier: GPL-3.0-or-later
#include "finder.h"
#include "service.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>

using namespace Qt::StringLiterals;

QList<Found> Finder::match(const QString &words, int most) const
{
    const QString typed = plain(words);
    const QStringList all = typed.split(u' ');
    QList<Found> out;
    const QJsonArray events = QJsonDocument::fromJson(m_service->Search(words).toUtf8()).array();
    for (const auto &one : events) {
        const QJsonObject event = one.toObject();
        const QString title = event.value("title"_L1).toString(), place = event.value("place"_L1).toString(), text = plain(title + u'\n' + place);
        // the search of the window also looks at the notes, and would tell here what they say
        if (!std::ranges::all_of(all, [&](const QString &word) { return text.contains(word); }))
            continue;
        const QDateTime at = QDateTime::fromString(event.value("start"_L1).toString(), Qt::ISODate);
        QString when = QLocale().toString(at.date(), at.date().year() == QDate::currentDate().year() ? u"ddd d MMM"_s : u"d MMM yyyy"_s);
        if (!event.value("allDay"_L1).toBool())
            when += u' ' + QLocale().toString(at.time(), QLocale::ShortFormat);
        out << Found{.id = QString::number(event.value("id"_L1).toInteger()) + u'/' + event.value("key"_L1).toString(), .title = title, .subtitle = place.isEmpty() ? when : when + u" · "_s + place, .close = plain(title).startsWith(typed)};
        if (out.size() == most)
            break;
    }
    return out;
}

void Finder::run(const QString &id, const QString &, const QString &token)
{
    const qlonglong event = id.section(u'/', 0, 0).toLongLong();
    const QString key = id.section(u'/', 1);
    if (QJsonDocument::fromJson(m_service->Event(event, key).toUtf8()).object().isEmpty())
        return;
    if (!token.isEmpty()) {
        const QString window = QStringLiteral(APP_ID) + u".Window"_s;
        QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(window, u"/Window"_s, window, u"Token"_s) << token);
    }
    m_service->Show(event, key);
}
