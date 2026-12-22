// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocsdiff.h"

#include <QRegularExpression>

#include <vector>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
namespace
{
QStringList tokens(const QString &s, bool words)
{
    QStringList out;
    if (!words) {
        out.reserve(s.size());
        for (const QChar c : s) {
            out << QString(c);
        }
        return out;
    }
    static const QRegularExpression re(u"[\\p{L}\\p{N}_]+|[ \\t]+|[\\s\\S]"_s);
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        out << it.next().captured(0);
    }
    return out;
}

struct TokHunk {
    int from, to, bFrom, bTo;
};

/// More edits than this: too far apart to compare token by token (the trace grows with their square).
constexpr int MaxEdits = 3000;

QList<TokHunk> myers(const QStringList &A0, const QStringList &B0, bool *gaveUp = nullptr)
{
    int pre = 0;
    while (pre < A0.size() && pre < B0.size() && A0.at(pre) == B0.at(pre)) {
        ++pre;
    }
    int suf = 0;
    while (suf < A0.size() - pre && suf < B0.size() - pre && A0.at(A0.size() - 1 - suf) == B0.at(B0.size() - 1 - suf)) {
        ++suf;
    }
    const QStringList A = A0.mid(pre, A0.size() - pre - suf);
    const QStringList B = B0.mid(pre, B0.size() - pre - suf);
    if (A.isEmpty() && B.isEmpty()) {
        return {};
    }
    if (A.isEmpty() || B.isEmpty()) {
        return {{pre, pre + int(A.size()), pre, pre + int(B.size())}};
    }
    const int n = A.size();
    const int m = B.size();
    const int max = n + m;
    std::vector<int> v(2 * max + 2, 0);
    std::vector<std::vector<int>> trace;
    bool found = false;
    for (int d = 0; d <= max && !found; ++d) {
        if (d > MaxEdits) {
            if (gaveUp) {
                *gaveUp = true;
            }
            return {{pre, pre + n, pre, pre + m}};
        }
        // Only the diagonals step d reads: k from -d-1 to d+1.
        trace.emplace_back(v.begin() + std::max(0, max - d - 1), v.begin() + std::min(2 * max + 2, max + d + 2));
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && v[max + k - 1] < v[max + k + 1])) ? v[max + k + 1] : v[max + k - 1] + 1;
            int y = x - k;
            while (x < n && y < m && A.at(x) == B.at(y)) {
                ++x;
                ++y;
            }
            v[max + k] = x;
            if (x >= n && y >= m) {
                found = true;
                break;
            }
        }
    }
    std::vector<char> ops;
    int x = n;
    int y = m;
    for (int d = int(trace.size()) - 1; d > 0; --d) {
        const std::vector<int> &vv = trace[d];
        const int mid = max - std::max(0, max - d - 1);
        const int k = x - y;
        const int prevK = (k == -d || (k != d && vv[mid + k - 1] < vv[mid + k + 1])) ? k + 1 : k - 1;
        const int px = vv[mid + prevK];
        const int py = px - prevK;
        while (x > px && y > py) {
            ops.push_back('e');
            --x;
            --y;
        }
        if (x == px) {
            ops.push_back('i');
            --y;
        } else {
            ops.push_back('d');
            --x;
        }
    }
    while (x > 0 && y > 0) {
        ops.push_back('e');
        --x;
        --y;
    }
    std::reverse(ops.begin(), ops.end());
    QList<TokHunk> hunks;
    int ai = pre;
    int bi = pre;
    bool open = false;
    TokHunk cur{};
    for (const char op : ops) {
        if (op == 'e') {
            if (open) {
                hunks << cur;
            }
            open = false;
            ++ai;
            ++bi;
            continue;
        }
        if (!open) {
            cur = {ai, ai, bi, bi};
            open = true;
        }
        if (op == 'd') {
            cur.to = ++ai;
        } else {
            cur.bTo = ++bi;
        }
    }
    if (open) {
        hunks << cur;
    }
    return hunks;
}

QList<int> offsets(const QStringList &t)
{
    QList<int> o{0};
    for (const QString &x : t) {
        o << o.last() + int(x.size());
    }
    return o;
}

bool clash(const Hunk &h, const Hunk &g)
{
    if (h.from < g.to && g.from < h.to) {
        return true;
    }
    if (h.from == h.to && g.from < h.from && h.from < g.to) {
        return true;
    }
    if (g.from == g.to && h.from < g.from && g.from < h.to) {
        return true;
    }
    return false;
}

/// The same edit on both sides; spaces and line breaks aside (a suggestion with a line
/// break the note could not show, accepted on both sides, has a space there).
bool same(const Hunk &h, const Hunk &g)
{
    return h.from == g.from && h.to == g.to && (h.text == g.text || (!h.text.simplified().isEmpty() && h.text.simplified() == g.text.simplified()));
}

/// Whether h (theirs) is the start of g (ours): our own text, sent by a sync whose result was lost, typed on since.
bool begins(const Hunk &g, const Hunk &h)
{
    return g.from == h.from && g.to == h.to && !h.text.simplified().isEmpty() && g.text.simplified().startsWith(h.text.simplified());
}
}

QStringList lines(const QString &text)
{
    QStringList out;
    for (int a = 0; a < text.size();) {
        const int nl = int(text.indexOf(u'\n', a));
        const int b = nl < 0 ? int(text.size()) : nl + 1;
        out << text.mid(a, b - a);
        a = b;
    }
    return out;
}

QSet<int> unmatched(const QStringList &mine, const QStringList &other)
{
    QSet<int> out;
    for (const TokHunk &h : myers(mine, other)) {
        for (int i = h.from; i < h.to; ++i) {
            out.insert(i);
        }
    }
    return out;
}

QList<Hunk> diff(const QString &a, const QString &b, bool words)
{
    const QStringList ta = tokens(a, words);
    const QStringList tb = tokens(b, words);
    const QList<int> offA = offsets(ta);
    QList<Hunk> out;
    bool gaveUp = false;
    const QList<TokHunk> hunks = myers(ta, tb, &gaveUp);
    if (gaveUp) {
        // Very different texts: by lines first, then inside each changed run of lines.
        const QStringList la = lines(a);
        const QStringList lb = lines(b);
        const QList<int> offLines = offsets(la);
        for (const TokHunk &l : myers(la, lb)) {
            const QString from = la.mid(l.from, l.to - l.from).join(QString());
            const QString to = lb.mid(l.bFrom, l.bTo - l.bFrom).join(QString());
            const QStringList fa = tokens(from, words);
            const QStringList fb = tokens(to, words);
            const QList<int> offF = offsets(fa);
            for (const TokHunk &h : myers(fa, fb)) {
                out << Hunk{offLines.at(l.from) + offF.at(h.from), offLines.at(l.from) + offF.at(h.to), fb.mid(h.bFrom, h.bTo - h.bFrom).join(QString())};
            }
        }
        return out;
    }
    for (const TokHunk &h : hunks) {
        out << Hunk{offA.at(h.from), offA.at(h.to), tb.mid(h.bFrom, h.bTo - h.bFrom).join(QString())};
    }
    return out;
}

QString patch(const QString &a, const QList<Hunk> &hunks)
{
    QString out;
    int at = 0;
    for (const Hunk &h : hunks) {
        out += a.mid(at, h.from - at) + h.text;
        at = h.to;
    }
    return out + a.mid(at);
}

QList<Hunk> theirsOnto(const QString &base, const QString &ours, const QString &theirs)
{
    const QList<Hunk> mine = diff(base, ours, true);
    const QList<Hunk> yours = diff(base, theirs, true);
    QList<Hunk> out;
    for (const Hunk &h : yours) {
        bool skip = false;
        for (const Hunk &g : mine) {
            if (same(g, h) || begins(g, h) || clash(g, h)) {
                skip = true;
                break;
            }
        }
        if (skip) {
            continue;
        }
        int shift = 0;
        for (const Hunk &g : mine) {
            const bool before = g.to < h.from || (g.to == h.from && (g.from < h.from || (g.from == g.to && h.from != h.to)));
            if (before) {
                shift += int(g.text.size()) - (g.to - g.from);
            }
        }
        out << Hunk{h.from + shift, h.to + shift, h.text};
    }
    return out;
}
}
