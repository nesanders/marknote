// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "colors.h"
#include "recent.h"
#include "reviewblock.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

using namespace Qt::StringLiterals;

namespace Colors
{
namespace
{
struct Entry {
    QString name;
    QString text; ///< as written in the note
    QString back;
    QStringList also; ///< others that are shown as it
    // The shades (the web app's are in web/src/app.css): text on light and dark, highlight in light and dark.
    QString shades[4];
};

const QList<Entry> &palette()
{
    static const QList<Entry> all = [] {
        const auto one = [](const QString &name, const QString &text, const QString &back, const QString &also, const QString &a, const QString &b, const QString &c, const QString &d) {
            return Entry{name, text, back, also.split(u' '), {a, b, c, d}};
        };
        return QList<Entry>{
            one(u"gray"_s, u"gray"_s, u"lightgray"_s, u"grey darkgray darkgrey lightgrey silver dimgray dimgrey slategray slategrey"_s, u"#6f7378"_s, u"#a5abb1"_s, u"#e6e8ea"_s, u"#44494e"_s),
            one(u"brown"_s, u"sienna"_s, u"tan"_s, u"brown peru saddlebrown chocolate wheat"_s, u"#8d5a3b"_s, u"#cf9f7f"_s, u"#efe0d6"_s, u"#523c30"_s),
            one(u"orange"_s, u"darkorange"_s, u"orange"_s, u"coral peachpuff"_s, u"#b85c00"_s, u"#f29a4a"_s, u"#fde2c4"_s, u"#613c18"_s),
            one(u"yellow"_s, u"goldenrod"_s, u"yellow"_s, u"gold khaki darkgoldenrod lightyellow"_s, u"#8f6a00"_s, u"#e3bf4b"_s, u"#fbefb0"_s, u"#574912"_s),
            one(u"green"_s, u"seagreen"_s, u"lightgreen"_s, u"green darkgreen forestgreen mediumseagreen limegreen lime palegreen"_s, u"#2b7a4b"_s, u"#6cc48d"_s, u"#d5efdc"_s, u"#214d33"_s),
            one(u"blue"_s,
                u"royalblue"_s,
                u"lightblue"_s,
                u"blue navy darkblue mediumblue steelblue dodgerblue cornflowerblue skyblue lightskyblue deepskyblue"_s,
                u"#2468b4"_s,
                u"#6db3f2"_s,
                u"#d4e8fb"_s,
                u"#1e4568"_s),
            one(u"purple"_s, u"mediumpurple"_s, u"plum"_s, u"purple violet indigo orchid mediumorchid darkviolet rebeccapurple lavender"_s, u"#7a4fb5"_s, u"#bd9af0"_s, u"#e7dcf8"_s, u"#46346b"_s),
            one(u"pink"_s, u"deeppink"_s, u"pink"_s, u"hotpink lightpink magenta fuchsia"_s, u"#b83280"_s, u"#f08cc0"_s, u"#fbdbea"_s, u"#5f2c49"_s),
            one(u"red"_s, u"red"_s, u"salmon"_s, u"crimson darkred firebrick tomato lightcoral"_s, u"#c9372c"_s, u"#ff8a80"_s, u"#fcd9d5"_s, u"#692f2b"_s),
        };
    }();
    return all;
}

const Entry *entry(const QString &name)
{
    for (const Entry &e : palette()) {
        if (e.name == name) {
            return &e;
        }
    }
    return nullptr;
}

QRegularExpressionMatch at(const QRegularExpression &re, const QString &s, qsizetype i)
{
    return re.match(s, i, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
}

bool hasSpan(QStringView s)
{
    return s.contains(u"<span", Qt::CaseInsensitive);
}

/// The tag that begins at i ("<…>"), or nothing. Only that is matched against a pattern: a match looks at all of
/// the text it is given first (whether it is valid), which for each tag of a long paragraph was most of a key.
QStringView tagText(const QString &s, int i)
{
    for (qsizetype j = i + 1; j < s.size(); ++j) {
        if (s.at(j) == u'>') {
            return QStringView(s).mid(i, j - i + 1);
        }
        if (s.at(j) == u'<') {
            break;
        }
    }
    return {};
}

/// The length of a tag <span …> or </span> at i, or 0.
int spanTag(const QString &s, int i, bool closing)
{
    static const QRegularExpression open(u"<span(?:[ \\t][^<>]*)?>"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression close(u"</span[ \\t]*>"_s, QRegularExpression::CaseInsensitiveOption);
    const QStringView tag = tagText(s, i);
    if (!tag.startsWith(closing ? u"</span"_s : u"<span"_s, Qt::CaseInsensitive)) {
        return 0;
    }
    const auto m = (closing ? close : open).matchView(tag, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
    return m.hasMatch() ? int(m.capturedLength()) : 0;
}

/// End of the inline code starting at i (a run of backticks), or -1: not closed before end.
int codeEnd(const QString &s, int i, int end)
{
    int n = 0;
    while (i + n < end && s.at(i + n) == u'`') {
        ++n;
    }
    for (qsizetype j = i + n; (j = s.indexOf(QString(n, u'`'), j)) >= 0 && j < end;) {
        int m = 0;
        while (j + m < s.size() && s.at(j + m) == u'`') {
            ++m;
        }
        if (m == n) {
            return int(j) + n;
        }
        j += m;
    }
    return -1;
}

/// The coloured spans in [begin, end) of a line, as they begin.
QList<Span> spansIn(const QString &s, int begin, int end)
{
    QList<Span> out;
    QList<std::optional<Span>> open;
    for (int i = begin; i < end;) {
        const QChar c = s.at(i);
        if (c == u'\\') {
            i += 2;
        } else if (c == u'`') {
            const int e = codeEnd(s, i, end);
            if (e >= 0) {
                i = e;
            } else {
                while (i < end && s.at(i) == u'`') {
                    ++i;
                }
            }
        } else if (c == u'<') {
            const Tag ours = tagAt(s, i);
            int length = ours.length ? ours.length : spanTag(s, i, false);
            int close = length ? 0 : spanTag(s, i, true);
            if (i + length + close > end) {
                length = close = 0;
            }
            if (length) {
                open << (ours.length ? std::optional(Span{i, i + length, 0, 0, ours.color, ours.back}) : std::nullopt);
            } else if (close && !open.isEmpty()) {
                if (std::optional<Span> span = open.takeLast()) {
                    span->to = i;
                    span->end = i + close;
                    out << *span;
                }
            }
            i += std::max(1, length + close);
        } else {
            ++i;
        }
    }
    std::ranges::stable_sort(out, {}, &Span::start);
    return out;
}

// ---------------------------------------------------------------------------
// Colouring a part of a text

/// What a line begins with: quote, list, checkbox, heading, callout.
int leadOf(const QString &line)
{
    static const QRegularExpression re(
        u"(?:[ \\t]*(?:>|(?:[-*+]|[0-9]{1,9}[.)])(?=[ \\t]|$)(?:[ \\t]+\\[[ xX]\\](?=[ \\t]|$))?|#{1,6}(?=[ \\t]|$)|\\[![A-Za-z]+\\][+-]?))*[ \\t]*"_s);
    return int(at(re, line, 0).capturedLength());
}

QString trimmedEnd(const QString &s)
{
    qsizetype n = s.size();
    while (n > 0 && s.at(n - 1).isSpace()) {
        --n;
    }
    return s.left(n);
}

struct Segment {
    int from;
    int to;
    QString marks; ///< those of "*_~" in the lines around it, in the same paragraph
};

/// Where text is that can be coloured: a line or a cell of a table each.
QList<Segment> segments(const QString &text)
{
    // What a to-do ends with: its dates and id (docs/todo.md).
    static const QRegularExpression dates(u"(?:[ \\t]+(?:(?:📅|✅)[ \\t]*[0-9]{4}-[0-9]{2}-[0-9]{2}|\\^[A-Za-z0-9-]+))+$"_s);
    static const QRegularExpression rule(u"^[ \\t]*([-*_=])[ \\t]*(?:\\1[ \\t]*)*$"_s);
    static const QRegularExpression delimiters(u"^[ \\t]*\\|?[ \\t]*:?-+:?[ \\t]*(?:\\|[ \\t]*:?-+:?[ \\t]*)*\\|?[ \\t]*$"_s);
    static const QRegularExpression database(u"^<!--[ \\t]*marknote-db[ \\t]"_s);
    static const QRegularExpression details(u"^</?(?:details|summary)\\b"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression heading(u"#[ \\t]*$"_s);
    static const QRegularExpression closingMarks(u"[ \\t]+#+$"_s);
    QList<Segment> out;
    const QList<Review::Line> ls = Review::lines(text);
    bool comment = false; // in "<!--" … "-->"
    bool math = false; // in "$$" … "$$"
    enum { None, Table, Database } rows = None; // (a database's cells are plain text)
    for (qsizetype n = 0; n < ls.size(); ++n) {
        const Review::Line &l = ls.at(n);
        if (l.code) {
            rows = None;
            continue;
        }
        const int lead = leadOf(l.text);
        const QString t = trimmedEnd(l.text.mid(lead));
        if (comment || t.startsWith("<!--"_L1)) {
            comment = !t.mid(comment ? 0 : 4).contains("-->"_L1);
            rows = database.match(t).hasMatch() ? Database : None;
            continue;
        }
        const bool closed = t.endsWith("$$"_L1);
        const auto closesLater = [&] {
            return std::any_of(ls.cbegin() + n + 1, ls.cend(), [](const Review::Line &x) {
                return trimmedEnd(x.text).endsWith("$$"_L1);
            });
        };
        if (math || (t.startsWith("$$"_L1) && ((closed && t.size() > 3) || closesLater()))) {
            math = !(closed && (math || t.size() > 3));
            continue;
        }
        if (!t.contains(u'|')) {
            rows = None;
        } else if (rows == None) {
            const QString next = n + 1 < ls.size() ? ls.at(n + 1).text : QString();
            if (t.startsWith(u'|') || (next.contains(u'|') && delimiters.match(next.mid(std::min(lead, leadOf(next)))).hasMatch())) {
                rows = Table;
            }
        }
        if (t.isEmpty() || rule.match(t).hasMatch() || rows == Database || details.match(t).hasMatch() || t.startsWith(u"[📎"_s)) {
            continue;
        }
        const int from = l.start + lead;
        if (rows == Table) {
            if (delimiters.match(t).hasMatch()) {
                continue;
            }
            int a = 0;
            for (int i = 0; i <= t.size(); ++i) {
                if (i < t.size() && t.at(i) == u'\\') {
                    ++i;
                } else if (i == t.size() || t.at(i) == u'|') {
                    const QString cell = t.mid(a, i - a);
                    const int end = int(trimmedEnd(cell).size());
                    if (end) {
                        out.append({from + a + end - int(cell.trimmed().size()), from + a + end, QString()});
                    }
                    a = i + 1;
                }
            }
            continue;
        }
        const auto closing = (heading.match(l.text.left(lead)).hasMatch() ? closingMarks : dates).match(t);
        const int to = closing.hasMatch() ? int(closing.capturedStart()) : int(t.size());
        if (to <= 0) {
            continue;
        }
        // The rest of the paragraph, where bold may go on.
        QString around;
        for (qsizetype k = n - 1; k >= 0 && !ls.at(k).text.trimmed().isEmpty(); --k) {
            around += ls.at(k).text;
        }
        for (qsizetype k = n + 1; k < ls.size() && !ls.at(k).text.trimmed().isEmpty(); ++k) {
            around += ls.at(k).text;
        }
        QString marks;
        for (const QChar c : u"*_~"_s) {
            if (around.contains(c)) {
                marks += c;
            }
        }
        out.append({from, from + to, marks});
    }
    return out;
}

/// A character (or a formula, an address …), or what is around others.
struct Item {
    int a = 0;
    int b = 0;
    bool seen = true;
    bool bar = false; ///< no span goes around it
    QString color; ///< as written; empty: none
    QString back;

    enum Kind { Leaf, Emphasis, Link, ReviewMarker } kind = Leaf;
    int from = 0; ///< a group: [a, from) opens it, [to, b) closes it
    int to = 0;
    std::vector<Item> items;

    [[nodiscard]] QString key() const
    {
        return color + u';' + back;
    }
};

const QString NoColor = u";"_s;

struct Now {
    QString color;
    QString back;
    QString marks;
};

/// The "]" for the "[" at open, or -1.
int bracketEnd(const QString &s, int open, int end)
{
    int depth = 0;
    for (int k = open; k < end; ++k) {
        if (s.at(k) == u'\\') {
            ++k;
        } else if (s.at(k) == u'[') {
            ++depth;
        } else if (s.at(k) == u']' && --depth == 0) {
            return k;
        }
    }
    return -1;
}

/// The end of the emphasis whose mark of n characters is at i: where it closes, or -1.
int emphasisEnd(const QString &s, int i, int n, int begin, int end)
{
    const QChar c = s.at(i);
    const int from = i + n;
    if (from >= end || s.at(from).isSpace() || (c == u'_' && i > begin && s.at(i - 1).isLetterOrNumber())) {
        return -1;
    }
    for (int j = from; j < end;) {
        if (s.at(j) == u'\\') {
            j += 2;
        } else if (s.at(j) == u'`') {
            const int e = codeEnd(s, j, end);
            if (e >= 0) {
                j = e;
            } else {
                while (j < end && s.at(j) == u'`') {
                    ++j;
                }
            }
        } else if (s.at(j) == c) {
            int m = 0;
            while (j + m < end && s.at(j + m) == c) {
                ++m;
            }
            const bool closes = !s.at(j - 1).isSpace() && !(c == u'_' && j + m < s.size() && s.at(j + m).isLetterOrNumber());
            // ("**a *b***": the outer one closes last.)
            if (closes && j > from && (m == n || (c != u'~' && m == 3))) {
                return j + (m == 3 && n < 3 ? m - n : 0);
            }
            j += m;
        } else {
            ++j;
        }
    }
    return -1;
}

/// What is in s from i to end. The coloured spans are not in it: their colours are with the characters.
std::vector<Item> parse(const QString &s, int i, const int end, const Now &now)
{
    static const QRegularExpression whole(
        u"(?:\\$\\$.+?\\$\\$" // formulas
        "|\\$(?=[^\\s$])[^$\\n]*?(?<=[^\\s\\\\])\\$(?![0-9])"
        "|\\[\\^[^\\]\\s]+\\]:?" // footnotes
        "|<(?:https?|ftp|mailto|file):[^\\s<>]+>"
        "|&(?:[A-Za-z][A-Za-z0-9]*|#[0-9]+|#[xX][0-9A-Fa-f]+);)"_s,
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression address(u"(?:https?|ftp|mailto|file):(?:(?!\\+\\+\\}|--\\}|==\\}|\\{(?:\\+\\+|--|==|#))[^\\s<>*~`])+"_s,
                                            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression hidden(u"(?:<!--.*?-->|</?[A-Za-z][^<>\\n]*>)"_s);
    static const QRegularExpression target(
        u"\\([ \\t]*(?:<[^<>\\n]*>|[^\\s()]*(?:\\([^\\s()]*\\)[^\\s()]*)*)(?:[ \\t]+(?:\"(?:[^\"\\\\\\n]|\\\\.)*\"|'(?:[^'\\\\\\n]|\\\\.)*'))?[ \\t]*\\)"_s,
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression id(u"\\{#[A-Za-z0-9_-]{1,64}\\}"_s);
    static const QString punct = u"!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"_s;

    const int begin = i;
    std::vector<Item> items;
    const auto leaf = [&](int b, bool seen = true, bool bar = false) {
        Item it;
        it.a = i;
        it.b = b;
        it.seen = seen;
        it.bar = bar;
        it.color = now.color;
        it.back = now.back;
        items.push_back(std::move(it));
        i = b;
    };
    const auto group = [&](Item::Kind kind, int from, int to, int b) {
        Item it;
        it.kind = kind;
        it.a = i;
        it.from = from;
        it.to = to;
        it.b = b;
        it.items = parse(s, from, to, now);
        items.push_back(std::move(it));
        i = b;
    };
    /// The length of what re finds at i, when it ends before `end`.
    const auto here = [&](const QRegularExpression &re, int from) {
        const auto m = at(re, s, from);
        return m.hasMatch() && m.capturedEnd() <= end ? int(m.capturedLength()) : 0;
    };
    const QList<Span> spans = hasSpan(QStringView(s).mid(i, end - i)) ? spansIn(s, i, end) : QList<Span>();
    while (i < end) {
        const QChar c = s.at(i);
        if (c == u'<') {
            const auto span = std::ranges::find(spans, i, &Span::start);
            if (span != spans.cend()) {
                Now in = now;
                in.color = span->color.isEmpty() ? now.color : span->color;
                in.back = span->back.isEmpty() ? now.back : span->back;
                for (Item &it : parse(s, span->from, span->to, in)) {
                    items.push_back(std::move(it));
                }
                i = span->end;
                continue;
            }
        }
        if (c == u'\\' && i + 1 < end && punct.contains(s.at(i + 1))) {
            leaf(i + 2);
            continue;
        }
        if (c == u'`') {
            const int e = codeEnd(s, i, end);
            if (e >= 0 && e <= end) {
                leaf(e);
            } else {
                while (i < end && s.at(i) == u'`') {
                    leaf(i + 1);
                }
            }
            continue;
        }
        if (c == u'{') {
            const QStringView open = QStringView(s).mid(i, 3);
            const QString close = open == u"{++" ? u"++}"_s : open == u"{--" ? u"--}"_s : open == u"{==" ? u"==}"_s : QString();
            const int to = close.isEmpty() ? -1 : int(s.indexOf(close, i + 3));
            if (to > i + 3 && to + 3 <= end) {
                group(Item::ReviewMarker, i + 3, to, to + 3 + here(id, to + 3));
                continue;
            }
        }
        if (c == u'[' || (c == u'!' && i + 1 < end && s.at(i + 1) == u'[')) {
            const int close = bracketEnd(s, c == u'!' ? i + 1 : i, end);
            const int length = close < 0 ? 0 : here(target, close + 1);
            if (length) {
                if (c == u'!') {
                    leaf(close + 1 + length, false);
                } else {
                    group(Item::Link, i + 1, close, close + 1 + length);
                }
                continue;
            }
        }
        if (c == u'$' || c == u'[' || c == u'<' || c == u'&') {
            if (const int length = here(whole, i)) {
                leaf(i + length);
                continue;
            }
        }
        if (u"hfmHFM"_s.contains(c) && !(i > begin && s.at(i - 1).isLetterOrNumber())) {
            const auto m = at(address, s, i);
            if (m.hasMatch()) {
                // (What ends the sentence is not of the address.)
                QString a = s.mid(i, std::min<qsizetype>(m.capturedLength(), end - i));
                const QString ends = a.contains(u'(') ? u".,;:!?'\""_s : u".,;:!?'\")]"_s;
                while (!a.isEmpty() && ends.contains(a.back())) {
                    a.chop(1);
                }
                leaf(i + int(a.size()));
                continue;
            }
        }
        if (c == u'<') {
            if (const int length = here(hidden, i)) {
                leaf(i + length, false, spanTag(s, i, false) || spanTag(s, i, true)); // (half of a span)
                continue;
            }
        }
        if (c == u'*' || c == u'_' || c == u'~') {
            int n = 0;
            while (i + n < end && s.at(i + n) == c) {
                ++n;
            }
            // ("***a***" is one in the other.)
            const int by = c != u'~' && n == 3 ? 2 : n;
            const int to = by <= 2 ? emphasisEnd(s, i, by, begin, end) : -1;
            const auto blankAt = [&](int k) {
                return k < begin || k >= end || s.at(k).isSpace();
            };
            if (to >= 0) {
                group(Item::Emphasis, i + by, to, to + by);
            } else if (now.marks.contains(c) && !(blankAt(i + n) && blankAt(i - 1))) {
                leaf(i + n, false, true); // (of bold text on several lines)
            } else {
                for (; n > 0; --n) {
                    leaf(i + 1);
                }
            }
            continue;
        }
        leaf(i + (c.isHighSurrogate() && i + 1 < end ? 2 : 1));
    }
    return items;
}

void leavesOf(std::vector<Item> &items, std::vector<Item *> &out, bool seenOnly)
{
    for (Item &it : items) {
        if (it.kind != Item::Leaf) {
            leavesOf(it.items, out, seenOnly);
        } else if (it.seen || !seenOnly) {
            out.push_back(&it);
        }
    }
}

std::vector<Item *> seenIn(Item &group)
{
    std::vector<Item *> out;
    leavesOf(group.items, out, true);
    return out;
}

bool sameColor(const std::vector<Item *> &leaves)
{
    return std::ranges::all_of(leaves, [&](const Item *l) {
        return l->key() == leaves.front()->key();
    });
}

/// Whether one span can be around all of a group.
bool uniform(Item &group)
{
    std::vector<Item *> all;
    leavesOf(group.items, all, false);
    return std::ranges::none_of(all, &Item::bar) && sameColor(seenIn(group));
}

struct Chosen {
    int a;
    int b;
    std::vector<Item> items;
    std::vector<Item *> leaves; ///< all that can be seen
    std::vector<Item *> chosen;
};

/// What is of a word, for the word at the caret.
bool isLetter(const QString &text, const Item *l)
{
    const QChar c = text.at(l->a);
    if (c == u'\'' || c == u'’') {
        return true;
    }
    const char32_t u = c.isHighSurrogate() && l->b > l->a + 1 ? QChar::surrogateToUcs4(c, text.at(l->a + 1)) : c.unicode();
    return QChar::isLetterOrNumber(u) || QChar::isMark(u);
}

/// The characters of [from, to), or of the word at a caret: of the segments they are in.
std::vector<std::unique_ptr<Chosen>> chosenIn(const QString &text, int from, int to)
{
    std::vector<std::unique_ptr<Chosen>> out;
    for (const Segment &s : segments(text)) {
        if (from == to ? !(s.from <= from && from <= s.to) : !(s.from < to && s.to > from)) {
            continue;
        }
        auto f = std::make_unique<Chosen>();
        f->a = s.from;
        f->b = s.to;
        f->items = parse(text, s.from, s.to, Now{QString(), QString(), s.marks});
        leavesOf(f->items, f->leaves, true);
        if (from != to) {
            std::ranges::copy_if(f->leaves, std::back_inserter(f->chosen), [&](const Item *l) {
                return l->a < to && l->b > from;
            });
        } else {
            auto first = std::ranges::find_if(f->leaves, [&](const Item *l) {
                return l->b > from;
            });
            auto last = first;
            while (first != f->leaves.begin() && isLetter(text, *(first - 1))) {
                --first;
            }
            while (last != f->leaves.end() && isLetter(text, *last)) {
                ++last;
            }
            f->chosen.assign(first, last);
        }
        out.push_back(std::move(f));
    }
    return out;
}

/// "x**<span>y</span> z**": a mark between a letter and a tag is not one for Markdown.
/// All that is between such marks gets the colour then.
void balance(const QString &text, std::vector<Item> &items, const std::vector<Item *> &leaves)
{
    for (Item &it : items) {
        if (it.kind == Item::Leaf) {
            continue;
        }
        balance(text, it.items, leaves);
        const std::vector<Item *> inside = seenIn(it);
        if (it.kind != Item::Emphasis || inside.empty() || sameColor(inside)) {
            continue;
        }
        const auto first = std::ranges::find(leaves, inside.front());
        const auto after = first + std::ptrdiff_t(inside.size());
        const Item *head = inside.front();
        const Item *tail = inside.back();
        const Item *bad = nullptr;
        if (head->key() != NoColor && first != leaves.begin() && (*(first - 1))->key() == NoColor && it.a > 0 && text.at(it.a - 1).isLetterOrNumber()) {
            bad = head;
        } else if (tail->key() != NoColor && after != leaves.end() && (*after)->key() == NoColor && it.b < text.size() && text.at(it.b).isLetterOrNumber()) {
            bad = tail;
        }
        if (bad) {
            const QString color = bad->color;
            const QString back = bad->back;
            for (Item *l : inside) {
                l->color = color;
                l->back = back;
            }
        }
    }
}

QString openTag(const Item &l)
{
    QStringList styles;
    if (!l.color.isEmpty()) {
        styles << u"color:"_s + l.color;
    }
    if (!l.back.isEmpty()) {
        styles << u"background-color:"_s + l.back;
    }
    return u"<span style=\""_s + styles.join(u';') + u"\">"_s;
}
}

QStringList names()
{
    QStringList out;
    for (const Entry &e : palette()) {
        out << e.name;
    }
    return out;
}

QString nameOf(const QString &css)
{
    static const QHash<QString, QString> known = [] {
        QHash<QString, QString> out;
        for (const Entry &e : palette()) {
            for (const QString &c : QStringList{e.text, e.back} + e.also) {
                out.insert(c, e.name);
            }
        }
        return out;
    }();
    return known.value(css.toLower());
}

QString cssOf(const QString &name, bool highlight)
{
    const Entry *e = entry(name);
    return e ? (highlight ? e->back : e->text) : QString();
}

QString shade(const QString &name, bool highlight, bool dark)
{
    const Entry *e = entry(name);
    return e ? e->shades[(highlight ? 2 : 0) + (dark ? 1 : 0)] : QString();
}

Tag tagAt(const QString &s, int i)
{
    static const QRegularExpression open(u"<span[ \\t]+style=([\"'])([^\"'<>]*)\\1[ \\t]*>"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression style(u"^[ \\t]*(color|background-color|background)[ \\t]*:[ \\t]*([a-z]+)[ \\t]*$"_s, QRegularExpression::CaseInsensitiveOption);
    if (i < 0 || i >= s.size() || s.at(i) != u'<') {
        return {};
    }
    const QStringView tag = tagText(s, i);
    if (!tag.startsWith(u"<span"_s, Qt::CaseInsensitive)) {
        return {};
    }
    const auto m = open.matchView(tag, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
    if (!m.hasMatch()) {
        return {};
    }
    Tag found;
    const QStringList list = m.captured(2).split(u';');
    for (const QString &part : list) {
        if (part.trimmed().isEmpty()) {
            continue;
        }
        const auto one = style.match(part);
        if (!one.hasMatch() || nameOf(one.captured(2)).isEmpty()) {
            return {};
        }
        (one.captured(1).compare("color"_L1, Qt::CaseInsensitive) == 0 ? found.color : found.back) = one.captured(2).toLower();
    }
    if (found.color.isEmpty() && found.back.isEmpty()) {
        return {};
    }
    found.length = int(m.capturedLength());
    return found;
}

namespace
{
Recent<QList<Span>> s_spans;

QList<Span> findSpans(const QString &text)
{
    QList<Span> out;
    if (!hasSpan(text)) {
        return out;
    }
    for (const Review::Line &l : Review::lines(text)) {
        if (l.code || !hasSpan(l.text)) {
            continue;
        }
        const QList<Span> in = spansIn(l.text, 0, int(l.text.size()));
        for (const Span &m : in) {
            out.append({m.start + l.start, m.from + l.start, m.to + l.start, m.end + l.start, m.color, m.back});
        }
    }
    return out;
}
}

QList<Span> spans(const QString &text)
{
    if (!hasSpan(text)) {
        return {};
    }
    return s_spans.get(text, [&text] {
        return findSpans(text);
    });
}

void forget()
{
    s_spans.clear();
}

QString withoutColors(const QString &text)
{
    QList<std::pair<int, int>> tags;
    for (const Span &m : spans(text)) {
        tags << std::pair{m.start, m.from} << std::pair{m.to, m.end};
    }
    std::ranges::sort(tags, std::greater());
    QString out = text;
    for (const auto &[a, b] : std::as_const(tags)) {
        out.remove(a, b - a);
    }
    return out;
}

QString withoutEmpty(QString text)
{
    for (;;) {
        QList<Span> empty = spans(text);
        empty.removeIf([](const Span &m) {
            return m.from != m.to;
        });
        if (empty.isEmpty()) {
            return text;
        }
        for (auto m = empty.crbegin(); m != empty.crend(); ++m) {
            text.remove(m->start, m->end - m->start);
        }
    }
}

QList<std::pair<int, int>> parts(const QString &text, int from, int to)
{
    QList<std::pair<int, int>> cuts;
    for (const Span &m : spans(text)) {
        if (from <= m.start && to >= m.end) {
            continue;
        }
        for (const auto &[a, b] : {std::pair{m.start, m.from}, std::pair{m.to, m.end}}) {
            if (a < to && b > from) {
                cuts.append({a, b});
            }
        }
    }
    if (cuts.isEmpty()) {
        return {{from, to}};
    }
    std::ranges::sort(cuts);
    cuts.append({to, to});
    QList<std::pair<int, int>> out;
    int now = from;
    for (const auto &[a, b] : std::as_const(cuts)) {
        const QString part = text.mid(now, std::max(0, a - now));
        const int end = int(trimmedEnd(part).size());
        if (end) {
            out.append({now + end - int(part.trimmed().size()), now + end});
        }
        now = std::max(now, b);
    }
    return out;
}

QList<Place> places(const QString &text)
{
    // Between the lines of one paragraph: a line end, and the marks of the quote it is in.
    static const QRegularExpression soft(u"^[ \\t\\\\]*\\r?\\n[ \\t>]*$"_s);
    // (Not from a heading or a callout's title on.)
    static const QRegularExpression own(u"(?:#|\\][+-]?)[ \\t]*$"_s);
    QList<Place> out;
    for (const Segment &s : segments(text)) {
        out.append({s.from, s.to, s.from, s.to});
    }
    for (qsizetype i = 1; i < out.size(); ++i) {
        const Place &last = out.at(i - 1);
        const int line = last.from > 0 ? int(text.lastIndexOf(u'\n', last.from - 1)) + 1 : 0;
        if (soft.match(text.mid(last.to, out.at(i).from - last.to)).hasMatch() && !own.match(text.mid(line, last.from - line)).hasMatch()) {
            out[i].start = last.start;
        }
    }
    for (qsizetype i = out.size() - 1; i > 0; --i) {
        if (out.at(i - 1).start == out.at(i).start) {
            out[i - 1].end = out.at(i).end;
        }
    }
    return out;
}

QList<Node> inlineNodes(const QString &text, int from, int to)
{
    QList<Node> out;
    const auto walk = [&](const auto &self, const std::vector<Item> &items) -> void {
        for (const Item &it : items) {
            if (it.kind != Item::Leaf) {
                const Node::Kind kind = it.kind == Item::Link ? Node::Link
                    : it.kind == Item::ReviewMarker           ? Node::Review
                    : text.at(it.a) == u'~'                   ? Node::Strike
                    : it.from - it.a == 2                     ? Node::Bold
                                                              : Node::Italic;
                out.append({kind, it.a, it.from, it.to, it.b});
                self(self, it.items);
            } else if (it.b - it.a > 1) {
                int ticks = 0;
                while (it.a + ticks + 1 < it.b && text.at(it.a + ticks) == u'`') {
                    ++ticks;
                }
                out.append({ticks ? Node::Code : Node::Whole, it.a, it.a + ticks, it.b - ticks, it.b});
            }
        }
    };
    walk(walk, parse(text, from, to, Now()));
    return out;
}

Look colorsOf(const QString &text, int from, int to)
{
    QSet<QString> colors;
    QSet<QString> backs;
    for (const auto &f : chosenIn(text, from, to)) {
        for (const Item *l : f->chosen) {
            colors.insert(l->color.isEmpty() ? QString() : nameOf(l->color));
            backs.insert(l->back.isEmpty() ? QString() : nameOf(l->back));
        }
    }
    const auto one = [](const QSet<QString> &all) -> std::optional<QString> {
        return all.size() > 1 ? std::nullopt : std::optional(all.isEmpty() ? QString() : *all.cbegin());
    };
    return {one(colors), one(backs)};
}

Painted paint(const QString &text, int from, int to, const Look &how)
{
    const bool caret = from == to;
    struct Change {
        int from;
        int to;
        QString text;
    };
    QList<Change> changes;
    std::optional<int> start; // of what was chosen, in the new text
    std::optional<int> stop;
    int shift = 0;
    for (const auto &f : chosenIn(text, from, to)) {
        if (f->chosen.empty()) {
            continue;
        }
        for (Item *l : f->chosen) {
            if (how.color) {
                l->color = cssOf(*how.color);
            }
            if (how.back) {
                l->back = cssOf(*how.back, true);
            }
        }
        balance(text, f->items, f->leaves);
        QHash<const Item *, std::pair<int, int>> where; // in the new text of the segment
        QString out;
        const std::function<void(std::vector<Item> &, bool)> write = [&](std::vector<Item> &items, bool tagged) {
            QString open = NoColor;
            const auto wrap = [&](const QString &key, const Item *l) {
                if (key == open) {
                    return;
                }
                if (open != NoColor) {
                    out += u"</span>"_s;
                }
                if (key != NoColor) {
                    out += openTag(*l);
                }
                open = key;
            };
            for (Item &it : items) {
                if (it.kind == Item::Leaf) {
                    if (!tagged && (it.seen || it.bar)) {
                        wrap(it.bar ? NoColor : it.key(), &it);
                    }
                    where.insert(&it, {int(out.size()), int(out.size()) + it.b - it.a});
                    out += QStringView(text).mid(it.a, it.b - it.a);
                    continue;
                }
                const std::vector<Item *> inside = seenIn(it);
                const bool whole = tagged || (it.kind == Item::Emphasis && uniform(it));
                if (!tagged && !inside.empty()) {
                    wrap(whole ? inside.front()->key() : NoColor, inside.front());
                }
                out += QStringView(text).mid(it.a, it.from - it.a);
                write(it.items, whole);
                out += QStringView(text).mid(it.to, it.b - it.to);
            }
            wrap(NoColor, nullptr);
        };
        write(f->items, false);
        if (caret) {
            // (After the character it is after.)
            const Item *before = nullptr;
            for (const Item *l : f->leaves) {
                if (l->b <= from) {
                    before = l;
                }
            }
            start = stop = f->a + shift + (before ? where.value(before).second : where.value(f->leaves.front()).first);
        } else {
            if (!start) {
                start = f->a + shift + where.value(f->chosen.front()).first;
            }
            stop = f->a + shift + where.value(f->chosen.back()).second;
        }
        if (QStringView(text).mid(f->a, f->b - f->a) == out) {
            continue;
        }
        changes.append({f->a, f->b, out});
        shift += int(out.size()) - (f->b - f->a);
    }
    QString out = text;
    for (auto c = changes.crbegin(); c != changes.crend(); ++c) {
        out.replace(c->from, c->to - c->from, c->text);
    }
    return {out, start.value_or(from), stop.value_or(to)};
}

QString renderHtml(const QString &html, bool dark)
{
    if (!hasSpan(html)) {
        return html;
    }
    QString out;
    qsizetype from = 0;
    for (qsizetype i = 0; (i = html.indexOf(u"<span"_s, i, Qt::CaseInsensitive)) >= 0;) {
        const Tag tag = tagAt(html, int(i));
        if (!tag.length) {
            ++i;
            continue;
        }
        QStringList styles;
        if (!tag.color.isEmpty()) {
            styles << u"color:"_s + shade(nameOf(tag.color), false, dark);
        }
        if (!tag.back.isEmpty()) {
            styles << u"background-color:"_s + shade(nameOf(tag.back), true, dark);
        }
        out += QStringView(html).mid(from, i - from);
        out += u"<span style=\""_s + styles.join(u';') + u"\">"_s;
        from = i += tag.length;
    }
    return out + QStringView(html).mid(from);
}
}
