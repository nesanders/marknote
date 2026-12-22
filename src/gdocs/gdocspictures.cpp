// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocspictures.h"

#include <QDateTime>
#include <QRegularExpression>

#include <cmath>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
namespace
{
constexpr ushort First = 0xE000;
constexpr ushort Last = 0xF8FF;
constexpr qint64 KeepMs = 10 * 60 * 1000; // a picture cut in the Doc can be pasted again this long

using Shapes = QList<QPair<QString, double>>; ///< object id, its width by its height (0: not a picture)

struct Objects {
    Shapes inText;
    Shapes around; ///< not in the running text
    bool has(const QString &id) const
    {
        return isIn(inText, id) || isIn(around, id);
    }
    double ratio(const QString &id) const
    {
        for (const Shapes *shapes : {&inText, &around}) {
            for (const auto &[i, r] : *shapes) {
                if (i == id) {
                    return r;
                }
            }
        }
        return 0;
    }
    static bool isIn(const Shapes &shapes, const QString &id)
    {
        return std::any_of(shapes.begin(), shapes.end(), [&](const auto &s) {
            return s.first == id;
        });
    }
};

double shape(const QJsonObject &properties)
{
    const QJsonObject e = properties.value(u"embeddedObject"_s).toObject();
    const QJsonObject size = e.value(u"size"_s).toObject();
    const double w = size.value(u"width"_s).toObject().value(u"magnitude"_s).toDouble();
    const double h = size.value(u"height"_s).toObject().value(u"magnitude"_s).toDouble();
    return e.contains(u"imageProperties"_s) && w > 0 && h > 0 ? std::round(w / h * 100) / 100 : 0;
}

void walk(const QJsonArray &content, const QJsonObject &tab, Shapes &into, Shapes &around)
{
    const auto add = [](Shapes &shapes, const QString &id, double ratio) {
        if (!id.isEmpty() && !Objects::isIn(shapes, id)) {
            shapes << qMakePair(id, ratio);
        }
    };
    for (const QJsonValue &sev : content) {
        const QJsonObject se = sev.toObject();
        const QJsonObject p = se.value(u"paragraph"_s).toObject();
        for (const QJsonValue &ev : p.value(u"elements"_s).toArray()) {
            const QString id = ev.toObject().value(u"inlineObjectElement"_s).toObject().value(u"inlineObjectId"_s).toString();
            add(into, id, shape(tab.value(u"inlineObjects"_s).toObject().value(id).toObject().value(u"inlineObjectProperties"_s).toObject()));
        }
        for (const QJsonValue &iv : p.value(u"positionedObjectIds"_s).toArray()) {
            const QString id = iv.toString();
            add(around, id, shape(tab.value(u"positionedObjects"_s).toObject().value(id).toObject().value(u"positionedObjectProperties"_s).toObject()));
        }
        for (const QJsonValue &row : se.value(u"table"_s).toObject().value(u"tableRows"_s).toArray()) {
            for (const QJsonValue &cell : row.toObject().value(u"tableCells"_s).toArray()) {
                walk(cell.toObject().value(u"content"_s).toArray(), tab, around, around);
            }
        }
    }
}

Objects objectsOf(const QJsonObject &json)
{
    const QJsonObject first = json.value(u"tabs"_s).toArray().at(0).toObject();
    const QJsonObject tab = first.contains(u"documentTab"_s) ? first.value(u"documentTab"_s).toObject() : json;
    Objects out;
    walk(tab.value(u"body"_s).toObject().value(u"content"_s).toArray(), tab, out.inText, out.around);
    return out;
}

bool alike(double a, double b)
{
    return a > 0 && b > 0 && std::abs(a / b - 1) < 0.03;
}

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &x : v.toArray()) {
        out << x.toString();
    }
    return out;
}
}

Pictures::Pictures(const QJsonObject &link, PictureSource *source, std::function<QString()> now)
    : m_source(source)
    , m_now(std::move(now))
    , m_others(strings(link.value(u"otherImages"_s)))
{
    const QJsonObject images = link.value(u"images"_s).toObject();
    for (auto it = images.begin(); it != images.end(); ++it) {
        const QString key = it.key();
        const QJsonObject e = it.value().toObject();
        if (key.size() != 1 || key.at(0).unicode() < First || key.at(0).unicode() > Last || e.value(u"src"_s).toString().isEmpty()) {
            continue;
        }
        m_entries.insert(key.at(0),
                         Entry{e.value(u"src"_s).toString(),
                               e.value(u"alt"_s).toString(),
                               strings(e.value(u"md5"_s)),
                               strings(e.value(u"objects"_s)),
                               e.value(u"ratio"_s).toDouble(),
                               e.value(u"gone"_s).toString()});
    }
}

QChar Pictures::charOf(const QString &objectId) const
{
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (it->objects.contains(objectId)) {
            return it.key();
        }
    }
    return {};
}

void Pictures::find(const QJsonObject &doc)
{
    const Objects objects = objectsOf(doc);
    Shapes fresh;
    for (const auto &[id, ratio] : objects.inText + objects.around) {
        if (ratio > 0 && charOf(id).isNull() && !m_others.contains(id)) {
            fresh << qMakePair(id, ratio);
        }
    }
    const QString now = m_now();
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        Entry &e = *it;
        QStringList here;
        for (const QString &id : std::as_const(e.objects)) {
            if (objects.has(id)) {
                here << id;
            }
        }
        const bool old = !e.gone.isEmpty() && QDateTime::fromString(e.gone, Qt::ISODateWithMs).msecsTo(QDateTime::fromString(now, Qt::ISODateWithMs)) > KeepMs;
        for (int missing = old ? 0 : std::max(1, int(e.objects.size())) - int(here.size()); missing > 0; --missing) {
            const auto same = std::find_if(fresh.begin(), fresh.end(), [&](const auto &s) {
                return alike(s.second, e.ratio);
            });
            if (same != fresh.end()) {
                here << same->first;
                fresh.erase(same);
            }
        }
        e.objects = here;
        if (!here.isEmpty()) {
            e.gone.clear();
        } else if (old) {
            it = m_entries.erase(it);
            continue;
        } else if (e.gone.isEmpty()) {
            e.gone = now;
        }
        if (!here.isEmpty() && std::none_of(here.begin(), here.end(), [&](const QString &id) {
                return Objects::isIn(objects.inText, id);
            })) {
            m_around.insert(it.key());
        }
        ++it;
    }
    m_others.removeIf([&](const QString &id) {
        return !objects.has(id);
    });
    for (const auto &[id, ratio] : std::as_const(fresh)) {
        m_others << id;
    }
}

void Pictures::assign(const QString &body, const QStringList &texts)
{
    m_chars.clear();
    QStringList found; // sources, in order
    QHash<QString, QString> alts;
    for (const Image &image : project(body).images) {
        if (!alts.contains(image.src)) {
            found << image.src;
            alts.insert(image.src, image.alt);
        }
    }
    const auto newest = [this](const auto &test) {
        QChar out;
        for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
            if (test(*it)) {
                out = it.key();
            }
        }
        return out;
    };
    for (const QString &src : std::as_const(found)) {
        if (m_failed.contains(src)) {
            continue;
        }
        const std::optional<QString> info = m_source ? m_source->info(src) : std::nullopt;
        const QString md5 = info.value_or(QString());
        QChar ch = newest([&](const Entry &e) {
            return e.src == src;
        });
        if (ch.isNull() && !md5.isEmpty()) {
            // The same file under another name: the picture was renamed, or its note moved.
            ch = newest([&](const Entry &e) {
                return e.gone.isEmpty() && e.md5.contains(md5) && !alts.contains(e.src);
            });
        }
        if (ch.isNull() && !info) {
            continue; // shown as its description
        }
        const QStringList before = ch.isNull() ? QStringList() : m_entries.value(ch).md5;
        if (ch.isNull() || (!md5.isEmpty() && !before.isEmpty() && !before.contains(md5) && !m_around.contains(ch))) {
            ch = free(QStringList{body} + texts);
            m_entries.insert(ch, Entry{src, {}, {}, {}, 0, {}});
        }
        Entry &e = m_entries[ch];
        e.src = src;
        e.alt = alts.value(src);
        if (!md5.isEmpty() && !e.md5.contains(md5) && !m_around.contains(ch)) {
            e.md5 = before + QStringList{md5};
        }
        m_chars.insert(src, m_around.contains(ch) ? QString() : QString(ch));
    }
    // Those the note does not have now can come back from the Doc.
    const QList<QChar> all = m_entries.keys();
    for (auto it = all.crbegin(); it != all.crend(); ++it) {
        const QString src = m_entries.value(*it).src;
        if (!m_failed.contains(src) && !m_chars.contains(src)) {
            m_chars.insert(src, m_around.contains(*it) ? QString() : QString(*it));
        }
    }
}

QChar Pictures::free(const QStringList &texts) const
{
    const auto taken = [&](QChar ch) {
        return m_entries.contains(ch) || std::any_of(texts.begin(), texts.end(), [&](const QString &t) {
                   return t.contains(ch);
               });
    };
    // After those in use: a later one is a newer picture.
    const int last = m_entries.isEmpty() ? First - 1 : int(m_entries.lastKey().unicode());
    for (int n = last + 1; n <= Last; ++n) {
        if (!taken(QChar(n))) {
            return QChar(n);
        }
    }
    for (int n = First; n < Last; ++n) {
        if (!taken(QChar(n))) {
            return QChar(n);
        }
    }
    return QChar(Last);
}

QString Pictures::running(const QString &text) const
{
    QString out = text;
    for (const QChar ch : m_around) {
        out.remove(ch);
    }
    return out;
}

QString Pictures::markdown(QChar ch) const
{
    const auto it = m_entries.constFind(ch);
    if (it == m_entries.cend()) {
        return {};
    }
    static const QRegularExpression space(u"\\s"_s);
    return u"!["_s + it->alt + u"]("_s + (it->src.contains(space) ? u'<' + it->src + u'>' : it->src) + u')';
}

Pictures::Upload Pictures::upload(const QString &text, ApiError *error)
{
    QList<QChar> want;
    QStringList srcs;
    for (const QChar ch : text) {
        if (m_entries.contains(ch) && !m_uris.contains(ch) && !want.contains(ch)) {
            want << ch;
            srcs << m_entries.value(ch).src;
        }
    }
    if (want.isEmpty()) {
        return Upload::Ready;
    }
    QHash<QString, QString> uris;
    if (m_source && !m_source->upload(srcs, &uris, error)) {
        return Upload::Failed;
    }
    QList<QChar> missing;
    for (const QChar ch : std::as_const(want)) {
        const QString uri = uris.value(m_entries.value(ch).src);
        if (uri.isEmpty()) {
            missing << ch;
        } else {
            m_uris.insert(ch, uri);
        }
    }
    fail(missing);
    return missing.isEmpty() ? Upload::Ready : Upload::Missing;
}

void Pictures::fail(const QList<QChar> &chars)
{
    for (const QChar ch : chars) {
        m_failed.insert(m_entries.value(ch).src);
        m_uris.remove(ch);
    }
}

void Pictures::insert(QJsonArray &requests, int index, const QString &text) const
{
    const QJsonObject location{{u"index"_s, index}};
    QJsonArray pieces;
    QString run;
    const auto end = [&]() {
        if (!run.isEmpty()) {
            pieces.prepend(QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, location}, {u"text"_s, run}}}});
        }
        run.clear();
    };
    for (const QChar ch : text) {
        if (!m_uris.contains(ch)) {
            run += ch;
            continue;
        }
        end();
        pieces.prepend(QJsonObject{{u"insertInlineImage"_s, QJsonObject{{u"location"_s, location}, {u"uri"_s, m_uris.value(ch)}}}});
    }
    end();
    for (const QJsonValue &piece : std::as_const(pieces)) {
        requests.append(piece);
    }
}

QChar Pictures::sentAs(const QJsonObject &request) const
{
    const QString uri = request.value(u"insertInlineImage"_s).toObject().value(u"uri"_s).toString();
    return uri.isEmpty() ? QChar() : m_uris.key(uri);
}

void Pictures::sent(const QJsonArray &requests, const QJsonObject &answer)
{
    const QJsonArray replies = answer.value(u"replies"_s).toArray();
    for (int i = 0; i < requests.size(); ++i) {
        const QChar ch = sentAs(requests.at(i).toObject());
        const QString id = replies.at(i).toObject().value(u"insertInlineImage"_s).toObject().value(u"objectId"_s).toString();
        if (!ch.isNull() && !id.isEmpty()) {
            m_entries[ch].objects << id;
            m_entries[ch].gone.clear();
        }
    }
}

bool Pictures::refused(const QJsonArray &requests)
{
    QList<QChar> chars;
    for (const QJsonValue &r : requests) {
        const QChar ch = sentAs(r.toObject());
        if (!ch.isNull() && !chars.contains(ch)) {
            chars << ch;
            if (m_source) {
                m_source->refused(m_entries.value(ch).src);
            }
        }
    }
    fail(chars);
    return !chars.isEmpty();
}

void Pictures::keep(QJsonObject &link, const QJsonObject *doc) const
{
    const Objects objects = doc ? objectsOf(*doc) : Objects();
    QJsonObject images;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
        Entry e = *it;
        if (doc) {
            e.objects.removeIf([&](const QString &id) {
                return !objects.has(id);
            });
            for (const QString &id : std::as_const(e.objects)) {
                if (const double ratio = objects.ratio(id); ratio > 0) {
                    e.ratio = ratio;
                    break;
                }
            }
        }
        if (e.objects.isEmpty() && e.gone.isEmpty()) {
            continue; // the note does not have it any more
        }
        QJsonObject o{{u"src"_s, e.src}, {u"objects"_s, QJsonArray::fromStringList(e.objects)}};
        if (!e.alt.isEmpty()) {
            o.insert(u"alt"_s, e.alt);
        }
        if (!e.md5.isEmpty()) {
            o.insert(u"md5"_s, QJsonArray::fromStringList(e.md5));
        }
        if (e.ratio > 0) {
            o.insert(u"ratio"_s, e.ratio);
        }
        if (!e.gone.isEmpty()) {
            o.insert(u"gone"_s, e.gone);
        }
        images.insert(QString(it.key()), o);
    }
    if (images.isEmpty()) {
        link.remove(u"images"_s);
    } else {
        link.insert(u"images"_s, images);
    }
    if (m_others.isEmpty()) {
        link.remove(u"otherImages"_s);
    } else {
        link.insert(u"otherImages"_s, QJsonArray::fromStringList(m_others));
    }
}
}
