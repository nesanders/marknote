// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "words.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace
{
/// In place of markup in the middle of a word ("un**believ**able"); a space is in place of any other.
constexpr QChar Nothing = QChar(0);

const QString Dest = uR"((?:<[^>\n]*>|[^\s()]*(?:\([^\s()]*\)[^\s()]*)*))"_s;
const QString Title = uR"rx((?:[ \t]+(?:"(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*'))?)rx"_s;
const QString Label = uR"((?:[^\]\\\n]|\\.)*)"_s;

/// What is no text (outside of fenced code), by what is left of it.
const QRegularExpression &markup()
{
    static const QRegularExpression re = [] {
        const QStringList parts{
            // What a line begins with: quote, list, checkbox, heading, callout.
            uR"((?<start>^(?:[ \t]*(?:>|(?:[-*+]|[0-9]{1,9}[.)])(?=[ \t]|$)(?:[ \t]+\[[ xX]\](?=[ \t]|$))?|#{1,6}(?=[ \t]|$)|\[![A-Za-z]+\][+-]?))+))"_s,
            uR"((?<comment><!--[\s\S]*?(?:-->|\z)))"_s,
            uR"((?<escape>\\[!-/:-@\[-`{-~]))"_s,
            uR"((?<code>(?<!`)(?<ticks>`+)(?!`)[^\n]*?[^`\n]\k<ticks>(?!`)))"_s,
            uR"((?<math>\$\$[\s\S]+?\$\$|\$(?=[^\s$])[^$\n]*?(?<=[^\s\\])\$(?![0-9])))"_s,
            uR"((?<image>!\[)"_s + Label + uR"(\]\([ \t]*)"_s + Dest + u"(?<caption>"_s + Title + uR"()[ \t]*\)))"_s,
            uR"((?<file>\[📎)"_s + Label + uR"(\]\([ \t]*)"_s + Dest + Title + uR"([ \t]*\)))"_s,
            uR"((?<link>\]\([ \t]*)"_s + Dest + Title + uR"([ \t]*\)|\]\[[^\]\n]*\]|\[|\]))"_s,
            // Suggestions and comments (docs/review.md): the text as it would be.
            uR"((?<review>\{--[\s\S]*?--\}|\{~~[\s\S]*?~>|~~\}|\{\+\+|\+\+\}|\{==|==\}|\{>>[\s\S]*?<<\}|\{#[A-Za-z0-9_-]+\}))"_s,
            uR"((?<address><?(?:https?|ftp|mailto|file):[^\s<>)\]]+>?))"_s,
            uR"((?<span></?span(?=[ \t>])[^<>\n]*>))"_s, // colours (docs/colors.md)
            uR"((?<tag></?[A-Za-z][^<>\n]*>|&(?:[A-Za-z][A-Za-z0-9]*|#[0-9]+|#[xX][0-9A-Fa-f]+);))"_s,
            uR"((?<mark>\*+|~+|(?<![\p{L}\p{N}])_+|_+(?![\p{L}\p{N}])))"_s,
        };
        return QRegularExpression(parts.join(u'|'), QRegularExpression::MultilineOption);
    }();
    return re;
}

void mask(const QString &markdown, qsizetype from, qsizetype to, QString &out)
{
    const auto blank = [&out](qsizetype start, qsizetype end, QChar with) {
        for (qsizetype i = start; i < end; ++i) {
            if (out.at(i) != u'\n' || with == Nothing) {
                out[i] = with;
            }
        }
    };
    const QString part = markdown.mid(from, to - from);
    auto it = markup().globalMatch(part);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const qsizetype start = from + m.capturedStart();
        const qsizetype end = from + m.capturedEnd();
        if (m.hasCaptured(u"code"_s)) {
            const qsizetype ticks = m.capturedLength(u"ticks"_s);
            blank(start, start + ticks, Nothing);
            blank(end - ticks, end, Nothing);
        } else if (m.capturedLength(u"caption"_s) > 0) { // the caption is text
            const QString caption = m.captured(u"caption"_s);
            const QString quoted = caption.trimmed();
            const qsizetype at = from + m.capturedEnd(u"caption"_s) - quoted.size() + 1;
            blank(start, at, u' ');
            blank(at + quoted.size() - 2, end, u' ');
        } else if (m.hasCaptured(u"escape"_s)) {
            blank(start, start + 1, Nothing);
        } else {
            blank(start, end, m.hasCaptured(u"link"_s) || m.hasCaptured(u"review"_s) || m.hasCaptured(u"span"_s) || m.hasCaptured(u"mark"_s) ? Nothing : QChar(u' '));
        }
    }
}

bool isLetter(char32_t ch)
{
    return QChar::isLetterOrNumber(ch) || QChar::isMark(ch) || ch == u'\'' || ch == u'’';
}
}

QString Words::textMask(const QString &markdown)
{
    static const QRegularExpression fence(uR"(^[ \t>]*(?:(?:[-*+]|[0-9]{1,9}[.)])[ \t]+)?(`{3,}|~{3,})([^`\n]*)$)"_s, QRegularExpression::MultilineOption);
    static const QRegularExpression close(uR"(^[ \t>]*(`{3,}|~{3,})[ \t]*$)"_s, QRegularExpression::MultilineOption);
    static const QRegularExpression drawing(u"^[ \\t]*mermaid\\b"_s, QRegularExpression::CaseInsensitiveOption);
    QString out = markdown;
    const auto blank = [&out](qsizetype start, qsizetype end) {
        for (qsizetype i = start; i < end; ++i) {
            if (out.at(i) != u'\n') {
                out[i] = u' ';
            }
        }
    };
    qsizetype from = 0; // of what is not masked yet
    while (from < markdown.size()) {
        const QRegularExpressionMatch open = fence.match(markdown, from);
        if (!open.hasMatch()) {
            break;
        }
        mask(markdown, from, open.capturedStart(), out);
        const QString ticks = open.captured(1);
        qsizetype start = markdown.size();
        qsizetype end = markdown.size();
        auto it = close.globalMatch(markdown, std::min(open.capturedEnd() + 1, markdown.size()));
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            if (m.captured(1).at(0) == ticks.at(0) && m.capturedLength(1) >= ticks.size()) {
                start = m.capturedStart();
                end = m.capturedEnd();
                break;
            }
        }
        blank(open.capturedStart(), open.capturedEnd());
        blank(start, end);
        if (drawing.match(open.captured(2)).hasMatch()) {
            blank(open.capturedEnd(), start);
        }
        from = std::min(end + 1, markdown.size());
    }
    mask(markdown, from, markdown.size(), out);
    return out;
}

int Words::count(QStringView mask)
{
    // (Chinese and Japanese are written without spaces: each character counts, as in other word processors.)
    static const QRegularExpression word = [] {
        const QString cjk = u"[\\p{Han}\\p{Hiragana}\\p{Katakana}]"_s;
        const QString letters = u"(?:(?!"_s + cjk + u")[\\p{L}\\p{N}\\p{M}])+"_s;
        return QRegularExpression(cjk + u'|' + letters + u"(?:['’.,_\\-]"_s + letters + u")*"_s);
    }();
    QString text = mask.toString();
    text.remove(Nothing);
    int words = 0;
    for (auto it = word.globalMatch(text); it.hasNext(); it.next()) {
        ++words;
    }
    return words;
}

Words::Changed Words::changeCase(const QString &text, int from, int to, Case how, const QString &mask)
{
    int start = from;
    int end = to;
    if (from == to) {
        const auto inWord = [&](int i) {
            return i >= 0 && i < mask.size() && (mask.at(i).isSurrogate() || isLetter(mask.at(i).unicode()) || mask.at(i) == Nothing);
        };
        while (inWord(start - 1)) {
            --start;
        }
        while (inWord(end)) {
            ++end;
        }
    }
    bool first = true; // letter of a word
    for (int i = start - 1; i >= 0; --i) {
        if (mask.at(i) != Nothing) {
            first = !isLetter(mask.at(i).isLowSurrogate() && i > 0 ? QChar::surrogateToUcs4(mask.at(i - 1), mask.at(i)) : mask.at(i).unicode());
            break;
        }
    }
    Changed out{text.left(start), from, to};
    for (int i = start; i < end;) {
        const int size = mask.at(i).isHighSurrogate() && i + 1 < mask.size() ? 2 : 1;
        const char32_t ch = size == 2 ? QChar::surrogateToUcs4(mask.at(i), mask.at(i + 1)) : mask.at(i).unicode();
        const QString before = mask.mid(i, size);
        const QString now = how == Case::Upper ? before.toUpper() : how == Case::Lower ? before.toLower() : first ? before.toUpper() : before;
        // (What is no text is as it was.)
        out.text += now == before ? QStringView(text).mid(i, size) : QStringView(now);
        if (ch != 0) {
            first = !isLetter(ch);
        }
        i += size;
        if (i <= from) {
            out.from = int(out.text.size());
        }
        if (i <= to) {
            out.to = int(out.text.size());
        }
    }
    if (from == to) {
        out.to = out.from;
    }
    out.text += QStringView(text).mid(end);
    return out;
}
