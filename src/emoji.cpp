// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "emoji.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <algorithm>

using namespace Qt::StringLiterals;

// The list is built into the (static) library; make sure it is linked in.
static void initEmojiResource()
{
    Q_INIT_RESOURCE(emoji);
}

namespace EmojiShortcodes
{
namespace
{
struct Entry {
    QString emoji;
    QStringList codes;
    QString name; ///< lower case
    QStringList keywords;
};

struct Data {
    QList<Entry> list;
    QHash<QString, QString> byCode;
    bool loaded = false;
};

Data &data()
{
    static Data d;
    return d;
}

void load(const QByteArray &json)
{
    Data &d = data();
    d.list.clear();
    d.byCode.clear();
    d.loaded = true;
    const QJsonArray rows = QJsonDocument::fromJson(json).array();
    d.list.reserve(rows.size());
    for (const QJsonValue &row : rows) {
        const QJsonArray r = row.toArray();
        if (r.size() < 3) {
            continue;
        }
        Entry e;
        e.emoji = r.at(0).toString();
        e.codes = r.at(1).toString().split(u' ', Qt::SkipEmptyParts);
        e.name = r.at(2).toString().toLower();
        e.keywords = r.size() > 3 ? r.at(3).toString().split(u' ', Qt::SkipEmptyParts) : QStringList();
        for (const QString &c : std::as_const(e.codes)) {
            if (!d.byCode.contains(c)) {
                d.byCode.insert(c, e.emoji);
            }
        }
        d.list << e;
    }
}

const Data &loaded()
{
    Data &d = data();
    if (!d.loaded) {
        initEmojiResource();
        QFile f(u":/marknote/emoji.json"_s);
        load(f.open(QFile::ReadOnly) ? f.readAll() : QByteArray("[]"));
    }
    return d;
}

bool isCodeChar(QChar c)
{
    const char16_t u = c.unicode();
    return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') || (u >= u'0' && u <= u'9') || u == u'_' || u == u'+' || u == u'-';
}

// What may come before the ":": the start of the line, a space, or opening punctuation.
bool isBoundary(const QString &text, int colon)
{
    if (colon == 0) {
        return true;
    }
    const QChar c = text.at(colon - 1);
    return c.isSpace() || QStringView(u"([{\"'“‘«").contains(c);
}

// Inline code (an odd number of backticks before on the line) or a link target ("](…" not closed).
bool inCodeOrLink(const QString &text, int pos)
{
    const qsizetype lineStart = text.lastIndexOf(u'\n', pos - 1) + 1;
    const QStringView line = QStringView(text).mid(lineStart, pos - lineStart);
    if (line.count(u'`') % 2 == 1) {
        return true;
    }
    const qsizetype target = line.lastIndexOf(u"](");
    return target >= 0 && line.indexOf(u')', target) < 0;
}
}

void setData(const QByteArray &json)
{
    load(json);
}

QList<Match> match(const QString &query, int max)
{
    const QString q = query.toLower();
    if (q.size() < 2) {
        return {};
    }
    QList<Match> tiers[4];
    for (const Entry &e : loaded().list) {
        const auto pre = std::find_if(e.codes.cbegin(), e.codes.cend(), [&](const QString &c) {
            return c.startsWith(q);
        });
        if (pre != e.codes.cend()) {
            tiers[0] << Match{e.emoji, *pre, e.name};
            continue;
        }
        const auto in = std::find_if(e.codes.cbegin(), e.codes.cend(), [&](const QString &c) {
            return c.contains(q);
        });
        if (in != e.codes.cend()) {
            tiers[1] << Match{e.emoji, *in, e.name};
            continue;
        }
        const QString first = e.codes.value(0);
        if (e.name.contains(q)) { // (a word starting with it is contained too)
            tiers[2] << Match{e.emoji, first, e.name};
            continue;
        }
        if (std::any_of(e.keywords.cbegin(), e.keywords.cend(), [&](const QString &k) {
                return k.startsWith(q);
            })) {
            tiers[3] << Match{e.emoji, first, e.name};
        }
    }
    // Starting with it: an exact shortcode first, then shorter ones (":fire" → 🔥), list order otherwise.
    std::stable_sort(tiers[0].begin(), tiers[0].end(), [&](const Match &a, const Match &b) {
        const bool ea = a.code == q;
        const bool eb = b.code == q;
        if (ea != eb) {
            return ea;
        }
        return a.code.size() < b.code.size();
    });
    QList<Match> out;
    for (const auto &tier : tiers) {
        for (const Match &m : tier) {
            if (out.size() >= max) {
                return out;
            }
            out << m;
        }
    }
    return out;
}

QString emojiFor(const QString &code)
{
    return loaded().byCode.value(code.toLower());
}

int triggerStart(const QString &text, int cursor)
{
    cursor = std::clamp(cursor, 0, int(text.size()));
    int i = cursor;
    while (i > 0 && isCodeChar(text.at(i - 1))) {
        --i;
    }
    if (cursor - i < 2 || i == 0 || text.at(i - 1) != u':') {
        return -1;
    }
    const int colon = i - 1;
    if (!isBoundary(text, colon) || inCodeOrLink(text, colon)) {
        return -1;
    }
    return colon;
}

int completedStart(const QString &text, int cursor, QString *emoji)
{
    cursor = std::clamp(cursor, 0, int(text.size()));
    if (cursor < 1 || text.at(cursor - 1) != u':') {
        return -1;
    }
    const int start = triggerStart(text, cursor - 1);
    if (start < 0) {
        return -1;
    }
    const QString found = emojiFor(text.mid(start + 1, cursor - 2 - start));
    if (found.isEmpty()) {
        return -1;
    }
    if (emoji) {
        *emoji = found;
    }
    return start;
}
}

EmojiHelper::EmojiHelper(QObject *parent)
    : QObject(parent)
{
}

QVariantList EmojiHelper::match(const QString &query) const
{
    QVariantList out;
    const auto matches = EmojiShortcodes::match(query);
    for (const EmojiShortcodes::Match &m : matches) {
        out << QVariantMap{{u"emoji"_s, m.emoji}, {u"code"_s, m.code}, {u"name"_s, m.name}};
    }
    return out;
}

QVariantMap EmojiHelper::trigger(const QString &text, int cursor) const
{
    const int start = EmojiShortcodes::triggerStart(text, cursor);
    if (start < 0) {
        return {{u"start"_s, -1}};
    }
    return {{u"start"_s, start}, {u"query"_s, text.mid(start + 1, cursor - start - 1)}};
}

QVariantMap EmojiHelper::completed(const QString &text, int cursor) const
{
    QString emoji;
    const int start = EmojiShortcodes::completedStart(text, cursor, &emoji);
    return {{u"start"_s, start}, {u"emoji"_s, emoji}};
}

void EmojiHelper::soon(const QJSValue &callback)
{
    if (!callback.isCallable()) {
        return;
    }
    QTimer::singleShot(0, this, [callback]() mutable {
        callback.call();
    });
}

#include "moc_emoji.cpp"
