// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <algorithm>
#include "mdtreemodel.h"
#include "crypto/vaults.h"
#include "notemetadata/frontmatter.h"
#include "reviewblock.h"
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QStringConverter>
#include <QTextStream>
#include <QTimer>
#include <md4qt/parser.h>
using namespace Qt::StringLiterals;

MDTreeModel::MDTreeModel(QObject *parent)
    : QAbstractItemModel(parent)
    , m_rootItem(std::make_unique<TreeItem>(QSharedPointer<MD::Document>::create()))
{
    m_rootItem->setItem(m_rootItem->doc());
    m_rootItem->appendChild(TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, m_rootItem->doc()));

    connect(this, &MDTreeModel::rowsRemoved, this, [this](const QModelIndex &parent) {
        if (!parent.isValid() && isEmpty()) {
            Q_EMIT modelEmpty();
        }
    });

    connect(this, &MDTreeModel::modelReset, this, [this]() {
        if (m_rootItem && isEmpty()) {
            Q_EMIT modelEmpty();
        }
    });

    // TODO: Delete all blocks and then undo it. You will now see an extra paragraph which shouldn't
    // have been there after undoing.
    connect(
        this,
        &MDTreeModel::modelEmpty,
        this,
        [this]() {
            if (m_rootItem && isEmpty()) {
                const int pos = m_rootItem->childCount();
                insertItem(m_rootItem.get(), pos, TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, m_rootItem->doc()));
                if (!m_focusedBlock) {
                    requestFocus(m_rootItem->child(pos), 0);
                }
            }
        },
        Qt::QueuedConnection);
}

QModelIndex MDTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (!hasIndex(row, column, parent))
        return QModelIndex();

    TreeItem *parentItem = parent.isValid() ? static_cast<TreeItem *>(parent.internalPointer()) : m_rootItem.get();

    if (auto *childItem = parentItem->child(row))
        return createIndex(row, column, childItem);

    return QModelIndex();
}

QModelIndex MDTreeModel::indexFromItem(TreeItem *item) const
{
    if (!item || item == m_rootItem.get()) {
        return QModelIndex();
    }

    return createIndex(item->row(), 0, item);
}

QModelIndex MDTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid())
        return QModelIndex();

    TreeItem *childItem = static_cast<TreeItem *>(child.internalPointer());
    TreeItem *parentItem = childItem->parent();

    if (parentItem == m_rootItem.get() || !parentItem)
        return QModelIndex();

    return createIndex(parentItem->row(), 0, parentItem);
}

int MDTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0) {
        return 0;
    }

    TreeItem *parentItem = parent.isValid() ? static_cast<TreeItem *>(parent.internalPointer()) : m_rootItem.get();

    return parentItem->childCount();
}

int MDTreeModel::columnCount(const QModelIndex &parent) const
{
    return 1;
}

QVariant MDTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return QVariant();

    TreeItem *item = static_cast<TreeItem *>(index.internalPointer());

    if (role == Roles::BlockRole) {
        return QVariant::fromValue(item);
    }

    if (role == Roles::BlockTypeRole) {
        return QVariant::fromValue(item->type());
    }

    return QVariant();
}

QHash<int, QByteArray> MDTreeModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles[Roles::BlockRole] = "block";
    roles[Roles::BlockTypeRole] = "blockType";
    return roles;
}

void MDTreeModel::setDocument(const QSharedPointer<MD::Document> &document)
{
    m_loaded = true;
    m_pendingSuggestions = {};
    beginResetModel();

    if (document) {
        TreeItem *newRoot = TreeItem::buildTree(document, document);
        m_rootItem.reset(newRoot);
    } else {
        m_rootItem = std::make_unique<TreeItem>(QSharedPointer<MD::Document>::create());
        m_rootItem->setItem(m_rootItem->doc());
    }

    setSearchMatchedBlock(nullptr);

    endResetModel();
    clearReviewSelection();
    refreshReview();
}

void MDTreeModel::markDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight)
{
    Q_EMIT dataChanged(topLeft, bottomRight);
}

void MDTreeModel::childRemoveBegin(TreeItem *parent, int row)
{
    QModelIndex parentIndex = indexFromItem(parent);
    beginRemoveRows(parentIndex, row, row);
}

void MDTreeModel::childRemoveBegin(TreeItem *parent, int rowStart, int rowEnd)
{
    QModelIndex parentIndex = indexFromItem(parent);
    beginRemoveRows(parentIndex, rowStart, rowEnd);
}

void MDTreeModel::childRemoveEnd()
{
    endRemoveRows();
}

void MDTreeModel::childAddBegin(TreeItem *parent, int row)
{
    QModelIndex parentIndex = indexFromItem(parent);
    beginInsertRows(parentIndex, row, row);
}

void MDTreeModel::childAddBegin(TreeItem *parent, int rowStart, int rowEnd)
{
    QModelIndex parentIndex = indexFromItem(parent);
    beginInsertRows(parentIndex, rowStart, rowEnd);
}

void MDTreeModel::childAddEnd()
{
    endInsertRows();
}

void MDTreeModel::childMoveBegin(TreeItem *parent, int rowStart, int rowEnd, TreeItem *newParent, int newRowStart)
{
    QModelIndex parentIndex = indexFromItem(parent);
    QModelIndex newParentIndex = indexFromItem(newParent);

    beginMoveRows(parentIndex, rowStart, rowEnd, newParentIndex, newRowStart);
}

void MDTreeModel::childMoveEnd()
{
    endMoveRows();
}

void MDTreeModel::childModified(TreeItem *parent, int rowStart, int rowEnd)
{
    QModelIndex parentIndex = indexFromItem(parent);
    Q_EMIT dataChanged(index(rowStart, 0, parentIndex), index(rowEnd, 0, parentIndex));
}

void MDTreeModel::setItemMD(TreeItem *block, const QString &md)
{
    block->setUnparsedMarkdown(md);
    if (block->parent()) {
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::setItemTableMD(TreeItem *block, int row, int col, const QString &md)
{
    if (!block || block->type() != MDOptions::ElementType::Table) {
        return;
    }
    block->setUnparsedMarkdownForTable(md, row, col);
    if (block->parent()) {
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::setTableCellMD(TreeItem *block, int row, int col, const QString &markdown)
{
    if (!block || block->type() != MDOptions::ElementType::Table) {
        return;
    }
    block->setTableCellMarkdown(row, col, markdown);
    if (block->parent()) {
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::setTodoMD(TreeItem *block, const QString &markdown)
{
    if (!block || block->blockMarkdown().isNull()) {
        return;
    }
    block->setTodoMarkdown(markdown);
    if (block->parent()) {
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::setItemCode(TreeItem *block, const QString &code, const QString &lang)
{
    if (block->type() != MDOptions::ElementType::Code) {
        return;
    }
    block->setCode(code, lang);
    if (block->parent()) {
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::insertRowInTable(TreeItem *block, int row, QSharedPointer<MD::TableRow> rowToInsert, const QList<QString> &unparsedRowData)
{
    if (block) {
        block->insertRowInTable(row, rowToInsert, unparsedRowData);
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::insertColInTable(TreeItem *block, int col, const QList<QSharedPointer<MD::TableCell>> &colToInsert, const QList<QString> &unparsedColData)
{
    if (block) {
        block->insertColInTable(col, colToInsert, unparsedColData);
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::removeRowFromTable(TreeItem *block, int row)
{
    if (block) {
        block->removeRowFromTable(row);
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::removeColFromTable(TreeItem *block, int col)
{
    if (block) {
        block->removeColFromTable(col);
        childModified(block->parent(), block->row(), block->row());
    }
}

void MDTreeModel::insertItem(TreeItem *parent, int row, TreeItem *child)
{
    if (!parent || !child || row < 0 || row > parent->childCount()) {
        return;
    }

    QModelIndex parentIndex = indexFromItem(parent);
    beginInsertRows(parentIndex, row, row);
    parent->insertChild(row, child);
    endInsertRows();
}

void MDTreeModel::insertItems(TreeItem *parent, int row, const QList<TreeItem *> &children)
{
    if (!parent || children.isEmpty() || row < 0 || row > parent->childCount()) {
        return;
    }

    QModelIndex parentIndex = indexFromItem(parent);
    beginInsertRows(parentIndex, row, row + children.size() - 1);
    parent->insertChildren(row, children);
    endInsertRows();
}

TreeItem *MDTreeModel::takeItem(TreeItem *parent, int row)
{
    if (!parent || row < 0 || row >= parent->childCount()) {
        return nullptr;
    }

    QModelIndex parentIndex = indexFromItem(parent);
    beginRemoveRows(parentIndex, row, row);
    TreeItem *child = parent->removeChild(row);
    endRemoveRows();

    return child;
}

QList<TreeItem *> MDTreeModel::takeItems(TreeItem *parent, int row, int count)
{
    if (!parent || row < 0 || count <= 0 || row + count > parent->childCount()) {
        return QList<TreeItem *>();
    }

    QModelIndex parentIndex = indexFromItem(parent);
    beginRemoveRows(parentIndex, row, row + count - 1);
    QList<TreeItem *> children = parent->takeChildren(row, count);
    endRemoveRows();

    return children;
}

void MDTreeModel::removeItem(TreeItem *parent, int row)
{
    delete takeItem(parent, row);
}

void MDTreeModel::removeItems(TreeItem *parent, int row, int count)
{
    qDeleteAll(takeItems(parent, row, count));
}

void MDTreeModel::moveItem(TreeItem *item, TreeItem *newParent, int targetRow)
{
    if (!item || !newParent || targetRow < 0 || targetRow > newParent->childCount()) {
        return;
    }

    TreeItem *currentParent = item->parent();
    if (!currentParent) {
        return;
    }

    int currentRow = item->row();
    if (currentParent == newParent && currentRow == targetRow) {
        return;
    }

    if (newParent == item || newParent->isDescendantOf(item)) {
        return;
    }

    auto takenItem = takeItem(currentParent, currentRow);

    if (currentParent == newParent && currentRow < targetRow) {
        targetRow--;
    }

    insertItem(newParent, targetRow, takenItem);
}

void MDTreeModel::moveItems(TreeItem *sourceParent, int sourceRow, int count, TreeItem *destinationParent, int destinationChild)
{
    if (!sourceParent || !destinationParent || count <= 0 || sourceRow < 0 || sourceRow + count > sourceParent->childCount() || destinationChild < 0
        || destinationChild > destinationParent->childCount()) {
        return;
    }

    if (sourceParent == destinationParent && destinationChild >= sourceRow && destinationChild <= sourceRow + count) {
        return;
    }

    bool descendant = false;
    for (int i = 0; i < count; ++i) {
        TreeItem *item = sourceParent->child(sourceRow + i);
        if (destinationParent == item || destinationParent->isDescendantOf(item)) {
            descendant = true;
            break;
        }
    }
    if (descendant) {
        return;
    }

    auto takenItems = takeItems(sourceParent, sourceRow, count);

    if (sourceParent == destinationParent && destinationChild > sourceRow) {
        destinationChild -= count;
    }

    insertItems(destinationParent, destinationChild, takenItems);
}

void MDTreeModel::updateListNumbers(TreeItem *list, bool reset)
{
    if (!list || list->childCount() == 0) {
        return;
    }

    TreeItem *firstChild = list->child(0);
    auto listItem = firstChild->itemAs<MD::ListItem>();

    if (!listItem || listItem->listType() != MD::ListItem::ListType::Ordered) {
        return;
    }

    int offset = (reset ? 1 : listItem->startNumber());
    bool changed = false;

    for (int i = 0; i < list->childCount(); ++i) {
        TreeItem *child = list->child(i);
        auto item = child->itemAs<MD::ListItem>();
        if (item) {
            if (item->startNumber() != offset) {
                item->setStartNumber(offset);
                changed = true;
            }
            offset++;
        }
    }

    if (changed) {
        childModified(list, 0, list->childCount() - 1);
    }
}

void MDTreeModel::requestFocus(TreeItem *block, int cursorPos)
{
    while (block) {
        const auto data = block->data();
        // A to-do block takes the caret into its items (-1: its "Add item" field).
        if (data.contains(u"md"_s) || data.contains(u"text"_s) || block->type() == MDOptions::ElementType::Todo) {
            break;
        }

        block = block->child(0);
    }

    if (!block) {
        return;
    }

    if (cursorPos == -1 && block->type() != MDOptions::ElementType::Todo) {
        cursorPos = block->data()[u"md"_s].value<QString>().length();
    }

    setFocusedBlock(block, cursorPos);
    Q_EMIT focusRequested(block, cursorPos);
}

void MDTreeModel::setFocusedBlock(TreeItem *block, int cursorPos)
{
    m_focusedBlock = block;
    m_focusedBlockCursorPos = cursorPos;
    m_focusedTableRow = -1;
    m_focusedTableColumn = -1;
}

void MDTreeModel::setFocusedBlockToTable(TreeItem *block, int row, int column, int cursorPos)
{
    if (!block || block->type() != MDOptions::ElementType::Table) {
        return;
    }

    m_focusedBlock = block;
    m_focusedBlockCursorPos = cursorPos;
    m_focusedTableRow = row;
    m_focusedTableColumn = column;
}

void MDTreeModel::requestFocusOnTable(TreeItem *block, int row, int column, int cursorPos)
{
    if (!block || block->type() != MDOptions::ElementType::Table) {
        return;
    }

    if (cursorPos == -1) {
        const auto data = block->data();
        if (data.contains(u"mdData"_s)) {
            QList<QVariantList> mdData = data[u"mdData"_s].value<QList<QVariantList>>();
            if (row >= 0 && row < mdData.size() && column >= 0 && column < mdData[row].size()) {
                cursorPos = mdData[row][column].toString().length();
            }
        }
    }

    setFocusedBlockToTable(block, row, column, cursorPos);
    Q_EMIT focusRequestedOnTable(block, row, column, cursorPos);
}

TreeItem *MDTreeModel::focusedBlock() const
{
    return m_focusedBlock;
}

int MDTreeModel::focusedBlockCursorPos() const
{
    if (m_focusedBlock) {
        return m_focusedBlockCursorPos;
    }

    return 0;
}

int MDTreeModel::focusedTableRow() const
{
    if (m_focusedBlock && m_focusedBlock->type() == MDOptions::ElementType::Table) {
        return m_focusedTableRow;
    }
    return -1;
}

int MDTreeModel::focusedTableColumn() const
{
    if (m_focusedBlock && m_focusedBlock->type() == MDOptions::ElementType::Table) {
        return m_focusedTableColumn;
    }
    return -1;
}

bool MDTreeModel::hasSelection() const
{
    return !m_selectedBlocksList.isEmpty();
}

bool MDTreeModel::isBlockSelected(TreeItem *block) const
{
    return m_selectedBlocksList.contains(block);
}

QVariantList MDTreeModel::selectedIndices() const
{
    QVariantList indices;
    for (TreeItem *block : m_selectedBlocksList) {
        if (block->parent() == m_rootItem.get()) {
            indices.append(block->row());
        }
    }
    return indices;
}

void MDTreeModel::setSelectedIndices(const QVariantList &indices)
{
    QList<TreeItem *> newSelected;
    for (const QVariant &var : indices) {
        int index = var.toInt();
        if (index >= 0 && index < m_rootItem->childCount()) {
            newSelected.append(m_rootItem->child(index));
        }
    }

    if (m_selectedBlocksList != newSelected) {
        bool hadSelection = hasSelection();
        m_selectedBlocksList = newSelected;
        Q_EMIT selectedIndicesChanged();
        Q_EMIT selectedBlocksChanged();
        if (hadSelection != hasSelection()) {
            Q_EMIT hasSelectionChanged();
        }
    }
}

QList<TreeItem *> MDTreeModel::selectedBlocks() const
{
    return m_selectedBlocksList;
}

void MDTreeModel::selectBlock(TreeItem *block)
{
    if (!block || !m_rootItem || block == m_rootItem.get()) {
        clearSelection();
        return;
    }

    bool hadSelection = hasSelection();
    m_selectedBlocksList = {block};
    Q_EMIT selectedIndicesChanged();
    Q_EMIT selectedBlocksChanged();
    if (hadSelection != hasSelection()) {
        Q_EMIT hasSelectionChanged();
    }
}

// A list item's first text block stands for the whole item.
static TreeItem *wholeItem(TreeItem *block)
{
    if (block && block->parent() && block->parent()->type() == MDOptions::ElementType::ListItem && block->row() == 0) {
        return block->parent();
    }
    return block;
}

void MDTreeModel::extendSelection(TreeItem *block)
{
    block = wholeItem(block);
    if (!block || m_selectedBlocksList.isEmpty()) {
        selectBlock(block);
        return;
    }
    TreeItem *anchor = wholeItem(m_selectedBlocksList.first());
    QList<TreeItem *> next;
    if (anchor->parent() == block->parent() && block->parent()) {
        const int a = std::min(anchor->row(), block->row());
        const int b = std::max(anchor->row(), block->row());
        if (anchor->row() > block->row()) {
            next.append(anchor); // keep the anchor first
        }
        for (int i = a; i <= b; ++i) {
            TreeItem *c = block->parent()->child(i);
            if (!next.contains(c)) {
                next.append(c);
            }
        }
    } else {
        next = m_selectedBlocksList;
        if (!next.contains(block)) {
            next.append(block);
        }
    }
    const bool hadSelection = hasSelection();
    m_selectedBlocksList = next;
    Q_EMIT selectedIndicesChanged();
    Q_EMIT selectedBlocksChanged();
    if (hadSelection != hasSelection()) {
        Q_EMIT hasSelectionChanged();
    }
}

void MDTreeModel::toggleSelection(TreeItem *block)
{
    block = wholeItem(block);
    if (!block) {
        return;
    }
    QList<TreeItem *> next = m_selectedBlocksList;
    if (!next.removeOne(block)) {
        next.append(block);
    }
    const bool hadSelection = hasSelection();
    m_selectedBlocksList = next;
    Q_EMIT selectedIndicesChanged();
    Q_EMIT selectedBlocksChanged();
    if (hadSelection != hasSelection()) {
        Q_EMIT hasSelectionChanged();
    }
}

bool MDTreeModel::isInSelection(TreeItem *block) const
{
    for (TreeItem *t = block; t; t = t->parent()) {
        if (m_selectedBlocksList.contains(t)) {
            return true;
        }
    }
    return false;
}

void MDTreeModel::selectAll(bool includeTitle)
{
    QList<TreeItem *> allBlocks;
    TreeItem *title = nullptr;
    if (m_rootItem) {
        int count = m_rootItem->childCount();
        for (int i = 0; i < count; ++i) {
            // Not the hidden review data: the comments and the Google Doc link would be deleted with the text.
            if (TreeItem *b = m_rootItem->child(i); b->type() != MDOptions::ElementType::Review) {
                allBlocks.append(b);
            }
        }
        // The note's title: a level 1 heading first in the note, after md4qt's invisible anchor (row 0).
        for (int i = 0; i < count && i <= 1; ++i) {
            TreeItem *b = m_rootItem->child(i);
            if (b->type() == MDOptions::ElementType::Heading && b->data().value(u"level"_s).toInt() == 1) {
                title = b;
                break;
            }
        }
    }

    // Select all leaves the title out; once that is selected, selecting all again takes the title too.
    if (title && !includeTitle) {
        QList<TreeItem *> body = allBlocks;
        body.removeOne(title);
        if (m_selectedBlocksList != body && m_selectedBlocksList != allBlocks) {
            allBlocks = body;
        }
    }

    if (m_selectedBlocksList != allBlocks) {
        bool hadSelection = hasSelection();
        m_selectedBlocksList = allBlocks;
        Q_EMIT selectedIndicesChanged();
        Q_EMIT selectedBlocksChanged();
        if (hadSelection != hasSelection()) {
            Q_EMIT hasSelectionChanged();
        }
    }
}

int MDTreeModel::topLevelRow(TreeItem *block) const
{
    TreeItem *root = m_rootItem.get();
    while (block && block->parent() && block->parent() != root) {
        block = block->parent();
    }
    return block && block->parent() == root ? block->row() : -1;
}

int MDTreeModel::topLevelCount() const
{
    TreeItem *root = m_rootItem.get();
    if (!root) {
        return 0;
    }
    int n = root->childCount();
    if (n > 0 && root->child(n - 1)->type() == MDOptions::ElementType::Review) {
        --n;
    }
    return n;
}

TreeItem *MDTreeModel::edgeBlockOfRow(int row, bool last) const
{
    TreeItem *root = m_rootItem.get();
    if (!root || row < 0 || row >= root->childCount()) {
        return nullptr;
    }
    TreeItem *item = root->child(row);
    // Down to a block with text (as requestFocus does), its first or last.
    while (item && item->childCount() > 0) {
        const QVariantMap data = item->data();
        if (data.contains(u"md"_s) || data.contains(u"text"_s)) {
            break;
        }
        item = item->child(last ? item->childCount() - 1 : 0);
    }
    return item;
}

void MDTreeModel::clearSelection()
{
    if (!m_selectedBlocksList.isEmpty()) {
        m_selectedBlocksList.clear();
        Q_EMIT selectedIndicesChanged();
        Q_EMIT selectedBlocksChanged();
        Q_EMIT hasSelectionChanged();
    }
}

void MDTreeModel::clearFocus()
{
    setFocusedBlock(nullptr, -1);
}

QString MDTreeModel::toMarkdown() const
{
    if (!m_rootItem) {
        return QString();
    }

    auto doc = m_rootItem->itemAs<MD::Document>();
    if (!doc) {
        doc = QSharedPointer<MD::Document>::create();
        for (TreeItem *child : m_rootItem->children()) {
            if (child && child->item()) {
                doc->appendItem(child->item());
            }
        }
    }

    // Include the block being typed in (its text is parsed only when the
    // cursor leaves it), so autosave and saves before locking keep it.
    QString markdown;
    m_rootItem->withUnparsedApplied([&]() {
        QTextStream stream(&markdown);
        MD::SerialiseHelper helper;
        doc->write(stream, &helper);
    });
    if (!m_pendingSuggestions.isEmpty()) {
        // Suggestions typed in suggesting mode: their authors (entries whose markers are gone are dropped).
        const Review::Split sp = Review::split(markdown);
        return Review::join(sp.body, withPending(sp.data), true);
    }
    return markdown;
}

QJsonObject MDTreeModel::withPending(QJsonObject data) const
{
    QJsonObject suggestions = data.value(u"suggestions"_s).toObject();
    for (auto it = m_pendingSuggestions.begin(); it != m_pendingSuggestions.end(); ++it) {
        if (!suggestions.contains(it.key())) {
            suggestions.insert(it.key(), it.value());
        }
    }
    data.insert(u"suggestions"_s, suggestions);
    return data;
}

void MDTreeModel::addPendingSuggestion(const QString &id, const QString &author, const QString &time)
{
    if (id.isEmpty() || m_pendingSuggestions.contains(id)) {
        return;
    }
    m_pendingSuggestions.insert(id, QJsonObject{{u"author"_s, author}, {u"time"_s, time}});
    refreshReview();
}

bool MDTreeModel::saveToFile(const QUrl &fileUrl)
{
    const QString filePath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    return saveToFile(filePath);
}

bool MDTreeModel::saveToFile(const QString &filePath, QString *error)
{
    if (filePath.isEmpty()) {
        return false;
    }

    QString markdown = toMarkdown();
    // Blocks added after the (hidden) review data line: keep it the last line.
    if (markdown.contains(u"marknote-review"_s)) {
        const Review::Split parts = Review::split(markdown);
        if (!parts.data.isEmpty()) {
            markdown = Review::join(parts.body, parts.data, false);
        }
    }

    // The editor only holds the note body. Re-read the front matter from disk
    // right before writing, so metadata changed meanwhile (tags, icon set from
    // the notes list) survives this save. Notes without front matter get one
    // with a stable id and their creation time.
    QString current;
    if (QFileInfo::exists(filePath) && NoteIO::read(filePath, &current, error) != NoteIO::Status::Ok) {
        return false; // locked (or unreadable): do not overwrite what we cannot see
    }
    const FrontMatter::Split existing = FrontMatter::split(current);
    const bool present = existing.present;
    QString raw = existing.raw;
    if (!present) {
        raw = FrontMatter::initialRaw(QFileInfo::exists(filePath) ? FrontMatter::fileCreationTime(filePath) : QDateTime::currentDateTime());
    } else if (FrontMatter::value(raw, u"id"_s).toString().isEmpty()) {
        raw = FrontMatter::setValue(raw, u"id"_s, FrontMatter::newId());
    }

    return NoteIO::write(filePath, FrontMatter::join(raw, markdown), error);
}

TreeItem *MDTreeModel::rootItem() const
{
    return m_rootItem.get();
}

TreeItem *MDTreeModel::searchMatchedBlock() const
{
    return m_searchMatchedBlock;
}

void MDTreeModel::setSearchMatchedBlock(TreeItem *block)
{
    if (m_searchMatchedBlock != block) {
        m_searchMatchedBlock = block;
        m_searchMatch.clear();
        Q_EMIT searchMatchedBlockChanged();
    }
}

QVariantMap MDTreeModel::searchMatch() const
{
    return m_searchMatch;
}

void MDTreeModel::setSearchMatch(TreeItem *block, const QVariantMap &match)
{
    m_searchMatchedBlock = block;
    m_searchMatch = block ? match : QVariantMap();
    Q_EMIT searchMatchedBlockChanged();
}

bool MDTreeModel::isEmpty() const
{
    if (!m_rootItem) {
        return true;
    }

    const int childCount = m_rootItem->childCount();
    return childCount == 0 || (childCount == 1 && m_rootItem->child(0)->item()->type() == MD::ItemType::Anchor);
}

bool MDTreeModel::setReviewSelection(TreeItem *block, const QString &text, int start, int end)
{
    if (!block || !block->parent() || !m_rootItem || start < 0 || end < start || end > text.size()) {
        clearReviewSelection();
        return false;
    }
    // Put private-use characters around the selection, serialize the note,
    // and find them: that is where the selection lands in the note's markdown.
    const QChar open(0xE000);
    const QChar close(0xE001);
    const QString old = block->swapUnparsedMarkdown(text);
    const QString snapshot = toMarkdown();
    block->swapUnparsedMarkdown(text.left(start) + open + text.mid(start, end - start) + close + text.mid(end));
    QString marked = toMarkdown();
    block->swapUnparsedMarkdown(old);

    const int from = marked.indexOf(open);
    const int to = marked.indexOf(close);
    if (from < 0 || to < from || marked.count(open) != 1 || marked.count(close) != 1) {
        clearReviewSelection();
        return false;
    }
    marked.remove(open);
    marked.remove(close);
    if (marked != snapshot) {
        clearReviewSelection();
        return false;
    }
    m_reviewSelection = {{u"valid"_s, true},
                         {u"from"_s, from},
                         {u"to"_s, to - 1},
                         {u"quote"_s, Review::plain(snapshot.mid(from, to - 1 - from))},
                         {u"snapshot"_s, snapshot}};
    Q_EMIT reviewSelectionChanged();
    return true;
}

void MDTreeModel::clearReviewSelection()
{
    if (m_reviewSelection.isEmpty()) {
        return;
    }
    m_reviewSelection.clear();
    Q_EMIT reviewSelectionChanged();
}

QVariantMap MDTreeModel::reviewSelection() const
{
    return m_reviewSelection;
}

void MDTreeModel::flushReviewSelection()
{
    Q_EMIT reviewSelectionFlushRequested();
}

void MDTreeModel::flushEdits()
{
    Q_EMIT editsFlushRequested();
}

QStringList MDTreeModel::resolvedComments() const
{
    return m_resolvedComments;
}

QString MDTreeModel::reviewData() const
{
    if (!m_rootItem) {
        return QString();
    }
    QString line;
    for (TreeItem *child : m_rootItem->children()) {
        const QString review = child ? child->reviewMarkdown() : QString();
        if (!review.isNull()) {
            line = review;
            break;
        }
    }
    if (m_pendingSuggestions.isEmpty()) {
        return line;
    }
    return Review::join(QString(), withPending(Review::readData(line).data), false).trimmed();
}

void MDTreeModel::refreshReview()
{
    QStringList resolved;
    const QJsonObject comments = Review::readData(reviewData()).data.value(u"comments"_s).toObject();
    for (auto it = comments.begin(); it != comments.end(); ++it) {
        if (it.value().toObject().value(u"status"_s).toString() == u"resolved"_s) {
            resolved << it.key();
        }
    }
    if (resolved != m_resolvedComments) {
        m_resolvedComments = resolved;
    }
    Q_EMIT reviewChanged();
}

int MDTreeModel::rowOfReviewId(const QString &id) const
{
    if (!m_rootItem || id.isEmpty()) {
        return -1;
    }
    const QString tag = u"{#"_s + id + u'}';
    for (int i = 0; i < m_rootItem->childCount(); ++i) {
        TreeItem *child = m_rootItem->child(i);
        if (!child || !child->item() || !child->reviewMarkdown().isNull()) {
            continue;
        }
        auto doc = QSharedPointer<MD::Document>::create();
        doc->appendItem(child->item());
        QString markdown;
        QTextStream stream(&markdown);
        MD::SerialiseHelper helper;
        child->withUnparsedApplied([&]() {
            doc->write(stream, &helper);
        });
        if (markdown.contains(tag)) {
            return i;
        }
    }
    return -1;
}
