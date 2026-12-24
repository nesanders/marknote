// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../noteimage.h"
#include "gdocsproject.h"
#include "calloutblock.h"
#include "reviewblock.h"

#include <QHash>
#include <QRegularExpression>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
namespace
{
struct BlockLine {
    int start = 0;
    int end = 0;
    QString prefix;
};

struct Block {
    QString kind;
    int level = 0;
    QString list;
    QString newPrefix;
    QList<BlockLine> lines;
    QString cont; ///< (see Para)
    bool inCallout = false;
    bool plain = false; ///< a paragraph, which the next line may go on
};

QChar at(const QString &s, int i)
{
    return i >= 0 && i < s.size() ? s.at(i) : QChar();
}

bool isSpace(QChar c)
{
    return !c.isNull() && c.isSpace();
}

bool word(QChar c)
{
    return !c.isNull() && c.isLetterOrNumber();
}

bool punct(QChar c)
{
    const ushort u = c.unicode();
    return (u >= '!' && u <= '/') || (u >= ':' && u <= '@') || (u >= '[' && u <= '`') || (u >= '{' && u <= '~');
}

int indentWidth(const QString &s)
{
    int n = 0;
    for (const QChar c : s) {
        n += c == u'\t' ? 4 : 1;
    }
    return n;
}

/// A line of the note, or of the content of a callout; what is left of it there is its lead.
struct Line {
    int start = 0;
    int end = 0;
    QString text;
    QString lead;
};

/// Adds the blocks of some lines. @p outer: what the lines begin with, in the content of
/// a callout or toggle (docs/callouts.md).
void blocksIn(const QList<Line> &ls, const QString &outer, QList<Block> &blocks)
{
    static const QRegularExpression dataRe(u"^<!-- marknote-review \\{.*\\} -->$"_s);
    static const QRegularExpression commentLine(u"^\\s*<!--.*-->\\s*$"_s);
    static const QRegularExpression fenceRe(u"^ {0,3}(`{3,}|~{3,})(.*)$"_s);
    static const QRegularExpression headingRe(u"^( {0,3})(#{1,6})([ \\t]+|$)"_s);
    static const QRegularExpression listRe(u"^([ \\t]*)([-*+]|\\d{1,9}[.)])([ \\t]+|$)(\\[[ xX]\\][ \\t]+)?"_s);
    static const QRegularExpression quoteRe(u"^ {0,3}> ?"_s);
    static const QRegularExpression hrRe(u"^ {0,3}([-*_])([ \\t]*\\1){2,}[ \\t]*$"_s);
    static const QRegularExpression tableRe(u"^ {0,3}\\|"_s);
    static const QRegularExpression closingRe(u" +#+ *$"_s);
    static const QRegularExpression leadRe(u"^[ \\t]*"_s);
    static const QRegularExpression titleHeadingRe(u"^(#{1,6})[ \\t]+"_s);

    const bool inCallout = !outer.isEmpty();
    const auto trimmedEnd = [](QString s) {
        while (!s.isEmpty() && s.back().isSpace()) {
            s.chop(1);
        }
        return s;
    };
    // What starts a new paragraph after one here.
    const QString paragraph = trimmedEnd(outer) + u'\n' + outer;
    const auto add = [&](Block block, const Line &l, const QString &m, int end) {
        block.lines = {{l.start + int(m.size()), end, l.lead + m}};
        block.inCallout = inCallout;
        if (inCallout && block.cont.isNull()) {
            block.cont = outer;
        }
        blocks << block;
    };
    int cur = -1; // index of the open block later lines may continue
    bool inFence = false;
    QChar fenceCh;
    int fenceLen = 0;
    for (int i = 0; i < ls.size(); ++i) {
        const Line &l = ls.at(i);
        const QString &t = l.text;
        const auto f = fenceRe.match(t);
        if (inFence) {
            if (f.hasMatch() && f.captured(1).at(0) == fenceCh && f.captured(1).size() >= fenceLen && f.captured(2).trimmed().isEmpty()) {
                inFence = false;
                continue;
            }
            blocks << Block{u"code"_s, 0, {}, {}, {{l.start, l.end, {}}}};
            continue;
        }
        if (f.hasMatch() && !(f.captured(1).at(0) == u'`' && f.captured(2).contains(u'`'))) {
            inFence = true;
            fenceCh = f.captured(1).at(0);
            fenceLen = f.captured(1).size();
            cur = -1;
            continue;
        }
        if (t.trimmed().isEmpty()) {
            cur = -1;
            continue;
        }
        if (dataRe.match(t).hasMatch() || commentLine.match(t).hasMatch() || hrRe.match(t).hasMatch()) {
            cur = -1;
            continue;
        }
        if (tableRe.match(t).hasMatch()) {
            cur = -1;
            blocks << Block{u"raw"_s, 0, {}, {}, {{l.start, l.end, {}}}};
            continue;
        }
        auto m = headingRe.match(t);
        if (m.hasMatch()) {
            cur = -1;
            int end = l.end;
            const auto c = closingRe.match(t);
            if (c.hasMatch() && c.capturedStart() >= m.capturedLength()) {
                end = l.start + c.capturedStart();
            }
            add(Block{u"heading"_s, int(m.captured(2).size()), {}, paragraph, {}}, l, m.captured(0), end);
            continue;
        }
        m = listRe.match(t);
        if (m.hasMatch() && (!m.captured(3).isEmpty() || m.capturedLength() == t.size())) {
            const int level = indentWidth(m.captured(1)) / 2;
            const bool check = m.capturedLength(4) > 0;
            const QString list = check ? u"check"_s : (m.captured(2).at(0).isDigit() ? u"number"_s : u"bullet"_s);
            const QString mark = m.captured(1) + m.captured(2) + u' ' + (check ? u"[ ] "_s : QString());
            Block block{u"list"_s, level, list, outer + mark, {}};
            block.cont = outer + QString(mark.size(), u' ');
            add(block, l, m.captured(0), l.end);
            cur = blocks.size() - 1;
            continue;
        }
        m = quoteRe.match(t);
        if (m.hasMatch()) {
            const QString q = m.captured(0);
            if (cur >= 0 && blocks[cur].kind == u"quote"_s && !blocks[cur].plain) {
                blocks[cur].lines << BlockLine{l.start + int(q.size()), l.end, l.lead + q};
                continue;
            }
            const int marked = int(q.size() + leadRe.match(t.mid(q.size())).capturedLength());
            const auto marker = Callouts::parseMarker(t.mid(marked));
            const QString inner = outer + u"> "_s;
            if (!marker) {
                Block block{u"quote"_s, 0, {}, outer + u">\n"_s + inner, {}};
                if (inCallout) {
                    block.cont = inner;
                }
                add(block, l, q, l.end);
                cur = blocks.size() - 1;
                continue;
            }
            // The marker line is not in the Doc: its title is, as a paragraph or a heading.
            cur = -1;
            if (!marker->title.isEmpty()) {
                const auto heading = titleHeadingRe.match(marker->title);
                const int from = marked + marker->titleAt + int(heading.capturedLength());
                Block block{heading.hasMatch() ? u"heading"_s : u"quote"_s, int(heading.capturedLength(1)), {}, outer + u">\n"_s + inner, {}};
                block.cont = inner;
                block.inCallout = true;
                block.lines = {{l.start + from, l.start + int(trimmedEnd(t).size()), l.lead + t.left(from)}};
                blocks << block;
            }
            QList<Line> content;
            while (i + 1 < ls.size()) {
                const Line &n = ls.at(i + 1);
                const auto nq = quoteRe.match(n.text);
                if (!nq.hasMatch()) {
                    break;
                }
                content << Line{n.start + int(nq.capturedLength()), n.end, n.text.mid(nq.capturedLength()), n.lead + nq.captured(0)};
                ++i;
            }
            blocksIn(content, inner, blocks);
            continue;
        }
        const QString lead = leadRe.match(t).captured(0);
        if (cur >= 0 && (blocks[cur].plain || blocks[cur].kind == u"list"_s)) {
            blocks[cur].lines << BlockLine{l.start + int(lead.size()), l.end, l.lead + lead};
            continue;
        }
        // (In a callout: indented, as a quote.)
        Block block{inCallout ? u"quote"_s : u"normal"_s, 0, {}, paragraph, {}};
        block.plain = true;
        add(block, l, lead, l.end);
        cur = blocks.size() - 1;
    }
}

QList<Block> blocksOf(const QString &body)
{
    QList<Line> ls;
    for (const Review::Line &l : Review::lines(body)) {
        ls << Line{l.start, l.end, l.text, {}};
    }
    QList<Block> blocks;
    blocksIn(ls, {}, blocks);
    return blocks;
}

struct Projector {
    const QString &s;
    Projection &out;
    const PictureChars &pictures;
    QHash<int, Review::Mark> marks;

    void emit(QChar ch, int a, int b, const Sugg &sugg)
    {
        out.text += ch;
        out.md0 << a;
        out.md1 << b;
        out.sugg << sugg;
    }

    void spanFrom(int start, const Style &st)
    {
        if (st.any() && out.text.size() > start) {
            out.spans << Span{start, int(out.text.size()), st};
        }
    }

    int matching(int open, int end) const
    {
        int depth = 0;
        for (int k = open; k < end; ++k) {
            if (s.at(k) == u'\\') {
                ++k;
                continue;
            }
            if (s.at(k) == u'[') {
                ++depth;
            } else if (s.at(k) == u']' && --depth == 0) {
                return k;
            }
        }
        return -1;
    }

    struct Link {
        int close; ///< its "]"
        int end;
        QString url;
        QString title; ///< as written
    };

    /// The link or image whose "[" is at open.
    std::optional<Link> linkAt(int open, int end) const
    {
        static const QRegularExpression angleRe(u"^\\s*<([^<>\\n]*)>"_s);
        static const QRegularExpression spaces(u"\\s+"_s);
        const int close = matching(open, end);
        if (close < 0 || at(s, close + 1) != u'(') {
            return std::nullopt;
        }
        const auto angle = angleRe.match(s.mid(close + 2, end - close - 2));
        const int from = close + 2 + int(angle.capturedLength(0));
        int paren = s.indexOf(u')', from);
        if (paren < 0 || paren >= end) {
            return std::nullopt;
        }
        // Brackets in the address, in pairs: "a_(b).png".
        int depth = 0;
        for (int k = from; k < end && !isSpace(s.at(k)); ++k) {
            if (s.at(k) == u'(') {
                ++depth;
            } else if (s.at(k) == u')' && --depth < 0) {
                paren = k;
                break;
            }
        }
        // A title may have brackets of its own.
        static const QRegularExpression titleRe(uR"rx(^[ \t]+("(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*')[ \t]*\))rx"_s);
        const QString url = angle.hasMatch() ? angle.captured(1) : s.mid(close + 2, paren - close - 2).trimmed().split(spaces).value(0);
        const int after = angle.hasMatch() ? from : int(s.indexOf(url, close + 2) + url.size());
        const auto title = titleRe.match(s.mid(after, end - after));
        return Link{close, title.hasMatch() ? after + int(title.capturedLength(0)) : paren + 1, url, title.captured(1)};
    }

    struct Emph {
        int from, to, end;
        Style style;
    };

    std::optional<Emph> emphasis(int i, int end) const
    {
        const QChar c = s.at(i);
        if (c == u'~') {
            return struck(i, end);
        }
        const bool two = at(s, i + 1) == c;
        if (c == u'_' && word(at(s, i - 1))) {
            return std::nullopt;
        }
        const QString d = two ? QString(2, c) : QString(c);
        const int from = i + int(d.size());
        if (from >= end || isSpace(at(s, from)) || (two && at(s, from) == c)) {
            if (!two || at(s, from) != c) {
                return std::nullopt;
            }
        }
        int j = from + 1;
        for (;;) {
            j = s.indexOf(d, j);
            if (j < 0 || j + d.size() > end) {
                return std::nullopt;
            }
            const bool okClose = !isSpace(at(s, j - 1)) && (two || at(s, j + 1) != c) && !(c == u'_' && word(at(s, j + int(d.size()))));
            if (okClose && j > from) {
                break;
            }
            j += 1;
        }
        Style st;
        (two ? st.bold : st.italic) = true;
        return Emph{from, j, j + int(d.size()), st};
    }

    /// The tildes that start at i, and whether they can begin and end struck-through text
    /// (web/src/tildes.js; md4qt has the same rule). None if they are part of a longer row.
    struct Tildes {
        int length;
        bool open, close;
    };
    std::optional<Tildes> tildesAt(int i) const
    {
        const auto isMark = [](QChar c) {
            return c.isPunct() || c.isSymbol();
        };
        const auto charAt = [this](int k) {
            const QChar c = at(s, k);
            return c.isNull() ? QChar(u' ') : c;
        };
        const int length = charAt(i + 1) == u'~' ? 2 : 1;
        const QChar before = charAt(i - 1);
        const QChar after = charAt(i + length);
        if (charAt(i) != u'~' || before == u'~' || after == u'~') {
            return std::nullopt;
        }
        return Tildes{length, //
                      !after.isSpace() && (!isMark(after) || before.isSpace() || isMark(before)),
                      !before.isSpace() && (!isMark(before) || after.isSpace() || isMark(after))};
    }

    /// Struck-through text opening at i: "~struck~" or "~~struck~~".
    std::optional<Emph> struck(int i, int end) const
    {
        const auto open = tildesAt(i);
        if (!open || !open->open) {
            return std::nullopt;
        }
        const int from = i + open->length;
        for (int j = from; (j = int(s.indexOf(u'~', j))) >= 0 && j + open->length <= end; ++j) {
            const auto close = tildesAt(j);
            if (close && close->close && close->length == open->length) {
                Style st;
                st.strike = true;
                return Emph{from, j, j + close->length, st};
            }
        }
        return std::nullopt;
    }

    static Style merge(const Style &a, const Style &b)
    {
        Style r = a;
        r.bold = r.bold || b.bold;
        r.italic = r.italic || b.italic;
        r.strike = r.strike || b.strike;
        r.code = r.code || b.code;
        if (!b.link.isEmpty()) {
            r.link = b.link;
        }
        return r;
    }

    void inline_(int i, int end, const Style &style, bool raw, const Sugg &sugg)
    {
        static const QRegularExpression autoRe(u"^<(https?://[^\\s<>]+|mailto:[^\\s<>]+)>"_s);
        while (i < end) {
            const auto mit = marks.constFind(i);
            if (mit != marks.cend() && mit->end <= end) {
                const Review::Mark m = *mit;
                const int start = out.text.size();
                if (m.type == u"color"_s) { // (the Doc does not have its colours)
                    inline_(m.from, m.to, style, raw, sugg);
                } else if (m.type == u"comment"_s) {
                    inline_(m.from, m.to, style, raw, sugg);
                    if (!m.id.isNull()) {
                        out.anchors << Anchor{m.id, start, int(out.text.size())};
                    }
                } else {
                    inline_(m.from, m.to, style, raw, Sugg{m.type, m.id.isNull() ? m.ref : m.id});
                }
                out.wrappers << Wrapper{start, int(out.text.size()), {{m.start, m.from}, {m.to, m.end}}};
                i = m.end;
                continue;
            }
            const QChar c = s.at(i);
            if (raw) {
                static const QRegularExpression codeRe(u"^(`+)(?!`).*?[^`]\\1(?!`)"_s);
                const auto img = c == u'!' && at(s, i + 1) == u'[' && at(s, i - 1) != u'\\' ? linkAt(i + 1, end) : std::nullopt;
                if (img) {
                    out.images << Image{img->url, s.mid(i + 2, img->close - i - 2), img->title, true};
                    if (const auto picture = pictures.constFind(img->url); picture != pictures.cend()) {
                        if (!picture->isEmpty()) {
                            emit(picture->at(0), i, img->end, sugg);
                        }
                        i = img->end;
                        continue;
                    }
                }
                const int code = c == u'`' ? int(codeRe.match(s.mid(i, end - i)).capturedLength(0)) : 0;
                for (const int to = i + std::max(code, 1); i < to; ++i) {
                    emit(s.at(i), i, i + 1, sugg);
                }
                continue;
            }
            if (c == u'\\' && i + 1 < end && punct(s.at(i + 1))) {
                emit(s.at(i + 1), i, i + 2, sugg);
                i += 2;
                continue;
            }
            if (c == u'`') {
                int n = 0;
                while (at(s, i + n) == u'`') {
                    ++n;
                }
                const QString tick(n, u'`');
                int j = s.indexOf(tick, i + n);
                while (j >= 0 && at(s, j + n) == u'`') {
                    j = s.indexOf(tick, j + n + 1);
                }
                if (j >= 0 && j + n <= end && j > i + n) {
                    const int start = out.text.size();
                    int a = i + n;
                    int b = j;
                    if (s.at(a) == u' ' && s.at(b - 1) == u' ' && b - a > 2) {
                        ++a;
                        --b;
                    }
                    for (int k = a; k < b; ++k) {
                        emit(s.at(k), k, k + 1, sugg);
                    }
                    Style st = style;
                    st.code = true;
                    spanFrom(start, st);
                    out.wrappers << Wrapper{start, int(out.text.size()), {{i, a}, {b, j + n}}};
                    i = j + n;
                    continue;
                }
                for (int k = 0; k < n; ++k) {
                    emit(u'`', i + k, i + k + 1, sugg);
                }
                i += n;
                continue;
            }
            if ((c == u'!' && at(s, i + 1) == u'[') || c == u'[') {
                const int open = c == u'!' ? i + 1 : i;
                if (const auto link = linkAt(open, end)) {
                    const int start = out.text.size();
                    if (c == u'!') {
                        out.images << Image{link->url, s.mid(open + 1, link->close - open - 1), link->title};
                        if (const auto picture = pictures.constFind(link->url); picture != pictures.cend()) {
                            if (!picture->isEmpty()) {
                                emit(picture->at(0), i, link->end, sugg);
                            }
                            i = link->end;
                            continue;
                        }
                    }
                    Style st = style;
                    if (c != u'!') {
                        st.link = link->url;
                    }
                    // ("description|300": its width is not of the description, docs/images.md.)
                    int textEnd = link->close;
                    if (c == u'!') {
                        QString alt = s.mid(open + 1, link->close - open - 1);
                        NoteImage::takeWidth(alt);
                        textEnd = open + 1 + int(alt.size());
                    }
                    inline_(open + 1, textEnd, st, raw, sugg);
                    if (c != u'!') {
                        Style ls;
                        ls.link = link->url;
                        spanFrom(start, ls);
                    }
                    out.wrappers << Wrapper{start, int(out.text.size()), {{i, open + 1}, {textEnd, link->end}}};
                    i = link->end;
                    continue;
                }
            }
            if (c == u'<') {
                const auto a = autoRe.match(s.mid(i, end - i));
                if (a.hasMatch()) {
                    const QString url = a.captured(1);
                    const int start = out.text.size();
                    for (int k = 0; k < url.size(); ++k) {
                        emit(url.at(k), i + 1 + k, i + 2 + k, sugg);
                    }
                    Style ls;
                    ls.link = url;
                    spanFrom(start, ls);
                    const int len = a.capturedLength();
                    out.wrappers << Wrapper{start, int(out.text.size()), {{i, i + 1}, {i + len - 1, i + len}}};
                    i += len;
                    continue;
                }
            }
            if (c == u'*' || c == u'_' || c == u'~') {
                if (const auto d = emphasis(i, end)) {
                    const int start = out.text.size();
                    inline_(d->from, d->to, merge(style, d->style), raw, sugg);
                    spanFrom(start, d->style);
                    out.wrappers << Wrapper{start, int(out.text.size()), {{i, d->from}, {d->to, d->end}}};
                    i = d->end;
                    continue;
                }
            }
            emit(c, i, i + 1, sugg);
            ++i;
        }
    }
};
}

namespace
{
/// Marks the paragraphs that are suggested insertions as a whole (Para::suggested), with the
/// break before each. List items only in a list, as the Doc gives a new paragraph the kind
/// of the one above.
void markSuggestedParagraphs(Projection &out)
{
    int above = 0; // the last paragraph that is not suggested
    for (int pi = 1; pi < out.paras.size(); ++pi) {
        Para &para = out.paras[pi];
        const int over = above;
        above = pi;
        if (para.kind != u"normal"_s && !(para.kind == u"list"_s && out.paras.at(over).kind == u"list"_s)) {
            continue;
        }
        bool whole = para.end - para.start >= 2;
        for (int i = para.start; i < para.end - 1 && whole; ++i) {
            whole = out.sugg.at(i).type == u"insert"_s;
        }
        if (!whole) {
            continue;
        }
        para.suggested = true;
        above = over;
        out.sugg[para.start - 1] = out.sugg.at(para.start);
    }
}
}

Projection project(const QString &body, const PictureChars &pictures)
{
    Projection out;
    Projector pr{body, out, pictures, {}};
    for (const Review::Mark &m : Review::editMarks(body)) {
        pr.marks.insert(m.start, m);
    }
    const QList<Block> blocks = blocksOf(body);
    for (int bi = 0; bi < blocks.size(); ++bi) {
        const Block &b = blocks.at(bi);
        const int start = out.text.size();
        for (int li = 0; li < b.lines.size(); ++li) {
            const BlockLine &l = b.lines.at(li);
            if (li > 0) {
                pr.emit(LineBreak, b.lines.at(li - 1).end, l.start, {});
            }
            if (b.kind == u"code"_s) {
                for (int i = l.start; i < l.end; ++i) {
                    pr.emit(body.at(i), i, i + 1, {});
                }
            } else {
                pr.inline_(l.start, l.end, {}, b.kind == u"raw"_s, {});
            }
        }
        const BlockLine &last = b.lines.last();
        int md1 = last.end;
        if (bi + 1 < blocks.size()) {
            const BlockLine &first = blocks.at(bi + 1).lines.first();
            static const QRegularExpression newLine(u"\\r?\\n"_s);
            static const QRegularExpression text(u"[^\\s>]"_s);
            const QStringList gap = body.mid(last.end, first.start - last.end).split(newLine);
            // (In a callout, blank lines have the marks of its quote.)
            if (gap.join(QString()) == first.prefix
                || (blocks.at(bi + 1).inCallout && gap.size() > 1 && gap.last() == first.prefix && !gap.first(gap.size() - 1).join(QString()).contains(text))) {
                md1 = first.start;
            }
        }
        pr.emit(u'\n', last.end, md1, {});
        out.paras << Para{start, int(out.text.size()), b.kind, b.level, b.list, b.newPrefix, b.kind == u"code"_s || b.kind == u"raw"_s, false, b.cont, b.inCallout};
    }
    markSuggestedParagraphs(out);
    if (blocks.isEmpty()) {
        QString t = body;
        static const QRegularExpression trailing(u"\\s+$"_s);
        t.remove(trailing);
        const int end = t.size();
        pr.emit(u'\n', end, end, {});
        out.paras << Para{0, 1, u"normal"_s, 0, {}, {}, false};
    }
    return out;
}

Committed committed(const Projection &p)
{
    Committed c;
    for (int i = 0; i < p.text.size(); ++i) {
        if (p.sugg.at(i).type == u"insert"_s) {
            continue;
        }
        c.text += p.text.at(i);
        c.at << i;
    }
    return c;
}
}
