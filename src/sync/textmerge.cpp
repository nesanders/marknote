// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "textmerge.h"

#include "../actionblock.h"
#include "../reviewblock.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <vector>

using namespace Qt::StringLiterals;

namespace TextMerge
{
namespace
{
/// Lines with their line ending kept, so joining gives the text back.
QStringList splitLines(const QString &text)
{
    QStringList out;
    qsizetype start = 0;
    while (start < text.size()) {
        const qsizetype nl = text.indexOf(u'\n', start);
        if (nl < 0) {
            out << text.mid(start);
            break;
        }
        out << text.mid(start, nl - start + 1);
        start = nl + 1;
    }
    return out;
}

struct Hunk {
    int from = 0; ///< replace base[from, to) with lines
    int to = 0;
    QStringList lines;
    int side = 0; ///< 0 ours, 1 theirs
};

/// The edits turning a into b, ascending; any two are separated by at least one unchanged line.
QList<Hunk> diffHunks(const QStringList &a, const QStringList &b)
{
    const int na = int(a.size());
    const int nb = int(b.size());
    int pre = 0;
    while (pre < na && pre < nb && a.at(pre) == b.at(pre)) {
        ++pre;
    }
    int suf = 0;
    while (suf < na - pre && suf < nb - pre && a.at(na - 1 - suf) == b.at(nb - 1 - suf)) {
        ++suf;
    }
    const int n = na - pre - suf;
    const int m = nb - pre - suf;
    QList<Hunk> out;
    if (n == 0 && m == 0) {
        return out;
    }
    // Too large to compare line by line (rare in notes): one hunk.
    if (n == 0 || m == 0 || qint64(n + 1) * qint64(m + 1) > 4'000'000) {
        out.append({pre, pre + n, b.mid(pre, m), 0});
        return out;
    }
    // L[i][j]: longest common subsequence of a[pre+i ..] and b[pre+j ..].
    std::vector<int> L(size_t(n + 1) * size_t(m + 1), 0);
    const auto at = [&](int i, int j) -> int & {
        return L[size_t(i) * size_t(m + 1) + size_t(j)];
    };
    for (int i = n - 1; i >= 0; --i) {
        for (int j = m - 1; j >= 0; --j) {
            at(i, j) = a.at(pre + i) == b.at(pre + j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
        }
    }
    int i = 0;
    int j = 0;
    int hi = -1;
    int hj = -1;
    const auto flush = [&]() {
        if (hi >= 0) {
            out.append({pre + hi, pre + i, b.mid(pre + hj, j - hj), 0});
            hi = hj = -1;
        }
    };
    while (i < n || j < m) {
        if (i < n && j < m && a.at(pre + i) == b.at(pre + j)) {
            flush();
            ++i;
            ++j;
            continue;
        }
        if (hi < 0) {
            hi = i;
            hj = j;
        }
        if (j < m && (i == n || at(i, j + 1) >= at(i + 1, j))) {
            ++j;
        } else {
            ++i;
        }
    }
    flush();
    return out;
}

QStringList applyIn(const QStringList &base, int from, int to, const QList<Hunk> &hunks)
{
    QStringList out;
    int pos = from;
    for (const Hunk &h : hunks) {
        out += base.mid(pos, h.from - pos);
        out += h.lines;
        pos = h.to;
    }
    out += base.mid(pos, to - pos);
    return out;
}

/// A line that is a thing of its own: a list item (or a line of its notes), a row of a table.
bool isRow(const QString &line)
{
    static const QRegularExpression re(u"^\\s*(?:[-*+]|\\d{1,9}[.)])(?:\\s|$)|^\\s+\\S|^\\s*\\|.*\\|\\s*$"_s);
    return re.match(line).hasMatch();
}

bool isNotes(const QString &line)
{
    static const QRegularExpression indented(u"^\\s+\\S"_s);
    static const QRegularExpression item(u"^\\s*(?:[-*+]|\\d{1,9}[.)])\\s"_s);
    return indented.match(line).hasMatch() && !item.match(line).hasMatch();
}

/// Hunks next to each other, put together: possible when they are about
/// different items of a list or rows of a table (docs/sync.md): an item edited
/// here and another added, edited or removed right beside it there. False when
/// both sides changed the same line, or lines of a running text.
bool rowByRow(const QStringList &base, const QList<Hunk> &cluster, int from, int to, QStringList *merged)
{
    QStringList out;
    int at = from;
    const Hunk *last = nullptr;
    for (const Hunk &h : cluster) {
        const QStringList before = base.mid(h.from, h.to - h.from);
        if (!std::all_of(before.cbegin(), before.cend(), isRow) || !std::all_of(h.lines.cbegin(), h.lines.cend(), isRow)) {
            return false;
        }
        if (h.from < at) {
            return false; // the same line
        }
        const bool adds = h.from == h.to;
        if (adds && h.from < base.size() && isNotes(base.at(h.from))) {
            return false; // between an item and its notes
        }
        if (last && last->side != h.side && adds && last->from == h.from && last->to == h.to) {
            // Both added something at the same place: only in a to-do list (docs/todo.md), ours first.
            const QString text = base.join(QString());
            if (!ActionBlock::isListAppend(text, h.from, last->lines) || !ActionBlock::isListAppend(text, h.from, h.lines)) {
                return false;
            }
        }
        out += base.mid(at, h.from - at);
        out += h.lines;
        at = h.to;
        last = &h;
    }
    out += base.mid(at, to - at);
    for (int i = 0; i + 1 < out.size(); ++i) {
        if (!out.at(i).endsWith(u'\n')) {
            out[i] += u'\n';
        }
    }
    *merged = out;
    return true;
}
} // namespace

Result mergeLines(const QString &base, const QString &ours, const QString &theirs)
{
    if (ours == theirs) {
        return {true, ours};
    }
    if (ours == base) {
        return {true, theirs};
    }
    if (theirs == base) {
        return {true, ours};
    }
    const QStringList b = splitLines(base);
    QList<Hunk> all = diffHunks(b, splitLines(ours));
    for (Hunk h : diffHunks(b, splitLines(theirs))) {
        h.side = 1;
        all.append(h);
    }
    std::stable_sort(all.begin(), all.end(), [](const Hunk &x, const Hunk &y) {
        return x.from != y.from ? x.from < y.from : x.to < y.to;
    });

    QStringList out;
    int pos = 0;
    int k = 0;
    while (k < all.size()) {
        // A cluster: hunks that overlap, or insert at the same place.
        int from = all.at(k).from;
        int to = all.at(k).to;
        QList<Hunk> cluster{all.at(k)};
        ++k;
        while (k < all.size()) {
            const Hunk &h = all.at(k);
            // Touching counts: changes to lines next to each other overlap (as in git).
            const bool joins = h.from <= to || h.from == from;
            if (!joins) {
                break;
            }
            to = std::max(to, h.to);
            cluster.append(h);
            ++k;
        }
        QList<Hunk> mine;
        QList<Hunk> other;
        for (const Hunk &h : std::as_const(cluster)) {
            (h.side == 0 ? mine : other).append(h);
        }
        out += b.mid(pos, from - pos);
        if (other.isEmpty()) {
            out += applyIn(b, from, to, mine);
        } else if (mine.isEmpty()) {
            out += applyIn(b, from, to, other);
        } else {
            const QStringList o = applyIn(b, from, to, mine);
            if (o == applyIn(b, from, to, other)) {
                out += o; // the same change on both sides
            } else {
                QStringList rows;
                if (!rowByRow(b, cluster, from, to, &rows)) {
                    return {false, {}};
                }
                out += rows;
            }
        }
        pos = to;
    }
    out += b.mid(pos);
    return {true, out.join(QString())};
}

QJsonObject mergeJson(const QJsonObject &base, const QJsonObject &ours, const QJsonObject &theirs, bool preferTheirs)
{
    QSet<QString> keys;
    for (const QJsonObject *o : {&base, &ours, &theirs}) {
        for (auto it = o->begin(); it != o->end(); ++it) {
            keys.insert(it.key());
        }
    }
    QStringList sorted(keys.cbegin(), keys.cend());
    sorted.sort();
    QJsonObject out;
    for (const QString &key : std::as_const(sorted)) {
        const QJsonValue b = base.value(key);
        const QJsonValue o = ours.value(key);
        const QJsonValue t = theirs.value(key);
        QJsonValue v;
        if (o == t || t == b) {
            v = o;
        } else if (o == b) {
            v = t;
        } else if (o.isObject() && t.isObject() && (b.isObject() || b.isUndefined())) {
            v = mergeJson(b.toObject(), o.toObject(), t.toObject(), preferTheirs);
        } else {
            v = preferTheirs ? t : o; // both changed it differently
        }
        if (!v.isUndefined()) {
            out.insert(key, v);
        }
    }
    return out;
}

Result mergeNote(const QString &base, const QString &ours, const QString &theirs)
{
    if (ours == theirs || theirs == base) {
        return {true, ours};
    }
    if (ours == base) {
        return {true, theirs};
    }
    const bool hasData = base.contains(u"marknote-review"_s) || ours.contains(u"marknote-review"_s) || theirs.contains(u"marknote-review"_s);
    if (!hasData) {
        return mergeLines(base, ours, theirs);
    }
    const Review::Split sb = Review::split(base);
    const Review::Split so = Review::split(ours);
    const Review::Split st = Review::split(theirs);
    const Result body = mergeLines(sb.body, so.body, st.body);
    if (!body.clean) {
        return body;
    }
    // Values both changed: the side that synced with its Google Doc last knows best.
    const auto synced = [](const QJsonObject &data) {
        return data.value(u"google"_s).toObject().value(u"synced"_s).toString();
    };
    const QJsonObject data = mergeJson(sb.data, so.data, st.data, synced(st.data) > synced(so.data));
    if (body.text == so.body && data == so.data) {
        return {true, ours};
    }
    if (body.text == st.body && data == st.data) {
        return {true, theirs};
    }
    return {true, Review::join(body.text, data, false)};
}

QList<DiffLine> diffLines(const QString &from, const QString &to)
{
    const QStringList a = splitLines(from);
    const QStringList b = splitLines(to);
    const auto strip = [](QString l) {
        while (l.endsWith(u'\n') || l.endsWith(u'\r')) {
            l.chop(1);
        }
        return l;
    };
    QList<DiffLine> out;
    int pos = 0;
    for (const Hunk &h : diffHunks(a, b)) {
        for (int i = pos; i < h.from; ++i) {
            out.append({u' ', strip(a.at(i))});
        }
        for (int i = h.from; i < h.to; ++i) {
            out.append({u'-', strip(a.at(i))});
        }
        for (const QString &l : h.lines) {
            out.append({u'+', strip(l)});
        }
        pos = h.to;
    }
    for (int i = pos; i < a.size(); ++i) {
        out.append({u' ', strip(a.at(i))});
    }
    return out;
}

} // namespace TextMerge
