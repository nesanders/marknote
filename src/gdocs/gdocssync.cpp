// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocssync.h"
#include "gdocsdiff.h"
#include "gdocsdoc.h"
#include "gdocspictures.h"
#include "gdocsproject.h"
#include "reviewblock.h"
#include "colors.h"
#include "sync/textmerge.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <climits>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
namespace
{
const QJsonObject Mono{{u"fontFamily"_s, u"Roboto Mono"_s}, {u"weight"_s, 400}};
const auto ResetFields = u"bold,italic,strikethrough,link,weightedFontFamily"_s;

QString preset(const QString &list)
{
    if (list == u"number"_s) {
        return u"NUMBERED_DECIMAL_ALPHA_ROMAN"_s;
    }
    if (list == u"check"_s) {
        return u"BULLET_CHECKBOX"_s;
    }
    return u"BULLET_DISC_CIRCLE_SQUARE"_s;
}

QString idFor(const QString &googleId, const QString &prefix, const std::function<bool(const QString &)> &taken)
{
    static const QRegularExpression bad(u"[^A-Za-z0-9_-]"_s);
    QString id = u"g"_s + QString(googleId).replace(bad, u"_"_s);
    if (id.size() > 64) {
        id.truncate(64);
    }
    while (taken(id)) {
        id = Review::newId(prefix);
    }
    return id;
}

/// Whether an error is about this one request (skip it and carry on), not
/// about reaching the Doc at all. A 403 only when it is "not the author"
/// (deleting someone else's thread): any other 403 (the Docs API not
/// enabled, missing permission) must stop the sync and be shown.
bool requestError(const ApiError &e)
{
    static const QRegularExpression notAuthor(u"not the author"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression re(u"Invalid requests|not found"_s, QRegularExpression::CaseInsensitiveOption);
    if (notAuthor.match(e.message).hasMatch()) {
        return true;
    }
    if (e.status == 403 || e.network || e.auth) {
        return false;
    }
    return e.status == 400 || e.status == 404 || re.match(e.message).hasMatch();
}

QJsonObject with(QJsonObject o, const QString &k, const QJsonValue &v)
{
    o.insert(k, v);
    return o;
}

QJsonObject range(int a, int b)
{
    return QJsonObject{{u"startIndex"_s, a}, {u"endIndex"_s, b}};
}

/// Escapes what Markdown would read as syntax: \ ` * _ [ ] < { ~
QString escaped(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (const QChar c : s) {
        if (QStringView(u"\\`*_[]<{~").contains(c)) {
            out += u'\\';
        }
        out += c;
    }
    return out;
}

QJsonObject insertText(int index, const QString &text)
{
    return QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, index}}}, {u"text"_s, text}}}};
}

int paraAt(const Projection &p, int i)
{
    for (int k = 0; k < p.paras.size(); ++k) {
        if (i >= p.paras.at(k).start && i < p.paras.at(k).end) {
            return k;
        }
    }
    return p.paras.size() - 1;
}

/// @p open and @p close: the tags of the colours there, which are on one line each.
QString toMarkdown(const QString &text, const Para &para, const Pictures &pics, const QString &open, const QString &close)
{
    QString out;
    for (const QChar ch : text) {
        if (ch == u'\n') {
            out += close + u'\n' + para.prefix + open;
        } else if (ch == LineBreak) {
            out += close + u'\n' + (!para.cont.isEmpty() ? para.cont : para.kind == u"list"_s ? QString(para.prefix.size(), u' ') : para.kind == u"quote"_s ? u"> "_s : QString()) + open;
        } else if (ch == QChar(0xFFFC)) {
            continue;
        } else if (const QString picture = pics.markdown(ch); !picture.isNull()) {
            out += para.kind == u"code"_s ? QString() : picture;
        } else {
            out += para.code ? QString(ch) : escaped(QString(ch));
        }
    }
    return out;
}

/// The projection index of the break ending the text before committed break i: suggested paragraphs may stand between them.
int ownBreak(const Projection &p, int i)
{
    int pi = paraAt(p, i);
    while (pi > 0 && p.paras.at(pi).suggested) {
        --pi;
    }
    return p.paras.at(pi).end - 1;
}

/// Whole paragraphs inserted before a paragraph (or after the last one) are inserted after
/// the one above instead, as when typed with Enter: they then continue that one, not the
/// heading or list below. Not after code or table rows, except at the end.
Hunk afterParagraphAbove(const Hunk &h, const Projection &p, const Committed &pc)
{
    if (h.from != h.to || h.from == 0 || !h.text.endsWith(u'\n') || pc.text.at(h.from - 1) != u'\n') {
        return h;
    }
    if (h.from < pc.at.size() && p.paras.at(paraAt(p, ownBreak(p, pc.at.at(h.from - 1)))).code) {
        return h;
    }
    return Hunk{h.from - 1, h.from - 1, u'\n' + h.text.chopped(1)};
}

/// The blank line to put after a new paragraph at the end of a line, when text comes right under it.
QString blankUnder(const QString &body, int pos, const Para &para)
{
    static const QRegularExpression nextLine(u"^\\r?\\n([^\\n]*)"_s);
    static const QRegularExpression text(u"[^\\s>]"_s);
    const auto next = nextLine.match(body.mid(pos, 2000));
    if (!next.hasMatch() || !next.captured(1).contains(text)) {
        return {};
    }
    QString marks = para.inCallout ? para.cont : QString();
    while (marks.endsWith(u' ')) {
        marks.chop(1);
    }
    return u'\n' + marks;
}

/// Applies hunks (committed coordinates of the projection) to the Markdown body.
QString noteEdits(const QString &body, const Projection &p, const Committed &pc, const QList<Hunk> &hunks, const Pictures &pics)
{
    QSet<int> deleted;
    for (const Hunk &h : hunks) {
        for (int k = h.from; k < h.to; ++k) {
            deleted.insert(pc.at.at(k));
        }
    }
    QList<QPair<int, int>> ranges;
    QList<int> sortedDeleted(deleted.cbegin(), deleted.cend());
    std::sort(sortedDeleted.begin(), sortedDeleted.end());
    for (const int i : std::as_const(sortedDeleted)) {
        if (p.md1.at(i) > p.md0.at(i)) {
            ranges << qMakePair(p.md0.at(i), p.md1.at(i));
        }
    }
    for (const Wrapper &w : p.wrappers) {
        bool any = false;
        bool all = true;
        for (int i = w.start; i < w.end; ++i) {
            if (p.sugg.at(i).type == u"insert"_s) {
                continue;
            }
            any = true;
            if (!deleted.contains(i)) {
                all = false;
            }
        }
        if (any && all) {
            ranges << w.md;
        }
    }
    std::stable_sort(ranges.begin(), ranges.end(), [](const auto &a, const auto &b) {
        return a.first < b.first;
    });
    struct Edit {
        int start, end;
        QString text;
    };
    QList<Edit> edits;
    for (const auto &r : std::as_const(ranges)) {
        if (!edits.isEmpty() && r.first <= edits.last().end) {
            edits.last().end = std::max(edits.last().end, r.second);
        } else {
            edits << Edit{r.first, r.second, {}};
        }
    }
    const qsizetype cuts = edits.size();
    struct Insert {
        int i;
        QString text;
        int para;
    };
    QList<Insert> inserts;
    for (const Hunk &hunk : hunks) {
        if (hunk.text.isEmpty()) {
            continue;
        }
        const Hunk h = afterParagraphAbove(hunk, p, pc);
        const int i = h.from < pc.at.size() ? pc.at.at(h.from) : int(p.text.size()) - 1;
        const int own = p.text.at(i) == u'\n' ? ownBreak(p, i) : i;
        // Text goes on the line it was typed on, new paragraphs after the suggested ones.
        const int cut = own == i ? int(h.text.size()) : int(QString(h.text + u'\n').indexOf(u'\n'));
        if (cut) {
            inserts << Insert{own, h.text.left(cut), paraAt(p, own)};
        }
        if (cut < h.text.size()) {
            inserts << Insert{i, h.text.mid(cut), paraAt(p, own)};
        }
    }
    const QList<Colors::Span> colors = Colors::spans(body);
    const auto isCut = [&, cut = edits](int at) {
        return std::any_of(cut.cbegin(), cut.cend(), [at](const Edit &e) {
            return e.start <= at && at < e.end;
        });
    };
    for (const Insert &ins : std::as_const(inserts)) {
        const int pos = p.md0.at(ins.i);
        const Para &para = p.paras.at(ins.para);
        QString open;
        QString close;
        for (const Colors::Span &m : colors) {
            if (m.from <= pos && pos < m.to && !isCut(m.start)) {
                open += QStringView(body).mid(m.start, m.from - m.start);
                close.prepend(QStringView(body).mid(m.to, m.end - m.to));
            }
        }
        QString md = toMarkdown(ins.text, para, pics, open, close);
        // New paragraphs right above text (under a heading or a title without a blank line): one there, or they would be one with it.
        if (md.contains(u'\n') && !para.code && para.kind != u"list"_s) {
            md += blankUnder(body, pos, para);
        }
        bool merged = false;
        for (qsizetype i = 0; i < cuts; ++i) {
            Edit &e = edits[i];
            if (e.start <= pos && pos < e.end) {
                e.text += md;
                merged = true;
                break;
            }
        }
        if (!merged) {
            edits << Edit{pos, pos, md};
        }
    }
    std::stable_sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) {
        return a.start != b.start ? a.start > b.start : a.end > b.end;
    });
    QString out = body;
    for (const Edit &e : std::as_const(edits)) {
        out = out.left(e.start) + e.text + out.mid(e.end);
    }
    return colors.isEmpty() ? out : Colors::withoutEmpty(out);
}

/// Committed range → note ranges, one per run of consecutive Markdown characters.
QList<QPair<int, int>> noteRuns(const Projection &p, const Committed &pc, int from, int to)
{
    QList<QPair<int, int>> runs;
    QList<int> paras;
    for (int k = from; k < to; ++k) {
        const int i = pc.at.at(k);
        if (p.text.at(i) == u'\n' || p.text.at(i) == LineBreak) {
            continue;
        }
        const int pa = paraAt(p, i);
        if (!runs.isEmpty() && runs.last().second == p.md0.at(i) && paras.last() == pa) {
            runs.last().second = p.md1.at(i);
        } else {
            runs << qMakePair(p.md0.at(i), p.md1.at(i));
            paras << pa;
        }
    }
    return runs;
}

/// The note's id of a Doc suggestion.
using NoteId = std::function<QString(const QString &)>;

/// Adds one suggested insertion of the Doc: its paragraphs as paragraphs where the note can show them so, else with spaces.
std::optional<QString> pullInsertion(const QString &body, const Projection &p, const Committed &pc, const DocInsertion &ins, const QString &id, const NoteId &noteId, const Pictures &pics)
{
    const auto md = [&pics](const QString &t) {
        QString out;
        for (const QChar ch : t) {
            const QString picture = pics.markdown(ch);
            out += picture.isNull() ? escaped(QString(ch)) : picture;
        }
        return out.replace(u"++}"_s, u"++\\}"_s);
    };
    const int k = ins.pos;
    QString text = ins.text;
    text.remove(QChar(0xFFFC)).replace(LineBreak, u' ');
    if (text.trimmed().isEmpty()) {
        return std::nullopt;
    }
    QStringList parts = text.split(u'\n');
    int at = k < pc.at.size() ? pc.at.at(k) : int(p.text.size()) - 1;
    QStringList paragraphs;
    if (parts.size() > 1) {
        // Before a paragraph ("New\n"), or at the end of one ("\nNew").
        const bool before = k > 0 && parts.last().trimmed().isEmpty() && pc.text.at(k - 1) == u'\n';
        const int end = before ? pc.at.at(k - 1) : p.text.at(at) == u'\n' ? at : -1;
        if (end >= 0 && !p.paras.at(paraAt(p, ownBreak(p, end))).code) {
            at = end;
            if (before) {
                parts.prepend(QString());
            }
            for (const QString &t : parts.mid(1)) {
                if (!t.trimmed().isEmpty()) {
                    paragraphs << u"{++"_s + md(t.trimmed()) + u"++}{#"_s + id + u'}';
                }
            }
            parts = parts.mid(0, 1);
        } else {
            static const QRegularExpression spaces(u" {2,}"_s);
            parts = {parts.join(u' ').replace(spaces, u" "_s)};
        }
    }
    const int own = p.text.at(at) == u'\n' ? ownBreak(p, at) : at;
    // Among the suggestions already there, in the Doc's order: after the last one it follows.
    QStringList follows;
    for (const QString &g : ins.after) {
        follows << noteId(g);
    }
    int prior = -1;
    int first = own;
    while (first > 0 && p.sugg.at(first - 1).type == u"insert"_s) {
        --first;
    }
    for (int i = first; i < at; ++i) {
        if (p.sugg.at(i).type == u"insert"_s && follows.contains(p.sugg.at(i).id)) {
            prior = i;
        }
    }
    QString out = body;
    if (!paragraphs.isEmpty()) {
        const Para &above = p.paras.at(paraAt(p, prior >= own ? prior : own));
        const QString gap = above.kind == u"list"_s || above.inCallout ? u'\n' + above.prefix : u"\n\n"_s;
        const int from = p.md0.at(above.end - 1);
        out.insert(from, gap + paragraphs.join(gap) + (above.kind == u"list"_s ? QString() : blankUnder(body, from, above)));
    }
    if (!parts.first().isEmpty()) {
        int on = p.md0.at(own);
        // Outside the markers there, never in one: after the last it follows, or before the first or the deleted text it replaces.
        for (const Wrapper &w : p.wrappers) {
            if ((prior >= 0 ? w.end == prior + 1 : w.start == first) && (QStringView(body).mid(w.md.first().first).startsWith(u"{++") || QStringView(body).mid(w.md.first().first).startsWith(u"{--"))) {
                on = prior >= 0 ? w.md.last().second : w.md.first().first;
                break;
            }
        }
        const auto r = Review::wrapSuggestion(out, on, on, md(parts.first()), id);
        if (r) {
            out = *r;
        } else if (paragraphs.isEmpty()) {
            return std::nullopt;
        }
    }
    return out;
}

std::optional<QString> pullSuggestion(const QString &body, const DocSuggestion &s, const QString &id, const NoteId &noteId, const Pictures &pics)
{
    struct Item {
        bool del;
        QPair<int, int> d;
        DocInsertion ins;
        int key() const
        {
            return del ? d.first : ins.pos;
        }
    };
    QList<Item> items;
    for (const auto &d : s.deletes) {
        items << Item{true, d, {}};
    }
    for (const auto &x : s.inserts) {
        items << Item{false, {}, x};
    }
    std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        return a.key() > b.key();
    });
    QString out = body;
    bool placed = false;
    for (const Item &it : std::as_const(items)) {
        const Projection p = project(out, pics.chars());
        const Committed pc = committed(p);
        if (it.del) {
            QList<QPair<int, int>> runs = noteRuns(p, pc, it.d.first, it.d.second);
            std::reverse(runs.begin(), runs.end());
            for (const auto &[a, b] : std::as_const(runs)) {
                if (const auto r = Review::wrapSuggestion(out, a, b, QString(), id)) {
                    out = *r;
                    placed = true;
                }
            }
        } else {
            if (const auto r = pullInsertion(out, p, pc, it.ins, id, noteId, pics)) {
                out = *r;
                placed = true;
            }
        }
    }
    if (!placed) {
        return std::nullopt;
    }
    return out;
}

QString pullAnchor(const QString &body, const Doc &doc, const DocComment &g, const QString &id, const Pictures &pics)
{
    QHash<int, int> cIndex;
    for (int k = 0; k < doc.cAt.size(); ++k) {
        cIndex.insert(doc.cAt.at(k), k);
    }
    QString out = body;
    QList<QPair<int, int>> ranges;
    for (const auto &r : g.ranges) {
        QList<int> ks;
        for (int i = r.first; i < r.second; ++i) {
            if (cIndex.contains(i)) {
                ks << cIndex.value(i);
            }
        }
        if (!ks.isEmpty()) {
            ranges << qMakePair(ks.first(), ks.last() + 1);
        }
    }
    std::reverse(ranges.begin(), ranges.end());
    for (const auto &[from, to] : std::as_const(ranges)) {
        const Projection p = project(out, pics.chars());
        const Committed pc = committed(p);
        QList<QPair<int, int>> byLine;
        for (const auto &r : noteRuns(p, pc, from, to)) {
            if (!byLine.isEmpty() && !out.mid(byLine.last().second, r.first - byLine.last().second).contains(u'\n')) {
                byLine.last().second = r.second;
            } else {
                byLine << r;
            }
        }
        std::reverse(byLine.begin(), byLine.end());
        for (const auto &[a, b] : std::as_const(byLine)) {
            if (const auto w = Review::wrapAnchor(out, a, b, id)) {
                out = w->body;
            }
        }
    }
    return out;
}

QList<QPair<int, int>> docRanges(const Doc &doc, int from, int to)
{
    QList<QPair<int, int>> out;
    for (int k = from; k < to; ++k) {
        const int d = doc.idx.at(doc.cAt.at(k));
        if (!out.isEmpty() && out.last().second == d) {
            out.last().second = d + 1;
        } else {
            out << qMakePair(d, d + 1);
        }
    }
    return out;
}

QJsonArray textRequests(const Doc &doc, QList<Hunk> hunks, const Pictures &pics)
{
    QJsonArray reqs;
    std::stable_sort(hunks.begin(), hunks.end(), [](const Hunk &a, const Hunk &b) {
        return a.from > b.from;
    });
    for (const Hunk &h : std::as_const(hunks)) {
        QList<QPair<int, int>> rs = docRanges(doc, h.from, h.to);
        std::reverse(rs.begin(), rs.end());
        for (const auto &[a, b] : std::as_const(rs)) {
            reqs.append(QJsonObject{{u"deleteContentRange"_s, QJsonObject{{u"range"_s, range(a, b)}}}});
        }
        if (h.text.isEmpty()) {
            continue;
        }
        // At the end of a paragraph with suggested paragraphs after it: text goes on its line, new paragraphs after them.
        int line = -1;
        if (h.from < doc.committed.size() && doc.committed.at(h.from) == u'\n') {
            for (int i = h.from ? doc.cAt.at(h.from - 1) + 1 : 0; i < doc.cAt.at(h.from) && line < 0; ++i) {
                if (!doc.ins.at(i).isEmpty() && doc.text.at(i) == u'\n') {
                    line = i;
                }
            }
        }
        const int cut = line < 0 ? 0 : int(QString(h.text + u'\n').indexOf(u'\n'));
        if (cut < h.text.size()) {
            pics.insert(reqs, docIndexOf(doc, h.from), h.text.mid(cut));
        }
        if (cut) {
            pics.insert(reqs, doc.idx.at(line), h.text.left(cut));
        }
    }
    return reqs;
}

QSet<int> touchedParas(const Projection &p, const Committed &pc, const QList<Hunk> &hunks)
{
    QSet<int> out;
    int shift = 0;
    for (const Hunk &h : hunks) {
        const int a = h.from + shift;
        const int b = a + h.text.size();
        for (int k = std::max(0, a - 1); k <= std::min(int(pc.at.size()) - 1, b); ++k) {
            const int i = pc.at.at(k);
            for (int pi = 0; pi < p.paras.size(); ++pi) {
                if (i >= p.paras.at(pi).start && i < p.paras.at(pi).end) {
                    out.insert(pi);
                    while (pi > 0 && p.paras.at(pi).suggested) {
                        out.insert(--pi); // this break ends the text above
                    }
                    break;
                }
            }
        }
        shift += int(h.text.size()) - (h.to - h.from);
    }
    return out;
}

/// Styles for paragraphs (all when @p only is null), the Doc's committed text being pc.text.
QJsonArray styleRequests(const Doc &doc, const Projection &p, const Committed &pc, const QSet<int> *only)
{
    QJsonArray reqs;
    if (doc.committed != pc.text) {
        return reqs;
    }
    QHash<int, int> cOf;
    for (int k = 0; k < pc.at.size(); ++k) {
        cOf.insert(pc.at.at(k), k);
    }
    const auto listRun = [&](int pi) {
        int a = pi;
        int b = pi;
        while (a > 0 && p.paras.at(a - 1).kind == u"list"_s && p.paras.at(a - 1).list == p.paras.at(pi).list) {
            --a;
        }
        while (b < p.paras.size() - 1 && p.paras.at(b + 1).kind == u"list"_s && p.paras.at(b + 1).list == p.paras.at(pi).list) {
            ++b;
        }
        return qMakePair(a, b);
    };
    QSet<int> selected;
    for (int pi = 0; pi < p.paras.size(); ++pi) {
        if (only && !only->contains(pi)) {
            continue;
        }
        selected.insert(pi);
        if (p.paras.at(pi).kind == u"list"_s) {
            const auto [a, b] = listRun(pi);
            for (int k = a; k <= b; ++k) {
                selected.insert(k);
            }
        }
    }
    struct R {
        int start, nl;
        QList<int> ks;
    };
    const auto rangeOf = [&](const Para &para) -> std::optional<R> {
        if (para.suggested) {
            return std::nullopt;
        }
        QList<int> ks;
        for (int i = para.start; i < para.end; ++i) {
            if (cOf.contains(i)) {
                ks << cOf.value(i);
            }
        }
        if (ks.isEmpty()) {
            return std::nullopt;
        }
        int nl = docIndexOf(doc, ks.last());
        if (!cOf.contains(para.end - 1)) {
            // Its break is a suggestion's: the paragraph's end in the Doc.
            int end = nl + 2;
            for (const DocPara &dp : doc.paras) {
                if (nl >= dp.startIndex && nl < dp.endIndex) {
                    end = dp.endIndex;
                    break;
                }
            }
            nl = end - 1;
        }
        return R{docIndexOf(doc, ks.first()), nl, ks};
    };
    const auto spanRequests = [&](const Para &para) {
        for (const Span &s : p.spans) {
            if (s.start < para.start || s.end > para.end) {
                continue;
            }
            QList<int> ks;
            for (int i = s.start; i < s.end; ++i) {
                if (cOf.contains(i)) {
                    ks << cOf.value(i);
                }
            }
            if (ks.isEmpty()) {
                continue;
            }
            QJsonObject style;
            QStringList fields;
            if (s.style.bold) {
                style.insert(u"bold"_s, true);
                fields << u"bold"_s;
            }
            if (s.style.italic) {
                style.insert(u"italic"_s, true);
                fields << u"italic"_s;
            }
            if (s.style.strike) {
                style.insert(u"strikethrough"_s, true);
                fields << u"strikethrough"_s;
            }
            if (s.style.code) {
                style.insert(u"weightedFontFamily"_s, Mono);
                fields << u"weightedFontFamily"_s;
            }
            if (!s.style.link.isEmpty()) {
                style.insert(u"link"_s, QJsonObject{{u"url"_s, s.style.link}});
                fields << u"link"_s;
            }
            if (fields.isEmpty()) {
                continue;
            }
            for (const auto &[a, b] : docRanges(doc, ks.first(), ks.last() + 1)) {
                reqs.append(QJsonObject{{u"updateTextStyle"_s, QJsonObject{{u"range"_s, range(a, b)}, {u"textStyle"_s, style}, {u"fields"_s, fields.join(u',')}}}});
            }
        }
    };
    QList<int> order(selected.cbegin(), selected.cend());
    std::sort(order.begin(), order.end(), std::greater<int>());
    QSet<int> done;
    for (const int pi : std::as_const(order)) {
        if (done.contains(pi)) {
            continue;
        }
        const Para &para = p.paras.at(pi);
        const auto r = rangeOf(para);
        if (!r) {
            continue;
        }
        if (r->nl > r->start) {
            reqs.append(QJsonObject{{u"updateTextStyle"_s, QJsonObject{{u"range"_s, range(r->start, r->nl)}, {u"textStyle"_s, QJsonObject()}, {u"fields"_s, ResetFields}}}});
        }
        if (para.code && r->nl > r->start) {
            reqs.append(QJsonObject{{u"updateTextStyle"_s,
                                     QJsonObject{{u"range"_s, range(r->start, r->nl)}, {u"textStyle"_s, QJsonObject{{u"weightedFontFamily"_s, Mono}}}, {u"fields"_s, u"weightedFontFamily"_s}}}});
        }
        spanRequests(para);
        QJsonObject pstyle{{u"namedStyleType"_s, para.kind == u"heading"_s ? u"HEADING_%1"_s.arg(para.level) : u"NORMAL_TEXT"_s}};
        if (para.kind == u"quote"_s) {
            pstyle.insert(u"indentStart"_s, QJsonObject{{u"magnitude"_s, 36}, {u"unit"_s, u"PT"_s}});
        }
        reqs.append(QJsonObject{{u"updateParagraphStyle"_s, QJsonObject{{u"range"_s, range(r->start, r->nl + 1)}, {u"paragraphStyle"_s, pstyle}, {u"fields"_s, u"namedStyleType,indentStart"_s}}}});
        bool docBullet = false;
        for (const DocPara &dp : doc.paras) {
            if (r->nl >= dp.startIndex && r->nl < dp.endIndex) {
                docBullet = !dp.bullet.isEmpty();
                break;
            }
        }
        if (para.kind != u"list"_s) {
            if (docBullet) {
                reqs.append(QJsonObject{{u"deleteParagraphBullets"_s, QJsonObject{{u"range"_s, range(r->start, r->nl + 1)}}}});
            }
            done.insert(pi);
            continue;
        }
        const int a = listRun(pi).first;
        const auto first = rangeOf(p.paras.at(a));
        if (!first) {
            continue;
        }
        reqs.append(QJsonObject{{u"deleteParagraphBullets"_s, QJsonObject{{u"range"_s, range(first->start, r->nl + 1)}}}});
        int tabs = 0;
        for (int k = pi; k >= a; --k) {
            const Para &kp = p.paras.at(k);
            const auto kr = rangeOf(kp);
            if (!kr) {
                continue;
            }
            if (k != pi) {
                if (kr->nl > kr->start) {
                    reqs.append(QJsonObject{{u"updateTextStyle"_s, QJsonObject{{u"range"_s, range(kr->start, kr->nl)}, {u"textStyle"_s, QJsonObject()}, {u"fields"_s, ResetFields}}}});
                }
                spanRequests(kp);
                reqs.append(QJsonObject{{u"updateParagraphStyle"_s,
                                         QJsonObject{{u"range"_s, range(kr->start, kr->nl + 1)},
                                                     {u"paragraphStyle"_s, QJsonObject{{u"namedStyleType"_s, u"NORMAL_TEXT"_s}}},
                                                     {u"fields"_s, u"namedStyleType,indentStart"_s}}}});
            }
            if (kp.level > 0) {
                reqs.append(QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, kr->start}}}, {u"text"_s, QString(kp.level, u'\t')}}}});
                tabs += kp.level;
            }
            done.insert(k);
        }
        reqs.append(QJsonObject{{u"createParagraphBullets"_s, QJsonObject{{u"range"_s, range(first->start, r->nl + 1 + tabs)}, {u"bulletPreset"_s, preset(para.list)}}}});
    }
    return reqs;
}

/// An insertion (its index and text) placed among the Doc's suggestions at the same place: after the last of those the note has it after.
QPair<int, QString> amongSuggestions(const Doc &doc, int k, const QStringList &after, const QString &text)
{
    const auto isAfter = [&](int i) {
        const QStringList &ins = doc.ins.at(i);
        return std::any_of(ins.begin(), ins.end(), [&](const QString &g) {
            return after.contains(g);
        });
    };
    const int end = k < doc.cAt.size() ? doc.cAt.at(k) : int(doc.text.size());
    int first = -1;
    int prior = -1;
    for (int i = k ? doc.cAt.at(k - 1) + 1 : 0; i < end; ++i) {
        if (doc.ins.at(i).isEmpty()) {
            continue;
        }
        if (first < 0) {
            first = i;
        }
        if (isAfter(i)) {
            prior = i;
        }
    }
    // Suggested paragraphs can also stand below the break ("New\n" before the next paragraph).
    if (text.startsWith(u'\n') && k < doc.committed.size() && doc.committed.at(k) == u'\n') {
        int below = -1;
        for (int i = end + 1; i < doc.text.size() && (!doc.ins.at(i).isEmpty() || doc.hidden.contains(i)); ++i) {
            if (doc.text.at(i) == u'\n' && isAfter(i)) {
                below = i;
            }
        }
        if (below >= 0) {
            return {doc.idx.at(below) + 1, text.mid(1) + u'\n'};
        }
    }
    if (prior >= 0) {
        return {doc.idx.at(prior) + 1, text};
    }
    return {first >= 0 ? doc.idx.at(first) : docIndexOf(doc, k), text};
}

QJsonArray suggestionRequests(const Doc &doc, const Projection &p, const QString &id, const std::function<QStringList(const QString &)> &googleIds, const Pictures &pics)
{
    QList<int> before;
    int c = 0;
    for (int i = 0; i < p.text.size(); ++i) {
        before << c;
        if (p.sugg.at(i).type != u"insert"_s) {
            ++c;
        }
    }
    struct Item {
        int at;
        bool del;
        QString text;
        int from, to;
        QStringList after;
    };
    QList<Item> items;
    int i = 0;
    while (i < p.text.size()) {
        const Sugg &s = p.sugg.at(i);
        if (s.type.isEmpty() || s.id != id) {
            ++i;
            continue;
        }
        int j = i;
        while (j < p.text.size() && p.sugg.at(j).id == id && p.sugg.at(j).type == s.type) {
            ++j;
        }
        if (s.type == u"insert"_s) {
            QStringList after;
            for (int b = i - 1; b >= 0 && p.sugg.at(b).type == u"insert"_s; --b) {
                after << googleIds(p.sugg.at(b).id);
            }
            items << Item{before.at(i), false, p.text.mid(i, j - i), 0, 0, after};
        } else {
            items << Item{before.at(i), true, {}, before.at(i), before.at(j - 1) + 1, {}};
        }
        i = j;
    }
    std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        // From the end; a deletion before the insertion in front of it, or it would take that text.
        return a.at != b.at ? a.at > b.at : a.del && !b.del;
    });
    QJsonArray reqs;
    for (const Item &it : std::as_const(items)) {
        if (it.del) {
            QList<QPair<int, int>> rs = docRanges(doc, it.from, it.to);
            std::reverse(rs.begin(), rs.end());
            for (const auto &[a, b] : std::as_const(rs)) {
                reqs.append(QJsonObject{{u"deleteContentRange"_s, QJsonObject{{u"range"_s, range(a, b)}}}});
            }
        } else {
            const auto [index, text] = amongSuggestions(doc, it.at, it.after, it.text);
            pics.insert(reqs, index, text);
        }
    }
    return reqs;
}

std::optional<QJsonObject> anchorRange(const Doc &doc, const Projection &p, const Committed &pc, const QString &id)
{
    QHash<int, int> cOf;
    for (int k = 0; k < pc.at.size(); ++k) {
        cOf.insert(pc.at.at(k), k);
    }
    QList<int> ks;
    for (const Anchor &a : p.anchors) {
        if (a.id != id) {
            continue;
        }
        for (int i = a.start; i < a.end; ++i) {
            if (cOf.contains(i)) {
                ks << cOf.value(i);
            }
        }
    }
    if (ks.isEmpty()) {
        return std::nullopt;
    }
    std::sort(ks.begin(), ks.end());
    return range(docIndexOf(doc, ks.first()), docIndexOf(doc, ks.last()) + 1);
}

/// JSON.stringify of a string (as JavaScript escapes it), so signatures match the web app's.
QString jsString(const QString &s)
{
    QString out = u"\""_s;
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        const char16_t u = c.unicode();
        if (u == u'"') {
            out += u"\\\""_s;
        } else if (u == u'\\') {
            out += u"\\\\"_s;
        } else if (u == u'\b') {
            out += u"\\b"_s;
        } else if (u == u'\f') {
            out += u"\\f"_s;
        } else if (u == u'\n') {
            out += u"\\n"_s;
        } else if (u == u'\r') {
            out += u"\\r"_s;
        } else if (u == u'\t') {
            out += u"\\t"_s;
        } else if (u < 0x20 || (c.isSurrogate() && !(c.isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate()) && !(c.isLowSurrogate() && i > 0 && s.at(i - 1).isHighSurrogate()))) {
            out += u"\\u"_s + QStringLiteral("%1").arg(int(u), 4, 16, QLatin1Char('0'));
        } else {
            out += c;
        }
    }
    return out + u'"';
}

QString signature(const QStringList &texts, int deleted)
{
    QStringList parts;
    for (const QString &t : texts) {
        parts << jsString(t);
    }
    return u"[["_s + parts.join(u',') + u"],"_s + QString::number(deleted) + u']';
}

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &x : v.toArray()) {
        out << x.toString();
    }
    return out;
}

QString squash(QString t)
{
    return t.remove(QChar(0xFFFC)).simplified();
}

using SigOf = QString (*)(const QStringList &, int);

/// A suggestion's content, comparable between the note and the Doc: its inserted texts
/// (runs of spaces and line breaks as one space, none at the ends) and how many characters
/// it deletes. The same string as sigOf in web/src/gdocs/sync.js (notes are shared).
QString sigOf(const QStringList &inserts, int deleted)
{
    QStringList texts;
    for (const QString &t : inserts) {
        if (const QString x = squash(t); !x.isEmpty()) {
            texts << x;
        }
    }
    return signature(texts, deleted);
}

/// A stored sig (older ones kept the spaces) as sigOf writes it now.
QString normalSig(const QString &sig)
{
    const QJsonArray a = QJsonDocument::fromJson(sig.toUtf8()).array();
    return a.size() == 2 ? sigOf(strings(a.at(0)), a.at(1).toInt()) : sig;
}

/// Like sigOf, with the paragraph breaks: before each new paragraph, wherever the Doc has them (blank lines do not count).
QString shapeOf(const QStringList &inserts, int deleted)
{
    QStringList texts;
    for (const QString &t : inserts) {
        QStringList parts = t.split(u'\n');
        for (QString &x : parts) {
            x = squash(x);
        }
        const bool own = parts.size() > 1 && (parts.first().isEmpty() || parts.last().isEmpty());
        parts.removeAll(QString());
        if (!parts.isEmpty()) {
            texts << (own ? u"\n"_s : QString()) + parts.join(u'\n');
        }
    }
    return signature(texts, deleted);
}

/// The note's side of sigOf for suggestion id (empty when the note has no markers for it).
QString noteSig(const Projection &p, const QString &id, SigOf of = sigOf)
{
    QStringList inserts;
    int deleted = 0;
    bool found = false;
    QString prev;
    for (int i = 0; i < p.text.size(); ++i) {
        const Sugg s = i < p.sugg.size() ? p.sugg.at(i) : Sugg();
        if (s.type.isEmpty() || s.id != id) {
            prev.clear();
            continue;
        }
        found = true;
        if (s.type == u"insert"_s) {
            if (prev == u"insert"_s) {
                inserts.last() += p.text.at(i);
            } else {
                inserts << QString(p.text.at(i));
            }
        } else {
            ++deleted;
        }
        prev = s.type;
    }
    return found ? of(inserts, deleted) : QString();
}

/// The Doc's side of sigOf for these suggestion ids.
QString docSig(const QHash<QString, DocSuggestion> &inDoc, const QStringList &gids, SigOf of = sigOf)
{
    QList<DocInsertion> ins;
    int deleted = 0;
    for (const QString &g : gids) {
        const DocSuggestion s = inDoc.value(g);
        ins << s.inserts;
        for (const auto &d : s.deletes) {
            deleted += d.second - d.first;
        }
    }
    std::stable_sort(ins.begin(), ins.end(), [](const auto &a, const auto &b) {
        return a.pos < b.pos;
    });
    QStringList texts;
    for (const auto &x : std::as_const(ins)) {
        texts << x.text;
    }
    return of(texts, deleted);
}

/// Where a suggestion's insertions stand: the committed positions, for comparing (docPlaces).
QList<int> notePlaces(const Projection &p, const QString &id)
{
    QList<int> out;
    int c = 0;
    for (int i = 0; i < p.text.size(); ++i) {
        if (p.sugg.at(i).type != u"insert"_s) {
            ++c;
        } else if (p.sugg.at(i).id == id && !(i > 0 && p.sugg.at(i - 1).type == u"insert"_s && p.sugg.at(i - 1).id == id)) {
            out << c;
        }
    }
    return out;
}

/// The Doc's side of notePlaces: "New\n" before a paragraph is "\nNew" after the one above.
QList<int> docPlaces(const Doc &doc, const QHash<QString, DocSuggestion> &inDoc, const QStringList &gids)
{
    static const QRegularExpression breakAtEnd(u"\\n\\s*$"_s);
    QList<int> out;
    for (const QString &g : gids) {
        for (const DocInsertion &x : inDoc.value(g).inserts) {
            if (x.text.trimmed().isEmpty()) {
                continue;
            }
            const bool above = x.pos > 0 && breakAtEnd.match(x.text).hasMatch() && doc.committed.at(x.pos - 1) == u'\n';
            out << (above ? x.pos - 1 : x.pos);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

/// The suggestion's markers with another id.
QString renameSuggestion(QString body, const QString &id, const QString &to)
{
    QList<Review::Mark> marks;
    for (const Review::Mark &m : Review::parseMarks(body)) {
        if (m.type != u"comment"_s && m.id == id) {
            marks << m;
        }
    }
    std::sort(marks.begin(), marks.end(), [](const Review::Mark &a, const Review::Mark &b) {
        return a.start > b.start;
    });
    const QString tail = u"{#"_s + id + u'}';
    for (const Review::Mark &m : std::as_const(marks)) {
        if (body.mid(m.end - tail.size(), tail.size()) == tail) {
            body.replace(m.end - tail.size(), tail.size(), u"{#"_s + to + u'}');
        }
    }
    return body;
}

/// The characters of pictures in the note's suggested text that the Doc may not have yet.
QString unsentPictures(const Projection &p, const QJsonObject &data)
{
    QString out;
    if (p.images.isEmpty()) {
        return out;
    }
    const QJsonObject all = data.value(u"suggestions"_s).toObject();
    QHash<QString, bool> resend; // suggestion → whether it goes to the Doc
    for (int i = 0; i < p.text.size(); ++i) {
        const Sugg &s = p.sugg.at(i);
        if (s.type != u"insert"_s) {
            continue;
        }
        if (!resend.contains(s.id)) {
            const QJsonObject entry = all.value(s.id).toObject();
            resend.insert(s.id, entry.value(u"google"_s).toArray().isEmpty() || normalSig(entry.value(u"sig"_s).toString()) != noteSig(p, s.id));
        }
        if (resend.value(s.id)) {
            out += p.text.at(i);
        }
    }
    return out;
}

/// Takes a suggestion out of the note (rejected), its suggested paragraphs with their breaks.
void dropSuggestion(QString &body, QJsonObject &data, const QString &id, const Pictures &pics)
{
    static const QRegularExpression start(u"^\\s*(?:(?:[-*+]|\\d+[.)])[ \\t]+(?:\\[[ xX]\\][ \\t]+)?)?(?:\\{==)?\\{\\+\\+"_s);
    const Projection p = project(body, pics.chars());
    for (int pi = p.paras.size() - 1; pi > 0; --pi) {
        const Para &para = p.paras.at(pi);
        bool its = para.suggested;
        for (int i = para.start; i < para.end - 1 && its; ++i) {
            its = p.sugg.at(i).id == id;
        }
        if (!its) {
            continue;
        }
        const int from = p.md0.at(para.start - 1);
        const int to = p.md0.at(para.end - 1);
        if (start.match(body.mid(from, to - from)).hasMatch()) {
            body.remove(from, to - from);
        }
    }
    if (const auto t = Review::apply(Review::join(body, data), QJsonObject{{u"type"_s, u"reject"_s}, {u"id"_s, id}, {u"quiet"_s, true}})) {
        const Review::Split s = Review::split(*t);
        body = s.body;
        data = s.data;
        return;
    }
    QJsonObject all = data.value(u"suggestions"_s).toObject();
    all.remove(id);
    data.insert(u"suggestions"_s, all);
}

QHash<QString, DocSuggestion> suggestionMap(const Doc &doc)
{
    QHash<QString, DocSuggestion> out;
    for (const DocSuggestion &s : suggestionsOf(doc)) {
        out.insert(s.id, s);
    }
    return out;
}

QString stripSynced(const QString &text)
{
    const Review::Split s = Review::split(text);
    if (!s.data.value(u"google"_s).isObject()) {
        return text;
    }
    QJsonObject g = s.data.value(u"google"_s).toObject();
    g.remove(u"synced"_s);
    g.remove(u"revision"_s);
    return Review::join(s.body, with(s.data, u"google"_s, g));
}

bool truthy(const QJsonValue &v)
{
    if (v.isString()) {
        return !v.toString().isEmpty();
    }
    if (v.isBool()) {
        return v.toBool();
    }
    if (v.isDouble()) {
        return v.toDouble() != 0;
    }
    return v.isArray() || v.isObject();
}

}

QString docUrl(const QString &docId)
{
    return u"https://docs.google.com/document/d/"_s + QString::fromLatin1(QUrl::toPercentEncoding(docId)) + u"/edit"_s;
}

QJsonObject linkOf(const QString &text)
{
    const QJsonValue g = Review::readData(text).data.value(u"google"_s);
    if (g.isObject() && truthy(g.toObject().value(u"docId"_s))) {
        return g.toObject();
    }
    return {};
}

QString unlink(const QString &text)
{
    const Review::Split s = Review::split(text);
    QJsonObject d = s.data;
    d.remove(u"google"_s);
    for (const QString k : {u"comments"_s, u"suggestions"_s}) {
        if (!d.contains(k)) {
            continue;
        }
        QJsonObject all = d.value(k).toObject();
        for (auto it = all.begin(); it != all.end(); ++it) {
            QJsonObject c = it.value().toObject();
            c.remove(u"google"_s);
            c.remove(u"gstatus"_s);
            if (c.contains(u"posts"_s)) {
                QJsonArray posts;
                for (const QJsonValue &pv : c.value(u"posts"_s).toArray()) {
                    QJsonObject q = pv.toObject();
                    q.remove(u"google"_s);
                    posts.append(q);
                }
                c.insert(u"posts"_s, posts);
            }
            it.value() = c;
        }
        d.insert(k, all);
    }
    return Review::join(s.body, d);
}

SyncResult publish(const QString &text, const QString &title, Api &api, const SyncOptions &opts)
{
    const Review::Split s = Review::split(text);
    if (!linkOf(text).isEmpty()) {
        return syncNote(text, api, opts);
    }
    SyncResult fail;
    fail.ok = false;
    fail.text = text;
    const auto created = api.create(title.isEmpty() ? u"Untitled"_s : title, &fail.error);
    if (!created) {
        return fail;
    }
    const QString docId = created->value(u"documentId"_s).toString();
    const auto json = api.get(docId, &fail.error);
    if (!json) {
        return fail;
    }
    const Doc doc = readDoc(*json);
    const QString linked = Review::join(s.body, with(s.data, u"google"_s, QJsonObject{{u"base"_s, doc.committed}, {u"docId"_s, docId}, {u"revision"_s, doc.revisionId}}));
    SyncOptions o = opts;
    o.publishing = true;
    return syncNote(linked, api, o);
}

QString rebaseResult(const QString &input, const QString &result, const QString &current)
{
    if (current == input) {
        return result;
    }
    const Review::Split i = Review::split(input);
    const Review::Split r = Review::split(result);
    const Review::Split c = Review::split(current);
    const QString body = i.body == r.body ? c.body : patch(c.body, theirsOnto(i.body, c.body, r.body));
    const auto synced = [](const QJsonObject &d) {
        return d.value(u"google"_s).toObject().value(u"synced"_s).toString();
    };
    const QJsonObject data = TextMerge::mergeJson(i.data, c.data, r.data, synced(r.data) > synced(c.data));
    return Review::join(body, data);
}

static QString traceEscaped(const QString &s)
{
    QString out;
    for (const QChar ch : s) {
        if (ch == u'\n') {
            out += u"\\n"_s;
        } else if (ch == u'\t') {
            out += u"\\t"_s;
        } else if (ch.unicode() < 0x20) {
            out += u"\\u%1"_s.arg(int(ch.unicode()), 4, 16, QChar(u'0'));
        } else {
            out += ch;
        }
    }
    return out;
}

QString firstDifference(const QString &doc, const QString &note)
{
    int at = 0;
    const int n = std::min(doc.size(), note.size());
    while (at < n && doc.at(at) == note.at(at)) {
        ++at;
    }
    const int from = std::max(0, at - 10);
    const auto side = [&](const QString &s) {
        return traceEscaped(s.mid(from, 40));
    };
    return u"at %1: doc \"%2\" note \"%3\""_s.arg(at).arg(side(doc), side(note));
}

bool traceEnabled()
{
    return qEnvironmentVariableIntValue("MARKNOTE_GDOCS_TRACE") != 0;
}

void trace(const QJsonObject &line)
{
    if (!traceEnabled()) {
        return;
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    QFile file(dir + u"/gdocs-trace.log"_s);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner); // it has the texts of notes
        file.write(QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n');
    }
}

SyncResult syncNote(const QString &text, Api &api, const SyncOptions &opts)
{
    const auto now = opts.now ? opts.now : std::function<QString()>(&Review::now);
    Review::Split sp = Review::split(text);
    QString body = sp.body;
    QJsonObject data = sp.data;
    const QJsonObject link = data.value(u"google"_s).toObject();
    SyncResult res;
    res.text = text;
    if (!data.value(u"google"_s).isObject() || !truthy(link.value(u"docId"_s))) {
        res.status = u"unlinked"_s;
        return res;
    }
    const QString docId = link.value(u"docId"_s).toString();
    bool docChanged = false;
    Pictures pics(link, opts.pictures, now);
    std::optional<QJsonObject> json; // the Doc as last read
    const auto over = qScopeGuard([&opts]() {
        if (opts.pictures) {
            opts.pictures->done();
        }
    });
    Doc doc;
    std::function<Doc(const Doc &)> view = [](const Doc &d) {
        return d; // from step 3 on: without the blank lines only the Doc has
    };
    bool restyle = false; // a suggestion was accepted: its paragraphs get their formatting
    Projection p;
    Committed pc;
    std::optional<QJsonObject> comments;
    bool pushed = false;
    bool agreed = false; // the texts matched after step 3
    bool unstyled = link.value(u"unstyled"_s).toBool(); // text went to the Doc in a sync that failed before its formatting
    const auto finish = [&](const QString &status) {
        if (comments) {
            data.insert(u"comments"_s, *comments);
        }
        QJsonObject g = data.value(u"google"_s).toObject();
        g.insert(u"revision"_s, doc.revisionId);
        g.insert(u"synced"_s, now());
        if (unstyled) {
            g.insert(u"unstyled"_s, true);
        } else {
            g.remove(u"unstyled"_s);
        }
        pics.keep(g, json ? &*json : nullptr);
        // Synced: the Doc and the note agree, so that is the base. Pending: our edits went to
        // the Doc but it differs from the note (someone typed there meanwhile): the base is
        // what we sent, so the next sync takes only the other edits and does not read our own
        // pushed text as theirs (which doubled it).
        if (status == u"synced"_s) {
            g.insert(u"base"_s, doc.committed);
        } else if (pushed || agreed) {
            g.insert(u"base"_s, pc.text);
        }
        SyncResult r;
        r.noteLength = pc.text.size();
        r.docLength = doc.committed.size();
        if (doc.committed != pc.text) {
            r.divergence = firstDifference(doc.committed, pc.text);
        }
        r.text = Review::join(body, with(data, u"google"_s, g));
        r.status = status;
        r.noteChanged = stripSynced(r.text) != stripSynced(text);
        r.docChanged = docChanged;
        return r;
    };
    const auto failed = [&](const ApiError &e) {
        if (docChanged) {
            // What was sent: the next sync goes on from there.
            json.reset();
            SyncResult r = finish(u"pending"_s);
            r.error = e;
            return r;
        }
        SyncResult r;
        r.ok = false;
        r.error = e;
        r.text = text;
        return r;
    };
    ApiError err;
    const auto read = [&]() {
        return readDoc(*json, [&pics](const QString &id) {
            return pics.charOf(id);
        });
    };
    const auto fetch = [&]() -> bool {
        json = api.get(docId, &err);
        if (!json) {
            if (err.status == 404) {
                err.message = QStringLiteral("The linked Google Doc was not found: it may have been deleted, or you no longer have access to it. Use Stop syncing to unlink this note (it keeps its text).");
            }
            return false;
        }
        doc = view(read());
        return true;
    };
    const auto update = [&](const QJsonArray &reqs, const QJsonObject &wc = {}) -> std::optional<QJsonObject> {
        return api.batchUpdate(docId, reqs, wc, &err);
    };
    if (!fetch()) {
        return failed(err);
    }
    if (!pics.find(*json, &err)) {
        return failed(err);
    }
    doc = read();

    // 1. The outbox.
    const QJsonArray outbox = link.value(u"outbox"_s).toArray();
    if (!outbox.isEmpty()) {
        for (const QJsonValue &ev : outbox) {
            const QJsonObject e = ev.toObject();
            const QString type = e.value(u"type"_s).toString();
            const QStringList gids = e.value(u"google"_s).isArray() ? strings(e.value(u"google"_s)) : QStringList{e.value(u"google"_s).toString()};
            for (const QString &gid : gids) {
                QJsonObject req;
                if (type == u"accept"_s) {
                    req = QJsonObject{{u"acceptSuggestion"_s, QJsonObject{{u"suggestionId"_s, gid}}}};
                } else if (type == u"reject"_s) {
                    req = QJsonObject{{u"rejectSuggestion"_s, QJsonObject{{u"suggestionId"_s, gid}}}};
                } else if (type == u"deleteComment"_s) {
                    req = QJsonObject{{u"deleteComment"_s, QJsonObject{{u"commentId"_s, gid}}}};
                } else {
                    continue;
                }
                if (update(QJsonArray{req})) {
                    docChanged = true;
                    restyle = restyle || type == u"accept"_s;
                    continue;
                }
                // Deleting someone else's thread: any 403 (however Google words it)
                // falls back to resolving; a 403 from the resolve then fails the sync.
                if (!requestError(err) && !(type == u"deleteComment"_s && err.status == 403)) {
                    return failed(err);
                }
                if (type == u"deleteComment"_s) {
                    // Only the author may delete a thread: resolve it instead.
                    if (update(QJsonArray{QJsonObject{{u"addCommentReply"_s, QJsonObject{{u"commentId"_s, gid}, {u"post"_s, QJsonObject{{u"commentAction"_s, u"RESOLVE"_s}}}}}}})) {
                        docChanged = true;
                    } else if (!requestError(err)) {
                        return failed(err);
                    }
                }
            }
        }
        data.insert(u"google"_s, with(data.value(u"google"_s).toObject(), u"outbox"_s, QJsonArray()));
        if (!fetch()) {
            return failed(err);
        }
    }

    const auto assign = [&]() {
        pics.assign(body, {data.value(u"google"_s).toObject().value(u"base"_s).toString(), doc.text});
    };
    assign();

    // 2. Linked suggestions resolved in the Doc.
    {
        QSet<QString> inDoc;
        for (const DocSuggestion &s : suggestionsOf(doc)) {
            inDoc.insert(s.id);
        }
        const QJsonObject sugg = data.value(u"suggestions"_s).toObject();
        for (auto it = sugg.begin(); it != sugg.end(); ++it) {
            const QStringList gids = strings(it.value().toObject().value(u"google"_s));
            if (gids.isEmpty() || std::any_of(gids.begin(), gids.end(), [&](const QString &g) {
                    return inDoc.contains(g);
                })) {
                continue;
            }
            const bool accepted = std::any_of(gids.begin(), gids.end(), [&](const QString &g) {
                return doc.threads.value(g).status == u"ACCEPTED"_s;
            });
            if (!accepted) {
                dropSuggestion(body, data, it.key(), pics);
                continue;
            }
            restyle = true;
            if (const auto t = Review::apply(Review::join(body, data), QJsonObject{{u"type"_s, u"accept"_s}, {u"id"_s, it.key()}, {u"quiet"_s, true}})) {
                const Review::Split s2 = Review::split(*t);
                body = s2.body;
                data = s2.data;
            }
        }
    }

    // 3. Text: merge on committed text.
    const QString noted = body;
    const QJsonValue agreedOn = data.value(u"google"_s).toObject().value(u"base"_s);
    const bool styleAll = unstyled || opts.publishing;
    QString base;
    QList<Hunk> ours;
    for (;;) {
        body = noted;
        assign();
        const Doc whole = read();
        base = pics.running(agreedOn.isString() ? agreedOn.toString() : whole.committed);
        p = project(body, pics.chars());
        pc = committed(p);
        view = [&pc, base](const Doc &d) {
            return withoutBlankLines(d, pc.text, base);
        };
        doc = view(whole);
        const QList<Hunk> theirs = theirsOnto(base, pc.text, doc.committed);
        if (!theirs.isEmpty()) {
            body = noteEdits(body, p, pc, theirs, pics);
        }
        // Pictures added in the Doc. Those that do not come into the note stay there: from the start, without them.
        const Pictures::Upload received = pics.receive(*json, body, &err);
        if (received == Pictures::Upload::Failed) {
            return failed(err);
        }
        if (received == Pictures::Upload::Missing) {
            continue;
        }
        if (!theirs.isEmpty()) {
            p = project(body, pics.chars());
            pc = committed(p);
            doc = view(whole);
        }
        // Never the Doc's last newline: Google refuses to delete it (both texts end with one).
        ours = diff(doc.committed.left(doc.committed.size() - 1), pc.text.left(pc.text.size() - 1));
        QString news = unsentPictures(p, data);
        for (const Hunk &h : std::as_const(ours)) {
            news += h.text;
        }
        const Pictures::Upload upload = pics.upload(news, &err);
        if (upload == Pictures::Upload::Failed) {
            return failed(err);
        }
        if (upload == Pictures::Upload::Missing) {
            continue; // a picture that cannot be sent goes as its description: from the start, without it
        }
        if (ours.isEmpty()) {
            break;
        }
        const QJsonArray reqs = textRequests(doc, ours, pics);
        const auto r = update(reqs, QJsonObject{{u"targetRevisionId"_s, doc.revisionId}});
        if (!r) {
            if (!requestError(err) || !pics.refused(reqs)) {
                return failed(err);
            }
            continue;
        }
        pics.sent(reqs, *r);
        docChanged = true;
        pushed = true;
        unstyled = true;
        if (!fetch()) {
            return failed(err);
        }
        break;
    }
    if (!ours.isEmpty() || restyle || styleAll) {
        QSet<int> touched = styleAll ? QSet<int>() : touchedParas(p, pc, ours);
        if (restyle) {
            touched += touchedParas(p, pc, diff(base, pc.text));
        }
        const QJsonArray reqs = styleRequests(doc, p, pc, styleAll ? nullptr : &touched);
        if (!reqs.isEmpty()) {
            if (!update(reqs)) {
                return failed(err);
            }
            docChanged = true;
            if (!fetch()) {
                return failed(err);
            }
        }
    }

    unstyled = false;
    if (doc.committed != pc.text) {
        return finish(u"pending"_s);
    }
    agreed = true;

    // 4. Suggestions.
    {
        // A linked suggestion changed on one side since the last sync (typing on in
        // a suggested insertion, say): the other side's copy is replaced.
        QHash<QString, DocSuggestion> inDoc = suggestionMap(doc);
        p = project(body, pics.chars());
        bool replaced = false;
        const NoteId noteId = [&data](const QString &gid) {
            const QJsonObject all = data.value(u"suggestions"_s).toObject();
            for (auto it = all.begin(); it != all.end(); ++it) {
                if (strings(it.value().toObject().value(u"google"_s)).contains(gid)) {
                    return it.key();
                }
            }
            return QString();
        };
        const QStringList sids = data.value(u"suggestions"_s).toObject().keys();
        for (const QString &id : sids) {
            const QJsonObject entry = data.value(u"suggestions"_s).toObject().value(id).toObject();
            if (entry.isEmpty()) {
                continue;
            }
            const QStringList gids = strings(entry.value(u"google"_s));
            if (gids.isEmpty() || !std::all_of(gids.begin(), gids.end(), [&](const QString &g) {
                    return inDoc.contains(g);
                })) {
                continue;
            }
            const QString mine = noteSig(p, id);
            if (mine.isEmpty()) {
                continue;
            }
            const QString theirs = docSig(inDoc, gids);
            const QString mineShape = noteSig(p, id, shapeOf);
            const QString theirShape = docSig(inDoc, gids, shapeOf);
            const bool theirBreaks = theirShape.contains(u"\\n"_s);
            const QList<int> theirPlaces = docPlaces(doc, inDoc, gids);
            const bool moved = mineShape == theirShape && notePlaces(p, id) != theirPlaces;
            if (mine == theirs && (moved || (mineShape != theirShape && theirBreaks))) {
                // The same words, but the note lacks the Doc's paragraph breaks, or has them on the
                // other side of text typed beside them: take it in again, if that puts it right.
                QString again = body;
                QJsonObject unused = data;
                dropSuggestion(again, unused, id, pics);
                for (const QString &g : gids) {
                    again = pullSuggestion(again, inDoc.value(g), id, noteId, pics).value_or(again);
                }
                const Projection ap = project(again, pics.chars());
                if (noteSig(ap, id, shapeOf) == theirShape && notePlaces(ap, id) == theirPlaces) {
                    body = again;
                    p = ap;
                }
            }
            if (mine == theirs && (mineShape == theirShape || theirBreaks)) {
                if (entry.value(u"sig"_s).toString() != mine || !entry.contains(u"sig"_s)) {
                    data.insert(u"suggestions"_s, with(data.value(u"suggestions"_s).toObject(), id, with(entry, u"sig"_s, mine)));
                }
                continue;
            }
            if (mine != theirs && entry.contains(u"sig"_s) && theirs != normalSig(entry.value(u"sig"_s).toString())) {
                // Changed in the Doc: drop the note's copy; it comes back below, as the Doc has it.
                dropSuggestion(body, data, id, pics);
                p = project(body, pics.chars());
                continue;
            }
            // Changed in the note: withdraw the Doc's copy; the note's is sent below.
            for (const QString &gid : gids) {
                if (!update(QJsonArray{QJsonObject{{u"rejectSuggestion"_s, QJsonObject{{u"suggestionId"_s, gid}}}}}) && !requestError(err)) {
                    return failed(err);
                }
            }
            QJsonObject rest = with(entry, u"google"_s, QJsonArray());
            rest.remove(u"sig"_s);
            data.insert(u"suggestions"_s, with(data.value(u"suggestions"_s).toObject(), id, rest));
            replaced = true;
        }
        if (replaced) {
            docChanged = true;
            if (!fetch()) {
                return failed(err);
            }
        }

        QSet<QString> linkedG;
        const QJsonObject sugg = data.value(u"suggestions"_s).toObject();
        for (auto it = sugg.begin(); it != sugg.end(); ++it) {
            for (const QString &gid : strings(it.value().toObject().value(u"google"_s))) {
                linkedG.insert(gid);
            }
        }
        const auto taken = [&](const QString &id) {
            if (data.value(u"suggestions"_s).toObject().contains(id) || data.value(u"comments"_s).toObject().contains(id)) {
                return true;
            }
            const QList<Review::Mark> marks = Review::parseMarks(body);
            return std::any_of(marks.begin(), marks.end(), [&](const Review::Mark &m) {
                return m.id == id;
            });
        };
        for (const DocSuggestion &s : suggestionsOf(doc)) {
            if (linkedG.contains(s.id)) {
                continue;
            }
            const bool known = doc.threads.contains(s.id);
            const DocThread thread = doc.threads.value(s.id);
            if (known && !thread.status.isEmpty() && thread.status != u"OPEN"_s) {
                continue;
            }
            const QString id = idFor(s.id, u"s"_s, taken);
            const auto nb = pullSuggestion(body, s, id, noteId, pics);
            if (!nb) {
                continue;
            }
            body = *nb;
            QJsonObject all = data.value(u"suggestions"_s).toObject();
            all.insert(id,
                       QJsonObject{{u"author"_s, known && !thread.author.isEmpty() ? thread.author : u"Google Docs"_s},
                                   {u"google"_s, QJsonArray{s.id}},
                                   {u"time"_s, known && !thread.time.isEmpty() ? thread.time : now()}});
            data.insert(u"suggestions"_s, all);
        }
        p = project(body, pics.chars());
        pc = committed(p);
        QStringList noteIds;
        for (const Sugg &s : std::as_const(p.sugg)) {
            if (!s.type.isEmpty() && !s.id.startsWith(u'@') && !noteIds.contains(s.id)) {
                noteIds << s.id;
            }
        }
        for (const QString &id : std::as_const(noteIds)) {
            const QJsonObject all = data.value(u"suggestions"_s).toObject();
            const bool hasEntry = all.contains(id);
            const QJsonObject entry = all.value(id).toObject();
            if (!entry.value(u"google"_s).toArray().isEmpty()) {
                continue;
            }
            QString suggested;
            for (int i = 0; i < p.text.size(); ++i) {
                if (p.sugg.at(i).id == id && p.sugg.at(i).type == u"insert"_s) {
                    suggested += p.text.at(i);
                }
            }
            const Pictures::Upload upload = pics.upload(suggested, &err);
            if (upload != Pictures::Upload::Ready) {
                return upload == Pictures::Upload::Failed ? failed(err) : finish(u"pending"_s);
            }
            const auto googleIds = [&all](const QString &other) {
                return strings(all.value(other).toObject().value(u"google"_s));
            };
            const QJsonArray reqs = suggestionRequests(doc, p, id, googleIds, pics);
            if (reqs.isEmpty()) {
                continue;
            }
            const auto r = update(reqs, QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}});
            if (!r) {
                return requestError(err) && pics.refused(reqs) ? finish(u"pending"_s) : failed(err);
            }
            pics.sent(reqs, *r);
            docChanged = true;
            QStringList gids;
            for (const QJsonValue &x : r->value(u"suggestionResponses"_s).toArray()) {
                for (const QString &gid : strings(x.toObject().value(u"createdSuggestionIds"_s)) + strings(x.toObject().value(u"updatedSummarySuggestionIds"_s))) {
                    if (!gids.contains(gid)) {
                        gids << gid;
                    }
                }
            }
            // Google adds a suggestion touching another one of the same person to that one: they are one in the note too.
            QString owner;
            for (auto it = all.begin(); it != all.end() && owner.isEmpty(); ++it) {
                const QStringList theirs = strings(it.value().toObject().value(u"google"_s));
                if (it.key() != id && std::any_of(theirs.begin(), theirs.end(), [&](const QString &g) {
                        return gids.contains(g);
                    })) {
                    owner = it.key();
                }
            }
            QJsonObject all2 = all;
            if (owner.isEmpty()) {
                QJsonObject e = hasEntry ? entry : QJsonObject{{u"author"_s, QString()}, {u"time"_s, now()}};
                e.insert(u"google"_s, QJsonArray::fromStringList(gids));
                all2.insert(id, e);
            } else {
                QStringList joined = strings(all.value(owner).toObject().value(u"google"_s));
                for (const QString &g : std::as_const(gids)) {
                    if (!joined.contains(g)) {
                        joined << g;
                    }
                }
                all2.remove(id);
                all2.insert(owner, with(all.value(owner).toObject(), u"google"_s, QJsonArray::fromStringList(joined)));
                body = renameSuggestion(body, id, owner);
                p = project(body, pics.chars());
                pc = committed(p);
            }
            data.insert(u"suggestions"_s, all2);
            if (!fetch()) {
                return failed(err);
            }
        }

        // What each linked suggestion is now, on both sides (to tell later which side changed it).
        p = project(body, pics.chars());
        inDoc = suggestionMap(doc);
        const QJsonObject all = data.value(u"suggestions"_s).toObject();
        for (auto it = all.begin(); it != all.end(); ++it) {
            const QJsonObject entry = it.value().toObject();
            const QStringList gids = strings(entry.value(u"google"_s));
            if (gids.isEmpty() || !std::all_of(gids.begin(), gids.end(), [&](const QString &g) {
                    return inDoc.contains(g);
                })) {
                continue;
            }
            const QString mine = noteSig(p, it.key());
            if (!mine.isEmpty() && mine == docSig(inDoc, gids) && (!entry.contains(u"sig"_s) || entry.value(u"sig"_s).toString() != mine)) {
                data.insert(u"suggestions"_s, with(data.value(u"suggestions"_s).toObject(), it.key(), with(entry, u"sig"_s, mine)));
            }
        }
    }

    // 5. Comment threads.
    QHash<QString, DocComment> docThreads;
    for (const DocComment &c : std::as_const(doc.comments)) {
        docThreads.insert(c.id, c);
    }
    comments = data.value(u"comments"_s).toObject();
    QSet<QString> linkedC;
    const QStringList keys = comments->keys();
    for (const QString &id : keys) {
        const QJsonObject t = comments->value(id).toObject();
        if (!truthy(t.value(u"google"_s))) {
            continue;
        }
        const QString gid = t.value(u"google"_s).toString();
        linkedC.insert(gid);
        if (!docThreads.contains(gid)) {
            // Deleted in the Doc.
            const auto nt = Review::apply(Review::join(body, with(data, u"comments"_s, *comments)), QJsonObject{{u"type"_s, u"deleteComment"_s}, {u"id"_s, id}, {u"quiet"_s, true}});
            if (nt) {
                body = Review::split(*nt).body;
                comments->remove(id);
            }
            continue;
        }
        const DocComment &g = docThreads[gid];
        QJsonObject thread = t;
        QList<QJsonObject> posts;
        for (const QJsonValue &pv : t.value(u"posts"_s).toArray()) {
            posts << pv.toObject();
        }
        QSet<QString> known;
        for (const QJsonObject &x : std::as_const(posts)) {
            if (truthy(x.value(u"google"_s))) {
                known.insert(x.value(u"google"_s).toString());
            }
        }
        for (const DocPost &gp : g.posts) {
            if (known.contains(gp.id) || gp.deleted || (gp.text.isEmpty() && !gp.action.isEmpty())) {
                continue;
            }
            posts << QJsonObject{{u"author"_s, gp.author}, {u"google"_s, gp.id}, {u"text"_s, gp.text}, {u"time"_s, gp.time}};
        }
        for (int i = 0; i < posts.size(); ++i) {
            if (truthy(posts.at(i).value(u"google"_s)) || i == 0) {
                continue;
            }
            const auto r = update(QJsonArray{
                QJsonObject{{u"addCommentReply"_s, QJsonObject{{u"commentId"_s, gid}, {u"post"_s, QJsonObject{{u"content"_s, posts.at(i).value(u"text"_s)}}}}}}});
            if (!r) {
                return failed(err);
            }
            docChanged = true;
            posts[i].insert(u"google"_s,
                            r->value(u"replies"_s).toArray().at(0).toObject().value(u"addCommentReply"_s).toObject().value(u"post"_s).toObject().value(u"postId"_s).toString());
            QJsonArray soFar;
            for (const QJsonObject &x : std::as_const(posts)) {
                soFar.append(x);
            }
            thread.insert(u"posts"_s, soFar);
            comments->insert(id, thread);
        }
        const QString status = thread.value(u"status"_s).toString();
        const QString gstatus = thread.contains(u"gstatus"_s) && !thread.value(u"gstatus"_s).isNull() ? thread.value(u"gstatus"_s).toString() : g.status;
        if (status != gstatus) {
            if (!update(QJsonArray{QJsonObject{
                    {u"addCommentReply"_s,
                     QJsonObject{{u"commentId"_s, gid}, {u"post"_s, QJsonObject{{u"commentAction"_s, status == u"resolved"_s ? u"RESOLVE"_s : u"REOPEN"_s}}}}}}})) {
                return failed(err);
            }
            docChanged = true;
            thread.insert(u"gstatus"_s, status);
        } else if (g.status != gstatus) {
            thread.insert(u"status"_s, g.status);
            thread.insert(u"gstatus"_s, g.status);
        } else {
            thread.insert(u"gstatus"_s, gstatus);
        }
        // The Doc's order; posts it does not list yet (just sent) last.
        QHash<QString, int> order;
        for (int i = 0; i < g.posts.size(); ++i) {
            order.insert(g.posts.at(i).id, i);
        }
        const auto rank = [&](const QJsonObject &x) {
            const QString k = x.value(u"google"_s).toString();
            return order.contains(k) ? order.value(k) : INT_MAX;
        };
        QList<int> idx;
        for (int i = 0; i < posts.size(); ++i) {
            idx << i;
        }
        std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
            return rank(posts.at(a)) < rank(posts.at(b));
        });
        QJsonArray sorted;
        for (const int i : std::as_const(idx)) {
            sorted.append(posts.at(i));
        }
        thread.insert(u"posts"_s, sorted);
        comments->insert(id, thread);
    }
    // New in the Doc.
    for (const DocComment &g : std::as_const(doc.comments)) {
        if (linkedC.contains(g.id)) {
            continue;
        }
        const QString id = idFor(g.id, u"c"_s, [&](const QString &x) {
            if (comments->contains(x) || data.value(u"suggestions"_s).toObject().contains(x)) {
                return true;
            }
            const QList<Review::Mark> marks = Review::parseMarks(body);
            return std::any_of(marks.begin(), marks.end(), [&](const Review::Mark &m) {
                return m.id == x;
            });
        });
        body = pullAnchor(body, doc, g, id, pics);
        QJsonArray posts;
        for (const DocPost &x : g.posts) {
            if (!x.deleted && (!x.text.isEmpty() || x.action.isEmpty())) {
                posts.append(QJsonObject{{u"author"_s, x.author}, {u"google"_s, x.id}, {u"text"_s, x.text}, {u"time"_s, x.time}});
            }
        }
        comments->insert(id, QJsonObject{{u"google"_s, g.id}, {u"gstatus"_s, g.status}, {u"posts"_s, posts}, {u"quote"_s, g.quote}, {u"status"_s, g.status}});
    }
    // New in the note.
    p = project(body, pics.chars());
    pc = committed(p);
    const QStringList keys2 = comments->keys();
    for (const QString &id : keys2) {
        const QJsonObject t = comments->value(id).toObject();
        const QJsonArray tposts = t.value(u"posts"_s).toArray();
        if (truthy(t.value(u"google"_s)) || tposts.isEmpty()) {
            continue;
        }
        const auto rg = anchorRange(doc, p, pc, id);
        if (!rg) {
            continue;
        }
        const auto r = update(QJsonArray{QJsonObject{{u"insertComment"_s, QJsonObject{{u"content"_s, tposts.at(0).toObject().value(u"text"_s)}, {u"range"_s, *rg}}}}});
        if (!r) {
            return failed(err);
        }
        docChanged = true;
        const QJsonObject ct = r->value(u"replies"_s).toArray().at(0).toObject().value(u"insertComment"_s).toObject().value(u"commentThread"_s).toObject();
        const QString cid = ct.value(u"commentId"_s).toString();
        // Kept after each step, so that nothing is sent twice if a later one fails.
        QJsonArray posts = tposts;
        posts[0] = with(tposts.at(0).toObject(), u"google"_s, ct.value(u"headPost"_s).toObject().value(u"postId"_s).toString());
        QJsonObject sent = t;
        sent.insert(u"google"_s, cid);
        sent.insert(u"gstatus"_s, u"open"_s);
        sent.insert(u"posts"_s, posts);
        comments->insert(id, sent);
        for (int i = 1; i < posts.size(); ++i) {
            const auto rr = update(QJsonArray{
                QJsonObject{{u"addCommentReply"_s, QJsonObject{{u"commentId"_s, cid}, {u"post"_s, QJsonObject{{u"content"_s, posts.at(i).toObject().value(u"text"_s)}}}}}}});
            if (!rr) {
                return failed(err);
            }
            posts[i] = with(posts.at(i).toObject(),
                            u"google"_s,
                            rr->value(u"replies"_s).toArray().at(0).toObject().value(u"addCommentReply"_s).toObject().value(u"post"_s).toObject().value(u"postId"_s).toString());
            sent.insert(u"posts"_s, posts);
            comments->insert(id, sent);
        }
        if (t.value(u"status"_s).toString() == u"resolved"_s) {
            if (!update(QJsonArray{QJsonObject{{u"addCommentReply"_s, QJsonObject{{u"commentId"_s, cid}, {u"post"_s, QJsonObject{{u"commentAction"_s, u"RESOLVE"_s}}}}}}})) {
                return failed(err);
            }
        }
        sent.insert(u"gstatus"_s, t.value(u"status"_s));
        comments->insert(id, sent);
    }
    if (docChanged && !fetch()) {
        return failed(err);
    }
    return finish(u"synced"_s);
}
}
