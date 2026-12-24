// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "todoblock.h"

#include <KLocalizedString>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace TodoBlock
{
namespace
{
const QRegularExpression &markerRe()
{
    static const QRegularExpression re(u"^<!--\\s*marknote-todo(?:\\s+(.*?))?\\s*-->\\s*$"_s);
    return re;
}

const QRegularExpression &itemRe()
{
    static const QRegularExpression re(u"^( {0,3})([-*+])[ \\t]+\\[([ xX])\\](?:[ \\t]+(.*?))?[ \\t]*$"_s);
    return re;
}

/// A due or done date at the end of an item's text (not inside it, e.g. in code).
const QRegularExpression &tailRe()
{
    static const QRegularExpression re(u"[ \\t]*(📅|✅)[ \\t]*(\\d{4}-\\d{2}-\\d{2})[ \\t]*$"_s);
    return re;
}

const QRegularExpression &dateRe()
{
    static const QRegularExpression re(u"^\\d{4}-\\d{2}-\\d{2}$"_s);
    return re;
}

/// A row id at the end of an item's first line, after its dates (" ^a3f9").
const QRegularExpression &idTailRe()
{
    static const QRegularExpression re(u"(?:^|[ \\t]+)\\^([a-z0-9]{4,8})$"_s);
    return re;
}

bool matches(const QRegularExpression &re, const QString &text)
{
    return re.match(text).hasMatch();
}

QString trimEnd(const QString &text)
{
    qsizetype n = text.size();
    while (n > 0 && text.at(n - 1).isSpace()) {
        --n;
    }
    return text.left(n);
}

Options parseOptions(const QString &text)
{
    static const QRegularExpression sortRe(u"^sort=(manual|due)$"_s);
    Options options;
    const QStringList words = text.trimmed().split(QRegularExpression(u"\\s+"_s), Qt::SkipEmptyParts);
    for (const QString &word : words) {
        const auto m = sortRe.match(word);
        if (m.hasMatch()) {
            options.sort = m.captured(1);
        } else {
            options.rest << word;
        }
    }
    return options;
}

std::optional<Item> parseItem(const QString &line, int lineNo)
{
    const auto m = itemRe().match(line);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    Item item;
    item.indent = m.captured(1);
    item.bullet = m.captured(2);
    item.checked = m.captured(3) != u" "_s;
    QString text = m.captured(4);
    if (const auto idHit = idTailRe().match(text); idHit.hasMatch()) {
        item.id = idHit.captured(1);
        text.truncate(idHit.capturedStart());
    }
    for (auto hit = tailRe().match(text); hit.hasMatch(); hit = tailRe().match(text)) {
        QString &date = hit.captured(1) == u"📅"_s ? item.due : item.done;
        if (date.isEmpty()) {
            date = hit.captured(2);
        }
        text.truncate(hit.capturedStart());
    }
    item.text = trimEnd(text);
    item.line = lineNo;
    return item;
}

int indentOf(const QString &line)
{
    int n = 0;
    for (const QChar c : line) {
        if (c == u' ') {
            ++n;
        } else if (c == u'\t') {
            n += 4;
        } else {
            break;
        }
    }
    return n;
}

/// Lines that end a paragraph instead of continuing it lazily (CommonMark).
bool interrupts(const QString &line)
{
    static const QRegularExpression re(u"^ {0,3}(#{1,6}(\\s|$)|>|`{3}|~{3}|<|[-*+][ \\t]|\\d+[.)][ \\t]|([-*_])([ \\t]*\\3){2,}[ \\t]*$)"_s);
    return matches(re, line);
}

/// Reads the item list starting at line i; returns the next line. Lines
/// indented deeper than the first item (notes, sub-items), blank lines inside
/// the list and lazy continuation lines belong to the item above.
int readItems(const QStringList &lines, int i, QList<Item> &items)
{
    int base = -1;
    const auto topItem = [&](int n) -> std::optional<Item> {
        auto item = parseItem(lines[n], n);
        if (item && (base < 0 || item->indent.size() <= base)) {
            return item;
        }
        return std::nullopt;
    };
    while (i < lines.size()) {
        const QString &line = lines[i];
        if (auto item = topItem(i)) {
            if (base < 0) {
                base = int(item->indent.size());
            }
            items << *item;
            ++i;
            continue;
        }
        if (items.isEmpty()) {
            break;
        }
        Item &last = items.last();
        if (line.trimmed().isEmpty()) {
            // Blank lines stay in the list only if it goes on after them.
            int j = i;
            while (j < lines.size() && lines[j].trimmed().isEmpty()) {
                ++j;
            }
            if (j < lines.size() && (topItem(j) || indentOf(lines[j]) > base)) {
                for (; i < j; ++i) {
                    last.extra << lines[i];
                }
                continue;
            }
            break;
        }
        if (indentOf(line) > base) {
            last.extra << line;
            ++i;
            continue;
        }
        const bool afterText = last.extra.isEmpty() || !last.extra.last().trimmed().isEmpty();
        if (afterText && !interrupts(line)) {
            last.extra << line; // a lazily wrapped line of the item's paragraph
            ++i;
            continue;
        }
        break;
    }
    return i;
}

/// The body with "\n" line ends, and whether it had "\r\n" ones.
QString toLf(const QString &body, bool *crlf)
{
    *crlf = body.contains(u"\r\n"_s);
    return *crlf ? QString(body).replace(u"\r\n"_s, u"\n"_s) : body;
}

QString fromLf(const QString &body, bool crlf)
{
    return crlf ? QString(body).replace(u'\n', u"\r\n"_s) : body;
}

int skipBlank(const QStringList &lines, int i)
{
    while (i < lines.size() && lines[i].trimmed().isEmpty()) {
        ++i;
    }
    return i;
}

/// The block whose marker is on line @p start.
std::optional<Block> parseBlockAt(const QStringList &lines, int start)
{
    static const QRegularExpression detailsRe(u"^\\s*<details(\\s+open)?\\s*>\\s*$"_s, QRegularExpression::CaseInsensitiveOption);
    // Only our own section ("Done (n)"), not a user's <details> after the list.
    static const QRegularExpression summaryRe(u"^\\s*<summary>\\s*Done \\(\\d+\\)\\s*</summary>\\s*$"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeRe(u"^\\s*</details>\\s*$"_s, QRegularExpression::CaseInsensitiveOption);

    const auto m = markerRe().match(lines[start]);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    Block block;
    block.start = start;
    block.end = start + 1;
    block.options = parseOptions(m.captured(1));
    int i = skipBlank(lines, start + 1);
    if (i < lines.size() && matches(itemRe(), lines[i])) {
        i = readItems(lines, i, block.open);
        block.end = i;
    }
    // The Done section: <details>, <summary>, done items, </details>.
    int j = skipBlank(lines, i);
    const auto details = j < lines.size() ? detailsRe.match(lines[j]) : QRegularExpressionMatch();
    if (details.hasMatch()) {
        const int detailsLine = j;
        j = skipBlank(lines, j + 1);
        if (j < lines.size() && matches(summaryRe, lines[j])) {
            j = skipBlank(lines, j + 1);
            QList<Item> done;
            if (j < lines.size() && matches(itemRe(), lines[j])) {
                j = readItems(lines, j, done);
            }
            j = skipBlank(lines, j);
            if (j < lines.size() && matches(closeRe, lines[j])) {
                block.done = done;
                block.doneStart = detailsLine;
                block.detailsOpen = details.hasCaptured(1);
                block.end = j + 1;
            }
        }
    }
    return block;
}

QList<Item> sortByDue(const QList<Item> &items)
{
    QList<Item> sorted = items;
    const QString undated = u"9999-99-99"_s;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const Item &a, const Item &b) {
        return (a.due.isEmpty() ? undated : a.due) < (b.due.isEmpty() ? undated : b.due);
    });
    return sorted;
}

/// Moves misplaced items, applies the sort and fills in completion dates.
void normalise(Block &block, const QString &today)
{
    QList<Item> open;
    QList<Item> done;
    QList<Item> misplacedOpen;
    for (const Item &it : std::as_const(block.open)) {
        (it.checked ? done : open) << it;
    }
    for (const Item &it : std::as_const(block.done)) {
        if (it.checked) {
            done << it;
        } else {
            misplacedOpen << it;
        }
    }
    open << misplacedOpen;
    for (Item &it : open) {
        it.done.clear();
    }
    for (Item &it : done) {
        if (it.done.isEmpty()) {
            it.done = today;
        }
    }
    if (block.options.sort == u"due"_s) {
        open = sortByDue(open);
    }
    block.open = open;
    block.done = done;
}

QString replaceBlock(const QString &body, Block block, const QString &today)
{
    normalise(block, today);
    QStringList lines = body.split(u'\n');
    QStringList replacement = serialize(block);
    // The block ends in HTML (</details>) or a list: a line right after it would join it.
    if (block.end < lines.size() && !lines[block.end].trimmed().isEmpty()) {
        replacement << QString();
    }
    lines.remove(block.start, block.end - block.start);
    for (int k = 0; k < replacement.size(); ++k) {
        lines.insert(block.start + k, replacement[k]);
    }
    return lines.join(u'\n');
}
}

bool isMarker(const QString &line)
{
    return matches(markerRe(), line);
}

QString localToday()
{
    return QDate::currentDate().toString(u"yyyy-MM-dd"_s);
}

QString addDays(const QString &date, int days)
{
    return QDate::fromString(date, u"yyyy-MM-dd"_s).addDays(days).toString(u"yyyy-MM-dd"_s);
}

QList<Block> findBlocks(const QString &body)
{
    static const QRegularExpression fenceRe(u"^ {0,3}(`{3,}|~{3,})(.*)$"_s);
    const QStringList lines = QString(body).replace(u"\r\n"_s, u"\n"_s).split(u'\n');
    QList<Block> blocks;
    QChar fence; // the open code fence's character and length (CommonMark rules)
    qsizetype fenceLength = 0;
    for (int i = 0; i < lines.size(); ++i) {
        const auto f = fenceRe.match(lines[i]);
        if (!fence.isNull()) {
            if (f.hasMatch() && f.captured(1).at(0) == fence && f.captured(1).size() >= fenceLength && f.captured(2).trimmed().isEmpty()) {
                fence = QChar();
            }
            continue;
        }
        if (f.hasMatch() && !(f.captured(1).at(0) == u'`' && f.captured(2).contains(u'`'))) {
            fence = f.captured(1).at(0);
            fenceLength = f.captured(1).size();
            continue;
        }
        if (auto block = parseBlockAt(lines, i)) {
            blocks << *block;
            i = block->end - 1;
        }
    }
    return blocks;
}

std::optional<Location> locate(const QString &body, int line)
{
    for (const Block &block : findBlocks(body)) {
        if (line < block.start || line >= block.end) {
            continue;
        }
        Location where{block, QString(), -1};
        for (const QString &list : {u"open"_s, u"done"_s}) {
            const QList<Item> &items = list == u"open"_s ? block.open : block.done;
            for (int k = 0; k < items.size(); ++k) {
                if (line >= items[k].line && line <= items[k].line + items[k].extra.size()) {
                    where.list = list;
                    where.index = k;
                    return where;
                }
            }
        }
        return where;
    }
    return std::nullopt;
}

QString itemLine(const Item &item)
{
    QStringList parts{u"%1%2 [%3]"_s.arg(item.indent, item.bullet, item.checked ? u"x"_s : u" "_s)};
    if (!item.text.isEmpty()) {
        parts << item.text;
    }
    if (!item.due.isEmpty()) {
        parts << u"📅 "_s + item.due;
    }
    if (!item.done.isEmpty()) {
        parts << u"✅ "_s + item.done;
    }
    if (!item.id.isEmpty()) {
        parts << u'^' + item.id;
    }
    // An empty item keeps the space after "[ ]", so text typed there stays an item.
    return parts.size() == 1 ? parts.first() + u' ' : parts.join(u' ');
}

namespace
{
/// An item's lines without blank lines at the end (they would pile up when items move).
QStringList extraLines(const Item &item)
{
    qsizetype n = item.extra.size();
    while (n > 0 && item.extra[n - 1].trimmed().isEmpty()) {
        --n;
    }
    return item.extra.mid(0, n);
}

void appendItems(QStringList &out, const QList<Item> &items)
{
    for (int k = 0; k < items.size(); ++k) {
        out << itemLine(items[k]) << (k == items.size() - 1 ? extraLines(items[k]) : items[k].extra);
    }
}
}

QStringList serialize(const Block &block)
{
    QStringList opts;
    if (block.options.sort == u"due"_s) {
        opts << u"sort=due"_s;
    }
    opts << block.options.rest;
    QStringList out{opts.isEmpty() ? markerLine.toString() : u"<!-- marknote-todo %1 -->"_s.arg(opts.join(u' '))};
    appendItems(out, block.open);
    if (!block.done.isEmpty()) {
        out << QString() << (block.detailsOpen ? u"<details open>"_s : u"<details>"_s) << u"<summary>Done (%1)</summary>"_s.arg(block.done.size())
            << QString();
        appendItems(out, block.done);
        out << QString() << u"</details>"_s;
    }
    return out;
}

namespace
{
/// One line: line breaks (with the spaces around them) become one space, the ends are trimmed.
QString oneLine(const QString &text)
{
    static const QRegularExpression re(u"\\s*\n\\s*"_s);
    return QString(text).replace(re, u" "_s).trimmed();
}

/// Gives @p item the indent @p indent, shifting its notes and sub-items along.
void reindent(Item &item, const QString &indent)
{
    if (item.indent == indent) {
        return;
    }
    for (QString &l : item.extra) {
        if (!l.trimmed().isEmpty() && l.startsWith(item.indent)) {
            l = indent + l.mid(item.indent.size());
        }
    }
    item.indent = indent;
}

/// Puts @p item into @p block's open list at @p at (out of range: the end).
void insertInto(Block &block, Item item, int at)
{
    reindent(item, block.open.isEmpty() ? QString() : block.open.first().indent);
    block.open.insert(at < 0 || at > block.open.size() ? block.open.size() : at, item);
}

std::optional<QString> applyLf(const QString &body, const Op &op, const QString &today)
{
    auto where = locate(body, op.line);
    if (!where) {
        return std::nullopt;
    }
    Block &block = where->block;
    QList<Item> *list = where->list.isEmpty() ? nullptr : (where->list == u"open"_s ? &block.open : &block.done);
    const int index = where->index;
    // Item operations act on the item's own line, not on its notes or sub-items
    // (a sub-item's checkbox is then ticked in place by toggleLine).
    if (list && list->at(index).line != op.line && op.type != Op::Sort && op.type != Op::Add) {
        return std::nullopt;
    }

    switch (op.type) {
    case Op::Toggle: {
        if (!list) {
            return std::nullopt;
        }
        Item item = list->at(index);
        const bool checked = op.checked.value_or(!item.checked);
        if (checked == item.checked) {
            return body;
        }
        list->removeAt(index);
        item.checked = checked;
        if (checked) {
            item.done = today;
            block.done.prepend(item);
        } else {
            item.done.clear();
            block.open.append(item);
        }
        return replaceBlock(body, block, today);
    }
    case Op::Due:
        if (!list || (!op.date.isNull() && !matches(dateRe(), op.date))) {
            return std::nullopt;
        }
        (*list)[index].due = op.date;
        return replaceBlock(body, block, today);
    case Op::Sort:
        if (op.sort != u"manual"_s && op.sort != u"due"_s) {
            return std::nullopt;
        }
        block.options.sort = op.sort;
        return replaceBlock(body, block, today);
    case Op::Add: {
        if (!op.date.isEmpty() && !matches(dateRe(), op.date)) {
            return std::nullopt;
        }
        Item item;
        item.text = op.text.simplified(); // one line: pasted text must not break the block
        item.due = op.date;
        if (static const QRegularExpression idRe(u"^[a-z0-9]{4,8}$"_s); matches(idRe, op.rowId)) {
            item.id = op.rowId;
        }
        block.open.append(item);
        return replaceBlock(body, block, today);
    }
    case Op::Insert: {
        // An item taken from another list, at the end of the open list (a ticked one moves to Done).
        if (list) {
            return std::nullopt;
        }
        Item item = op.item;
        item.text = oneLine(item.text);
        item.extra = extraLines(item);
        item.line = -1;
        reindent(item, !block.open.isEmpty() ? block.open.first().indent : (!block.done.isEmpty() ? block.done.first().indent : QString()));
        block.open.append(item);
        return replaceBlock(body, block, today);
    }
    case Op::Text: {
        if (!list) {
            return std::nullopt;
        }
        Item &item = (*list)[index];
        if (op.plainText) {
            item.text = oneLine(op.text);
            return replaceBlock(body, block, today);
        }
        // Parse the new text like a task line, so typed dates become dates.
        QString text = op.text;
        text.replace(u'\n', u' ');
        const auto parsed = parseItem(u"- [ ] "_s + text.trimmed(), -1);
        item.text = parsed ? parsed->text : QString();
        if (parsed && !parsed->due.isEmpty()) {
            item.due = parsed->due;
        }
        return replaceBlock(body, block, today);
    }
    case Op::Remove:
        if (!list) {
            return std::nullopt;
        }
        list->removeAt(index);
        return replaceBlock(body, block, today);
    case Op::Transfer: {
        if (list != &block.open) {
            return std::nullopt;
        }
        auto target = locate(body, op.toLine);
        if (!target) {
            return std::nullopt;
        }
        Block &to = target->block;
        if (to.start == block.start) {
            Op move = op;
            move.type = Op::Move;
            move.to = std::clamp<int>(op.to < 0 ? block.open.size() - 1 : op.to, 0, block.open.size() - 1);
            return applyLf(body, move, today);
        }
        insertInto(to, block.open.takeAt(index), op.to);
        // The later block first, so the earlier one's line numbers stay right.
        const bool sourceFirst = block.start < to.start;
        const QString later = replaceBlock(body, sourceFirst ? to : block, today);
        return replaceBlock(later, sourceFirst ? block : to, today);
    }
    case Op::Move: {
        if (list != &block.open || op.to < 0 || op.to >= block.open.size()) {
            return std::nullopt;
        }
        // Placing an item by hand means the order is now manual.
        block.options.sort = QStringLiteral("manual");
        block.open.move(index, op.to);
        return replaceBlock(body, block, today);
    }
    }
    return std::nullopt;
}

}

std::optional<QString> apply(const QString &body, const Op &op, const QString &today)
{
    bool crlf = false;
    const auto out = applyLf(toLf(body, &crlf), op, today);
    return out ? std::optional<QString>(fromLf(*out, crlf)) : std::nullopt;
}

std::optional<std::pair<QString, QString>> transfer(const QString &source, int line, const QString &target, int to, const QString &today)
{
    bool crlf = false;
    const QString src = toLf(source, &crlf);
    bool crlfTarget = false;
    const QString dst = toLf(target, &crlfTarget);
    auto from = locate(src, line);
    const auto blocks = findBlocks(dst);
    if (!from || from->list != u"open"_s || from->block.open.at(from->index).line != line || blocks.isEmpty()) {
        return std::nullopt;
    }
    Block into = blocks.first();
    insertInto(into, from->block.open.takeAt(from->index), to);
    return std::pair{fromLf(replaceBlock(src, from->block, today), crlf), fromLf(replaceBlock(dst, into, today), crlfTarget)};
}

std::optional<std::pair<QString, int>> split(const QString &body, int line, int position, const QString &today)
{
    bool crlf = false;
    const QString lf = toLf(body, &crlf);
    auto where = locate(lf, line);
    if (!where || where->list != u"open"_s || where->block.open.at(where->index).line != line) {
        return std::nullopt;
    }
    Block &block = where->block;
    Item &item = block.open[where->index];
    const int at = std::clamp(position, 0, static_cast<int>(item.text.size()));
    Item next;
    next.text = item.text.mid(at).trimmed();
    item.text = trimEnd(item.text.left(at));
    // Right after it; a block sorted by due date puts the undated item last.
    const bool byDue = block.options.sort == u"due"_s;
    insertInto(block, next, byDue ? -1 : where->index + 1);
    const int index = byDue ? static_cast<int>(block.open.size()) - 1 : where->index + 1;
    return std::pair{fromLf(replaceBlock(lf, block, today), crlf), index};
}

std::optional<Merge> mergeWithPrevious(const QString &body, int line, const QString &today)
{
    bool crlf = false;
    const QString lf = toLf(body, &crlf);
    auto where = locate(lf, line);
    if (!where || where->list != u"open"_s || where->index == 0 || where->block.open.at(where->index).line != line) {
        return std::nullopt;
    }
    Block &block = where->block;
    const Item item = block.open.takeAt(where->index);
    Item &previous = block.open[where->index - 1];
    const int join = previous.text.size();
    previous.text += item.text;
    if (previous.due.isEmpty()) {
        previous.due = item.due;
    }
    // Its notes and sub-items go with the text.
    for (QString l : item.extra) {
        if (!l.trimmed().isEmpty() && l.startsWith(item.indent)) {
            l = previous.indent + l.mid(item.indent.size());
        }
        previous.extra << l;
    }
    return Merge{fromLf(replaceBlock(lf, block, today), crlf), where->index - 1, join};
}

QString toggleLine(const QString &body, int line, bool checked, const QString &today)
{
    Op op;
    op.type = Op::Toggle;
    op.line = line;
    op.checked = checked;
    if (auto moved = apply(body, op, today)) {
        return *moved;
    }
    QStringList lines = body.split(u'\n');
    if (line < 0 || line >= lines.size()) {
        return body;
    }
    // Also inside block quotes ("> - [ ] …").
    static const QRegularExpression boxRe(u"^((?:\\s*>)*\\s*(?:[-*+]|\\d+[.)])\\s+)\\[[ xX]\\]"_s);
    const auto m = boxRe.match(lines[line]);
    if (m.hasMatch()) {
        lines[line].replace(0, m.capturedLength(), m.captured(1) + (checked ? u"[x]"_s : u"[ ]"_s));
    }
    return lines.join(u'\n');
}

namespace
{
std::optional<QString> makeBlockLf(const QString &body, int line, const QString &today)
{
    if (locate(body, line)) {
        return std::nullopt;
    }
    QStringList lines = body.split(u'\n');
    if (line < 0 || line >= lines.size()) {
        return std::nullopt;
    }
    static const QRegularExpression indentedRe(u"^\\s+\\S"_s);
    const auto isTaskish = [](const QString &l) {
        return matches(itemRe(), l) || matches(indentedRe, l);
    };
    if (!isTaskish(lines[line])) {
        return std::nullopt;
    }
    int start = line;
    while (start > 0 && isTaskish(lines[start - 1])) {
        --start;
    }
    while (start < lines.size() && !matches(itemRe(), lines[start])) {
        ++start;
    }
    if (start > line && !matches(itemRe(), lines[line])) {
        return std::nullopt;
    }
    lines.insert(start, markerLine.toString());
    const QString withMarker = lines.join(u'\n');
    const auto block = parseBlockAt(withMarker.split(u'\n'), start);
    if (!block || block->open.isEmpty()) {
        return std::nullopt;
    }
    return replaceBlock(withMarker, *block, today);
}
}

std::optional<QString> makeBlock(const QString &body, int line, const QString &today)
{
    bool crlf = false;
    const auto out = makeBlockLf(toLf(body, &crlf), line, today);
    return out ? std::optional<QString>(fromLf(*out, crlf)) : std::nullopt;
}

QString dueState(const QString &due, const QString &today)
{
    if (due < today) {
        return u"overdue"_s;
    }
    if (due == today) {
        return u"today"_s;
    }
    return QString();
}

QString dateLabel(const QString &date, const QString &today)
{
    if (date == today) {
        return i18nc("@info due date", "Today");
    }
    if (date == addDays(today, 1)) {
        return i18nc("@info due date", "Tomorrow");
    }
    if (date == addDays(today, -1)) {
        return i18nc("@info due date", "Yesterday");
    }
    const QDate d = QDate::fromString(date, u"yyyy-MM-dd"_s);
    if (!d.isValid()) {
        return date;
    }
    const QLocale locale;
    if (d.year() == QStringView(today).left(4).toInt()) {
        return locale.toString(d, u"MMM d"_s);
    }
    return locale.toString(d, u"MMM d, yyyy"_s);
}
}

TodoHelper::TodoHelper(QObject *parent)
    : QObject(parent)
{
}

namespace
{
QVariantList itemsToVariant(const QList<TodoBlock::Item> &items)
{
    QVariantList list;
    for (const auto &it : items) {
        list << QVariantMap{
            {u"line"_s, it.line},
            {u"text"_s, it.text},
            {u"due"_s, it.due},
            {u"done"_s, it.done},
            {u"checked"_s, it.checked},
            {u"notes"_s, it.extra.join(u'\n')},
        };
    }
    return list;
}

QString orSame(const std::optional<QString> &result, const QString &markdown)
{
    return result ? *result : markdown;
}
}

QVariantMap TodoHelper::parse(const QString &markdown) const
{
    const auto blocks = TodoBlock::findBlocks(markdown);
    if (blocks.isEmpty() || blocks.first().start != 0) {
        return {{u"sort"_s, u"manual"_s}, {u"open"_s, QVariantList()}, {u"done"_s, QVariantList()}};
    }
    const auto &block = blocks.first();
    return {
        {u"sort"_s, block.options.sort},
        {u"open"_s, itemsToVariant(block.open)},
        {u"done"_s, itemsToVariant(block.done)},
    };
}

QString TodoHelper::toggle(const QString &markdown, int line) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Toggle;
    op.line = line;
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QString TodoHelper::setDue(const QString &markdown, int line, const QString &date) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Due;
    op.line = line;
    op.date = date.isEmpty() ? QString() : date;
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QString TodoHelper::setSort(const QString &markdown, const QString &sort) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Sort;
    op.line = 0;
    op.sort = sort;
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QString TodoHelper::addItem(const QString &markdown, const QString &text) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Add;
    op.line = 0;
    op.text = text.trimmed();
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QString TodoHelper::setText(const QString &markdown, int line, const QString &text) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Text;
    op.line = line;
    op.text = text;
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QString TodoHelper::removeItem(const QString &markdown, int line) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Remove;
    op.line = line;
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QString TodoHelper::moveItem(const QString &markdown, int line, int to) const
{
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Move;
    op.line = line;
    op.to = to;
    return orSame(TodoBlock::apply(markdown, op), markdown);
}

QVariantMap TodoHelper::splitItem(const QString &markdown, int line, int position) const
{
    const auto out = TodoBlock::split(markdown, line, position);
    return out ? QVariantMap{{u"markdown"_s, out->first}, {u"index"_s, out->second}} : QVariantMap{{u"markdown"_s, markdown}, {u"index"_s, -1}};
}

QVariantMap TodoHelper::duplicateItem(const QString &markdown, int line) const
{
    // A new item after it with all that it has, but its row id (it is no other note's action).
    const auto at = TodoBlock::locate(markdown, line);
    if (!at || at->list != u"open") {
        return {{u"markdown"_s, markdown}, {u"index"_s, -1}};
    }
    TodoBlock::Block block = at->block;
    TodoBlock::Item copy = block.open.at(at->index);
    copy.id.clear();
    block.open.insert(at->index + 1, copy);
    QStringList lines = markdown.split(u'\n');
    const QStringList fresh = TodoBlock::serialize(block);
    lines = lines.first(block.start) + fresh + lines.mid(block.end);
    return {{u"markdown"_s, lines.join(u'\n')}, {u"index"_s, at->index + 1}};
}

QVariantMap TodoHelper::mergeItem(const QString &markdown, int line) const
{
    const auto out = TodoBlock::mergeWithPrevious(markdown, line);
    return out ? QVariantMap{{u"markdown"_s, out->body}, {u"index"_s, out->index}, {u"position"_s, out->position}}
               : QVariantMap{{u"markdown"_s, markdown}, {u"index"_s, -1}, {u"position"_s, 0}};
}

QStringList TodoHelper::transferItem(const QString &source, int line, const QString &target, int to) const
{
    const auto out = TodoBlock::transfer(source, line, target, to);
    return out ? QStringList{out->first, out->second} : QStringList();
}

QString TodoHelper::today() const
{
    return TodoBlock::localToday();
}

QString TodoHelper::addDays(const QString &date, int days) const
{
    return TodoBlock::addDays(date, days);
}

QString TodoHelper::dueState(const QString &due) const
{
    return due.isEmpty() ? QString() : TodoBlock::dueState(due);
}

QString TodoHelper::dateLabel(const QString &date) const
{
    return date.isEmpty() ? QString() : TodoBlock::dateLabel(date);
}

QDate TodoHelper::toDate(const QString &date) const
{
    return QDate::fromString(date, u"yyyy-MM-dd"_s);
}

QString TodoHelper::fromDate(const QDate &date) const
{
    return date.isValid() ? date.toString(u"yyyy-MM-dd"_s) : QString();
}

QString TodoHelper::newBlock() const
{
    return TodoBlock::markerLine.toString() + u"\n- [ ] "_s; // the space keeps typed text an item
}
