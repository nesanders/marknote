// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "calloutblock.h"
#include "mdtreemodel/treeitem.h"

#include <KLocalizedString>
#include <QRegularExpression>
#include <QTextStream>
#include <md4qt/parser.h>

using namespace Qt::StringLiterals;

namespace Callouts
{
bool Marker::isToggle() const
{
    return kind == u"toggle"_s;
}

bool Marker::foldable() const
{
    return isToggle() || !fold.isEmpty();
}

bool Marker::titled() const
{
    return foldable() || !title.isEmpty();
}

bool Marker::startsFolded() const
{
    return fold == u"-"_s;
}

QString kindOf(const QString &word)
{
    static const QHash<QString, QString> kinds = [] {
        QHash<QString, QString> out;
        for (const QString &same : {u"toggle"_s, u"note"_s, u"tip hint success check done"_s, u"important question help faq"_s, u"warning attention"_s, u"caution danger error bug failure fail missing"_s}) {
            const QStringList words = same.split(u' ');
            for (const QString &w : words) {
                out.insert(w, words.first());
            }
        }
        return out;
    }();
    return kinds.value(word.toLower().section(u'|', 0, 0), u"note"_s);
}

QString nameOf(const QString &kind)
{
    if (kind == u"tip"_s) {
        return i18nc("@item a kind of callout", "Tip");
    }
    if (kind == u"important"_s) {
        return i18nc("@item a kind of callout", "Important");
    }
    if (kind == u"warning"_s) {
        return i18nc("@item a kind of callout", "Warning");
    }
    if (kind == u"caution"_s) {
        return i18nc("@item a kind of callout", "Caution");
    }
    if (kind == u"toggle"_s) {
        return i18nc("@item a line that folds what is under it", "Toggle");
    }
    return i18nc("@item a kind of callout", "Note");
}

std::optional<Marker> parseMarker(const QString &text)
{
    static const QRegularExpression re(u"^\\[!([A-Za-z][A-Za-z0-9_|-]*)\\]([+-]?)(?:([ \\t]+)(.*?))?[ \\t]*$"_s);
    const auto m = re.match(text);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    Marker out;
    out.word = m.captured(1);
    out.kind = kindOf(out.word);
    out.fold = m.captured(2);
    out.title = m.captured(4);
    out.titleAt = int(out.word.size() + 3 + out.fold.size() + m.capturedLength(3));
    return out;
}

QList<Found> find(const QString &body)
{
    QList<Found> out;
    if (!body.contains(u"[!"_s)) {
        return out;
    }
    static const QRegularExpression mark(u"^[ \\t]*>[ \\t]?"_s);
    static const QRegularExpression spaces(u"^[ \\t]*"_s);
    static const QRegularExpression fenceRe(u"^(`{3,}|~{3,})(.*)$"_s);
    const QStringList lines = body.split(u'\n');
    QList<std::pair<int, int>> marks; // the depth of each line, and where its text begins
    marks.reserve(lines.size());
    for (const QString &line : lines) {
        int depth = 0;
        int at = 0;
        for (auto m = mark.match(line); m.hasMatch(); m = mark.match(line.mid(at))) {
            at += int(m.capturedLength());
            ++depth;
        }
        marks.append({depth, depth ? at + int(spaces.match(line.mid(at)).capturedLength()) : 0});
    }
    bool inFence = false;
    QChar fenceCh;
    int fenceLen = 0;
    int fenceDepth = 0;
    int before = 0;
    for (int n = 0; n < lines.size(); ++n) {
        const auto [depth, at] = marks.at(n);
        const QString text = depth ? lines.at(n).mid(at) : lines.at(n).mid(spaces.match(lines.at(n)).capturedLength());
        if (inFence && depth < fenceDepth) {
            inFence = false; // (the quote it is in has ended)
        }
        const auto f = fenceRe.match(text);
        if (inFence) {
            if (f.hasMatch() && f.captured(1).at(0) == fenceCh && f.capturedLength(1) >= fenceLen && f.captured(2).trimmed().isEmpty()) {
                inFence = false;
            }
        } else if (f.hasMatch() && !(f.captured(1).at(0) == u'`' && f.captured(2).contains(u'`'))) {
            inFence = true;
            fenceCh = f.captured(1).at(0);
            fenceLen = int(f.capturedLength(1));
            fenceDepth = depth;
        } else if (depth > before) {
            if (const auto marker = parseMarker(text)) {
                Found found{*marker};
                found.line = n;
                found.end = n + 1;
                while (found.end < lines.size() && marks.at(found.end).first >= depth) {
                    ++found.end;
                }
                found.depth = depth;
                found.at = at;
                out << found;
            }
        }
        before = depth;
    }
    return out;
}

QString hash(const QString &text)
{
    quint32 h = 0x811c9dc5;
    for (const QChar c : text) {
        h ^= c.unicode();
        h *= 0x01000193;
    }
    return QString::number(h, 16).rightJustified(8, u'0');
}

QString Keys::next(const QString &kind, const QString &title)
{
    // The letters of the title, without its Markdown's signs.
    static const QRegularExpression signs(u"[^\\p{L}\\p{N}]+"_s, QRegularExpression::UseUnicodePropertiesOption);
    QString plain = title;
    plain.replace(signs, u" "_s);
    const QString name = kind + u':' + plain.trimmed().toLower();
    return hash(name + u':' + QString::number(++m_seen[name]));
}

// ---- In the document -------------------------------------------------------

Item::Item(const QString &word, const QString &fold, bool titled)
    : word(word)
    , kind(kindOf(word))
    , fold(fold)
    , titled(titled)
{
}

bool Item::foldable() const
{
    return kind == u"toggle"_s || !fold.isEmpty();
}

MD::ItemType Item::type() const
{
    return Type;
}

MD::Item::SharedPointer Item::clone(MD::Document *doc) const
{
    auto copy = QSharedPointer<Item>::create(word, fold, titled);
    copy->applyBlock(*this, doc);
    return copy;
}

void Item::writeStartOfLine(QTextStream &stream) const
{
    stream << "> ";
}

void Item::write(QTextStream &stream, MD::SerialiseHelper *helper) const
{
    helper->push(this);
    stream << "> [!" << word << ']' << fold;

    const Items &all = items();
    qsizetype i = 0;
    if (titled && !all.isEmpty()) {
        QString title;
        {
            QTextStream s(&title);
            all.at(0)->write(s, helper);
        }
        // (What titleItem() put in for the parser: not needed here.)
        static const QRegularExpression escaped(u"^(\\d{0,9})\\\\(?=[-*+>.)])"_s);
        title = title.trimmed().replace(escaped, u"\\1"_s);
        if (!title.isEmpty()) {
            stream << ' ' << title;
        }
        ++i;
    }
    const auto blankLine = [&]() {
        QString marks;
        {
            QTextStream s(&marks);
            helper->startLine(s);
        }
        while (marks.endsWith(u' ')) {
            marks.chop(1);
        }
        stream << marks << '\n';
    };
    if (i + 1 == all.size() && all.at(i)->type() == MD::ItemType::Paragraph) {
        // Nothing but an empty line to type in: nothing.
        QString text;
        {
            QTextStream s(&text);
            all.at(i)->write(s, helper);
        }
        if (text.trimmed().isEmpty()) {
            ++i;
        }
    }
    bool first = true;
    for (; i < all.size(); ++i) {
        const auto &item = all.at(i);
        if (item->type() == MD::ItemType::Anchor) {
            continue;
        }
        stream << '\n';
        // A line of "---" right under the marker line would make a heading of it.
        if ((!first && helper->writeEmptyLines()) || (first && item->type() == MD::ItemType::HorizontalLine)) {
            blankLine();
        }
        helper->startLine(stream);
        item->write(stream, helper);
        first = false;
    }
    helper->pop();
}

namespace
{
QSharedPointer<MD::Document> parse(const QString &markdown)
{
    QByteArray utf8 = markdown.toUtf8();
    QTextStream stream{utf8};
    MD::Parser parser;
    return parser.parse(stream, QString(), QString());
}

QList<QSharedPointer<MD::Item>> itemsOf(const QString &markdown)
{
    QList<QSharedPointer<MD::Item>> out;
    if (markdown.trimmed().isEmpty()) {
        return out;
    }
    const auto doc = parse(markdown);
    TreeItem::keepAsWritten(doc, markdown);
    for (const auto &item : doc->items()) {
        if (item->type() != MD::ItemType::Anchor) {
            out << item;
        }
    }
    return out;
}

/// The callout a quote is (@p depth quotes deep), or null.
QSharedPointer<Item> fromQuote(const MD::Block *quote, const QStringList &lines, int depth)
{
    if (quote->isEmpty() || quote->items().at(0)->type() != MD::ItemType::Paragraph) {
        return {};
    }
    const auto &paragraph = quote->items().at(0);
    const qsizetype start = paragraph->startLine();
    const qsizetype end = paragraph->endLine();
    if (start < 0 || end < start || end >= lines.size()) {
        return {};
    }
    const auto marker = parseMarker(lines.at(start).mid(paragraph->startColumn()));
    // (A link with that text, or a marker that is another line of a longer text.)
    if (!marker || start != quote->startLine()) {
        return {};
    }
    auto out = QSharedPointer<Item>::create(marker->word, marker->fold, marker->titled());
    out->setStartColumn(quote->startColumn());
    out->setStartLine(quote->startLine());
    out->setEndColumn(quote->endColumn());
    out->setEndLine(quote->endLine());
    if (marker->titled()) {
        out->appendItem(titleItem(marker->title));
    }
    // What follows in the same paragraph may be anything ("2. an item").
    static const QRegularExpression mark(u"^[ \\t]*>[ \\t]?"_s);
    QStringList rest;
    for (qsizetype n = start + 1; n <= end; ++n) {
        QString line = lines.at(n);
        for (int i = 0; i < depth; ++i) {
            const auto m = mark.match(line);
            if (!m.hasMatch()) {
                break;
            }
            line = line.mid(m.capturedLength());
        }
        rest << (line.startsWith(u"    "_s) ? line.trimmed() : line);
    }
    for (const auto &item : itemsOf(rest.join(u'\n'))) {
        out->appendItem(item);
    }
    for (qsizetype i = 1; i < quote->items().size(); ++i) {
        out->appendItem(quote->items().at(i));
    }
    return out;
}

void groupIn(MD::Block *block, const QStringList &lines, int depth)
{
    for (qsizetype i = 0; i < block->items().size(); ++i) {
        const auto item = block->items().at(i);
        if (item->type() == MD::ItemType::Paragraph) {
            continue;
        }
        auto *inner = dynamic_cast<MD::Block *>(item.get());
        if (!inner) {
            continue;
        }
        const bool quote = item->type() == MD::ItemType::Blockquote;
        // Inside first: its lines are the note's; the callout takes its items over.
        groupIn(inner, lines, depth + (quote ? 1 : 0));
        if (quote) {
            if (const auto callout = fromQuote(inner, lines, depth + 1)) {
                block->removeItemAt(i);
                block->insertItem(i, callout);
            }
        }
    }
}
}

QSharedPointer<MD::Item> titleItem(const QString &title)
{
    const auto one = [](const QString &text) -> QSharedPointer<MD::Item> {
        const auto doc = parse(text);
        TreeItem::keepAsWritten(doc, text);
        QSharedPointer<MD::Item> only;
        for (const auto &item : doc->items()) {
            if (item->type() == MD::ItemType::Anchor) {
                continue;
            }
            if (only || (item->type() != MD::ItemType::Paragraph && item->type() != MD::ItemType::Heading)) {
                return {};
            }
            only = item;
        }
        return only;
    };
    const QString text = title.trimmed();
    if (!text.isEmpty()) {
        if (const auto item = one(text)) {
            return item;
        }
        // It looks like a list, a quote …: its first sign does not count.
        static const QRegularExpression number(u"^(\\d{1,9})([.)])"_s);
        QString plain = text;
        if (const auto m = number.match(plain); m.hasMatch()) {
            plain.insert(m.capturedLength(1), u'\\');
        } else {
            plain.prepend(u'\\');
        }
        if (const auto item = one(plain)) {
            return item;
        }
    }
    return TreeItem::createMDItem(MDOptions::ElementType::Paragraph, text);
}

void group(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (doc && markdown.contains(u"[!"_s)) {
        groupIn(doc.get(), markdown.split(u'\n'), 0);
    }
}
}
