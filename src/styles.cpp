// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "styles.h"

#include "colors.h"

#include <QHash>
#include <QSet>

#include <algorithm>

using namespace Qt::Literals::StringLiterals;
using Colors::Node;
using Colors::Place;

namespace Styles
{
namespace
{
using Range = std::pair<int, int>;

Node::Kind kindOf(Style style)
{
    return style == Bold ? Node::Bold : style == Italic ? Node::Italic : style == Strike ? Node::Strike : Node::Code;
}

QString markOf(Style style)
{
    return style == Bold ? u"**"_s : style == Italic ? u"*"_s : style == Strike ? u"~~"_s : u"`"_s;
}

Range trimmed(const QString &text, Range r)
{
    while (r.first < r.second && text.at(r.first).isSpace()) {
        ++r.first;
    }
    while (r.second > r.first && text.at(r.second - 1).isSpace()) {
        --r.second;
    }
    return r;
}

/// [from, to) in parts that Markdown can have marks around: none has half of a link or of other marks in it. @p own: the style's, which go.
QList<Range> pieces(const QString &text, const QList<Node> &nodes, const QList<Node> &own, int from, int to)
{
    QList<Range> list{{from, to}};
    for (const Node &n : nodes) {
        QList<Range> next;
        for (const auto &[a, b] : std::as_const(list)) {
            if (b <= n.from || a >= n.to || (a <= n.from && b >= n.to)) {
                next.append({a, b});
            } else if (n.kind == Node::Whole || n.kind == Node::Code || (n.kind != Node::Review && a <= n.a && b >= n.b)) {
                // (Around the marks of a text that is in it from one end to the other, but in those of a suggestion or comment.)
                next.append({std::min(a, n.from), std::max(b, n.to)});
            } else if (a >= n.a && b <= n.b) {
                next.append({a, b});
            } else {
                next.append({{a, std::min(b, n.from)}, {std::max(a, n.a), std::min(b, n.b)}, {std::max(a, n.to), b}});
            }
        }
        list = next;
    }
    // (Marks between a letter and a sign are none for Markdown.)
    const auto plain = [&](int at) {
        const QChar c = text.at(at);
        const auto marks = [at](const Node &n) {
            return n.from <= at && at < n.to && (at < n.a || at >= n.b || n.kind == Node::Whole);
        };
        return (c.isPunct() || c.isSymbol()) && std::ranges::none_of(nodes, marks) && std::ranges::none_of(own, marks);
    };
    QList<Range> out;
    for (const Range &r : std::as_const(list)) {
        if (r.first >= r.second) {
            continue;
        }
        auto [a, b] = trimmed(text, r);
        while (a < b && a > 0 && text.at(a - 1).isLetterOrNumber() && plain(a)) {
            ++a;
        }
        while (b > a && b < text.size() && text.at(b).isLetterOrNumber() && plain(b - 1)) {
            --b;
        }
        const Range left = trimmed(text, {a, b});
        if (left.first < left.second) {
            out.append(left);
        }
    }
    return out;
}

/// The word at a position ("don't" is one); empty: none.
Range wordAt(const QString &text, int pos)
{
    const auto letter = [&](int at) {
        if (at < 0 || at >= text.size()) {
            return false;
        }
        const QChar c = text.at(at);
        return c.isLetterOrNumber() || c.isMark() || c == u'\'' || c == u'’';
    };
    Range r{pos, pos};
    while (letter(r.first - 1)) {
        --r.first;
    }
    while (letter(r.second)) {
        ++r.second;
    }
    return r;
}

struct Spot {
    int a;
    int b;
    QList<Node> own; ///< the marks of the style that are in its paragraph
    QList<Node> others;
};

/// What is chosen, line by line.
QList<Spot> chosenIn(const QString &text, int from, int to, Style style)
{
    QList<Spot> out;
    int start = -1;
    QList<Node> nodes;
    for (const Place &p : Colors::places(text)) {
        if (p.from >= to || p.to <= from) {
            continue;
        }
        if (p.start != start) {
            start = p.start;
            nodes = Colors::inlineNodes(text, p.start, p.end);
        }
        QList<Node> own;
        QList<Node> others;
        for (const Node &n : std::as_const(nodes)) {
            (n.kind == kindOf(style) ? own : others).append(n);
        }
        int a = std::max(p.from, from);
        int b = std::min(p.to, to);
        // (Marks at the ends of what is selected are not text.)
        for (bool again = true; again;) {
            again = false;
            for (const Node &n : std::as_const(own)) {
                if (a >= n.from && a < n.a) {
                    a = n.a;
                    again = true;
                }
                if (b > n.b && b <= n.to) {
                    b = n.b;
                    again = true;
                }
            }
        }
        if (a >= b) {
            continue;
        }
        for (const Range &part : Colors::parts(text, a, b)) {
            const auto [x, y] = trimmed(text, part);
            if (x < y) {
                out.append({x, y, own, others});
            }
        }
    }
    return out;
}

/// Whether all the text that is chosen is in marks of the style: its letters, or its signs where there are none.
bool allHave(const QString &text, const QList<Spot> &spots)
{
    int letters = 0;
    int styledLetters = 0;
    int signs = 0;
    int styledSigns = 0;
    for (const Spot &s : spots) {
        for (int p = s.a; p < s.b; ++p) {
            const auto isMark = [p](const Node &n) {
                return (n.from <= p && p < n.a) || (n.b <= p && p < n.to);
            };
            if (text.at(p).isSpace() || std::ranges::any_of(s.own, isMark) || std::ranges::any_of(s.others, isMark)) {
                continue;
            }
            const bool styled = std::ranges::any_of(s.own, [p](const Node &n) {
                return n.a <= p && p < n.b;
            });
            const bool letter = text.at(p).isLetterOrNumber();
            ++(letter ? letters : signs);
            (letter ? styledLetters : styledSigns) += styled;
        }
    }
    return letters ? styledLetters == letters : signs && styledSigns == signs;
}

/// The marks of a style that a caret is in or beside.
std::optional<Node> around(const QString &text, int pos, Style style)
{
    std::optional<Node> out;
    for (const Place &p : Colors::places(text)) {
        if (p.from > pos || p.to < pos) {
            continue;
        }
        for (const Node &n : Colors::inlineNodes(text, p.start, p.end)) {
            if (n.kind == kindOf(style) && n.from <= pos && pos <= n.to) {
                out = n;
            }
        }
    }
    return out;
}

struct Change {
    int from;
    int to;
    QString insert;
    int rank; ///< at one place: what closes, what opens, what goes
};
}

bool has(const QString &text, int from, int to, Style style)
{
    return from == to ? around(text, from, style).has_value() : allHave(text, chosenIn(text, from, to, style));
}

std::optional<Toggled> toggle(const QString &text, int from, int to, Style style, const QString &fill)
{
    const QString mark = markOf(style);
    const bool caret = from == to;
    Range chosen{from, to};
    if (caret) {
        // (Where a letter typed here would be text.)
        const QList<Place> typed = Colors::places(text.left(from) + u'x' + text.mid(from));
        const auto spot = std::ranges::find_if(typed, [&](const Place &p) {
            return p.from <= from && from < p.to;
        });
        if (spot == typed.end()) {
            return std::nullopt;
        }
        const QList<Place> now = Colors::places(text);
        if (spot->to - spot->from > 1 && std::ranges::none_of(now, [&](const Place &p) {
                return p.from < spot->to && p.to >= spot->from;
            })) {
            return std::nullopt;
        }
        const auto n = around(text, from, style);
        if (n && from == n->b && from > n->a) {
            return Toggled{text, n->to, n->to};
        }
        chosen = n ? Range{n->a, n->b} : wordAt(text, from);
        if (chosen.first == chosen.second) {
            const int at = from + int(mark.size());
            return Toggled{text.left(from) + mark + fill + mark + text.mid(from), at, at + int(fill.size())};
        }
    }
    const QList<Spot> spots = chosenIn(text, chosen.first, chosen.second, style);
    if (spots.isEmpty()) {
        return std::nullopt;
    }
    QList<Change> changes;
    QSet<int> gone;
    const auto drop = [&](const Node &n) {
        if (!gone.contains(n.from)) {
            gone.insert(n.from);
            changes.append({n.from, n.a, QString(), 2});
            changes.append({n.b, n.to, QString(), 2});
        }
    };
    int start = std::ranges::min(spots, {}, &Spot::a).a;
    int stop = std::ranges::max(spots, {}, &Spot::b).b;
    int first = -1;
    int last = -1;
    const auto put = [&](int a, int b, const QString &m) {
        changes.append({a, a, m, 1});
        changes.append({b, b, m, 0});
        first = first < 0 ? a : std::min(first, a);
        last = std::max(last, b);
    };
    const bool off = allHave(text, spots);
    for (const Spot &spot : spots) {
        if (off) {
            for (const Node &n : spot.own) {
                if (n.a >= spot.b || n.b <= spot.a || gone.contains(n.from)) {
                    continue;
                }
                drop(n);
                if (style == Code) {
                    continue; // (all of it)
                }
                // The rest of it keeps the style.
                int at = n.a;
                const auto keep = [&](int until) {
                    for (const auto &[x, y] : pieces(text, spot.others, spot.own, at, std::max(at, until))) {
                        put(x, y, mark);
                    }
                };
                for (const Spot &s : spots) {
                    if (s.a < n.b && s.b > n.a) {
                        keep(s.a);
                        at = s.b;
                    }
                }
                keep(n.b);
            }
            continue;
        }
        // One that is there in part is made longer.
        int x = spot.a;
        int y = spot.b;
        bool some = false;
        bool made = true;
        for (const Node &n : spot.own) {
            if (n.from <= spot.b && n.to >= spot.a) {
                some = true;
                made = made && gone.contains(n.from);
                x = std::min(x, n.from);
                y = std::max(y, n.to);
            }
        }
        if (some && made) {
            continue;
        }
        for (const Node &n : spot.own) {
            if (n.from <= spot.b && n.to >= spot.a) {
                drop(n);
            }
        }
        if (style != Code) {
            for (const auto &[p, q] : pieces(text, spot.others, spot.own, x, y)) {
                put(p, q, mark);
            }
        } else {
            int longest = 0;
            for (int i = x, run = 0; i < y; ++i) {
                run = text.at(i) == u'`' ? run + 1 : 0;
                longest = std::max(longest, run);
            }
            put(x, y, QString(longest + 1, u'`'));
        }
    }
    std::ranges::stable_sort(changes, [](const Change &p, const Change &q) {
        return p.from != q.from ? p.from < q.from : p.rank < q.rank;
    });
    /// Where a position is then; before or after what is put in there.
    const auto map = [&](int pos, bool after) {
        int out = pos;
        for (const Change &c : std::as_const(changes)) {
            if (c.from > pos || (c.from == pos && c.to == pos && !after)) {
                break;
            }
            out += int(c.insert.size()) - std::max(0, std::min(c.to, pos) - c.from);
        }
        return out;
    };
    Toggled made;
    int at = 0;
    for (const Change &c : std::as_const(changes)) {
        made.text += text.mid(at, std::max(0, c.from - at)) + c.insert;
        at = std::max(at, c.to);
    }
    made.text += text.mid(at);
    if (caret) {
        made.from = made.to = map(from, (!off && from == chosen.second) || from == chosen.first);
        return made;
    }
    if (!off && first >= 0) {
        start = std::max(start, first);
        stop = std::min(stop, last);
    }
    made.from = map(start, true);
    made.to = map(stop, false);
    return made;
}
}

StyleHelper::StyleHelper(QObject *parent)
    : QObject(parent)
{
}

QVariantMap StyleHelper::stylesOf(const QString &text, int from, int to) const
{
    return {{u"bold"_s, Styles::has(text, from, to, Styles::Bold)},
            {u"italic"_s, Styles::has(text, from, to, Styles::Italic)},
            {u"strike"_s, Styles::has(text, from, to, Styles::Strike)}};
}

QVariantMap StyleHelper::toggle(const QString &text, int from, int to, Style style) const
{
    const auto made = Styles::toggle(text, from, to, Styles::Style(style));
    return made ? QVariantMap{{u"text"_s, made->text}, {u"from"_s, made->from}, {u"to"_s, made->to}} : QVariantMap();
}

#include "moc_styles.cpp"
