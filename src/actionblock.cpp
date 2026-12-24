// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "actionblock.h"
#include "colors.h"

#include "databaseblock.h"
#include "notemetadata/frontmatter.h"

#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>

#include <atomic>

using namespace Qt::StringLiterals;

namespace ActionBlock
{
namespace
{
std::atomic<int> s_parses{0};

const QRegularExpression &cardRe()
{
    static const QRegularExpression re(u"^<!--\\s*marknote-action\\s+(\\{.*\\})\\s*-->\\s*$"_s);
    return re;
}

const QRegularExpression &fenceRe()
{
    static const QRegularExpression re(u"^ {0,3}(`{3,}|~{3,})(.*)$"_s);
    return re;
}

QStringList lfLines(const QString &body)
{
    return QString(body).replace(u"\r\n"_s, u"\n"_s).split(u'\n');
}

/// Whether @p f (a fence match) closes the fence @p ch / @p len.
bool closesFence(const QRegularExpressionMatch &f, QChar ch, qsizetype len)
{
    return f.hasMatch() && f.captured(1).at(0) == ch && f.captured(1).size() >= len && f.captured(2).trimmed().isEmpty();
}

bool opensFence(const QRegularExpressionMatch &f)
{
    return f.hasMatch() && !(f.captured(1).at(0) == u'`' && f.captured(2).contains(u'`'));
}
}

// ---------------------------------------------------------------------------
// Row ids

QString newRowId(const QSet<QString> &taken, const std::function<int(int)> &rand)
{
    static const QString alphabet = u"abcdefghijklmnopqrstuvwxyz0123456789"_s;
    const auto next = [&](int n) {
        return rand ? rand(n) : int(QRandomGenerator::global()->bounded(n));
    };
    for (int len = 4; len <= 8; ++len) {
        for (int tries = 0; tries < 40; ++tries) {
            QString id;
            for (int i = 0; i < len; ++i) {
                id += alphabet.at(next(int(alphabet.size())));
            }
            if (!taken.contains(id)) {
                return id;
            }
        }
    }
    return {}; // 8 characters of 36 are never used up
}

bool isRowId(const QString &id)
{
    static const QRegularExpression re(u"^[a-z0-9]{4,8}$"_s);
    return re.match(id).hasMatch();
}

// ---------------------------------------------------------------------------
// The card line

std::optional<Card> parseCardLine(const QString &rawLine)
{
    QString line = rawLine;
    if (line.endsWith(u'\r')) {
        line.chop(1);
    }
    const auto m = cardRe().match(line);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    QJsonParseError err;
    const auto doc = QJsonDocument::fromJson(m.captured(1).toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::nullopt;
    }
    const QJsonObject meta = doc.object();
    const QString id = meta.value(u"id"_s).toString();
    const QJsonValue to = meta.value(u"to"_s);
    if (!meta.value(u"id"_s).isString() || !isRowId(id) || !to.isString() || to.toString().isEmpty()) {
        return std::nullopt;
    }
    Card card;
    card.id = id;
    card.to = to.toString();
    card.meta = meta;
    return card;
}

QString cardLine(const QString &id, const QString &to, const QJsonObject &meta)
{
    QJsonObject all = meta;
    all.insert(u"id"_s, id);
    all.insert(u"to"_s, to);
    return u"<!-- marknote-action "_s + DatabaseBlock::stringify(all) + u" -->"_s;
}

QList<Card> findCards(const QString &body)
{
    QList<Card> cards;
    if (!body.contains(u"marknote-action"_s)) {
        return cards;
    }
    const QStringList lines = lfLines(body);
    QChar fence;
    qsizetype fenceLen = 0;
    for (int i = 0; i < lines.size(); ++i) {
        const auto f = fenceRe().match(lines[i]);
        if (!fence.isNull()) {
            if (closesFence(f, fence, fenceLen)) {
                fence = QChar();
            }
            continue;
        }
        if (opensFence(f)) {
            fence = f.captured(1).at(0);
            fenceLen = f.captured(1).size();
            continue;
        }
        if (!lines[i].contains(u"marknote-action"_s)) {
            continue;
        }
        if (auto card = parseCardLine(lines[i])) {
            card->start = i;
            card->end = i + 1;
            cards << *card;
        }
    }
    return cards;
}

namespace
{
/// Which card line a card is: the one at line @p hint if it is that card, else the first with its id and target.
std::optional<Card> cardAt(const QString &body, const QString &id, const QString &to, int hint)
{
    const QList<Card> cards = findCards(body);
    for (const Card &c : cards) {
        if (c.start == hint && c.id == id && c.to == to) {
            return c;
        }
    }
    for (const Card &c : cards) {
        if (c.id == id && c.to == to) {
            return c;
        }
    }
    return std::nullopt;
}
}

std::optional<QString> replaceCard(const QString &text, const QString &id, const QString &to, const QString &nextId, const QString &nextTo, int hint)
{
    const auto parts = FrontMatter::split(text);
    const auto hit = cardAt(parts.body, id, to, hint);
    if (!hit) {
        return std::nullopt;
    }
    QStringList lines = parts.body.split(u'\n');
    const QString cr = lines[hit->start].endsWith(u'\r') ? u"\r"_s : QString();
    lines[hit->start] = cardLine(nextId, nextTo, hit->meta) + cr;
    return FrontMatter::join(parts.raw, lines.join(u'\n'));
}

std::optional<QString> removeCard(const QString &text, const QString &id, const QString &to, int hint)
{
    const auto parts = FrontMatter::split(text);
    const auto hit = cardAt(parts.body, id, to, hint);
    if (!hit) {
        return std::nullopt;
    }
    QStringList lines = parts.body.split(u'\n');
    const auto blank = [&](int i) {
        return i < 0 || i >= lines.size() || lines[i].trimmed().isEmpty();
    };
    const bool both = hit->start > 0 && blank(hit->start - 1) && hit->start + 1 < lines.size() && blank(hit->start + 1);
    for (int n = both ? 2 : 1; n > 0; --n) {
        lines.removeAt(hit->start);
    }
    return FrontMatter::join(parts.raw, lines.join(u'\n'));
}

// ---------------------------------------------------------------------------
// Rows by id

namespace
{
/// Headings (ATX, outside code) above each block.
QStringList headingsAbove(const QString &body, const QList<TodoBlock::Block> &blocks)
{
    QStringList out;
    if (blocks.isEmpty()) {
        return out;
    }
    static const QRegularExpression headingRe(u"^ {0,3}#{1,6}[ \\t]+(.*?)(?:[ \\t]+#+)?[ \\t]*$"_s);
    const QStringList lines = lfLines(body);
    QChar fence;
    qsizetype fenceLen = 0;
    QString heading;
    int b = 0;
    for (int i = 0; i < lines.size() && b < blocks.size(); ++i) {
        while (b < blocks.size() && blocks[b].start == i) {
            out << heading;
            ++b;
        }
        if (b >= blocks.size()) {
            break;
        }
        const auto f = fenceRe().match(lines[i]);
        if (!fence.isNull()) {
            if (closesFence(f, fence, fenceLen)) {
                fence = QChar();
            }
            continue;
        }
        if (opensFence(f)) {
            fence = f.captured(1).at(0);
            fenceLen = f.captured(1).size();
            continue;
        }
        const auto h = headingRe.match(lines[i]);
        if (h.hasMatch() && !h.captured(1).trimmed().isEmpty()) {
            heading = Colors::withoutColors(h.captured(1).trimmed());
        }
    }
    while (out.size() < blocks.size()) {
        out << heading;
    }
    return out;
}
}

IndexPtr buildIndex(const QString &text)
{
    auto index = QSharedPointer<Index>::create();
    // Cheap pre-test: no marker, no blocks (the common case in a big notebook).
    if (text.isEmpty() || !text.contains(u"marknote-todo"_s)) {
        return index;
    }
    ++s_parses;
    index->body = FrontMatter::split(text).body;
    index->blocks = TodoBlock::findBlocks(index->body);
    index->headings = headingsAbove(index->body, index->blocks);
    for (int b = 0; b < index->blocks.size(); ++b) {
        const TodoBlock::Block &block = index->blocks.at(b);
        for (const QString &list : {u"open"_s, u"done"_s}) {
            const QList<TodoBlock::Item> &items = list == u"open"_s ? block.open : block.done;
            for (int i = 0; i < items.size(); ++i) {
                const TodoBlock::Item &item = items.at(i);
                if (!item.id.isEmpty() && !index->rows.contains(item.id)) {
                    index->rows.insert(item.id, RowLoc{b, list, i, item.line, item});
                }
            }
        }
    }
    return index;
}

int parseCount()
{
    return s_parses.load();
}

std::optional<RowLoc> findRow(const Index &index, const QString &id)
{
    const auto it = index.rows.constFind(id);
    return it == index.rows.cend() ? std::nullopt : std::optional<RowLoc>(*it);
}

namespace
{
std::optional<QString> viaBody(const QString &text, const std::function<std::optional<QString>(const QString &)> &fn)
{
    const auto parts = FrontMatter::split(text);
    const auto out = fn(parts.body);
    return out ? std::optional<QString>(FrontMatter::join(parts.raw, *out)) : std::nullopt;
}
}

std::optional<QString> editRow(const QString &text, const QString &id, const Edit &edit, const QString &today)
{
    const auto index = buildIndex(text);
    const auto loc = findRow(*index, id);
    if (!loc) {
        return std::nullopt;
    }
    TodoBlock::Op op;
    op.line = loc->line;
    switch (edit.type) {
    case Edit::Toggle:
        op.type = TodoBlock::Op::Toggle;
        op.checked = edit.checked;
        break;
    case Edit::Due:
        op.type = TodoBlock::Op::Due;
        op.date = edit.date;
        break;
    case Edit::Text:
        op.type = TodoBlock::Op::Text;
        op.text = edit.text;
        op.plainText = true;
        break;
    }
    return viaBody(text, [&](const QString &body) {
        return TodoBlock::apply(body, op, today);
    });
}

std::optional<Taken> takeRow(const QString &text, const QString &id, const QString &today)
{
    const auto index = buildIndex(text);
    const auto loc = findRow(*index, id);
    if (!loc) {
        return std::nullopt;
    }
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Remove;
    op.line = loc->line;
    const auto out = viaBody(text, [&](const QString &body) {
        return TodoBlock::apply(body, op, today);
    });
    if (!out) {
        return std::nullopt;
    }
    return Taken{*out, loc->item};
}

std::optional<Put> putRow(const QString &text, int block, const TodoBlock::Item &row, const QString &today, const std::function<int(int)> &rand)
{
    const auto index = buildIndex(text);
    if (block < 0 || block >= index->blocks.size()) {
        return std::nullopt;
    }
    QSet<QString> taken;
    for (auto it = index->rows.cbegin(); it != index->rows.cend(); ++it) {
        taken.insert(it.key());
    }
    const QString id = !row.id.isEmpty() && !taken.contains(row.id) ? row.id : newRowId(taken, rand);
    TodoBlock::Op op;
    op.type = TodoBlock::Op::Insert;
    op.line = index->blocks.at(block).start;
    op.item = row;
    op.item.id = id;
    const auto out = viaBody(text, [&](const QString &body) {
        return TodoBlock::apply(body, op, today);
    });
    if (!out) {
        return std::nullopt;
    }
    return Put{*out, id};
}

std::optional<Put> appendRow(const QString &text, int block, const QString &rowText, const QString &due, const QString &id, const QString &today, const std::function<int(int)> &rand)
{
    TodoBlock::Item item;
    item.text = rowText;
    item.due = due;
    item.id = id;
    return putRow(text, block, item, today, rand);
}

NoteId withNoteId(const QString &text)
{
    const auto parts = FrontMatter::split(text);
    const QString have = FrontMatter::value(parts.raw, u"id"_s).toString();
    if (!have.isEmpty()) {
        return {text, have};
    }
    const QString id = FrontMatter::newId();
    return {FrontMatter::join(FrontMatter::setValue(parts.raw, u"id"_s, id), parts.body), id};
}

QString withTodoBlock(const QString &text)
{
    const auto parts = FrontMatter::split(text);
    QString body = parts.body;
    qsizetype n = body.size();
    while (n > 0 && body.at(n - 1).isSpace()) {
        --n;
    }
    body.truncate(n);
    return FrontMatter::join(parts.raw, body + (body.isEmpty() ? QString() : u"\n\n"_s) + u"<!-- marknote-todo -->\n"_s);
}

// ---------------------------------------------------------------------------
// The Inbox

QString newInboxText(const QDateTime &now)
{
    return FrontMatter::join(FrontMatter::setValue(FrontMatter::initialRaw(now), u"inbox"_s, true), u"# "_s + inboxTitle + u"\n\n<!-- marknote-todo -->\n"_s);
}

bool isInboxText(const QString &text)
{
    return FrontMatter::parse(FrontMatter::split(text).raw).inbox;
}

bool isEmptyInbox(const QString &text)
{
    const QString body = FrontMatter::split(text).body;
    const QStringList lines = lfLines(body);
    QSet<int> covered;
    for (const TodoBlock::Block &block : TodoBlock::findBlocks(body)) {
        if (!block.open.isEmpty() || !block.done.isEmpty()) {
            return false;
        }
        for (int i = block.start; i < block.end; ++i) {
            covered.insert(i);
        }
    }
    static const QRegularExpression headingRe(u"^ {0,3}#{1,6}[ \\t]"_s);
    bool title = false;
    for (int i = 0; i < lines.size(); ++i) {
        if (covered.contains(i) || lines[i].trimmed().isEmpty()) {
            continue;
        }
        if (!title && headingRe.match(lines[i]).hasMatch()) {
            title = true;
            continue;
        }
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Destinations

QString placeName(const QString &title, const Index &index, int block)
{
    const QString heading = block < index.headings.size() ? index.headings.at(block) : QString();
    return !heading.isEmpty() && heading != title ? heading : u"to-do list %1"_s.arg(block + 1);
}

QString locationLabel(const QString &title, const Index &index, int block, bool isInbox)
{
    if (isInbox && block == 0) {
        return inboxTitle.toString();
    }
    return title + u" › "_s + placeName(title, index, block);
}

Destinations destinations(const QList<NoteRef> &notes, const QString &inboxId, const std::function<IndexPtr(const NoteRef &)> &indexOf, const QString &inboxFile)
{
    Destinations out;
    Dest inbox;
    inbox.key = (inboxId.isEmpty() ? u"null"_s : inboxId) + u"#0"_s;
    inbox.noteId = inboxId;
    inbox.label = inboxTitle.toString();
    inbox.inbox = true;
    inbox.file = inboxFile;
    out.entries << inbox;

    const auto key = [](const NoteRef &n) {
        return (n.path.isEmpty() ? n.title : n.path).toLower();
    };
    QList<const NoteRef *> sorted;
    for (const NoteRef &n : notes) {
        sorted << &n;
    }
    std::stable_sort(sorted.begin(), sorted.end(), [&](const NoteRef *a, const NoteRef *b) {
        return key(*a) < key(*b);
    });
    for (const NoteRef *note : std::as_const(sorted)) {
        if (!note->loaded) {
            ++out.skipped;
            continue;
        }
        if (!note->text.contains(u"marknote-todo"_s) && !note->index) {
            continue;
        }
        const IndexPtr idx = indexOf ? indexOf(*note) : (note->index ? note->index : buildIndex(note->text));
        for (int b = 0; b < idx->blocks.size(); ++b) {
            const int open = int(idx->blocks.at(b).open.size());
            const bool isInbox = (!inboxId.isEmpty() && note->id == inboxId) || (!inboxFile.isEmpty() && note->file == inboxFile);
            if (isInbox && b == 0) {
                out.entries[0].open = open;
                continue;
            }
            Dest d;
            d.key = (note->id.isEmpty() ? note->file : note->id) + u'#' + QString::number(b);
            d.noteId = note->id;
            d.file = note->file;
            d.block = b;
            d.label = u"%1 › %2 (%3 open)"_s.arg(note->title, placeName(note->title, *idx, b)).arg(open);
            d.open = open;
            out.entries << d;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Merging appends

bool isListAppend(const QString &baseText, int at, const QStringList &inserted)
{
    static const QRegularExpression taskLine(u"^ {0,3}[-*+][ \\t]+\\[[ xX]\\]"_s);
    if (inserted.isEmpty() || !taskLine.match(inserted.first()).hasMatch()) {
        return false;
    }
    for (const TodoBlock::Block &block : TodoBlock::findBlocks(baseText)) {
        const int end = block.open.isEmpty() ? block.start + 1 : block.open.last().line + int(block.open.last().extra.size()) + 1;
        if (at > block.start && at <= end) {
            return true;
        }
    }
    return false;
}
}
