// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "reviewblock.h"
#include "colors.h"
#include "databaseblock.h"
#include "crypto/vaults.h"
#include "gdocs/gdocssync.h"
#include "recent.h"

#include <marknotesettings.h>

#include <KFormat>
#include <KLocalizedString>
#include <QClipboard>
#include <QGuiApplication>
#include <KUser>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>

#include <algorithm>
#include <climits>
#include <map>

using namespace Qt::Literals::StringLiterals;

namespace Review
{
namespace
{
const QRegularExpression &dataRe()
{
    static const QRegularExpression re(u"^<!-- marknote-review (\\{.*\\}) -->\\r?$"_s);
    return re;
}

const QRegularExpression &idRe()
{
    static const QRegularExpression re(u"^\\{#([A-Za-z0-9_-]{1,64})\\}"_s);
    return re;
}

bool validId(const QString &id)
{
    static const QRegularExpression re(u"^[A-Za-z0-9_-]{1,64}$"_s);
    return re.match(id).hasMatch();
}

/// {type, closer} for an opener, or empty.
std::pair<QString, QString> kind(QStringView s)
{
    if (s == u"{++") {
        return {u"insert"_s, u"++}"_s};
    }
    if (s == u"{--") {
        return {u"delete"_s, u"--}"_s};
    }
    if (s == u"{==") {
        return {u"comment"_s, u"==}"_s};
    }
    return {};
}

int runLength(const QString &s, int i)
{
    int n = 0;
    while (i + n < s.size() && s.at(i + n) == u'`') {
        ++n;
    }
    return n;
}

/// End of the inline code span starting at i (a run of backticks), or -1 if it is not closed on the line.
int codeSpanEnd(const QString &s, int i)
{
    const int n = runLength(s, i);
    const QString run(n, u'`');
    int j = i + n;
    for (;;) {
        j = s.indexOf(run, j);
        if (j < 0) {
            return -1;
        }
        const int m = runLength(s, j);
        if (m == n) {
            return j + n;
        }
        j += m;
    }
}

Mark finish(const QString &s, Mark m, int after)
{
    // (Up to its end only: a match looks at all it is given.)
    const auto id = QStringView(s).mid(after).startsWith(u"{#") ? idRe().match(s.mid(after, 67)) : QRegularExpressionMatch();
    if (id.hasMatch()) {
        m.id = id.captured(1);
        m.end = after + id.capturedLength(0);
    } else {
        m.end = after;
    }
    m.text = s.mid(m.from, m.to - m.from);
    return m;
}

/// From where on in a line they are known not to be closed any more: then no further one is.
/// (Else each of many looks through the rest of the line: a text of them stopped the window.)
struct Open {
    int inserts = INT_MAX;
    int deletions = INT_MAX;
    int comments = INT_MAX;
};

std::optional<Mark> suggestionAt(const QString &s, int i, Open &open)
{
    if (s.at(i) != u'{') {
        return std::nullopt;
    }
    const auto [type, closer] = kind(QStringView(s).mid(i, 3));
    if (type.isEmpty() || type == u"comment"_s) {
        return std::nullopt;
    }
    int &unclosed = type == u"insert"_s ? open.inserts : open.deletions;
    if (i >= unclosed) {
        return std::nullopt;
    }
    const int close = s.indexOf(closer, i + 3);
    if (close < 0) {
        unclosed = i;
    }
    if (close < 0 || close == i + 3) {
        return std::nullopt;
    }
    Mark m;
    m.type = type;
    m.start = i;
    m.from = i + 3;
    m.to = close;
    return finish(s, m, close + 3);
}

std::optional<Mark> commentAt(const QString &s, int i, Open &open)
{
    if (i >= open.comments || QStringView(s).mid(i, 3) != u"{==") {
        return std::nullopt;
    }
    QList<Mark> children;
    int k = i + 3;
    while (k < s.size()) {
        if (QStringView(s).mid(k, 3) == u"==}") {
            if (k == i + 3) {
                return std::nullopt;
            }
            Mark m;
            m.type = u"comment"_s;
            m.start = i;
            m.from = i + 3;
            m.to = k;
            m = finish(s, m, k + 3);
            m.children = children;
            return m;
        }
        if (s.at(k) == u'`') {
            const int e = codeSpanEnd(s, k);
            k = e < 0 ? k + runLength(s, k) : e;
            continue;
        }
        if (const auto sm = suggestionAt(s, k, open)) {
            children << *sm;
            k = sm->end;
            continue;
        }
        ++k;
    }
    open.comments = i;
    return std::nullopt;
}

Mark shifted(const Mark &m, int by)
{
    Mark out = m;
    out.start += by;
    out.from += by;
    out.to += by;
    out.end += by;
    out.ref = m.id.isNull() ? u"@"_s + QString::number(out.start) : m.id;
    out.children.clear();
    for (const Mark &c : m.children) {
        Mark child = shifted(c, by);
        child.parent = out.ref;
        child.parentStart = out.start;
        out.children << child;
    }
    return out;
}

struct Scan {
    QList<Mark> marks;
    QList<std::pair<int, int>> code;
};

Scan scanLine(const QString &s)
{
    Scan out;
    Open open;
    int i = 0;
    while (i < s.size()) {
        if (s.at(i) == u'`') {
            const int e = codeSpanEnd(s, i);
            if (e < 0) {
                i += runLength(s, i);
            } else {
                out.code.append({i, e});
                i = e;
            }
            continue;
        }
        if (s.at(i) == u'{') {
            auto m = commentAt(s, i, open);
            if (!m) {
                m = suggestionAt(s, i, open);
            }
            if (m) {
                out.marks << *m;
                i = m->end;
                continue;
            }
        }
        ++i;
    }
    return out;
}

bool isEmptyValue(const QJsonValue &v)
{
    return !v.isObject() || v.toObject().isEmpty();
}

QJsonObject post(const QJsonObject &op)
{
    return QJsonObject{{u"author"_s, op.value(u"author"_s).toString()}, {u"text"_s, op.value(u"text"_s).toString()}, {u"time"_s, op.value(u"time"_s).toString()}};
}

bool idTaken(const QString &id, const QList<Mark> &marks, const QJsonObject &data)
{
    for (const Mark &m : marks) {
        if (m.id == id) {
            return true;
        }
    }
    return data.value(u"comments"_s).toObject().contains(id) || data.value(u"suggestions"_s).toObject().contains(id);
}

bool overlaps(int a0, int a1, int b0, int b1)
{
    return a0 < b1 && a1 > b0;
}

/// One line, outside code, not cutting a code span.
bool rangeLine(const QString &body, int from, int to)
{
    if (!(from >= 0 && to >= from && to <= body.size())) {
        return false;
    }
    const QList<Line> ls = lines(body);
    const Line *l = nullptr;
    for (const Line &x : ls) {
        if (from >= x.start && from <= x.end) {
            l = &x;
            break;
        }
    }
    if (!l || l->code || to > l->end) {
        return false;
    }
    if (dataRe().match(l->text).hasMatch()) {
        return false;
    }
    for (const auto &[s, e] : scanLine(l->text).code) {
        const int cs = l->start + s;
        const int ce = l->start + e;
        const auto inside = [&](int p) {
            return p > cs && p < ce;
        };
        if (inside(from) || inside(to)) {
            return false;
        }
    }
    return true;
}

struct Result {
    QString body;
    QJsonObject data;
};

using Wrapped = std::optional<std::pair<QString, QString>>;

Wrapped wrapAnchorImpl(const QString &body, int from, int to, const QString &id)
{
    if (!(to > from) || !validId(id) || !rangeLine(body, from, to)) {
        return std::nullopt;
    }
    const QList<Mark> marks = parseMarks(body);
    for (bool changed = true; changed;) {
        changed = false;
        for (const Mark &m : marks) {
            if (!overlaps(from, to, m.start, m.end)) {
                continue;
            }
            if (m.type == u"comment"_s || !m.parent.isEmpty()) {
                return std::nullopt;
            }
            if (m.start < from || m.end > to) {
                from = std::min(from, m.start);
                to = std::max(to, m.end);
                changed = true;
            }
        }
        // (A coloured span is in the anchor, or the anchor in its text.)
        for (const Colors::Span &m : Colors::spans(body)) {
            if (!overlaps(from, to, m.start, m.end) || (from <= m.start && to >= m.end) || (from >= m.from && to <= m.to)) {
                continue;
            }
            from = std::min(from, m.start);
            to = std::max(to, m.end);
            changed = true;
        }
    }
    const QString inner = body.mid(from, to - from);
    return std::pair{body.left(from) + u"{=="_s + inner + u"==}{#"_s + id + u'}' + body.mid(to), inner};
}

std::optional<Result> comment(const QString &body, const QJsonObject &data, const QJsonObject &op)
{
    if (!op.contains(u"from"_s) || !op.contains(u"to"_s)) {
        return std::nullopt;
    }
    const QString id = op.value(u"id"_s).toString();
    if (!validId(id) || op.value(u"text"_s).toString().isEmpty()) {
        return std::nullopt;
    }
    if (idTaken(id, parseMarks(body), data)) {
        return std::nullopt;
    }
    const auto w = wrapAnchorImpl(body, op.value(u"from"_s).toInt(), op.value(u"to"_s).toInt(), id);
    if (!w) {
        return std::nullopt;
    }
    QJsonObject comments = data.value(u"comments"_s).toObject();
    comments.insert(id, QJsonObject{{u"posts"_s, QJsonArray{post(op)}}, {u"quote"_s, plain(w->second)}, {u"status"_s, u"open"_s}});
    QJsonObject d = data;
    d.insert(u"comments"_s, comments);
    return Result{w->first, d};
}

std::optional<QJsonObject> thread(const QJsonObject &data, const QString &id, const std::function<QJsonObject(QJsonObject)> &fn)
{
    const QJsonObject comments = data.value(u"comments"_s).toObject();
    if (!comments.contains(id) || !comments.value(id).isObject()) {
        return std::nullopt;
    }
    QJsonObject c = comments;
    c.insert(id, fn(comments.value(id).toObject()));
    QJsonObject d = data;
    d.insert(u"comments"_s, c);
    return d;
}

/// Appends to a linked note's outbox (docs/gdocs.md); other notes are left alone.
QJsonObject queue(const QJsonObject &data, const QJsonObject &entry, bool quiet)
{
    if (quiet || !data.value(u"google"_s).isObject()) {
        return data;
    }
    QJsonObject g = data.value(u"google"_s).toObject();
    QJsonArray outbox = g.value(u"outbox"_s).toArray();
    outbox.append(entry);
    g.insert(u"outbox"_s, outbox);
    QJsonObject d = data;
    d.insert(u"google"_s, g);
    return d;
}

std::optional<Result> deleteComment(const QString &body, const QJsonObject &data, const QString &ref, bool quiet)
{
    QList<Mark> marks;
    for (const Mark &m : parseMarks(body)) {
        if (m.type == u"comment"_s && m.ref == ref) {
            marks << m;
        }
    }
    QJsonObject comments = data.value(u"comments"_s).toObject();
    if (marks.isEmpty() && !comments.contains(ref)) {
        return std::nullopt;
    }
    QString out = body;
    for (auto it = marks.crbegin(); it != marks.crend(); ++it) {
        out = out.left(it->start) + it->text + out.mid(it->end);
    }
    const QJsonValue linked = comments.value(ref).toObject().value(u"google"_s);
    comments.remove(ref);
    QJsonObject d = data;
    d.insert(u"comments"_s, comments);
    if (!linked.isUndefined() && !linked.isNull() && !(linked.isString() && linked.toString().isEmpty())) {
        d = queue(d, QJsonObject{{u"google"_s, linked}, {u"type"_s, u"deleteComment"_s}}, quiet);
    }
    return Result{out, d};
}

std::optional<QString> wrapSuggestionImpl(const QString &body, int from, int to, const QString &insert, const QString &id)
{
    if (!validId(id)) {
        return std::nullopt;
    }
    if (from == to && insert.isEmpty()) {
        return std::nullopt;
    }
    if (insert.contains(u'\r') || insert.contains(u'\n') || insert.contains(u"++}"_s)) {
        return std::nullopt;
    }
    if (!rangeLine(body, from, to)) {
        return std::nullopt;
    }
    const QString old = body.mid(from, to - from);
    if (old.contains(u"--}"_s)) {
        return std::nullopt;
    }
    for (const Mark &m : parseMarks(body)) {
        const bool hits = from == to ? (m.start < from && from < m.end) : overlaps(from, to, m.start, m.end);
        if (!hits) {
            continue;
        }
        if (m.type == u"comment"_s && from >= m.from && to <= m.to) {
            continue;
        }
        return std::nullopt;
    }
    const QString tag = u"{#"_s + id + u'}';
    // Not the tags of a coloured span that is only partly deleted.
    QList<std::pair<int, int>> cuts;
    for (const Colors::Span &m : Colors::spans(body)) {
        if (from <= m.start && to >= m.end && from < to) {
            continue;
        }
        for (const auto &[a, b] : {std::pair{m.start, m.from}, std::pair{m.to, m.end}}) {
            if (overlaps(from, to, a, b) || (from == to && a < from && from < b)) {
                cuts.append({a, b});
            }
        }
    }
    std::sort(cuts.begin(), cuts.end());
    QString out = body.left(from);
    int at = from;
    const auto remove = [&](int end) {
        if (end > at) {
            out += u"{--"_s + body.mid(at, end - at) + u"--}"_s + tag;
        }
    };
    for (const auto &[a, b] : std::as_const(cuts)) {
        remove(a);
        out += body.mid(std::max(a, from), b - std::max(a, from));
        at = std::max(b, at);
    }
    remove(to);
    return out + (insert.isEmpty() ? QString() : u"{++"_s + insert + u"++}"_s + tag) + body.mid(std::max(at, to));
}

std::optional<Result> suggest(const QString &body, const QJsonObject &data, const QJsonObject &op)
{
    if (!op.contains(u"from"_s) || !op.contains(u"to"_s)) {
        return std::nullopt;
    }
    const QString id = op.value(u"id"_s).toString();
    if (!validId(id) || idTaken(id, parseMarks(body), data)) {
        return std::nullopt;
    }
    const auto out = wrapSuggestionImpl(body, op.value(u"from"_s).toInt(), op.value(u"to"_s).toInt(), op.value(u"insert"_s).toString(), id);
    if (!out) {
        return std::nullopt;
    }
    QJsonObject suggestions = data.value(u"suggestions"_s).toObject();
    suggestions.insert(id, QJsonObject{{u"author"_s, op.value(u"author"_s).toString()}, {u"time"_s, op.value(u"time"_s).toString()}});
    QJsonObject d = data;
    d.insert(u"suggestions"_s, suggestions);
    return Result{*out, d};
}

std::optional<Result> resolve(const QString &body, const QJsonObject &data, bool accept, const std::optional<QString> &ref, bool quiet)
{
    const QList<Mark> marks = parseMarks(body);
    QList<Mark> targets;
    for (const Mark &m : marks) {
        if (m.type != u"comment"_s && (!ref || m.ref == *ref)) {
            targets << m;
        }
    }
    if (targets.isEmpty()) {
        return ref ? std::nullopt : std::optional<Result>(Result{body, data});
    }
    const auto keep = [&](const Mark &m) {
        return (m.type == u"insert"_s) == accept;
    };
    struct Edit {
        int start;
        int end;
        QString text;
    };
    QList<Edit> edits;
    std::map<int, QList<Mark>> byParent;
    QList<int> parentOrder;
    for (const Mark &m : std::as_const(targets)) {
        if (!m.parent.isEmpty()) {
            if (!byParent.count(m.parentStart)) {
                parentOrder << m.parentStart;
            }
            byParent[m.parentStart] << m;
        } else {
            edits.append({m.start, m.end, keep(m) ? m.text : QString()});
        }
    }
    for (const int pstart : std::as_const(parentOrder)) {
        const QList<Mark> &kids = byParent[pstart];
        const Mark *p = nullptr;
        for (const Mark &m : marks) {
            if (m.type == u"comment"_s && m.start == pstart) {
                p = &m;
                break;
            }
        }
        QString inner = body.mid(p->from, p->to - p->from);
        for (auto it = kids.crbegin(); it != kids.crend(); ++it) {
            inner = inner.left(it->start - p->from) + (keep(*it) ? it->text : QString()) + inner.mid(it->end - p->from);
        }
        if (inner.isEmpty()) {
            edits.append({p->start, p->end, QString()});
        } else {
            for (const Mark &k : kids) {
                edits.append({k.start, k.end, keep(k) ? k.text : QString()});
            }
        }
    }
    std::stable_sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) {
        return a.start > b.start;
    });
    QString out = body;
    for (const Edit &e : std::as_const(edits)) {
        out = out.left(e.start) + e.text + out.mid(e.end);
    }
    out = Colors::withoutEmpty(out);
    QJsonObject suggestions = data.value(u"suggestions"_s).toObject();
    QJsonObject d = data;
    QSet<QString> sent;
    for (const Mark &m : std::as_const(targets)) {
        if (m.id.isNull()) {
            continue;
        }
        const QJsonValue g = suggestions.value(m.id).toObject().value(u"google"_s);
        const bool linked = g.isArray() || g.isObject() || (g.isString() && !g.toString().isEmpty()) || (g.isBool() && g.toBool()) || (g.isDouble() && g.toDouble() != 0);
        if (linked && !sent.contains(m.id)) {
            sent.insert(m.id);
            d = queue(d, QJsonObject{{u"google"_s, g}, {u"type"_s, accept ? u"accept"_s : u"reject"_s}}, quiet);
        }
        suggestions.remove(m.id);
    }
    d.insert(u"suggestions"_s, suggestions);
    return Result{out, d};
}
}

QList<Line> lines(const QString &text)
{
    static const QRegularExpression fenceRe(u"^ {0,3}(`{3,}|~{3,})(.*)$"_s);
    QList<Line> out;
    QChar fenceCh;
    int fenceLen = 0;
    bool inFence = false;
    int at = 0;
    for (const QString &raw : text.split(u'\n')) {
        const QString line = raw.endsWith(u'\r') ? raw.chopped(1) : raw;
        const auto f = line.contains(u"```"_s) || line.contains(u"~~~"_s) ? fenceRe.match(line) : QRegularExpressionMatch();
        bool code = false;
        if (inFence) {
            code = true;
            if (f.hasMatch() && f.captured(1).at(0) == fenceCh && f.captured(1).size() >= fenceLen && f.captured(2).trimmed().isEmpty()) {
                inFence = false;
            }
        } else if (f.hasMatch() && !(f.captured(1).at(0) == u'`' && f.captured(2).contains(u'`'))) {
            inFence = true;
            fenceCh = f.captured(1).at(0);
            fenceLen = f.captured(1).size();
            code = true;
        }
        out.append({at, at + int(line.size()), line, code});
        at += raw.size() + 1;
    }
    return out;
}

namespace
{
Recent<QList<Mark>> s_marks;
Recent<QList<Mark>> s_editMarks;

QList<Mark> findMarks(const QString &text)
{
    QList<Mark> out;
    for (const Line &l : lines(text)) {
        if (l.code || !l.text.contains(u'{')) {
            continue;
        }
        for (const Mark &m : scanLine(l.text).marks) {
            const Mark g = shifted(m, l.start);
            out << g;
            out << g.children;
        }
    }
    return out;
}

QList<Mark> findEditMarks(const QString &text)
{
    QList<Mark> out = parseMarks(text);
    const QList<Colors::Span> colors = Colors::spans(text);
    if (colors.isEmpty()) {
        return out;
    }
    for (const Colors::Span &c : colors) {
        Mark m;
        m.type = u"color"_s;
        m.start = c.start;
        m.from = c.from;
        m.to = c.to;
        m.end = c.end;
        m.text = text.mid(c.from, c.to - c.from);
        out << m;
    }
    std::stable_sort(out.begin(), out.end(), [](const Mark &a, const Mark &b) {
        return a.start != b.start ? a.start < b.start : a.end > b.end;
    });
    return out;
}
}

QList<Mark> parseMarks(const QString &text)
{
    if (!text.contains(u'{')) {
        return {}; // (most notes: this is looked for after every edit)
    }
    return s_marks.get(text, [&text] {
        return findMarks(text);
    });
}

QList<Mark> editMarks(const QString &text)
{
    return s_editMarks.get(text, [&text] {
        return findEditMarks(text);
    });
}

void forget()
{
    s_marks.clear();
    s_editMarks.clear();
}

QString plain(const QString &text)
{
    const QString s = Colors::withoutColors(text);
    QString out;
    int at = 0;
    for (const Mark &m : scanLine(s).marks) {
        out += s.mid(at, m.start - at) + (m.type == u"comment"_s ? plain(m.text) : m.text);
        at = m.end;
    }
    return out + s.mid(at);
}

Data readData(const QString &text)
{
    if (!text.contains(u"marknote-review"_s)) {
        return {};
    }
    const QList<Line> ls = lines(text);
    int last = int(ls.size()) - 1;
    while (last >= 0 && ls.at(last).text.trimmed().isEmpty()) {
        --last;
    }
    for (int i = ls.size() - 1; i >= 0; --i) {
        // The last line is the data line also below a code fence that is not closed.
        if (ls.at(i).code && i != last) {
            continue;
        }
        const auto m = dataRe().match(ls.at(i).text);
        if (!m.hasMatch()) {
            continue;
        }
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(m.captured(1).toUtf8(), &error);
        if (error.error == QJsonParseError::NoError && doc.isObject()) {
            return {doc.object(), i};
        }
    }
    return {};
}

bool isDataLine(const QString &line)
{
    const auto m = dataRe().match(line);
    if (!m.hasMatch()) {
        return false;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(m.captured(1).toUtf8(), &error);
    return error.error == QJsonParseError::NoError && doc.isObject();
}

Split split(const QString &text, bool typing)
{
    const Data d = readData(text);
    if (d.line < 0) {
        return {text, d.data};
    }
    QStringList raw = text.split(u'\n');
    bool blankAfter = true;
    for (int i = d.line + 1; i < raw.size(); ++i) {
        QString l = raw.at(i);
        if (l.endsWith(u'\r')) {
            l.chop(1);
        }
        blankAfter = blankAfter && l.trimmed().isEmpty();
    }
    if (blankAfter) {
        QStringList before = raw.mid(0, d.line);
        const auto stripCr = [](QString l) {
            return l.endsWith(u'\r') ? l.chopped(1) : l;
        };
        while (!before.isEmpty() && stripCr(before.last()).isEmpty()) {
            before.removeLast();
            if (typing) {
                break;
            }
        }
        const QString eol = text.contains(u"\r\n"_s) ? u"\r\n"_s : u"\n"_s;
        for (QString &l : before) {
            l = stripCr(l);
        }
        const QString body = before.join(eol);
        return {body.isEmpty() ? QString() : body + eol, d.data};
    }
    raw.removeAt(d.line);
    return {raw.join(u'\n'), d.data};
}

QString join(const QString &body, const QJsonObject &data, bool prune, bool typing)
{
    QJsonObject d = data;
    if (prune && d.contains(u"suggestions"_s) && d.value(u"suggestions"_s).isObject()) {
        QSet<QString> used;
        for (const Mark &m : parseMarks(body)) {
            if (m.type != u"comment"_s && !m.id.isNull()) {
                used.insert(m.id);
            }
        }
        QJsonObject kept;
        const QJsonObject s = d.value(u"suggestions"_s).toObject();
        for (auto it = s.begin(); it != s.end(); ++it) {
            if (used.contains(it.key())) {
                kept.insert(it.key(), it.value());
            }
        }
        d.insert(u"suggestions"_s, kept);
    }
    for (const QString k : {u"comments"_s, u"suggestions"_s}) {
        if (d.contains(k) && isEmptyValue(d.value(k))) {
            d.remove(k);
        }
    }
    if (d.isEmpty()) {
        return body;
    }
    const QString eol = body.contains(u"\r\n"_s) ? u"\r\n"_s : u"\n"_s;
    static const QRegularExpression trailing(u"(\\r?\\n)+$"_s);
    static const QRegularExpression lastEnd(u"\\r?\\n\\z"_s);
    QString b = body;
    b.remove(typing ? lastEnd : trailing);
    return (b.isEmpty() ? QString() : b + eol + eol) + u"<!-- marknote-review "_s + DatabaseBlock::stringify(d) + u" -->"_s + eol;
}

std::optional<QString> apply(const QString &text, const QJsonObject &op)
{
    const Split s = split(text);
    const QString type = op.value(u"type"_s).toString();
    const QString id = op.value(u"id"_s).toString();
    const bool quiet = op.value(u"quiet"_s).toBool();
    std::optional<Result> r;
    if (type == u"comment"_s) {
        r = comment(s.body, s.data, op);
    } else if (type == u"reply"_s) {
        if (op.value(u"text"_s).toString().isEmpty()) {
            return std::nullopt;
        }
        if (const auto d = thread(s.data, id, [&](QJsonObject t) {
                QJsonArray posts = t.value(u"posts"_s).toArray();
                posts.append(post(op));
                t.insert(u"posts"_s, posts);
                return t;
            })) {
            r = Result{s.body, *d};
        }
    } else if (type == u"resolve"_s || type == u"reopen"_s) {
        if (const auto d = thread(s.data, id, [&](QJsonObject t) {
                t.insert(u"status"_s, type == u"resolve"_s ? u"resolved"_s : u"open"_s);
                return t;
            })) {
            r = Result{s.body, *d};
        }
    } else if (type == u"deleteComment"_s) {
        r = deleteComment(s.body, s.data, id, quiet);
    } else if (type == u"suggest"_s) {
        r = suggest(s.body, s.data, op);
    } else if (type == u"accept"_s || type == u"reject"_s) {
        r = resolve(s.body, s.data, type == u"accept"_s, id, quiet);
    } else if (type == u"acceptAll"_s || type == u"rejectAll"_s) {
        r = resolve(s.body, s.data, type == u"acceptAll"_s, std::nullopt, quiet);
    } else {
        return std::nullopt;
    }
    if (!r) {
        return std::nullopt;
    }
    return join(r->body, r->data);
}

std::optional<Wrap> wrapAnchor(const QString &body, int from, int to, const QString &id)
{
    const auto w = wrapAnchorImpl(body, from, to, id);
    if (!w) {
        return std::nullopt;
    }
    return Wrap{w->first, w->second};
}

std::optional<QString> wrapSuggestion(const QString &body, int from, int to, const QString &insert, const QString &id)
{
    return wrapSuggestionImpl(body, from, to, insert, id);
}

QJsonObject overview(const QString &text)
{
    const Split s = split(text);
    const QList<Mark> marks = parseMarks(s.body);
    const QJsonObject commentData = s.data.value(u"comments"_s).toObject();
    const QJsonObject suggestionData = s.data.value(u"suggestions"_s).toObject();

    QList<QJsonObject> comments;
    QHash<QString, int> seen;
    for (const Mark &m : marks) {
        if (m.type != u"comment"_s) {
            continue;
        }
        if (seen.contains(m.ref)) {
            QJsonObject &c = comments[seen.value(m.ref)];
            c.insert(u"quote"_s, QString(c.value(u"quote"_s).toString() + u" … "_s + plain(m.text)));
            continue;
        }
        const QJsonObject t = m.id.isNull() ? QJsonObject() : commentData.value(m.id).toObject();
        seen.insert(m.ref, comments.size());
        comments << QJsonObject{{u"ref"_s, m.ref},
                                {u"id"_s, m.id.isNull() ? QJsonValue() : QJsonValue(m.id)},
                                {u"status"_s, t.value(u"status"_s).toString(u"open"_s)},
                                {u"posts"_s, t.value(u"posts"_s).toArray()},
                                {u"quote"_s, plain(m.text)},
                                {u"anchored"_s, true},
                                {u"start"_s, m.start}};
    }
    for (auto it = commentData.begin(); it != commentData.end(); ++it) {
        if (seen.contains(it.key())) {
            continue;
        }
        const QJsonObject t = it.value().toObject();
        comments << QJsonObject{{u"ref"_s, it.key()},
                                {u"id"_s, it.key()},
                                {u"status"_s, t.value(u"status"_s).toString(u"open"_s)},
                                {u"posts"_s, t.value(u"posts"_s).toArray()},
                                {u"quote"_s, t.value(u"quote"_s).toString()},
                                {u"anchored"_s, false},
                                {u"start"_s, INT_MAX}};
    }

    QList<QJsonObject> suggestions;
    QHash<QString, int> sseen;
    for (const Mark &m : marks) {
        if (m.type == u"comment"_s) {
            continue;
        }
        if (!sseen.contains(m.ref)) {
            const QJsonObject info = m.id.isNull() ? QJsonObject() : suggestionData.value(m.id).toObject();
            sseen.insert(m.ref, suggestions.size());
            suggestions << QJsonObject{{u"ref"_s, m.ref},
                                       {u"id"_s, m.id.isNull() ? QJsonValue() : QJsonValue(m.id)},
                                       {u"author"_s, info.value(u"author"_s).toString()},
                                       {u"time"_s, info.value(u"time"_s).toString()},
                                       {u"deleted"_s, QString()},
                                       {u"inserted"_s, QString()},
                                       {u"start"_s, m.start},
                                       {u"parent"_s, m.parent.isEmpty() ? QJsonValue() : QJsonValue(m.parent)}};
        }
        QJsonObject &sg = suggestions[sseen.value(m.ref)];
        const QString key = m.type == u"delete"_s ? u"deleted"_s : u"inserted"_s;
        const QString prev = sg.value(key).toString();
        sg.insert(key, QString(prev + (prev.isEmpty() ? QString() : u" … "_s) + Colors::withoutColors(m.text)));
    }

    QJsonArray c;
    for (const auto &x : std::as_const(comments)) {
        c.append(x);
    }
    QJsonArray sg;
    for (const auto &x : std::as_const(suggestions)) {
        sg.append(x);
    }
    return QJsonObject{{u"comments"_s, c}, {u"suggestions"_s, sg}};
}

QString renderHtml(const QString &html, const QStringList &resolvedIds, const Styles &styles)
{
    static const QRegularExpression any(u"\\{\\+\\+|\\{--|\\{=="_s);
    if (!any.match(html).hasMatch()) {
        return html;
    }
    static const QRegularExpression segRe(u"<[^>]*>|[^<]+"_s);
    static const QRegularExpression tokenRe(u"\\{\\+\\+|\\+\\+\\}|\\{--|--\\}|\\{==|==\\}"_s);
    static const QRegularExpression blockTag(u"^</?(p|li|h[1-6]|td|th|div|ul|ol|blockquote|table|tr|br)\\b"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression codeOpen(u"^<(code|pre)\\b"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression codeClose(u"^</(code|pre)>"_s, QRegularExpression::CaseInsensitiveOption);

    struct Part {
        QString text; ///< plain text or a tag
        QString open; ///< kind of an opener
        QString close; ///< kind of a closer
        QString id;
        bool closed = false;
    };
    QList<Part> parts;
    QList<int> stack; // indexes of open parts
    int code = 0;
    const auto kindOf = [](const QString &tok, bool opener) -> QString {
        if (opener) {
            return tok == u"{++"_s ? u"insert"_s : tok == u"{--"_s ? u"delete"_s : tok == u"{=="_s ? u"comment"_s : QString();
        }
        return tok == u"++}"_s ? u"insert"_s : tok == u"--}"_s ? u"delete"_s : tok == u"==}"_s ? u"comment"_s : QString();
    };

    auto it = segRe.globalMatch(html);
    while (it.hasNext()) {
        const QString seg = it.next().captured(0);
        if (seg.startsWith(u'<')) {
            if (blockTag.match(seg).hasMatch()) {
                stack.clear();
            }
            if (codeOpen.match(seg).hasMatch()) {
                ++code;
            } else if (codeClose.match(seg).hasMatch()) {
                code = std::max(0, code - 1);
            }
            parts.append({seg});
            continue;
        }
        if (code) {
            parts.append({seg});
            continue;
        }
        int at = 0;
        int pos = 0;
        for (;;) {
            const auto t = tokenRe.match(seg, pos);
            if (!t.hasMatch()) {
                break;
            }
            const QString tok = t.captured(0);
            if (QStringView(seg).mid(at, t.capturedStart() - at).contains(u'\n')) {
                stack.clear();
            }
            if (t.capturedStart() > at) {
                parts.append({seg.mid(at, t.capturedStart() - at)});
            }
            at = t.capturedEnd();
            pos = at;
            const QString opener = kindOf(tok, true);
            if (!opener.isEmpty()) {
                Part p;
                p.text = tok;
                p.open = opener;
                parts.append(p);
                stack.append(parts.size() - 1);
                continue;
            }
            const QString kindClose = kindOf(tok, false);
            if (stack.isEmpty() || parts.at(stack.last()).open != kindClose) {
                parts.append({tok});
                continue;
            }
            const int top = stack.takeLast();
            const auto id = idRe().match(seg.mid(at));
            if (id.hasMatch()) {
                parts[top].id = id.captured(1);
                at += id.capturedLength(0);
                pos = at;
            }
            parts[top].closed = true;
            Part c;
            c.close = kindClose;
            parts.append(c);
        }
        if (at < seg.size()) {
            parts.append({seg.mid(at)});
        }
    }

    QString out;
    for (const Part &p : std::as_const(parts)) {
        if (!p.open.isEmpty()) {
            if (!p.closed) {
                out += p.text;
                continue;
            }
            QString style;
            if (p.open == u"insert"_s) {
                style = styles.insert;
            } else if (p.open == u"delete"_s) {
                style = styles.remove;
            } else {
                style = !p.id.isEmpty() && resolvedIds.contains(p.id) ? styles.resolved : styles.anchor;
            }
            out += u"<span style=\""_s + style.toHtmlEscaped() + u"\">"_s;
        } else if (!p.close.isEmpty()) {
            out += u"</span>"_s;
        } else {
            out += p.text;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Suggesting mode (docs/review.md): a port of suggestEdit in web/src/review.js.

namespace
{
const QChar Cursor(0xE000);

struct SEdit {
    int start;
    int end;
    QString text;
    bool wrap = false;
};

bool linkedToGoogle(const QJsonValue &g)
{
    if (g.isArray()) {
        return !g.toArray().isEmpty();
    }
    if (g.isString()) {
        return !g.toString().isEmpty();
    }
    return false;
}

QString mergeOwn(QString body, const QJsonObject &data, const QString &author, const QString &newId)
{
    const QJsonObject suggestions = data.value(u"suggestions"_s).toObject();
    const auto ownId = [&](const Mark &m) {
        if (m.id.isEmpty()) {
            return false;
        }
        const QJsonObject e = suggestions.value(m.id).toObject();
        return e.value(u"author"_s).toString() == author;
    };
    // A suggestion already sent to a Google Doc can grow (the sync sends it again,
    // docs/gdocs.md), but two that are both in the Doc stay apart.
    const auto linked = [&](const Mark &m) {
        return linkedToGoogle(suggestions.value(m.id).toObject().value(u"google"_s));
    };
    for (int guard = 0; guard < 1000; ++guard) {
        QList<Mark> ms;
        for (const Mark &m : parseMarks(body)) {
            if (m.type != u"comment"_s) {
                ms << m;
            }
        }
        bool done = true;
        for (int i = 0; i + 1 < ms.size(); ++i) {
            const Mark &a = ms.at(i);
            const Mark &b = ms.at(i + 1);
            if (a.type != b.type || a.end != b.start || !ownId(a) || !ownId(b) || a.parent != b.parent || (linked(a) && linked(b))) {
                continue;
            }
            // The linked one, else the one that was there first.
            const QString keep = linked(a) ? a.id : linked(b) ? b.id : a.id == newId ? b.id : a.id;
            const bool ins = a.type == u"insert"_s;
            body = body.left(a.start) + (ins ? u"{++"_s : u"{--"_s) + body.mid(a.from, a.to - a.from) + body.mid(b.from, b.to - b.from)
                + (ins ? u"++}"_s : u"--}"_s) + u"{#"_s + keep + u"}"_s + body.mid(b.end);
            done = false;
            break;
        }
        if (done) {
            break;
        }
    }
    return body;
}
}

std::optional<SuggestResult> suggestEdit(const QString &text, int from, int to, const QString &insert, const SuggestOptions &opts)
{
    const Split sp = split(text, true);
    const auto r = suggestEditIn(sp.body, sp.data, from, to, insert, opts);
    if (!r) {
        return std::nullopt;
    }
    return SuggestResult{join(r->body, r->data, true, true), r->cursor};
}

LineBreak lineBreakAt(const QString &body, int pos)
{
    QString t = body;
    int opened = 0;
    pos = std::clamp(pos, 0, int(t.size()));
    for (int guard = 0; guard < 20; ++guard) {
        // The innermost marker around pos (a suggestion inside an anchor first).
        std::optional<Mark> in;
        for (const Mark &m : editMarks(t)) {
            if (m.start < pos && pos < m.end && (!in || m.end - m.start < in->end - in->start)) {
                in = m;
            }
        }
        if (!in) {
            break;
        }
        if (pos <= in->from) {
            pos = in->start;
        } else if (pos >= in->to) {
            pos = in->end;
        } else {
            const QString close = t.mid(in->to, in->end - in->to);
            const QString open = t.mid(in->start, in->from - in->start);
            t = t.left(pos) + close + open + t.mid(pos);
            pos += close.size();
            opened += open.size();
        }
    }
    return LineBreak{t, pos, opened};
}

namespace
{
/// Without the coloured spans, and the insertions around them, that have nothing in them now (but the caret, which stays).
QString tidied(QString text)
{
    static const QRegularExpression color(u"<span[^<>]*>(\\x{E000}?)</span[ \\t]*>"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression inserted(u"\\{\\+\\+(\\x{E000}?)\\+\\+\\}(?:\\{#[A-Za-z0-9_-]{1,64}\\})?"_s);
    for (bool changed = true; changed;) {
        changed = false;
        for (qsizetype from = 0;;) {
            const auto m = color.match(text, from);
            if (!m.hasMatch()) {
                break;
            }
            from = m.capturedStart() + 1;
            if (Colors::tagAt(text, int(m.capturedStart())).length) {
                text.replace(m.capturedStart(), m.capturedLength(), m.captured(1));
                from = 0;
                changed = true;
            }
        }
        const qsizetype size = text.size();
        text.replace(inserted, u"\\1"_s);
        changed = changed || text.size() != size;
    }
    return text;
}
}

std::optional<SuggestBodyResult> suggestEditIn(const QString &body, QJsonObject data, int from, int to, const QString &insert, const SuggestOptions &opts)
{
    if (from > to) {
        std::swap(from, to);
    }
    to = std::min(to, int(body.size()));
    from = std::min(from, to);
    const QString author = opts.author;
    const QString id = opts.id;
    if (!validId(id)) {
        return std::nullopt;
    }
    if (insert.contains(u'\n')) {
        // Line by line: line breaks are typed directly, never inside a marker.
        const QStringList parts = QString(insert).remove(u'\r').split(u'\n');
        SuggestBodyResult r{body, data, from};
        SuggestOptions first = opts;
        first.forward = opts.forward || (parts.first().isEmpty() && from != to); // a replaced selection: the break after it
        if (const auto r0 = suggestEditIn(body, data, from, to, parts.first(), first)) {
            r = *r0;
        }
        for (int i = 1; i < parts.size(); ++i) {
            const LineBreak br = lineBreakAt(r.body, r.cursor);
            r.body = br.text.left(br.at) + u'\n' + br.text.mid(br.at);
            r.cursor = br.at + 1;
            if (!parts.at(i).isEmpty()) {
                if (const auto ri = suggestEditIn(r.body, r.data, r.cursor, r.cursor, parts.at(i), opts)) {
                    r = *ri;
                }
            }
        }
        return r;
    }
    const bool forward = opts.forward;
    const QList<Mark> marks = parseMarks(body);
    const QList<Colors::Span> colors = Colors::spans(body);
    /// The coloured span whose tags p is in.
    const auto tagged = [&](int p) -> const Colors::Span * {
        for (const Colors::Span &m : colors) {
            if ((p >= m.start && p < m.from) || (p >= m.to && p < m.end)) {
                return &m;
            }
        }
        return nullptr;
    };
    const QJsonObject suggestions = data.value(u"suggestions"_s).toObject();
    const auto own = [&](const Mark &m) {
        return m.type != u"comment"_s && !m.id.isEmpty() && suggestions.value(m.id).toObject().value(u"author"_s).toString() == author;
    };
    const QList<Line> ls = lines(body);
    const auto lineOf = [&](int p) -> const Line * {
        for (const Line &l : ls) {
            if (p >= l.start && p <= l.end) {
                return &l;
            }
        }
        return nullptr;
    };
    const auto inCode = [&](int p) {
        const Line *l = lineOf(p);
        if (!l) {
            return false;
        }
        if (l->code) {
            return true;
        }
        for (const auto &[a, b] : scanLine(l->text).code) {
            if (p > l->start + a && p < l->start + b) {
                // (All of the code goes: then the marks go around it.)
                return from > l->start + a || to < l->start + b;
            }
        }
        return false;
    };
    const auto suggestionAtPos = [&](int p) -> const Mark * {
        for (const Mark &m : marks) {
            if (m.type != u"comment"_s && p >= m.start && p < m.end) {
                return &m;
            }
        }
        return nullptr;
    };
    const auto commentAtPos = [&](int p) -> const Mark * {
        for (const Mark &m : marks) {
            if (m.type == u"comment"_s && p >= m.start && p < m.end) {
                return &m;
            }
        }
        return nullptr;
    };
    const auto charAt = [&](int p) {
        return p >= 0 && p < body.size() ? body.at(p) : QChar();
    };
    enum Kind { Keep, Drop, WrapIt };
    const auto kind = [&](int p) {
        const QChar ch = charAt(p);
        if (ch == u'\n' || ch == u'\r') {
            return Keep;
        }
        if (tagged(p)) {
            return Keep;
        }
        if (const Mark *m = suggestionAtPos(p)) {
            if (p < m->from || p >= m->to) {
                return Keep;
            }
            if (m->type == u"insert"_s && own(*m)) {
                return Drop;
            }
            return Keep;
        }
        const Mark *c = commentAtPos(p);
        if (c && (p < c->from || p >= c->to)) {
            return Keep;
        }
        if (inCode(p)) {
            return Drop;
        }
        return WrapIt;
    };
    // One character deleted next to a marker or text already suggested for
    // deletion: skip over it to the next character that can be deleted.
    if (insert.isEmpty() && to - from == 1) {
        for (int guard = 0; guard < 200 && kind(from) == Keep && charAt(from) != u'\n' && charAt(from) != u'\r'; ++guard) {
            const Mark *m = suggestionAtPos(from);
            Mark tag;
            if (const Colors::Span *c = tagged(from); c && (!m || (m->type == u"insert"_s && own(*m)))) {
                tag.start = c->start;
                tag.from = c->from;
                tag.to = c->to;
                tag.end = c->end;
                m = &tag;
            }
            if (!m) {
                m = commentAtPos(from);
            }
            if (!m) {
                break;
            }
            const bool around = m == &tag || m->type == u"comment"_s; // what is in it can be deleted
            if (forward) {
                const int stop = around ? (from < m->from ? m->from : m->end) : m->end;
                if (stop >= body.size() || charAt(stop) == u'\n') {
                    return std::nullopt;
                }
                from = stop;
            } else {
                const int stop = around ? (from >= m->to ? m->to : m->start) : m->start;
                if (stop <= 0 || charAt(stop - 1) == u'\n') {
                    return std::nullopt;
                }
                from = stop - 1;
            }
            to = from + 1;
        }
    }
    QList<SEdit> edits;
    int p = from;
    while (p < to) {
        const Kind k = kind(p);
        int q = p + 1;
        while (q < to && kind(q) == k && charAt(q) != u'\n') {
            ++q;
        }
        if (k == Drop) {
            const Mark *m = suggestionAtPos(p);
            if (m && m->type == u"insert"_s && p == m->from && q == m->to) {
                edits << SEdit{m->start, m->end, QString()};
            } else {
                edits << SEdit{p, q, QString()};
            }
        } else if (k == WrapIt) {
            edits << SEdit{p, q, u"{--"_s + body.mid(p, q - p) + u"--}{#"_s + id + u"}"_s, true};
        }
        p = q;
    }
    bool anyWrap = false;
    for (const SEdit &e : std::as_const(edits)) {
        anyWrap = anyWrap || e.wrap;
    }
    int at = from == to ? from : (anyWrap ? to : from);
    std::optional<SEdit> insertEdit;
    if (!insert.isEmpty()) {
        for (const Colors::Span &x : colors) {
            if ((at > x.start && at < x.from) || (at > x.to && at < x.end)) {
                at = at < x.from ? x.from : x.end;
                break;
            }
        }
        const Mark *m = nullptr;
        for (const Mark &x : marks) {
            if (x.type != u"comment"_s && at > x.start && at < x.end) {
                m = &x;
                break;
            }
        }
        if (!m) {
            for (const Mark &x : marks) {
                if (x.type == u"insert"_s && own(x) && at == x.end) {
                    m = &x;
                    break;
                }
            }
        }
        enum { New, Inside, Direct } mode = New;
        if (m && m->type == u"insert"_s && own(*m) && at >= m->from && at <= m->to) {
            mode = Inside;
        } else if (m && m->type == u"insert"_s && own(*m) && at == m->end) {
            mode = Inside;
            at = m->to;
        } else if (m) {
            at = m->end;
        }
        if (mode == Inside) {
            // Replacing all of an insertion's text: the marker stays, for the new text.
            for (SEdit &e : edits) {
                if (e.text.isEmpty() && e.start == m->start && e.end == m->end) {
                    e.start = m->from;
                    e.end = m->to;
                    at = m->from;
                }
            }
        }
        if (inCode(at)) {
            mode = Direct;
        }
        QString cleaned = insert;
        cleaned.remove(u'\r');
        QStringList parts = cleaned.split(u'\n');
        for (QString &s : parts) {
            s.replace(u"++}"_s, u"++\\}"_s);
        }
        const QString tail = u"++}{#"_s + id + u"}"_s;
        const auto wrapPart = [&](const QString &s, bool first) -> QString {
            if (s.isEmpty()) {
                return QString();
            }
            if (mode == Direct || (mode == Inside && first)) {
                return s;
            }
            return u"{++"_s + s + tail;
        };
        QString t;
        for (int i = 0; i < parts.size(); ++i) {
            if (i > 0) {
                t += u'\n';
            }
            const QString w = wrapPart(parts.at(i), i == 0);
            t += w;
            if (i == parts.size() - 1) {
                if (w.endsWith(tail)) {
                    t = t.left(t.size() - tail.size()) + Cursor + tail;
                } else {
                    t += Cursor;
                }
            }
        }
        insertEdit = SEdit{at, at, t};
    }
    if (edits.isEmpty() && !insertEdit) {
        return std::nullopt;
    }
    if (!insertEdit) {
        const int pos = forward ? to : from;
        SEdit *e = nullptr;
        for (SEdit &x : edits) {
            if (x.start <= pos && pos <= x.end && (x.start < pos || x.end > pos || x.start == pos)) {
                e = &x;
                break;
            }
        }
        if (e && forward && pos >= e->end) {
            e->text += Cursor;
        } else if (e && (pos <= e->start || e->text.isEmpty())) {
            e->text = forward && e->text.isEmpty() && pos == e->end ? QString(Cursor) : QString(Cursor + e->text);
        } else if (e) {
            e->text = forward ? QString(e->text + Cursor) : QString(Cursor + e->text);
        } else {
            edits << SEdit{pos, pos, QString(Cursor)};
        }
    } else {
        edits << *insertEdit;
    }
    // Later first: a deletion before what is inserted where it starts.
    std::stable_sort(edits.begin(), edits.end(), [](const SEdit &a, const SEdit &b) {
        return a.start != b.start ? a.start > b.start : a.end > b.end;
    });
    QString out = body;
    for (const SEdit &e : std::as_const(edits)) {
        out = out.left(e.start) + e.text + out.mid(e.end);
    }
    if (!colors.isEmpty()) {
        out = tidied(out);
    }
    if (out.contains(u"{#"_s + id + u"}"_s) && !suggestions.contains(id)) {
        QJsonObject sg = suggestions;
        sg.insert(id, QJsonObject{{u"author"_s, author}, {u"time"_s, opts.time.isEmpty() ? now() : opts.time}});
        data.insert(u"suggestions"_s, sg);
    }
    out = mergeOwn(out, data, author, id);
    const int cursor = out.indexOf(Cursor);
    out.remove(Cursor);
    return SuggestBodyResult{out, data, cursor < 0 ? from : int(cursor)};
}

DirectResult directEditIn(const QString &body, int from, int to, const QString &insert, bool forward)
{
    if (from > to) {
        std::swap(from, to);
    }
    from = std::clamp(from, 0, int(body.size()));
    to = std::clamp(to, 0, int(body.size()));
    const QList<Mark> marks = editMarks(body);
    const auto isSyntax = [&](int p) {
        for (const Mark &m : marks) {
            if ((p >= m.start && p < m.from) || (p >= m.to && p < m.end)) {
                return true;
            }
        }
        return false;
    };
    if (!insert.isEmpty() && from < to) {
        // Only syntax selected: nothing people see is replaced.
        bool seen = false;
        for (int p = from; p < to && !seen; ++p) {
            seen = !isSyntax(p);
        }
        if (!seen) {
            from = to = forward ? to : from;
        }
    }
    if (insert.contains(u'\n')) {
        QString cleaned = insert;
        cleaned.remove(u'\r');
        QStringList parts = cleaned.split(u'\n');
        // ("  \n" is a line break only when the blanks are the last of their line: after what is closed there.)
        QStringList blanks;
        for (int i = 0; i + 1 < parts.size(); ++i) {
            QString &part = parts[i];
            const qsizetype size = part.size();
            while (part.endsWith(u' ')) {
                part.chop(1);
            }
            blanks << QString(size - part.size(), u' ');
        }
        DirectResult r = directEditIn(body, from, to, parts.first(), forward);
        for (int i = 1; i < parts.size(); ++i) {
            // A break inside markers' text reopens them on the next line: go on in there.
            const LineBreak br = lineBreakAt(r.text, r.cursor);
            const QString t = br.text.left(br.at) + blanks.at(i - 1) + u'\n' + br.text.mid(br.at);
            const int next = br.at + int(blanks.at(i - 1).size()) + 1 + br.opened;
            r = directEditIn(t, next, next, parts.at(i), forward);
        }
        return r;
    }
    // Innermost first (shortest).
    QList<Mark> bySize = marks;
    std::stable_sort(bySize.begin(), bySize.end(), [](const Mark &a, const Mark &b) {
        return (a.end - a.start) < (b.end - b.start);
    });
    if (from == to) {
        // Typing: out of any syntax (the innermost marker decides).
        int pos = from;
        for (int guard = 0; guard < 10; ++guard) {
            const Mark *in = nullptr;
            for (const Mark &x : bySize) {
                if ((pos > x.start && pos < x.from) || (pos > x.to && pos < x.end)) {
                    in = &x;
                    break;
                }
            }
            if (!in) {
                break;
            }
            pos = pos < in->from ? in->from : in->end;
        }
        return {body.left(pos) + insert + body.mid(pos), int(pos + insert.size())};
    }
    QList<bool> del(body.size(), false);
    bool any = false;
    for (int p = from; p < to; ++p) {
        if (!isSyntax(p)) {
            del[p] = true;
            any = true;
        }
    }
    if (!any) {
        // Only syntax: the next character people see.
        int p = forward ? to : from - 1;
        while (p >= 0 && p < body.size() && isSyntax(p)) {
            p += forward ? 1 : -1;
        }
        if (p < 0 || p >= body.size()) {
            return {body, forward ? to : from};
        }
        del[p] = true;
    }
    // Markers left with no text go as a whole (inner ones first: their syntax is an anchor's text).
    for (const Mark &m : std::as_const(bySize)) {
        bool empty = true;
        for (int p = m.from; p < m.to && empty; ++p) {
            empty = del.at(p);
        }
        // (What is typed over all of a coloured text has its colour.)
        if (empty && !(!insert.isEmpty() && m.type == u"color"_s && from >= m.start && to <= m.end)) {
            for (int p = m.start; p < m.end; ++p) {
                del[p] = true;
            }
        }
    }
    // The insertion goes where the first deleted character was.
    const int first = int(del.indexOf(true));
    QString out;
    out.reserve(body.size() + insert.size());
    int cursor = 0;
    for (int p = 0; p <= body.size(); ++p) {
        if (p == first) {
            out += insert;
            cursor = int(out.size());
        }
        if (p < body.size() && !del.at(p)) {
            out += body.at(p);
        }
    }
    return {out, cursor};
}

Visible visibleText(const QString &md)
{
    QList<bool> drop(md.size(), false);
    const auto dropRange = [&](qsizetype a, qsizetype b) {
        for (qsizetype i = std::max<qsizetype>(0, a); i < std::min<qsizetype>(b, md.size()); ++i) {
            drop[i] = true;
        }
    };
    if (md.contains(u'{') || md.contains(u'<')) {
        for (const Mark &m : editMarks(md)) {
            dropRange(m.start, m.from);
            dropRange(m.to, m.end);
        }
    }
    static const QRegularExpression image(u"!\\[[^\\]]*\\]\\([^)\"]*(?:\"(?:[^\"\\\\\\n]|\\\\.)*\"[^)]*)?\\)"_s);
    static const QRegularExpression link(u"(\\[)[^\\]]*(\\]\\([^)]*\\))"_s);
    static const QRegularExpression syntax(u"\\[\\[|\\]\\]|</?[A-Za-z][^>]*>|^#{1,6}[ \\t]+|\\*+|~~|`+|\\\\(?=[!-/:-@\\[-`{-~])|(?<![\\p{L}\\p{N}])_+|_+(?![\\p{L}\\p{N}])"_s,
                                          QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression autolink(u"(<)[a-z][a-z0-9+.-]*:[^>\\s]*(>)"_s, QRegularExpression::CaseInsensitiveOption);
    for (auto it = image.globalMatch(md); it.hasNext();) {
        const auto m = it.next();
        dropRange(m.capturedStart(), m.capturedEnd());
    }
    for (auto it = link.globalMatch(md); it.hasNext();) {
        const auto m = it.next();
        dropRange(m.capturedStart(1), m.capturedEnd(1));
        dropRange(m.capturedStart(2), m.capturedEnd(2));
    }
    for (auto it = autolink.globalMatch(md); it.hasNext();) {
        const auto m = it.next();
        dropRange(m.capturedStart(1), m.capturedEnd(1));
        dropRange(m.capturedStart(2), m.capturedEnd(2));
    }
    for (auto it = syntax.globalMatch(md); it.hasNext();) {
        const auto m = it.next();
        dropRange(m.capturedStart(), m.capturedEnd());
    }
    Visible v;
    for (int i = 0; i < md.size(); ++i) {
        if (!drop.at(i)) {
            v.text += md.at(i) == u'\n' ? QChar(u' ') : md.at(i);
            v.map << i;
        }
    }
    return v;
}

DirectResult replaceVisible(const QString &md, int from, int to, const QString &insert)
{
    if (from > to) {
        std::swap(from, to);
    }
    from = std::clamp(from, 0, int(md.size()));
    to = std::clamp(to, 0, int(md.size()));
    QList<bool> syntax(md.size(), false);
    for (const Mark &m : editMarks(md)) {
        for (int p = m.start; p < m.from; ++p) {
            syntax[p] = true;
        }
        for (int p = m.to; p < m.end; ++p) {
            syntax[p] = true;
        }
    }
    const auto delim = [&](int p) {
        const QChar c = md.at(p);
        return !syntax.at(p) && (c == u'*' || c == u'_' || c == u'~' || c == u'`');
    };
    while (from > 0 && delim(from - 1)) {
        --from;
    }
    while (to < md.size() && delim(to)) {
        ++to;
    }
    // Delimiter runs in the range; paired ones (same character and length) go.
    struct Run {
        int start;
        int end;
    };
    QList<Run> kept;
    std::map<QString, QList<Run>> open;
    for (int p = from; p < to;) {
        if (!delim(p)) {
            ++p;
            continue;
        }
        int q = p;
        while (q < to && md.at(q) == md.at(p) && !syntax.at(q)) {
            ++q;
        }
        const QString key = md.mid(p, q - p);
        auto &list = open[key];
        if (!list.isEmpty()) {
            list.removeLast();
        } else {
            list << Run{p, q};
        }
        p = q;
    }
    for (const auto &[key, list] : open) {
        kept << list;
    }
    std::sort(kept.begin(), kept.end(), [](const Run &a, const Run &b) {
        return a.start < b.start;
    });
    // The pieces between kept runs, right to left; the insertion in the first.
    QList<Run> pieces;
    int p = from;
    for (const Run &r : std::as_const(kept)) {
        pieces << Run{p, r.start};
        p = r.end;
    }
    pieces << Run{p, to};
    DirectResult r{md, from};
    for (qsizetype i = pieces.size() - 1; i >= 0; --i) {
        const Run &piece = pieces.at(i);
        if (i > 0 && piece.start == piece.end) {
            continue;
        }
        bool any = false;
        for (int x = piece.start; x < piece.end && !any; ++x) {
            any = !syntax.at(x);
        }
        if (!any && (i > 0 || insert.isEmpty())) {
            continue; // only marker syntax: nothing to do (directEdit would delete a neighbour)
        }
        r = directEditIn(r.text, piece.start, any ? piece.end : piece.start, i == 0 ? insert : QString());
    }
    return r;
}

std::optional<DirectResult> directEdit(const QString &text, int from, int to, const QString &insert, bool forward)
{
    const Split sp = split(text, true);
    if (std::max(from, to) > sp.body.size()) {
        return std::nullopt;
    }
    const DirectResult r = directEditIn(sp.body, from, to, insert, forward);
    return DirectResult{join(r.text, sp.data, true, true), r.cursor};
}

int skipMarkerSyntax(const QString &text, int pos, bool forward)
{
    pos = std::clamp(pos, 0, int(text.size()));
    for (int guard = 0; guard < 50; ++guard) {
        bool moved = false;
        for (const Mark &m : editMarks(text)) {
            // Strictly inside the opener, or inside the closer and its {#id}.
            const bool inOpen = pos > m.start && pos < m.from;
            const bool inClose = pos > m.to && pos < m.end;
            if (inOpen) {
                pos = forward ? m.from : m.start;
                moved = true;
            } else if (inClose) {
                pos = forward ? m.end : m.to;
                moved = true;
            }
        }
        if (!moved) {
            break;
        }
    }
    return pos;
}

QString newId(const QString &prefix)
{
    static const QString abc = u"abcdefghijklmnopqrstuvwxyz0123456789"_s;
    QString s = prefix;
    for (int i = 0; i < 8; ++i) {
        s += abc.at(QRandomGenerator::global()->bounded(int(abc.size())));
    }
    return s;
}

QString now()
{
    return QDateTime::currentDateTimeUtc().toString(u"yyyy-MM-ddTHH:mm:ssZ"_s);
}
}

// ---------------------------------------------------------------------------

ReviewHelper::ReviewHelper(QObject *parent)
    : QObject(parent)
{
}

QVariantMap ReviewHelper::overview(const QString &markdown) const
{
    return Review::overview(markdown).toVariantMap();
}

QStringList ReviewHelper::resolvedIds(const QString &markdown) const
{
    QStringList out;
    const QJsonObject comments = Review::readData(markdown).data.value(u"comments"_s).toObject();
    for (auto it = comments.begin(); it != comments.end(); ++it) {
        if (it.value().toObject().value(u"status"_s).toString() == u"resolved"_s) {
            out << it.key();
        }
    }
    return out;
}

QString ReviewHelper::renderHtml(const QString &html, const QStringList &resolvedIds, const QString &suggestColor, const QString &anchorColor, const QString &deleteColor) const
{
    Review::Styles styles;
    styles.insert = u"color:"_s + suggestColor + u"; text-decoration: underline;"_s;
    styles.remove = u"color:"_s + (deleteColor.isEmpty() ? suggestColor : deleteColor) + u"; text-decoration: line-through;"_s;
    styles.anchor = u"background-color:"_s + anchorColor + u";"_s;
    styles.resolved = QString();
    return Review::renderHtml(html, resolvedIds, styles);
}

bool ReviewHelper::hasHidden(const QString &text) const
{
    return hasMarkers(text) || !Colors::spans(text).isEmpty();
}

bool ReviewHelper::hasMarkers(const QString &text) const
{
    return text.contains(u"{++"_s) || text.contains(u"{--"_s) || text.contains(u"{=="_s);
}

QString ReviewHelper::newId(const QString &prefix) const
{
    return Review::newId(prefix);
}

QVariantMap ReviewHelper::lineBreakAt(const QString &blockText, int pos) const
{
    const Review::LineBreak br = Review::lineBreakAt(blockText, pos);
    return QVariantMap{{u"text"_s, br.text}, {u"at"_s, br.at}};
}

QVariantMap ReviewHelper::suggestInBlock(const QString &blockText, const QString &reviewLine, int from, int to, const QString &insert, bool forward) const
{
    const QJsonObject data = Review::readData(reviewLine).data; // (with suggestions still being typed: MDTreeModel::reviewData)
    Review::SuggestOptions opts;
    opts.author = authorName();
    opts.time = Review::now();
    opts.id = Review::newId(u"s"_s);
    opts.forward = forward;
    const auto r = Review::suggestEditIn(blockText, data, from, to, insert, opts);
    if (!r) {
        return {{u"ok"_s, false}};
    }
    const bool known = data.value(u"suggestions"_s).toObject().contains(opts.id);
    const bool added = !known && r->body.contains(u"{#"_s + opts.id + u"}"_s);
    return {{u"ok"_s, true},
            {u"text"_s, r->body},
            {u"cursor"_s, r->cursor},
            {u"newId"_s, added ? opts.id : QString()},
            {u"author"_s, opts.author},
            {u"time"_s, opts.time}};
}

QVariantMap ReviewHelper::directInBlock(const QString &blockText, int from, int to, const QString &insert, bool forward) const
{
    const Review::DirectResult r = Review::directEditIn(blockText, from, to, insert, forward);
    return {{u"text"_s, r.text}, {u"cursor"_s, r.cursor}};
}

QVariantMap ReviewHelper::replaceVisible(const QString &md, int from, int to, const QString &insert) const
{
    const Review::DirectResult r = Review::replaceVisible(md, from, to, insert);
    return {{u"text"_s, r.text}, {u"cursor"_s, r.cursor}};
}

bool ReviewHelper::inSyntax(const QString &text, int pos) const
{
    for (const Review::Mark &m : Review::editMarks(text)) {
        if ((pos > m.start && pos < m.from) || (pos > m.to && pos < m.end)) {
            return true;
        }
    }
    return false;
}

bool ReviewHelper::touchesSyntax(const QString &text, int from, int to) const
{
    if (from > to) {
        std::swap(from, to);
    }
    for (const Review::Mark &m : Review::editMarks(text)) {
        if ((from < m.from && to > m.start) || (from < m.end && to > m.to)) {
            return true;
        }
    }
    return false;
}

int ReviewHelper::skipSyntax(const QString &text, int pos, bool forward) const
{
    return Review::skipMarkerSyntax(text, pos, forward);
}

namespace
{
QList<bool> syntaxMask(const QString &text)
{
    QList<bool> mask(text.size(), false);
    if (!text.contains(u'{') && !text.contains(u'<')) {
        return mask;
    }
    for (const Review::Mark &m : Review::editMarks(text)) {
        for (int p = m.start; p < m.from; ++p) {
            mask[p] = true;
        }
        for (int p = m.to; p < m.end; ++p) {
            mask[p] = true;
        }
    }
    return mask;
}
}

int ReviewHelper::stepCaret(const QString &text, int pos, bool forward) const
{
    const QList<bool> mask = syntaxMask(text);
    int p = std::clamp(pos, 0, int(text.size()));
    if (forward) {
        while (p < text.size() && mask.at(p)) {
            ++p;
        }
        if (p < text.size()) {
            p += (text.at(p).isHighSurrogate() && p + 1 < text.size()) ? 2 : 1;
        }
    } else {
        while (p > 0 && mask.at(p - 1)) {
            --p;
        }
        if (p > 0) {
            p -= (text.at(p - 1).isLowSurrogate() && p > 1) ? 2 : 1;
        }
    }
    return p;
}

bool ReviewHelper::hasVisible(const QString &text, int from, int to) const
{
    const QList<bool> mask = syntaxMask(text);
    from = std::clamp(from, 0, int(text.size()));
    to = std::clamp(to, 0, int(text.size()));
    for (int p = from; p < to; ++p) {
        if (!mask.at(p)) {
            return true;
        }
    }
    return false;
}

QString ReviewHelper::copyText(const QString &text, int from, int to) const
{
    if (from > to) {
        std::swap(from, to);
    }
    from = std::clamp(from, 0, int(text.size()));
    to = std::clamp(to, 0, int(text.size()));
    QList<bool> drop(text.size(), false);
    for (const Review::Mark &m : Review::editMarks(text)) {
        if (m.start >= from && m.end <= to) {
            continue; // whole: kept as it is
        }
        for (int p = m.start; p < m.from; ++p) {
            drop[p] = true;
        }
        for (int p = m.to; p < m.end; ++p) {
            drop[p] = true;
        }
    }
    QString out;
    for (int p = from; p < to; ++p) {
        if (!drop.at(p)) {
            out += text.at(p);
        }
    }
    return out;
}

void ReviewHelper::copyToClipboard(const QString &text, int from, int to) const
{
    QGuiApplication::clipboard()->setText(copyText(text, from, to));
}

QString ReviewHelper::clipboardText() const
{
    return QGuiApplication::clipboard()->text();
}

void ReviewHelper::setClipboardText(const QString &text) const
{
    QGuiApplication::clipboard()->setText(text);
}

QString ReviewHelper::now() const
{
    return Review::now();
}

QString ReviewHelper::googleDocUrl(const QString &notePath) const
{
    QString path = notePath;
    if (path.startsWith(u"file://"_s)) {
        path = QUrl(path).toLocalFile();
    }
    const QString text = NoteIO::readText(path);
    if (!text.contains(u"marknote-review"_s)) {
        return {};
    }
    const QString docId = GDocs::linkOf(text).value(u"docId"_s).toString();
    return docId.isEmpty() ? QString() : GDocs::docUrl(docId);
}

QString ReviewHelper::authorName() const
{
    const QString configured = Config::self()->reviewName().trimmed();
    if (!configured.isEmpty()) {
        return configured;
    }
    const KUser user;
    const QString full = user.property(KUser::FullName).toString().trimmed();
    return full.isEmpty() ? user.loginName() : full;
}

QString ReviewHelper::shortAge(const QString &time) const
{
    const QDateTime t = QDateTime::fromString(time, Qt::ISODate);
    if (!t.isValid()) {
        return QString();
    }
    const qint64 s = std::max<qint64>(0, t.secsTo(QDateTime::currentDateTimeUtc()));
    if (s < 60) {
        return i18nc("@info:status a very short age", "now");
    }
    if (s < 3600) {
        return i18nc("@info:status minutes ago, short", "%1m", s / 60);
    }
    if (s < 86400) {
        return i18nc("@info:status hours ago, short", "%1h", s / 3600);
    }
    return i18nc("@info:status days ago, short", "%1d", s / 86400);
}

QString ReviewHelper::relativeTime(const QString &time) const
{
    const QDateTime t = QDateTime::fromString(time, Qt::ISODate);
    if (!t.isValid()) {
        return QString();
    }
    return KFormat().formatRelativeDateTime(t.toLocalTime(), QLocale::ShortFormat);
}
