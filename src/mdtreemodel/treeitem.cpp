// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "treeitem.h"
#include "mddatagenerator.h"
#include "todoblock.h"
#include "actionblock.h"
#include "calloutblock.h"
#include "databaseblock.h"
#include "reviewblock.h"
#include "attachments.h"
#include <QFileInfo>
#include <md4qt/html.h>
#include <md4qt/parser.h>
using namespace Qt::StringLiterals;

// Marks the raw items groupTodoBlocks made (a lone marker comment is not one).
// Raw HTML has no text style options of its own, so a high bit is free.
static constexpr int s_todoBlockOpt = 1 << 24;
// Marks the raw items groupAttachments made.
static constexpr int s_attachmentOpt = 1 << 25;
// Marks the raw items groupDatabases made.
static constexpr int s_databaseOpt = 1 << 26;
// Marks the raw item groupReview made.
static constexpr int s_reviewOpt = 1 << 27;
// Marks the raw items groupActions made.
static constexpr int s_actionOpt = 1 << 28;

namespace
{
/// Replaces the top-level items of @p doc that make up each line range
/// [start, end) of @p markdown with one raw item holding the range's text.
void groupRanges(const QSharedPointer<MD::Document> &doc, const QString &markdown, const QList<std::pair<int, int>> &ranges, int opt)
{
    const QStringList lines = markdown.split(u'\n');
    qsizetype i = 0;
    for (const auto &[start, end] : ranges) {
        const auto &items = doc->items();
        while (i < items.size() && (items.at(i)->type() == MD::ItemType::Anchor || items.at(i)->startLine() < start)) {
            ++i;
        }
        if (i >= items.size() || items.at(i)->startLine() != start || items.at(i)->type() != MD::ItemType::RawHtml) {
            continue;
        }
        qsizetype j = i;
        while (j < items.size() && items.at(j)->type() != MD::ItemType::Anchor && items.at(j)->startLine() < end) {
            ++j;
        }
        // Something that starts inside the block runs on past its end (text
        // right after </details>, a lazy continuation line): leave it alone.
        // Lists end after the blank line that follows them.
        bool runsOn = false;
        for (qsizetype k = end; k <= items.at(j - 1)->endLine() && k < lines.size(); ++k) {
            runsOn = runsOn || !lines.at(k).trimmed().isEmpty();
        }
        if (runsOn) {
            continue;
        }

        auto raw = QSharedPointer<MD::RawHtml>::create();
        raw->setText(lines.mid(start, end - start).join(u'\n'));
        raw->setOpts(opt);
        raw->setStartColumn(0);
        raw->setStartLine(start);
        raw->setEndLine(end - 1);
        raw->setEndColumn(qMax<qsizetype>(0, lines.at(end - 1).size() - 1));
        for (qsizetype k = j - 1; k >= i; --k) {
            doc->removeItemAt(k);
        }
        doc->insertItem(i, raw);
        ++i;
    }
}
}

TreeItem::TreeItem(QSharedPointer<MD::Document> doc, TreeItem *parent, QObject *parentObject)
    : QObject(parent ? parent : parentObject)
    , m_doc(doc)
    , m_parent(parent)
{
}

TreeItem::~TreeItem()
{
}

void TreeItem::appendChild(TreeItem *child)
{
    if (!child)
        return;

    m_children.append(child);
    child->m_parent = this;
    child->setParent(this);

    auto block = m_item.dynamicCast<MD::Block>();
    if (block && child->m_item) {
        block->appendItem(child->m_item);
    }
}

void TreeItem::insertChild(int childRow, TreeItem *child)
{
    if (!child)
        return;

    if (childRow < 0) {
        childRow = 0;
    }
    if (childRow > m_children.size()) {
        childRow = m_children.size();
    }

    m_children.insert(childRow, child);
    child->m_parent = this;
    child->setParent(this);

    auto block = m_item.dynamicCast<MD::Block>();
    if (block && child->m_item) {
        block->insertItem(childRow, child->m_item);
    }
}

TreeItem *TreeItem::removeChild(int childRow)
{
    if (childRow < 0 || childRow >= m_children.size())
        return nullptr;

    TreeItem *child = m_children.takeAt(childRow);
    child->m_parent = nullptr;

    auto block = m_item.dynamicCast<MD::Block>();
    if (block && childRow < block->items().size()) {
        block->removeItemAt(childRow);
    }

    return child;
}

QList<TreeItem *> TreeItem::takeChildren(int startIndex, int count)
{
    QList<TreeItem *> result;
    if (startIndex < 0 || startIndex >= m_children.size()) {
        return result;
    }

    if (count == -1 || startIndex + count > m_children.size()) {
        count = m_children.size() - startIndex;
    }

    auto block = m_item.dynamicCast<MD::Block>();

    for (int i = 0; i < count; ++i) {
        TreeItem *child = m_children.takeAt(startIndex);
        child->m_parent = nullptr;
        result.append(child);

        if (block && startIndex < block->items().size()) {
            block->removeItemAt(startIndex);
        }
    }

    return result;
}

void TreeItem::insertChildren(int startIndex, const QList<TreeItem *> &children)
{
    if (startIndex < 0) {
        startIndex = 0;
    }
    if (startIndex > m_children.size()) {
        startIndex = m_children.size();
    }

    auto block = m_item.dynamicCast<MD::Block>();

    int i = 0;
    for (TreeItem *child : children) {
        if (!child)
            continue;

        m_children.insert(startIndex + i, child);
        child->m_parent = this;
        child->setParent(this);

        if (block && child->m_item) {
            block->insertItem(startIndex + i, child->m_item);
        }
        i++;
    }
}

void TreeItem::removeChildren(int startIndex, int count)
{
    takeChildren(startIndex, count);
}

void TreeItem::moveChildren(int sourceRow, int count, TreeItem *destination, int destRow)
{
    if (!destination || count <= 0) {
        return;
    }

    if (this == destination && destRow >= sourceRow && destRow <= sourceRow + count) {
        return;
    }

    QList<TreeItem *> itemsToMove = takeChildren(sourceRow, count);
    if (itemsToMove.isEmpty()) {
        return;
    }

    if (this == destination && destRow > sourceRow) {
        destRow -= itemsToMove.size();
    }

    destination->insertChildren(destRow, itemsToMove);
}

QList<TreeItem *> TreeItem::fromMarkdown(const QString &markdown, QSharedPointer<MD::Document> doc)
{
    if (markdown.isEmpty()) {
        return {createTreeItem(MDOptions::ElementType::Paragraph, doc)};
    }
    return fromParsed(parseMarkdown(markdown, notePath(doc)), doc);
}

QList<TreeItem *> TreeItem::fromMarkdownFor(const TreeItem *place, const QString &markdown)
{
    if (place->isCalloutTitle()) {
        return {buildTree(Callouts::titleItem(markdown), place->doc())};
    }
    const QList<TreeItem *> items = fromMarkdown(withoutIndent(markdown), place->doc());
    // (Blanks alone are no paragraph in Markdown; here they are an empty one, not what was there before.)
    return items.isEmpty() ? QList<TreeItem *>{createTreeItem(MDOptions::ElementType::Paragraph, place->doc())} : items;
}

QString TreeItem::withoutIndent(const QString &text)
{
    static const QRegularExpression indent(u"^[ \\t]+(?=\\S)"_s);
    return QString(text).remove(indent);
}

bool TreeItem::isCallout() const
{
    return m_item && m_item->type() == Callouts::Item::Type;
}

bool TreeItem::isCalloutTitle() const
{
    const auto callout = m_parent ? m_parent->m_item.dynamicCast<Callouts::Item>() : nullptr;
    return callout && callout->titled && m_parent->m_children.value(0) == this;
}

bool TreeItem::folded() const
{
    return m_fold > 0;
}

void TreeItem::setFoldState(int state)
{
    const bool was = folded();
    m_fold = state;
    if (was != folded()) {
        Q_EMIT foldedChanged();
    }
}

QString TreeItem::notePath(const QSharedPointer<MD::Document> &doc)
{
    if (doc && !doc->isEmpty() && doc->items().at(0)->type() == MD::ItemType::Anchor) {
        return doc->items().at(0).staticCast<MD::Anchor>()->label();
    }
    return {};
}

QSharedPointer<MD::Document> TreeItem::parseMarkdown(const QString &markdown, const QString &notePath)
{
    QByteArray utf8 = markdown.toUtf8();
    QTextStream stream{utf8};

    MD::Parser parser;
    QString path;
    QString fileName;
    if (!notePath.isEmpty()) {
        const QFileInfo fileInfo(notePath);
        path = fileInfo.absolutePath();
        fileName = fileInfo.fileName();
    }

    auto parsed = parser.parse(stream, path, fileName);
    groupSpecialBlocks(parsed, markdown);
    return parsed;
}

QList<TreeItem *> TreeItem::fromParsed(const QSharedPointer<MD::Document> &parsed, QSharedPointer<MD::Document> doc)
{
    QList<TreeItem *> items;
    if (!parsed) {
        return items;
    }
    for (const auto &item : parsed->items()) {
        if (item->type() == MD::ItemType::Anchor) {
            continue;
        }

        items.append(buildTree(item, doc));
    }

    return items;
}

void TreeItem::groupTodoBlocks(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (!doc || !markdown.contains(u"marknote-todo"_s)) {
        return;
    }
    QList<std::pair<int, int>> ranges;
    for (const auto &block : TodoBlock::findBlocks(markdown)) {
        ranges.append({block.start, block.end});
    }
    groupRanges(doc, markdown, ranges, s_todoBlockOpt);
}

void TreeItem::groupDatabases(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (!doc || !markdown.contains(u"marknote-db"_s)) {
        return;
    }
    QList<std::pair<int, int>> ranges;
    for (const auto &db : DatabaseBlock::findBlocks(markdown)) {
        ranges.append({db.start, db.end});
    }
    groupRanges(doc, markdown, ranges, s_databaseOpt);
}

void TreeItem::groupActions(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (!doc || !markdown.contains(u"marknote-action"_s)) {
        return;
    }
    QList<std::pair<int, int>> ranges;
    for (const auto &card : ActionBlock::findCards(markdown)) {
        ranges.append({card.start, card.end});
    }
    groupRanges(doc, markdown, ranges, s_actionOpt);
}

void TreeItem::groupAttachments(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (!doc || !markdown.contains(u"📎"_s)) {
        return;
    }
    const QStringList lines = markdown.split(u'\n');
    for (qsizetype i = 0; i < doc->items().size(); ++i) {
        const auto &item = doc->items().at(i);
        if (item->type() != MD::ItemType::Paragraph) {
            continue;
        }
        const qsizetype start = item->startLine();
        const qsizetype end = item->endLine();
        if (start < 0 || end < start || end >= lines.size()) {
            continue;
        }
        const QString text = lines.mid(start, end - start + 1).join(u'\n');
        if (!Attachments::parse(text) && !Attachments::isEmptyBlock(text)) {
            continue;
        }
        auto raw = QSharedPointer<MD::RawHtml>::create();
        raw->setText(text);
        raw->setOpts(s_attachmentOpt);
        raw->setStartColumn(0);
        raw->setStartLine(start);
        raw->setEndLine(end);
        raw->setEndColumn(qMax<qsizetype>(0, lines.at(end).size() - 1));
        doc->removeItemAt(i);
        doc->insertItem(i, raw);
    }
}

void TreeItem::groupReview(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (!doc || !markdown.contains(u"marknote-review"_s)) {
        return;
    }
    const int line = Review::readData(markdown).line;
    if (line >= 0) {
        groupRanges(doc, markdown, {{line, line + 1}}, s_reviewOpt);
    }
}

/// md4qt drops the line breaks right inside the dollars of a formula written
/// over several lines, and would write it with the dollars on its own lines.
static void keepFormulaLines(MD::Block *block, const QStringList &lines)
{
    for (const auto &item : block->items()) {
        if (item->type() == MD::ItemType::Math) {
            auto *math = static_cast<MD::Math *>(item.get());
            if (math->isInline() || math->expr().isEmpty()) {
                continue;
            }
            // Nothing after the first dollars on their line, nothing but the marks of a quote before the last.
            const MD::WithPosition start = math->startDelim();
            const MD::WithPosition end = math->endDelim();
            const bool before = QStringView(lines.value(start.startLine())).mid(start.endColumn() + 1).trimmed().isEmpty();
            const QString last = lines.value(end.startLine()).left(end.startColumn());
            const bool after = std::all_of(last.begin(), last.end(), [](QChar c) {
                return c.isSpace() || c == u'>';
            });
            math->setExpr((before ? u"\n"_s : QString()) + math->expr() + (after ? u"\n"_s : QString()));
        } else if (auto *inner = dynamic_cast<MD::Block *>(item.get())) {
            keepFormulaLines(inner, lines);
        }
    }
}

/// "# A {==word==}{#c1} here": the parser takes the id of a comment or suggestion for the
/// heading's own label, which goes to its end. Such a heading's text is read again without that.
static void keepHeadingMarks(MD::Block *block, const QStringList &lines)
{
    static const QRegularExpression mark(u"(?:\\+\\+|--|==)\\}\\{#"_s);
    static const QRegularExpression before(u"^[\\s>]*(?:(?:[-*+]|\\d{1,9}[.)])[ \\t]+(?:\\[[ xX]\\][ \\t]+)?)*#{1,6}[ \\t]+"_s);
    static const QRegularExpression closing(u"[ \\t]+#+[ \\t]*$"_s);
    for (const auto &item : block->items()) {
        if (item->type() == MD::ItemType::Heading) {
            auto *heading = static_cast<MD::Heading *>(item.get());
            QString line = lines.value(heading->startLine());
            const auto found = mark.match(line);
            // (The label is the first "{#" of the line.)
            if (heading->originalLabel().isEmpty() || !found.hasMatch() || line.indexOf(u"{#"_s) != found.capturedEnd() - 2) {
                continue;
            }
            if (const auto text = Callouts::titleItem(line.remove(before).remove(closing)).dynamicCast<MD::Paragraph>()) {
                heading->setText(text);
                heading->setOriginalLabel({});
                heading->setLabel({});
            }
        } else if (auto *inner = dynamic_cast<MD::Block *>(item.get()); inner && item->type() != MD::ItemType::Paragraph) {
            keepHeadingMarks(inner, lines);
        }
    }
}

void TreeItem::keepAsWritten(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    if (doc && markdown.contains(u"$$"_s)) {
        keepFormulaLines(doc.get(), markdown.split(u'\n'));
    }
    if (doc && markdown.contains(u"}{#"_s)) {
        keepHeadingMarks(doc.get(), markdown.split(u'\n'));
    }
}

void TreeItem::groupSpecialBlocks(const QSharedPointer<MD::Document> &doc, const QString &markdown)
{
    keepAsWritten(doc, markdown);
    groupTodoBlocks(doc, markdown);
    groupDatabases(doc, markdown);
    groupActions(doc, markdown);
    groupAttachments(doc, markdown);
    groupReview(doc, markdown);
    Callouts::group(doc, markdown);
}

QString TreeItem::attachmentMarkdown() const
{
    const auto raw = m_item.dynamicCast<MD::RawHtml>();
    if (!raw || !(raw->opts() & s_attachmentOpt)) {
        return QString();
    }
    return raw->text();
}

QString TreeItem::todoMarkdown() const
{
    const auto raw = m_item.dynamicCast<MD::RawHtml>();
    if (!raw || !(raw->opts() & s_todoBlockOpt)) {
        return QString();
    }
    return raw->text();
}

QString TreeItem::databaseMarkdown() const
{
    const auto raw = m_item.dynamicCast<MD::RawHtml>();
    if (!raw || !(raw->opts() & s_databaseOpt)) {
        return QString();
    }
    return raw->text();
}

QString TreeItem::actionMarkdown() const
{
    const auto raw = m_item.dynamicCast<MD::RawHtml>();
    if (!raw || !(raw->opts() & s_actionOpt)) {
        return QString();
    }
    return raw->text();
}

QString TreeItem::reviewMarkdown() const
{
    const auto raw = m_item.dynamicCast<MD::RawHtml>();
    if (!raw || !(raw->opts() & s_reviewOpt)) {
        return QString();
    }
    return raw->text();
}

QString TreeItem::blockMarkdown() const
{
    const QString todo = todoMarkdown();
    if (!todo.isNull()) {
        return todo;
    }
    const QString database = databaseMarkdown();
    if (!database.isNull()) {
        return database;
    }
    const QString action = actionMarkdown();
    return action.isNull() ? reviewMarkdown() : action;
}

void TreeItem::setTodoMarkdown(const QString &markdown)
{
    if (const auto raw = m_item.dynamicCast<MD::RawHtml>()) {
        raw->setText(markdown);
        Q_EMIT dataChanged();
    }
}

TreeItem *TreeItem::child(int childRow)
{
    if (childRow < 0 || childRow >= m_children.size())
        return nullptr;
    return m_children.at(childRow);
}

int TreeItem::childCount() const
{
    return m_children.count();
}

int TreeItem::columnCount() const
{
    // we don't need more than 1 column
    return 1;
}

QVariantMap TreeItem::data() const
{
    QVariantMap map = outline();
    if (const QString shown = html(); !shown.isNull()) {
        map[u"html"_s] = shown;
    }
    return map;
}

QString TreeItem::html() const
{
    if (!m_unparsedMd.isNull()) {
        // What is shown is what the note says, whoever parses the block later (its text field, usually).
        return unparsedHtml();
    }
    if (!m_item || isCallout() || (m_item->type() != MD::ItemType::Paragraph && m_item->type() != MD::ItemType::Heading)) {
        return {};
    }
    return MDDataGenerator::toHtml(m_item, doc());
}

QVariantMap TreeItem::outline() const
{
    if (!m_item) {
        return QVariantMap();
    }

    QVariantMap map;

    if (const auto callout = m_item.dynamicCast<Callouts::Item>()) {
        return MDDataGenerator::fromCallout(*callout);
    }

    switch (m_item->type()) {
    case MD::ItemType::Heading:
        map = MDDataGenerator::fromHeading(m_item, m_unparsedMd);
        break;
    case MD::ItemType::Paragraph:
        map = MDDataGenerator::fromParagraph(m_item, m_unparsedMd);
        break;
    case MD::ItemType::Blockquote:
        map = MDDataGenerator::fromBlockquote(m_item);
        break;
    case MD::ItemType::ListItem:
        map = MDDataGenerator::fromListItem(m_item);
        break;
    case MD::ItemType::List:
        map = MDDataGenerator::fromList(m_item);
        break;
    case MD::ItemType::Code:
        map = MDDataGenerator::fromCodeBlock(m_item);
        break;
    case MD::ItemType::Table:
        map = MDDataGenerator::fromTable(m_item, doc());
        break;
    case MD::ItemType::Footnote:
        map = MDDataGenerator::fromFootnote(m_item);
        break;
    case MD::ItemType::Document:
        break;
    case MD::ItemType::PageBreak:
        map = MDDataGenerator::fromPageBreak(m_item);
        break;
    case MD::ItemType::Anchor:
        map = MDDataGenerator::fromAnchor(m_item);
        break;
    case MD::ItemType::HorizontalLine:
        map = MDDataGenerator::fromHorizontalLine(m_item);
        break;
    case MD::ItemType::RawHtml: {
        const QString todo = todoMarkdown();
        if (!todo.isNull()) {
            map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Todo);
            map[u"todo"_s] = todo;
        }
        const QString database = databaseMarkdown();
        if (!database.isNull()) {
            map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Database);
            map[u"database"_s] = database;
        }
        const QString action = actionMarkdown();
        if (!action.isNull()) {
            map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Action);
            map[u"action"_s] = action;
        }
        const QString review = reviewMarkdown();
        if (!review.isNull()) {
            map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Review);
            map[u"review"_s] = review;
        }
        const QString attachment = attachmentMarkdown();
        if (!attachment.isNull()) {
            map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Attachment);
            map[u"attachment"_s] = attachment;
        }
        break;
    }
    default:
        break;
    }

    if (!m_unparsedMd.isNull()) {
        map[u"md"_s] = m_unparsedMd;
    }

    if (m_item->type() == MD::ItemType::Table && m_unparsedTableMd) {
        if (map.contains(u"mdData"_s)) {
            QList<QVariantList> mdData = map[u"mdData"_s].value<QList<QVariantList>>();

            for (int r = 0; r < m_unparsedTableMd->size() && r < mdData.size(); ++r) {
                for (int c = 0; c < (*m_unparsedTableMd)[r].size() && c < mdData[r].size(); ++c) {
                    const QString &unparsedText = (*m_unparsedTableMd)[r][c];
                    if (!unparsedText.isNull()) {
                        mdData[r][c] = unparsedText;
                    }
                }
            }

            map[u"mdData"_s] = QVariant::fromValue(mdData);
        }
    }

    return map;
}

MDOptions::ElementType TreeItem::type() const
{
    // Not data(): that renders the block to HTML and Markdown, and stats the note's folder.
    if (!m_item) {
        return MDOptions::ElementType(0);
    }
    if (isCallout()) {
        return MDOptions::ElementType::Blockquote;
    }
    switch (m_item->type()) {
    case MD::ItemType::Heading:
        return MDOptions::ElementType::Heading;
    case MD::ItemType::Paragraph:
        return MDOptions::ElementType::Paragraph;
    case MD::ItemType::Blockquote:
        return MDOptions::ElementType::Blockquote;
    case MD::ItemType::ListItem:
        return MDOptions::ElementType::ListItem;
    case MD::ItemType::List:
        return MDOptions::ElementType::List;
    case MD::ItemType::Code:
        return MDOptions::ElementType::Code;
    case MD::ItemType::Table:
        return MDOptions::ElementType::Table;
    default:
        return data()[u"type"_s].value<MDOptions::ElementType>();
    }
}

TreeItem *TreeItem::parent()
{
    return m_parent;
}

const TreeItem *TreeItem::topmost() const
{
    const TreeItem *item = this;
    while (item->m_parent) {
        item = item->m_parent;
    }
    return item;
}

int TreeItem::row() const
{
    if (m_parent)
        return m_parent->m_children.indexOf(this);

    return 0;
}

QSharedPointer<MD::Item> TreeItem::item() const
{
    return m_item;
}

void TreeItem::setItem(const QSharedPointer<MD::Item> &item)
{
    m_item = item;
}

QList<TreeItem *> TreeItem::children() const
{
    return m_children;
}

bool TreeItem::isDescendantOf(TreeItem *other) const
{
    TreeItem *p = m_parent;
    while (p) {
        if (p == other)
            return true;
        p = p->m_parent;
    }
    return false;
}

TreeItem *TreeItem::buildTree(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> doc)
{
    TreeItem *treeItem = new TreeItem(doc);
    treeItem->m_item = item;

    // items that are not "blocks" don't have any children, so we can return early
    auto block = item.dynamicCast<MD::Block>();

    if (!block) {
        return treeItem;
    }

    for (auto it = block->items().cbegin(); it != block->items().cend(); ++it) {
        TreeItem *child = buildTree(*it, doc);
        treeItem->m_children.append(child);
        child->m_parent = treeItem;
        child->setParent(treeItem);
    }

    if (treeItem->childCount() == 0) {
        treeItem->appendChild(createTreeItem(MDOptions::ElementType::Paragraph, doc));
    }

    return treeItem;
}

QSharedPointer<MD::Item> TreeItem::createMDItem(MDOptions::ElementType type, const QString &text)
{
    switch (type) {
    case MDOptions::ElementType::Document: {
        return QSharedPointer<MD::Document>::create();
    }
    case MDOptions::ElementType::Heading: {
        auto heading = QSharedPointer<MD::Heading>::create();
        int level = 1;
        QString headingText = text;
        int hashCount = 0;
        while (hashCount < headingText.size() && headingText[hashCount] == u'#' && hashCount < 6) {
            hashCount++;
        }
        if (hashCount > 0) {
            level = hashCount;
            headingText = headingText.mid(hashCount).trimmed();
        }
        heading->setLevel(level);
        heading->setText(createMDItem(MDOptions::ElementType::Paragraph, headingText).dynamicCast<MD::Paragraph>());
        return heading;
    }
    case MDOptions::ElementType::Paragraph: {
        auto paragraph = QSharedPointer<MD::Paragraph>::create();
        paragraph->appendItem(createMDItem(MDOptions::ElementType::Text, text));
        return paragraph;
    }
    case MDOptions::ElementType::Text: {
        auto textItem = QSharedPointer<MD::Text>::create();
        textItem->setText(text);
        return textItem;
    }
    case MDOptions::ElementType::Blockquote: {
        auto blockquote = QSharedPointer<MD::Blockquote>::create();
        blockquote->appendItem(createMDItem(MDOptions::ElementType::Paragraph, text));
        return blockquote;
    }
    case MDOptions::ElementType::ListItem: {
        auto listItem = QSharedPointer<MD::ListItem>::create();
        listItem->appendItem(createMDItem(MDOptions::ElementType::Paragraph, text));
        return listItem;
    }
    case MDOptions::ElementType::List: {
        auto list = QSharedPointer<MD::List>::create();
        list->appendItem(createMDItem(MDOptions::ElementType::ListItem, text));
        return list;
    }
    case MDOptions::ElementType::Code: {
        return QSharedPointer<MD::Code>::create(text, true, false);
    }
    case MDOptions::ElementType::Table: {
        return QSharedPointer<MD::Table>::create();
    }
    case MDOptions::ElementType::Footnote: {
        return QSharedPointer<MD::Footnote>::create();
    }
    case MDOptions::ElementType::HorizontalLine: {
        return QSharedPointer<MD::HorizontalLine>::create();
    }
    default: {
        return createMDItem(MDOptions::ElementType::Paragraph, text);
    }
    }
}

TreeItem *TreeItem::createTreeItem(MDOptions::ElementType type, QSharedPointer<MD::Document> doc, const QString &text)
{
    return buildTree(createMDItem(type, text), doc);
}

QString TreeItem::unparsedHtml() const
{
    if (m_unparsedHtml.isNull()) {
        m_unparsedHtml = u""_s;
        for (const auto &item : unparsedItems()) {
            m_unparsedHtml += MDDataGenerator::toHtml(item, doc());
        }
    }
    return m_unparsedHtml;
}

QList<QSharedPointer<MD::Item>> TreeItem::unparsedItems() const
{
    const bool asTitle = isCalloutTitle();
    if (m_unparsedItems.isEmpty() || m_unparsedAsTitle != asTitle) {
        m_unparsedItems.clear();
        m_unparsedAsTitle = asTitle;
        const QList<TreeItem *> parsed = fromMarkdownFor(this, m_unparsedMd);
        for (const TreeItem *item : parsed) {
            m_unparsedItems << item->m_item;
        }
        qDeleteAll(parsed);
    }
    return m_unparsedItems;
}

bool TreeItem::hasUnparsedMarkdown() const
{
    return !m_unparsedMd.isNull();
}

void TreeItem::setUnparsedMarkdown(const QString &text)
{
    m_unparsedHtml.clear();
    m_unparsedItems.clear();
    m_unparsedMd = text;
    Q_EMIT dataChanged();
}

QString TreeItem::unparsedMarkdown() const
{
    return m_unparsedMd;
}

QString TreeItem::swapUnparsedMarkdown(const QString &text)
{
    QString old = m_unparsedMd;
    m_unparsedMd = text;
    m_unparsedHtml.clear();
    m_unparsedItems.clear();
    return old;
}

void TreeItem::clearUnparsedMarkdown()
{
    m_unparsedMd.clear();
    m_unparsedHtml.clear();
    m_unparsedItems.clear();
    Q_EMIT dataChanged();
}

void TreeItem::swapContent(TreeItem *other)
{
    std::swap(m_item, other->m_item);
    std::swap(m_children, other->m_children);
    for (TreeItem *item : {this, other}) {
        for (TreeItem *child : std::as_const(item->m_children)) {
            child->m_parent = item;
            child->setParent(item);
        }
    }
}

void TreeItem::commitUnparsedMarkdown()
{
    if (!m_unparsedMd.isNull()) {
        const auto parsed = fromMarkdownFor(this, m_unparsedMd);
        if (!parsed.isEmpty() && parsed[0]->m_item) {
            m_item = parsed[0]->m_item;

            if (m_parent && m_parent->m_item) {
                auto parentBlock = m_parent->m_item.dynamicCast<MD::Block>();
                int r = row();
                if (parentBlock && r >= 0 && r < parentBlock->items().size()) {
                    parentBlock->removeItemAt(r);
                    parentBlock->insertItem(r, m_item);
                }
            }
        }
        qDeleteAll(parsed);
        m_unparsedMd.clear();
        m_unparsedHtml.clear();
        m_unparsedItems.clear();
    }

    if (m_item && m_item->type() == MD::ItemType::Table && m_unparsedTableMd) {
        for (int r = 0; r < m_unparsedTableMd->size(); ++r) {
            for (int c = 0; c < (*m_unparsedTableMd)[r].size(); ++c) {
                const QString &unparsedCell = (*m_unparsedTableMd)[r][c];
                if (!unparsedCell.isNull()) {
                    setTableCellMarkdown(r, c, unparsedCell);
                }
            }
        }
        clearUnparsedTableMarkdown();
    }

    for (TreeItem *child : m_children) {
        if (child) {
            child->commitUnparsedMarkdown();
        }
    }

    Q_EMIT dataChanged();
}

namespace
{
/// What the text of one block reads as when that is several blocks (pasted paragraphs, say):
/// all of them, written in the place of the one they were typed in.
class SeveralBlocks : public MD::Block
{
public:
    MD::ItemType type() const override
    {
        return static_cast<MD::ItemType>(static_cast<int>(MD::ItemType::UserDefined) + 2);
    }
    MD::Item::SharedPointer clone(MD::Document *doc = nullptr) const override
    {
        auto copy = QSharedPointer<SeveralBlocks>::create();
        copy->applyBlock(*this, doc);
        return copy;
    }
    void write(QTextStream &stream, MD::SerialiseHelper *helper) const override
    {
        for (qsizetype i = 0; i < items().size(); ++i) {
            for (int line = 0; i > 0 && line < 2; ++line) { // (a blank line between them, in a tight list too)
                stream << '\n';
                helper->startLine(stream);
            }
            items().at(i)->write(stream, helper);
        }
    }
};

/// Whether a list item holds a paragraph that needs a blank line before it, or it is read as a part of what is above.
bool needsBlankLine(const QSharedPointer<MD::Item> &listItem)
{
    const auto block = listItem.dynamicCast<MD::Block>();
    for (qsizetype i = 1; block && i < block->items().size(); ++i) {
        const auto above = block->items().at(i - 1)->type();
        if (block->items().at(i)->type() == MD::ItemType::Paragraph
            && (above == MD::ItemType::Paragraph || above == MD::ItemType::List || above == MD::ItemType::Blockquote)) {
            return true;
        }
    }
    return false;
}
}

void TreeItem::withUnparsedApplied(const std::function<void()> &fn)
{
    struct Swap {
        QSharedPointer<MD::Block> parent;
        int row;
        QSharedPointer<MD::Item> original;
    };
    QList<Swap> swaps;
    QList<QSharedPointer<MD::List>> loosened;

    const std::function<void(TreeItem *)> apply = [&](TreeItem *item) {
        if (!item->m_unparsedMd.isNull() && item->m_parent && item->m_parent->m_item) {
            auto parentBlock = item->m_parent->m_item.dynamicCast<MD::Block>();
            const int r = item->row();
            if (parentBlock && r >= 0 && r < parentBlock->items().size()) {
                const auto parsed = item->unparsedItems();
                QSharedPointer<MD::Item> now = parsed.isEmpty() ? nullptr : parsed.first();
                if (parsed.size() > 1) {
                    auto all = QSharedPointer<SeveralBlocks>::create();
                    for (const auto &one : parsed) {
                        all->appendItem(one);
                    }
                    now = all;
                }
                if (now) {
                    swaps.append({parentBlock, r, parentBlock->items().at(r)});
                    parentBlock->removeItemAt(r);
                    parentBlock->insertItem(r, now);
                }
            }
        }
        for (TreeItem *child : item->m_children) {
            if (child) {
                apply(child);
            }
        }
        const auto list = item->itemAs<MD::List>();
        if (list && list->looseness() == MD::ListLooseness::Tight && std::ranges::any_of(list->items(), needsBlankLine)) {
            list->setLooseness(MD::ListLooseness::Loose);
            loosened << list;
        }
    };
    apply(this);

    fn();

    for (const auto &list : std::as_const(loosened)) {
        list->setLooseness(MD::ListLooseness::Tight);
    }
    for (auto it = swaps.crbegin(); it != swaps.crend(); ++it) {
        it->parent->removeItemAt(it->row);
        it->parent->insertItem(it->row, it->original);
    }
}

void TreeItem::setUnparsedMarkdownForTable(const QString &text, int row, int col)
{
    if (m_item->type() != MD::ItemType::Table) {
        return;
    }

    auto table = m_item.dynamicCast<MD::Table>();
    if (!table) {
        return;
    }

    if (!m_unparsedTableMd) {
        int rowCount = table->rows().size();
        int colCount = table->columnsCount();
        m_unparsedTableMd = std::make_unique<QList<QList<QString>>>();
        for (int r = 0; r < rowCount; ++r) {
            QList<QString> rowData;
            for (int c = 0; c < colCount; ++c) {
                rowData.append(QString());
            }
            m_unparsedTableMd->append(rowData);
        }
    }

    if (row >= 0 && row < m_unparsedTableMd->size() && col >= 0 && col < (*m_unparsedTableMd)[row].size()) {
        (*m_unparsedTableMd)[row][col] = text;
    }

    Q_EMIT dataChanged();
}

void TreeItem::clearUnparsedTableMarkdown()
{
    m_unparsedTableMd.reset();
    Q_EMIT dataChanged();
}

void TreeItem::setCode(const QString &text, const QString &lang)
{
    if (m_item->type() != MD::ItemType::Code) {
        return;
    }

    auto codeItem = m_item.dynamicCast<MD::Code>();
    codeItem->setText(text);
    codeItem->setSyntax(lang);

    // A line of the code that would end the block ("```") needs a longer fence around it.
    MD::WithPosition delim = codeItem->startDelim();
    if (codeItem->isFensedCode() && delim.startColumn() >= 0) {
        static const QRegularExpression fenceRe(u"^ {0,3}(`{3,}|~{3,})[ \\t]*$"_s, QRegularExpression::MultilineOption);
        const QChar sign = codeItem->fensedCodeSymbol() == MD::FensedCodeSymbol::Tilde ? u'~' : u'`';
        if (m_codeFence == 0) {
            m_codeFence = delim.endColumn() - delim.startColumn() + 1;
        }
        qsizetype length = m_codeFence;
        for (auto it = fenceRe.globalMatch(text); it.hasNext();) {
            const QString found = it.next().captured(1);
            if (found.startsWith(sign)) {
                length = std::max(length, found.size() + 1);
            }
        }
        delim.setEndColumn(delim.startColumn() + length - 1);
        codeItem->setStartDelim(delim);
    }
    Q_EMIT dataChanged();
}

void TreeItem::setTableCellMarkdown(int row, int col, const QString &markdown)
{
    if (m_item->type() != MD::ItemType::Table) {
        return;
    }

    auto tableItem = m_item.dynamicCast<MD::Table>();

    if (row < 0 || row >= tableItem->rows().size()) {
        return;
    }

    auto tableRow = tableItem->rows()[row];
    if (col < 0 || col >= tableRow->cells().size()) {
        return;
    }

    QString markdownInTable{QString(u"|%1|\n|-|"_s).arg(markdown)};
    const auto output = fromMarkdown(markdownInTable, doc());

    if (output.empty()) {
        return;
    }

    const auto parsedTable = output[0]->item().dynamicCast<MD::Table>();
    if (parsedTable && !parsedTable->rows().empty() && !parsedTable->rows()[0]->cells().empty()) {
        auto parsedCell = parsedTable->rows()[0]->cells()[0].dynamicCast<MD::Block>();
        auto targetCell = tableRow->cells()[col].dynamicCast<MD::Block>();

        for (int i = targetCell->items().size() - 1; i >= 0; --i) {
            targetCell->removeItemAt(i);
        }

        for (const auto &inlineItem : parsedCell->items()) {
            targetCell->appendItem(inlineItem);
        }
    }
    qDeleteAll(output);

    Q_EMIT dataChanged();
}

void TreeItem::insertRowInTable(int rowToInsert, QSharedPointer<MD::TableRow> rowData, const QList<QString> &unparsedMdRow)
{
    if (m_item->type() != MD::ItemType::Table) {
        return;
    }

    auto oldTable = m_item.dynamicCast<MD::Table>();
    if (rowToInsert < 0 || rowToInsert > oldTable->rows().size()) {
        return;
    }

    int colCount = oldTable->columnsCount();
    if (colCount == 0 && oldTable->rows().size() > 0) {
        colCount = oldTable->rows()[0]->cells().size();
    }
    if (colCount == 0) {
        colCount = 1;
    }

    auto newTable = QSharedPointer<MD::Table>::create();
    for (int c = 0; c < oldTable->columnsCount(); ++c) {
        newTable->setColumnAlignment(c, oldTable->columnAlignment(c));
    }

    for (int r = 0; r <= oldTable->rows().size(); ++r) {
        if (r == rowToInsert) {
            auto newRow = QSharedPointer<MD::TableRow>::create();
            if (rowData) {
                for (int c = 0; c < rowData->cells().size(); ++c) {
                    auto oldCell = rowData->cells()[c];
                    auto newCell = QSharedPointer<MD::TableCell>::create();
                    for (const auto &item : oldCell->items()) {
                        newCell->appendItem(item);
                    }
                    newRow->appendCell(newCell);
                }
            } else {
                for (int c = 0; c < colCount; ++c) {
                    auto newCell = QSharedPointer<MD::TableCell>::create();
                    auto newText = QSharedPointer<MD::Text>::create();
                    newText->setText(QString());
                    newCell->appendItem(newText);
                    newRow->appendCell(newCell);
                }
            }
            newTable->appendRow(newRow);
        }

        if (r < oldTable->rows().size()) {
            auto oldRow = oldTable->rows()[r];
            auto newRow = QSharedPointer<MD::TableRow>::create();

            for (int c = 0; c < oldRow->cells().size(); ++c) {
                auto oldCell = oldRow->cells()[c];
                auto newCell = QSharedPointer<MD::TableCell>::create();

                for (const auto &item : oldCell->items()) {
                    newCell->appendItem(item);
                }
                newRow->appendCell(newCell);
            }
            newTable->appendRow(newRow);
        }
    }

    m_item = newTable;

    if (m_unparsedTableMd) {
        if (rowToInsert >= 0 && rowToInsert <= m_unparsedTableMd->size()) {
            QList<QString> mdRow;
            if (!unparsedMdRow.isEmpty()) {
                mdRow = unparsedMdRow;
            } else {
                for (int c = 0; c < colCount; ++c) {
                    mdRow.append(QString());
                }
            }
            m_unparsedTableMd->insert(rowToInsert, mdRow);
        }
    }

    Q_EMIT dataChanged();
}

void TreeItem::insertColInTable(int colToInsert, const QList<QSharedPointer<MD::TableCell>> &colData, const QList<QString> &unparsedMdCol)
{
    if (m_item->type() != MD::ItemType::Table) {
        return;
    }

    auto oldTable = m_item.dynamicCast<MD::Table>();
    int colCount = oldTable->columnsCount();
    if (colCount == 0 && oldTable->rows().size() > 0) {
        colCount = oldTable->rows()[0]->cells().size();
    }

    if (colToInsert < 0 || colToInsert > colCount) {
        return;
    }

    auto newTable = QSharedPointer<MD::Table>::create();
    for (int c = 0, newC = 0; c <= oldTable->columnsCount(); ++c) {
        if (c == colToInsert) {
            newTable->setColumnAlignment(newC++, MD::Table::AlignLeft);
        }
        if (c < oldTable->columnsCount()) {
            newTable->setColumnAlignment(newC++, oldTable->columnAlignment(c));
        }
    }

    for (int r = 0; r < oldTable->rows().size(); ++r) {
        auto oldRow = oldTable->rows()[r];
        auto newRow = QSharedPointer<MD::TableRow>::create();

        for (int c = 0; c <= oldRow->cells().size(); ++c) {
            if (c == colToInsert) {
                auto newCell = QSharedPointer<MD::TableCell>::create();
                if (r < colData.size() && colData[r]) {
                    for (const auto &item : colData[r]->items()) {
                        newCell->appendItem(item);
                    }
                } else {
                    auto newText = QSharedPointer<MD::Text>::create();
                    newText->setText(QString());
                    newCell->appendItem(newText);
                }
                newRow->appendCell(newCell);
            }

            if (c < oldRow->cells().size()) {
                auto oldCell = oldRow->cells()[c];
                auto newCell = QSharedPointer<MD::TableCell>::create();

                for (const auto &item : oldCell->items()) {
                    newCell->appendItem(item);
                }
                newRow->appendCell(newCell);
            }
        }
        newTable->appendRow(newRow);
    }

    m_item = newTable;

    if (m_unparsedTableMd) {
        for (int r = 0; r < m_unparsedTableMd->size(); ++r) {
            if (colToInsert >= 0 && colToInsert <= (*m_unparsedTableMd)[r].size()) {
                QString cellMd = (r < unparsedMdCol.size()) ? unparsedMdCol[r] : QString();
                (*m_unparsedTableMd)[r].insert(colToInsert, cellMd);
            }
        }
    }

    Q_EMIT dataChanged();
}

void TreeItem::removeRowFromTable(int rowToRemove)
{
    if (m_item->type() != MD::ItemType::Table) {
        return;
    }

    auto oldTable = m_item.dynamicCast<MD::Table>();
    if (rowToRemove < 0 || rowToRemove >= oldTable->rows().size()) {
        return;
    }

    auto newTable = QSharedPointer<MD::Table>::create();
    for (int c = 0; c < oldTable->columnsCount(); ++c) {
        newTable->setColumnAlignment(c, oldTable->columnAlignment(c));
    }

    for (int r = 0; r < oldTable->rows().size(); ++r) {
        if (r == rowToRemove) {
            continue;
        }

        auto oldRow = oldTable->rows()[r];
        auto newRow = QSharedPointer<MD::TableRow>::create();

        for (int c = 0; c < oldRow->cells().size(); ++c) {
            auto oldCell = oldRow->cells()[c];
            auto newCell = QSharedPointer<MD::TableCell>::create();

            for (const auto &item : oldCell->items()) {
                newCell->appendItem(item);
            }
            newRow->appendCell(newCell);
        }
        newTable->appendRow(newRow);
    }

    m_item = newTable;

    if (m_unparsedTableMd) {
        if (rowToRemove >= 0 && rowToRemove < m_unparsedTableMd->size()) {
            m_unparsedTableMd->removeAt(rowToRemove);
        }
    }

    Q_EMIT dataChanged();
}

void TreeItem::removeColFromTable(int colToRemove)
{
    if (m_item->type() != MD::ItemType::Table) {
        return;
    }

    auto oldTable = m_item.dynamicCast<MD::Table>();
    int colCount = oldTable->columnsCount();
    if (colCount == 0 && oldTable->rows().size() > 0) {
        colCount = oldTable->rows()[0]->cells().size();
    }

    if (colToRemove < 0 || colToRemove >= colCount) {
        return;
    }

    auto newTable = QSharedPointer<MD::Table>::create();
    for (int c = 0, newC = 0; c < oldTable->columnsCount(); ++c) {
        if (c == colToRemove)
            continue;
        newTable->setColumnAlignment(newC++, oldTable->columnAlignment(c));
    }

    for (int r = 0; r < oldTable->rows().size(); ++r) {
        auto oldRow = oldTable->rows()[r];
        auto newRow = QSharedPointer<MD::TableRow>::create();

        for (int c = 0; c < oldRow->cells().size(); ++c) {
            if (c == colToRemove) {
                continue;
            }

            auto oldCell = oldRow->cells()[c];
            auto newCell = QSharedPointer<MD::TableCell>::create();

            for (const auto &item : oldCell->items()) {
                newCell->appendItem(item);
            }
            newRow->appendCell(newCell);
        }
        newTable->appendRow(newRow);
    }

    m_item = newTable;

    if (m_unparsedTableMd) {
        for (auto &mdRow : *m_unparsedTableMd) {
            if (colToRemove >= 0 && colToRemove < mdRow.size()) {
                mdRow.removeAt(colToRemove);
            }
        }
    }

    Q_EMIT dataChanged();
}

QSharedPointer<MD::Document> TreeItem::doc() const
{
    return m_doc;
}
