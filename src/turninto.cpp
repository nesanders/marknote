// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "turninto.h"
#include "colors.h"

#include "words.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace
{
const QRegularExpression &itemRe()
{
    static const QRegularExpression re(uR"(^([-*+]|[0-9]{1,9}[.)])([ \t]+|$)(\[[ xX]\](?:[ \t]+|$))?)"_s);
    return re;
}
const QRegularExpression &calloutRe()
{
    static const QRegularExpression re(uR"(^>[ \t]?\[!([A-Za-z]+)\][+-]?[ \t]*(.*)$)"_s);
    return re;
}
const QRegularExpression &fenceRe()
{
    static const QRegularExpression re(u"^(`{3,}|~{3,})"_s);
    return re;
}

bool isBlank(const QString &line)
{
    return line.trimmed().isEmpty();
}

QString line(const QStringList &lines)
{
    static const QRegularExpression lineBreak(uR"((?: {2,}|\\)$)"_s);
    QStringList out;
    for (QString one : lines) {
        one = one.remove(lineBreak).trimmed();
        if (!one.isEmpty()) {
            out << one;
        }
    }
    return out.join(u' ');
}

QStringList quoted(const QStringList &lines)
{
    QStringList out;
    for (const QString &one : lines) {
        out << (one.isEmpty() ? u">"_s : u"> "_s + one);
    }
    return out;
}

QStringList indented(const QStringList &lines, int by)
{
    QStringList out;
    for (const QString &one : lines) {
        out << (one.isEmpty() ? one : QString(by, u' ') + one);
    }
    return out;
}

/// What is in a block: its lines, and the lines of the blocks in it.
struct Content {
    QStringList text;
    QStringList more;
};

void dropBlankStart(QStringList &lines)
{
    while (!lines.isEmpty() && isBlank(lines.first())) {
        lines.removeFirst();
    }
}

Content contentOf(const QStringList &lines, const QString &kind)
{
    const QString &first = lines.first();
    if (kind == u"Code block") {
        const bool closed = lines.size() > 1 && fenceRe().match(lines.last().trimmed()).hasMatch();
        return {lines.mid(1, closed ? lines.size() - 2 : -1), {}};
    }
    if (kind.startsWith(u"Heading")) {
        if (!first.startsWith(u'#')) {
            return {lines.first(lines.size() - 1), {}};
        }
        static const QRegularExpression mark(uR"(^#+[ \t]*)"_s);
        return {QStringList{QString(first).remove(mark)} + lines.mid(1), {}};
    }
    if (kind == u"Quote" || kind == u"Callout" || kind == u"Toggle") {
        static const QRegularExpression mark(uR"(^[ \t]*>[ ]?)"_s);
        QStringList inner;
        for (const QString &one : lines) {
            inner << QString(one).remove(mark);
        }
        if (kind != u"Quote") {
            static const QRegularExpression heading(uR"(^#{1,6}[ \t]+)"_s);
            const QString title = calloutRe().match(first).captured(2).remove(heading);
            inner = (title.isEmpty() ? QStringList{} : QStringList{title, {}}) + inner.mid(1);
        }
        dropBlankStart(inner);
        const auto end = std::ranges::find_if(inner, isBlank) - inner.begin();
        return end == inner.size() ? Content{inner, {}} : Content{inner.first(end), inner.mid(end + 1)};
    }
    const QRegularExpressionMatch item = itemRe().match(first);
    if (!item.hasMatch()) {
        return {lines, {}};
    }
    // (What comes with an item is as far in as its text.)
    const qsizetype by = item.capturedLength(1) + (item.capturedLength(2) > 4 ? 1 : std::max<qsizetype>(1, item.capturedLength(2)));
    static const QRegularExpression block(u"^(>|`{3}|~{3}|#{1,6} )"_s);
    Content out{{first.mid(item.capturedLength())}, {}};
    bool inside = false;
    for (QString one : lines.mid(1)) {
        qsizetype spaces = 0;
        while (spaces < one.size() && spaces < by && one.at(spaces) == u' ') {
            ++spaces;
        }
        one = one.mid(spaces);
        inside = inside || isBlank(one) || itemRe().match(one).hasMatch() || block.match(one).hasMatch();
        (inside ? out.more : out.text) << one;
    }
    dropBlankStart(out.more);
    return out;
}
}

QStringList TurnInto::kinds()
{
    return {u"Text"_s, u"Heading 1"_s, u"Heading 2"_s, u"Heading 3"_s, u"Heading 4"_s, u"Bulleted list"_s, u"Numbered list"_s, u"Checklist"_s, u"Quote"_s, u"Callout"_s, u"Toggle"_s, u"Code block"_s};
}

QString TurnInto::kindOf(const QString &markdown)
{
    const QStringList lines = markdown.split(u'\n');
    const QString &first = lines.first();
    if (fenceRe().match(first).hasMatch()) {
        static const QRegularExpression mermaid(uR"(^(`{3,}|~{3,})[ \t]*mermaid\b)"_s, QRegularExpression::CaseInsensitiveOption);
        return mermaid.match(first).hasMatch() ? QString() : u"Code block"_s;
    }
    static const QRegularExpression heading(uR"(^(#{1,6})(?:[ \t]|$))"_s);
    if (const auto m = heading.match(first); m.hasMatch()) {
        return u"Heading %1"_s.arg(m.capturedLength(1));
    }
    if (const auto m = calloutRe().match(first); m.hasMatch()) {
        return m.captured(1).toLower() == u"toggle" ? u"Toggle"_s : u"Callout"_s;
    }
    if (first.startsWith(u'>')) {
        return u"Quote"_s;
    }
    static const QRegularExpression rule(uR"(^([-*_])[ \t]*(?:\1[ \t]*){2,}$)"_s);
    if (rule.match(first).hasMatch()) {
        return {};
    }
    if (const auto m = itemRe().match(first); m.hasMatch()) {
        return m.capturedLength(3) > 0 ? u"Checklist"_s : m.captured(1).at(0).isDigit() ? u"Numbered list"_s : u"Bulleted list"_s;
    }
    static const QRegularExpression object(uR"(^(<|\$\$|\||\[📎|!\[))"_s);
    static const QRegularExpression columns(uR"(^[ \t]*\|?[ \t]*:?-+:?[ \t]*(\|[ \t]*:?-*:?[ \t]*)*$)"_s);
    if (object.match(first).hasMatch() || (lines.size() > 1 && first.contains(u'|') && columns.match(lines.at(1)).hasMatch())) {
        return {};
    }
    // (A heading with a line of "=" or "-" under it.)
    static const QRegularExpression underline(uR"(^(=+|-+)[ \t]*$)"_s);
    if (lines.size() > 1 && underline.match(lines.last()).hasMatch()) {
        return lines.last().startsWith(u'=') ? u"Heading 1"_s : u"Heading 2"_s;
    }
    return u"Text"_s;
}

QString TurnInto::into(const QString &markdown, const QString &kind)
{
    const QString now = kindOf(markdown);
    if (now.isNull() || now == kind || !kinds().contains(kind)) {
        return {};
    }
    auto [text, more] = contentOf(markdown.split(u'\n'), now);
    if (text.isEmpty()) {
        text << QString();
    }
    const QStringList after = more.isEmpty() ? QStringList{} : QStringList{QString()} + more;
    const auto item = [&](const QString &mark, int by) {
        QStringList out = QStringList{mark + text.first()} + indented(text.mid(1), by);
        // (What comes after an item's text in it stays a list right under it.)
        if (!more.isEmpty() && !itemRe().match(more.first()).hasMatch()) {
            out << QString();
        }
        return out + indented(more, by);
    };
    QStringList out;
    if (kind == u"Text") {
        out = text + after;
    } else if (kind.startsWith(u"Heading")) {
        out = QStringList{QString(kind.last(1).toInt(), u'#') + u' ' + line(text)} + after;
    } else if (kind == u"Bulleted list") {
        out = item(u"- "_s, 2);
    } else if (kind == u"Numbered list") {
        out = item(u"1. "_s, 3);
    } else if (kind == u"Checklist") {
        out = item(u"- [ ] "_s, 2);
    } else if (kind == u"Quote") {
        out = quoted(text + after);
    } else if (kind == u"Callout") {
        out = QStringList{u"> [!NOTE]"_s} + quoted(text + after);
    } else if (kind == u"Toggle") {
        out = QStringList{u"> [!toggle]- "_s + line(text)} + quoted(more);
    } else {
        static const QRegularExpression ticks(u"^ *(`+)"_s);
        const QStringList lines = Colors::withoutColors((text + after).join(u'\n')).split(u'\n'); // (code has none)
        qsizetype fence = 3;
        for (const QString &one : lines) {
            fence = std::max(fence, ticks.match(one).capturedLength(1) + 1);
        }
        out = QStringList{QString(fence, u'`')} + lines + QStringList{QString(fence, u'`')};
    }
    for (QString &one : out) {
        if (isBlank(one)) {
            one.clear();
        }
    }
    QString made = out.join(u'\n');
    // (An empty one keeps the blank after its mark.)
    static const QRegularExpression bare(uR"(^(#+|[-*+]|[0-9]+\.|- \[ \]|> \[!toggle\]-)$)"_s);
    if (bare.match(made).hasMatch()) {
        made += u' ';
    }
    return made.isNull() ? u""_s : made;
}

QString TurnInto::slug(const QString &markdown)
{
    static const QRegularExpression between(uR"([^\p{L}\p{N}\p{M}]+)"_s);
    const QStringList lines = Words::textMask(markdown).split(u'\n');
    for (QString one : lines) {
        const QStringList words = one.remove(QChar(0)).toLower().split(between, Qt::SkipEmptyParts);
        if (!words.isEmpty()) {
            return words.first(std::min<qsizetype>(8, words.size())).join(u'-');
        }
    }
    return {};
}
