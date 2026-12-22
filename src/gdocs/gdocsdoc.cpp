// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocsdoc.h"
#include "gdocsdiff.h"

#include <QJsonArray>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
namespace
{
QStringList ids(const QJsonObject &el, const QString &key)
{
    QStringList out;
    for (const QJsonValue &v : el.value(key).toArray()) {
        out << v.toString();
    }
    return out;
}
}

QList<QPair<QString, QString>> getParams()
{
    return {{u"includeTabsContent"_s, u"true"_s}, {u"suggestionsViewMode"_s, u"SUGGESTIONS_INLINE"_s}, {u"commentsViewMode"_s, u"COMMENTS_VIEW_MODE_INCLUDED"_s}};
}

Doc readDoc(const QJsonObject &json, const CharOf &charOf)
{
    Doc d;
    const QJsonArray tabs = json.value(u"tabs"_s).toArray();
    const QJsonObject tab = !tabs.isEmpty() && tabs.at(0).toObject().contains(u"documentTab"_s) ? tabs.at(0).toObject().value(u"documentTab"_s).toObject() : json;
    const QJsonArray content = tab.value(u"body"_s).toObject().value(u"content"_s).toArray();
    const auto push = [&](QChar ch, int at, const QJsonObject &el) {
        d.text += ch;
        d.idx << at;
        d.ins << ids(el, u"suggestedInsertionIds"_s);
        d.del << ids(el, u"suggestedDeletionIds"_s);
    };
    static const QStringList others{u"inlineObjectElement"_s, u"person"_s, u"richLink"_s, u"dateElement"_s, u"horizontalRule"_s, u"pageBreak"_s,
                                    u"footnoteReference"_s, u"equation"_s, u"autoText"_s, u"columnBreak"_s, u"dropdown"_s};
    for (const QJsonValue &sev : content) {
        const QJsonObject se = sev.toObject();
        if (!se.contains(u"paragraph"_s)) {
            continue;
        }
        const QJsonObject p = se.value(u"paragraph"_s).toObject();
        const int start = d.text.size();
        for (const QJsonValue &ev : p.value(u"elements"_s).toArray()) {
            const QJsonObject el = ev.toObject();
            const int si = el.value(u"startIndex"_s).toInt();
            if (el.contains(u"textRun"_s)) {
                const QJsonObject tr = el.value(u"textRun"_s).toObject();
                const QString c = tr.value(u"content"_s).toString();
                for (int k = 0; k < c.size(); ++k) {
                    push(c.at(k), si + k, tr);
                }
            } else {
                QJsonObject inner;
                for (const QString &k : others) {
                    if (el.contains(k)) {
                        inner = el.value(k).toObject();
                        break;
                    }
                }
                const QString object = el.value(u"inlineObjectElement"_s).toObject().value(u"inlineObjectId"_s).toString();
                const QChar ch = charOf && !object.isEmpty() ? charOf(object) : QChar();
                for (int at = si; at < el.value(u"endIndex"_s).toInt(); ++at) {
                    if (ch.isNull() && inner.value(u"suggestedInsertionIds"_s).toArray().isEmpty()) {
                        d.hidden.insert(int(d.text.size()));
                    }
                    push(ch.isNull() ? QChar(0xFFFC) : ch, at, inner);
                }
            }
        }
        d.paras << DocPara{start, int(d.text.size()), p.value(u"paragraphStyle"_s).toObject(), p.value(u"bullet"_s).toObject(),
                           se.value(u"startIndex"_s).toInt(), se.value(u"endIndex"_s).toInt()};
    }
    for (int i = 0; i < d.text.size(); ++i) {
        if (!d.ins.at(i).isEmpty() || d.hidden.contains(i)) {
            continue;
        }
        d.committed += d.text.at(i);
        d.cAt << i;
    }
    QHash<int, int> byIndex;
    for (int i = 0; i < d.idx.size(); ++i) {
        byIndex.insert(d.idx.at(i), i);
    }
    const QJsonObject anchors = tab.value(u"commentAnchors"_s).toObject();
    for (const QJsonValue &tv : json.value(u"comments"_s).toArray()) {
        const QJsonObject t = tv.toObject();
        DocComment c;
        c.id = t.value(u"commentId"_s).toString();
        c.status = t.value(u"status"_s).toString() == u"RESOLVED"_s ? u"resolved"_s : u"open"_s;
        c.quote = t.value(u"plainTextQuote"_s).toString();
        for (const QJsonValue &rv : anchors.value(t.value(u"anchorId"_s).toString()).toObject().value(u"ranges"_s).toArray()) {
            const QJsonObject r = rv.toObject();
            if (!r.value(u"segmentId"_s).toString().isEmpty()) {
                continue;
            }
            const int s = r.value(u"startIndex"_s).toInt();
            const int e = r.value(u"endIndex"_s).toInt() - 1;
            if (!byIndex.contains(s) || !byIndex.contains(e)) {
                continue;
            }
            c.ranges << qMakePair(byIndex.value(s), byIndex.value(e) + 1);
        }
        QList<QJsonObject> posts;
        if (t.value(u"headPost"_s).isObject()) {
            posts << t.value(u"headPost"_s).toObject();
        }
        for (const QJsonValue &rv : t.value(u"replies"_s).toArray()) {
            if (rv.isObject()) {
                posts << rv.toObject();
            }
        }
        for (const QJsonObject &p : std::as_const(posts)) {
            const QJsonObject a = p.value(u"author"_s).toObject();
            QString author = a.value(u"displayName"_s).toString();
            if (!a.contains(u"displayName"_s)) {
                author = a.value(u"anonymous"_s).toBool() ? u"Anonymous"_s : QString();
            }
            c.posts << DocPost{p.value(u"postId"_s).toString(), author, a.value(u"me"_s).toBool(), p.value(u"createTime"_s).toString(),
                               p.value(u"content"_s).toString(), p.value(u"commentAction"_s).toString(), p.value(u"deleted"_s).toBool()};
        }
        d.comments << c;
    }
    for (const QJsonValue &sv : json.value(u"suggestions"_s).toArray()) {
        const QJsonObject s = sv.toObject();
        const QJsonObject head = s.value(u"headPost"_s).toObject();
        d.threads.insert(s.value(u"suggestionId"_s).toString(),
                         DocThread{s.value(u"status"_s).toString(u"OPEN"_s), head.value(u"author"_s).toObject().value(u"displayName"_s).toString(), head.value(u"createTime"_s).toString()});
    }
    d.revisionId = json.value(u"revisionId"_s).toString();
    d.title = json.value(u"title"_s).toString();
    d.endIndex = content.isEmpty() ? 1 : content.last().toObject().value(u"endIndex"_s).toInt();
    return d;
}

Doc withoutBlankLines(const Doc &doc, const QString &noteText, const QString &base)
{
    const QStringList mine = lines(doc.committed);
    const QSet<int> extra = unmatched(mine, lines(noteText));
    if (extra.isEmpty()) {
        return doc;
    }
    const QSet<int> isNew = unmatched(mine, lines(base));
    Doc out = doc;
    out.cAt.clear();
    out.committed.clear();
    int k = 0;
    for (int i = 0; i < mine.size(); ++i) {
        const QString &l = mine.at(i);
        const bool blank = l.trimmed().isEmpty() && extra.contains(i) && isNew.contains(i);
        for (int c = 0; c < l.size(); ++c, ++k) {
            const int at = doc.cAt.at(k);
            if (blank) {
                out.hidden.insert(at);
            } else {
                out.cAt << at;
                out.committed += doc.text.at(at);
            }
        }
    }
    return out;
}

QList<DocSuggestion> suggestionsOf(const Doc &doc)
{
    QList<DocSuggestion> out;
    QHash<QString, int> pos;
    const auto get = [&](const QString &id) -> DocSuggestion & {
        if (!pos.contains(id)) {
            pos.insert(id, out.size());
            out << DocSuggestion{id, {}, {}};
        }
        return out[pos.value(id)];
    };
    int c = 0;
    QString open;
    QStringList here; // suggestions with text since the last committed character (a break aside)
    for (int i = 0; i < doc.text.size(); ++i) {
        if (doc.hidden.contains(i)) {
            // A left out break after suggested text counts as part of that suggestion.
            if (!open.isEmpty()) {
                get(open).inserts.last().text += doc.text.at(i);
            }
            continue;
        }
        if (!doc.ins.at(i).isEmpty()) {
            const QString id = doc.ins.at(i).first();
            DocSuggestion &s = get(id);
            if (open == id && !s.inserts.isEmpty() && s.inserts.last().pos == c) {
                s.inserts.last().text += doc.text.at(i);
            } else {
                s.inserts << DocInsertion{c, QString(doc.text.at(i)), here};
            }
            if (!here.contains(id)) {
                here << id;
            }
            open = id;
            for (int k = 1; k < doc.ins.at(i).size(); ++k) {
                get(doc.ins.at(i).at(k));
            }
            continue;
        }
        open.clear();
        for (const QString &id : doc.del.at(i)) {
            DocSuggestion &s = get(id);
            if (!s.deletes.isEmpty() && s.deletes.last().second == c) {
                s.deletes.last().second = c + 1;
            } else {
                s.deletes << qMakePair(c, c + 1);
            }
        }
        ++c;
        if (doc.text.at(i) != u'\n') {
            here.clear(); // paragraphs suggested on both sides of a break follow each other
        }
    }
    return out;
}

int docIndexOf(const Doc &doc, int k)
{
    if (k < doc.cAt.size()) {
        return doc.idx.at(doc.cAt.at(k));
    }
    return doc.endIndex - 1;
}
}
