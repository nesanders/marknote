// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <algorithm>
#include "mdtreemodel.h"
#include "calloutblock.h"
#include "crypto/vaults.h"
#include "notemetadata/frontmatter.h"
#include "reviewblock.h"
#include <KConfigGroup>
#include <KSharedConfig>
#include <QCryptographicHash>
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

namespace
{
/// What is folded on this device, a line per note: when it was last changed, then "key=1" (folded) or "key=0" for
/// each that is not as the file says.
KConfigGroup foldsGroup()
{
    return KSharedConfig::openStateConfig()->group(u"Folds"_s);
}

/// What the note of @p doc is remembered by, or empty: a note without a file, or an encrypted one (what is folded says something about its titles).
QString foldsEntry(const QSharedPointer<MD::Document> &doc)
{
    const QString path = TreeItem::notePath(doc);
    if (path.isEmpty() || !Vaults::notebookOf(path).isEmpty()) {
        return {};
    }
    return QString::fromLatin1(QCryptographicHash::hash(QFileInfo(path).canonicalFilePath().toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QHash<QString, bool> rememberedFolds(const QSharedPointer<MD::Document> &doc)
{
    QHash<QString, bool> out;
    const QString entry = foldsEntry(doc);
    if (entry.isEmpty()) {
        return out;
    }
    const QStringList list = foldsGroup().readEntry(entry, QStringList());
    for (const QString &one : list.mid(1)) {
        out.insert(one.section(u'=', 0, 0), one.endsWith(u"=1"_s));
    }
    return out;
}

/// The callouts among @p items and in them, in the note's order.
void collectCallouts(const QList<TreeItem *> &items, QList<TreeItem *> &out)
{
    for (TreeItem *item : items) {
        if (item->isCallout()) {
            out << item;
        }
        if (item->childCount() > 0) {
            collectCallouts(item->children(), out);
        }
    }
}

bool startsFolded(TreeItem *callout)
{
    return callout->itemAs<Callouts::Item>()->fold == u"-"_s;
}
}

QList<std::pair<TreeItem *, QString>> MDTreeModel::foldables() const
{
    QList<std::pair<TreeItem *, QString>> out;
    QList<TreeItem *> callouts;
    collectCallouts({m_rootItem.get()}, callouts);
    Callouts::Keys keys;
    for (TreeItem *callout : std::as_const(callouts)) {
        const auto item = callout->itemAs<Callouts::Item>();
        if (!item->foldable()) {
            continue;
        }
        QString title;
        if (TreeItem *first = callout->child(0)) {
            title = first->unparsedMarkdown();
            if (title.isNull() && first->item()) {
                QTextStream stream(&title);
                MD::SerialiseHelper helper;
                first->item()->write(stream, &helper);
            }
        }
        out.append({callout, keys.next(item->kind, title)});
    }
    return out;
}

void MDTreeModel::settleFolds(const QList<TreeItem *> &items)
{
    QList<TreeItem *> callouts;
    collectCallouts(items, callouts);
    const bool unknown = std::any_of(callouts.cbegin(), callouts.cend(), [](TreeItem *c) {
        return c->foldState() < 0;
    });
    if (!unknown) {
        return;
    }
    if (!m_foldsFromElsewhere) {
        for (TreeItem *callout : std::as_const(callouts)) {
            if (callout->foldState() < 0) {
                callout->setFoldState(0);
            }
        }
        return;
    }
    for (const auto &[callout, key] : foldables()) {
        if (callout->foldState() < 0) {
            callout->setFoldState(m_folds.value(key, startsFolded(callout)) ? 1 : 0);
        }
    }
}

void MDTreeModel::rememberFolds()
{
    m_folds.clear();
    QStringList list{QString::number(QDateTime::currentSecsSinceEpoch())};
    for (const auto &[callout, key] : foldables()) {
        m_folds.insert(key, callout->folded());
        if (callout->folded() != startsFolded(callout)) {
            list << key + (callout->folded() ? u"=1"_s : u"=0"_s);
        }
    }
    const QString entry = foldsEntry(m_rootItem->doc());
    if (entry.isEmpty()) {
        return;
    }
    KConfigGroup group = foldsGroup();
    if (group.readEntry(entry, QStringList()).mid(1) == list.mid(1)) {
        return;
    }
    if (list.size() > 1) {
        group.writeEntry(entry, list);
    } else {
        group.deleteEntry(entry);
    }
    // Of the notes used last.
    constexpr int most = 300;
    QStringList notes = group.keyList();
    if (notes.size() > most) {
        std::sort(notes.begin(), notes.end(), [&group](const QString &a, const QString &b) {
            return group.readEntry(a, QStringList()).value(0).toLongLong() < group.readEntry(b, QStringList()).value(0).toLongLong();
        });
        for (const QString &old : notes.first(notes.size() - most)) {
            group.deleteEntry(old);
        }
    }
    group.sync();
}

void MDTreeModel::setFolded(TreeItem *callout, bool folded)
{
    const auto item = callout ? callout->itemAs<Callouts::Item>() : nullptr;
    if (!item || !item->foldable() || callout->folded() == folded) {
        return;
    }
    // The caret stays in sight: in the title.
    const bool inside = folded && m_focusedBlock && m_focusedBlock != callout->child(0) && m_focusedBlock->isDescendantOf(callout);
    callout->setFoldState(folded ? 1 : 0);
    if (inside) {
        requestFocus(callout->child(0));
    }
    rememberFolds();
}

void MDTreeModel::reveal(TreeItem *block)
{
    for (TreeItem *at = block; at && at->parent(); at = at->parent()) {
        if (at->parent()->folded() && at->row() > 0) {
            setFolded(at->parent(), false);
        }
    }
}

void MDTreeModel::revealReviewId(const QString &id)
{
    const int row = rowOfReviewId(id);
    TreeItem *item = row < 0 ? nullptr : m_rootItem->child(row);
    const QString tag = u"{#"_s + id + u'}';
    while (item) {
        TreeItem *next = nullptr;
        for (TreeItem *child : item->children()) {
            QString markdown;
            QTextStream stream(&markdown);
            MD::SerialiseHelper helper;
            const int at = child->row();
            item->withUnparsedApplied([&]() {
                item->itemAs<MD::Block>()->items().at(at)->write(stream, &helper);
            });
            if (markdown.contains(tag)) {
                next = child;
                break;
            }
        }
        if (!next) {
            break;
        }
        reveal(next);
        item = next;
    }
}

void MDTreeModel::replaceContainer(TreeItem *block, const QSharedPointer<MD::Item> &item)
{
    const auto from = block->itemAs<MD::Block>();
    const auto to = item.dynamicCast<MD::Block>();
    if (!from || !to) {
        return;
    }
    to->setItems(from->items());
    block->setItem(item);
    if (TreeItem *parent = block->parent()) {
        const int row = block->row();
        const auto holder = parent->itemAs<MD::Block>();
        if (holder && row < holder->items().size()) {
            holder->removeItemAt(row);
            holder->insertItem(row, item);
        }
        childModified(parent, row, row);
    }
    Q_EMIT block->dataChanged();
}

void MDTreeModel::setDocument(const QSharedPointer<MD::Document> &document)
{
    m_loaded = true;
    m_pendingSuggestions = {};
    beginResetModel();

    // The blocks shown until now go after the views have let go of them.
    clearFocus();
    clearSelection();
    if (m_rootItem) {
        TreeItem *old = m_rootItem.release();
        old->setParent(this); // (or with the model, if that is sooner)
        QTimer::singleShot(2000, old, &QObject::deleteLater);
    }
    if (document) {
        TreeItem *newRoot = TreeItem::buildTree(document, document);
        m_rootItem.reset(newRoot);
    } else {
        m_rootItem = std::make_unique<TreeItem>(QSharedPointer<MD::Document>::create());
        m_rootItem->setItem(m_rootItem->doc());
    }

    setSearchMatchedBlock(nullptr);
    m_folds = rememberedFolds(m_rootItem->doc());
    m_foldsFromElsewhere = true;
    settleFolds({m_rootItem.get()});
    m_foldsFromElsewhere = false;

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
    settleFolds({child});
    endInsertRows();
}

void MDTreeModel::own(const QList<TreeItem *> &blocks)
{
    for (TreeItem *block : blocks) {
        if (!block->QObject::parent()) {
            block->setParent(m_rootItem.get());
        }
    }
}

void MDTreeModel::insertItems(TreeItem *parent, int row, const QList<TreeItem *> &children)
{
    if (!parent || children.isEmpty() || row < 0 || row > parent->childCount()) {
        return;
    }

    QModelIndex parentIndex = indexFromItem(parent);
    beginInsertRows(parentIndex, row, row + children.size() - 1);
    parent->insertChildren(row, children);
    settleFolds(children);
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

int MDTreeModel::firstNumber(TreeItem *list)
{
    if (!list || list->type() != MDOptions::ElementType::List || list->childCount() == 0) {
        return -1;
    }
    const auto item = list->child(0)->itemAs<MD::ListItem>();
    return item && item->listType() == MD::ListItem::ListType::Ordered ? item->startNumber() : -1;
}

void MDTreeModel::numberList(TreeItem *list, int first)
{
    if (first < 0 || firstNumber(list) < 0) {
        return;
    }
    bool changed = false;
    for (int i = 0; i < list->childCount(); ++i) {
        const auto item = list->child(i)->itemAs<MD::ListItem>();
        if (!item) {
            continue;
        }
        if (item->startNumber() != first) {
            item->setStartNumber(first);
            changed = true;
        }
        first++;
    }
    if (changed) {
        childModified(list, 0, list->childCount() - 1);
    }
}

void MDTreeModel::updateListNumbers(TreeItem *list, bool reset)
{
    numberList(list, reset ? 1 : firstNumber(list));
}

void MDTreeModel::requestFocus(TreeItem *block, int cursorPos)
{
    if (!block || block->topmost() != m_rootItem.get()) {
        return; // (no longer in the note)
    }
    while (block) {
        const auto data = block->outline();
        if (block->type() == MDOptions::ElementType::Table) {
            // Its first cell, or its last.
            const bool last = cursorPos == -1;
            requestFocusOnTable(block,
                                last ? data.value(u"rowCount"_s).toInt() - 1 : 0,
                                last ? data.value(u"columnCount"_s).toInt() - 1 : 0,
                                last ? -1 : 0);
            return;
        }
        // A to-do block takes the caret into its items (-1: its "Add item" field).
        if (data.contains(u"md"_s) || data.contains(u"text"_s) || block->type() == MDOptions::ElementType::Todo) {
            break;
        }

        block = block->child(0);
    }

    if (!block) {
        return;
    }
    reveal(block);

    if (cursorPos == -1 && block->type() != MDOptions::ElementType::Todo) {
        const auto data = block->data();
        cursorPos = data.value(data.contains(u"text"_s) ? u"text"_s : u"md"_s).toString().length();
    }

    clearSelection(); // (an undo with blocks selected brings the caret back)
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
    reveal(block);

    if (cursorPos == -1) {
        const auto data = block->data();
        if (data.contains(u"mdData"_s)) {
            QList<QVariantList> mdData = data[u"mdData"_s].value<QList<QVariantList>>();
            if (row >= 0 && row < mdData.size() && column >= 0 && column < mdData[row].size()) {
                cursorPos = mdData[row][column].toString().length();
            }
        }
    }

    clearSelection();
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

// What a block is the first line of: a list item, or the callout or toggle it is the title of.
static TreeItem *begunBy(TreeItem *block)
{
    for (;;) {
        TreeItem *whole = block->isCalloutTitle() ? block->parent() : wholeItem(block);
        if (whole == block) {
            return block;
        }
        block = whole;
    }
}

// The child of a block that is, or holds, one further in.
static TreeItem *childWith(const TreeItem *block, TreeItem *inner)
{
    while (inner->parent() != block) {
        inner = inner->parent();
    }
    return inner;
}

// Adds the blocks in @p holder from @p first (none: its start) to @p last (none: its end). Returns whether that is all.
static bool takeBetween(TreeItem *holder, TreeItem *first, TreeItem *last, QList<TreeItem *> &taken)
{
    const qsizetype before = taken.size();
    const int from = first ? childWith(holder, first)->row() : 0;
    const int to = last ? childWith(holder, last)->row() : holder->childCount() - 1;
    bool all = from == 0 && to == holder->childCount() - 1;
    for (int i = from; i <= to; ++i) {
        TreeItem *child = holder->child(i);
        if (child->type() == MDOptions::ElementType::Review || child->type() == MDOptions::ElementType::Anchor) {
            continue;
        }
        TreeItem *firstIn = first && first->isDescendantOf(child) ? first : nullptr;
        TreeItem *lastIn = last && last->isDescendantOf(child) ? last : nullptr;
        // (An item goes with what is under it, once its own line is in between.)
        const bool begins = child->childCount() > 0 && begunBy(child->child(0)) != child->child(0);
        if ((!firstIn && !lastIn) || (!firstIn && begins)) {
            taken.append(child);
        } else if (!takeBetween(child, firstIn, lastIn, taken)) {
            all = false;
        }
    }
    // All of a list or quote is that. (Not of a list under an item: its items may go on with those after it.)
    const bool list = holder->type() == MDOptions::ElementType::List && holder->parent()->type() != MDOptions::ElementType::ListItem;
    if (all && (list || holder->type() == MDOptions::ElementType::Blockquote)) {
        taken.remove(before, taken.size() - before);
        taken.append(holder);
    }
    return all;
}

void MDTreeModel::selectBetween(TreeItem *from, TreeItem *to)
{
    TreeItem *root = m_rootItem.get();
    if (!from || !to || !root || !from->isDescendantOf(root) || !to->isDescendantOf(root)) {
        return;
    }
    from = begunBy(from);
    to = begunBy(to);
    if (from->isDescendantOf(to)) {
        from = to;
    } else if (to->isDescendantOf(from)) {
        to = from;
    }
    const auto place = [](TreeItem *block) {
        QList<int> rows;
        for (; block->parent(); block = block->parent()) {
            rows.prepend(block->row());
        }
        return rows;
    };
    if (place(to) < place(from)) {
        std::swap(from, to);
    }
    QList<TreeItem *> between;
    takeBetween(root, from, to, between);
    if (between == m_selectedBlocksList) {
        return;
    }
    const bool hadSelection = hasSelection();
    m_selectedBlocksList = between;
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

static void addLines(TreeItem *holder, int from, QList<TreeItem *> &lines)
{
    for (int i = from; i < holder->childCount(); ++i) {
        TreeItem *child = holder->child(i);
        const bool holds = (child->type() == MDOptions::ElementType::List || child->type() == MDOptions::ElementType::ListItem || child->type() == MDOptions::ElementType::Blockquote)
            && child->childCount() > 0;
        if (child->type() == MDOptions::ElementType::Review || child->type() == MDOptions::ElementType::Anchor) {
            continue;
        }
        const bool begins = holds && begunBy(child->child(0)) != child->child(0);
        if (!holds || begins || child->folded()) {
            lines.append(child);
        }
        if (holds && !child->folded()) {
            addLines(child, begins ? 1 : 0, lines);
        }
    }
}

static int lineIn(const QList<TreeItem *> &lines, TreeItem *block, bool last)
{
    if (!block) {
        return -1;
    }
    block = begunBy(block);
    int found = -1;
    int around = -1;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines.at(i) == block || lines.at(i)->isDescendantOf(block)) {
            found = i;
            if (!last) {
                break;
            }
        } else if (block->isDescendantOf(lines.at(i))) {
            around = i;
        }
    }
    return found >= 0 ? found : around;
}

static QList<TreeItem *> linesOf(TreeItem *root)
{
    QList<TreeItem *> lines;
    if (root) {
        addLines(root, 0, lines);
    }
    return lines;
}

int MDTreeModel::lineOf(TreeItem *block, bool last) const
{
    return lineIn(linesOf(m_rootItem.get()), block, last);
}

TreeItem *MDTreeModel::lineAt(int number) const
{
    return linesOf(m_rootItem.get()).value(number);
}

TreeItem *MDTreeModel::selectedLine(bool last) const
{
    const QSet<TreeItem *> selected(m_selectedBlocksList.cbegin(), m_selectedBlocksList.cend());
    TreeItem *found = nullptr;
    const QList<TreeItem *> lines = linesOf(m_rootItem.get());
    for (TreeItem *line : lines) {
        for (TreeItem *at = line; at; at = at->parent()) {
            if (selected.contains(at)) {
                found = line;
                break;
            }
        }
        if (found && !last) {
            break;
        }
    }
    return found;
}

TreeItem *MDTreeModel::extendLines(TreeItem *anchor, TreeItem *cursor, int steps)
{
    const QList<TreeItem *> lines = linesOf(m_rootItem.get());
    const int start = lineIn(lines, anchor, false);
    const int from = lineIn(lines, cursor, false);
    if (start < 0 || from < 0) {
        return nullptr;
    }
    const auto before = m_selectedBlocksList;
    const int step = steps < 0 ? -1 : 1;
    int to = int(std::clamp<qint64>(qint64(from) + steps, 0, lines.size() - 1));
    selectBetween(lines.at(start), lines.at(to));
    while (m_selectedBlocksList == before && to != start && to + step >= 0 && to + step < lines.size()) {
        to += step;
        selectBetween(lines.at(start), lines.at(to));
    }
    return lines.at(to);
}

TreeItem *MDTreeModel::edgeTextOf(TreeItem *item, bool last)
{
    // Down to a block with text (as requestFocus does), its first or last.
    while (item && item->childCount() > 0) {
        const QVariantMap data = item->outline();
        if (data.contains(u"md"_s) || data.contains(u"text"_s)) {
            break;
        }
        item = item->child(last && !item->folded() ? item->childCount() - 1 : 0);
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

QString MDTreeModel::markdownOf(const QList<TreeItem *> &blocks) const
{
    QList<std::pair<QList<int>, TreeItem *>> places;
    for (TreeItem *block : blocks) {
        const bool inside = std::ranges::any_of(blocks, [block](TreeItem *other) {
            return block && other && block != other && block->isDescendantOf(other);
        });
        if (!block || !block->parent() || inside || block->topmost() != m_rootItem.get()) {
            continue;
        }
        QList<int> place;
        for (TreeItem *at = block; at->parent(); at = at->parent()) {
            place.prepend(at->row());
        }
        places.append({place, block});
    }
    std::ranges::sort(places, {}, [](const auto &place) {
        return place.first;
    });

    // Whether items next to each other in the selection go in one list: those of a list, and of the lists in it.
    const auto together = [](TreeItem *item, TreeItem *next) {
        const auto outermost = [](TreeItem *at) {
            TreeItem *list = nullptr;
            for (; at; at = at->parent()) {
                if (at->type() == MDOptions::ElementType::List) {
                    list = at;
                }
            }
            return list;
        };
        const auto kind = [](TreeItem *at) {
            const auto listItem = at->itemAs<MD::ListItem>();
            return listItem ? listItem->listType() : MD::ListItem::Unordered;
        };
        return item->parent() == next->parent() || (outermost(item) == outermost(next) && kind(item) == kind(next));
    };

    QString markdown;
    m_rootItem->withUnparsedApplied([&]() {
        auto doc = QSharedPointer<MD::Document>::create();
        TreeItem *lastItem = nullptr;
        for (const auto &[place, block] : std::as_const(places)) {
            TreeItem *parent = block->parent();
            const auto holder = parent->itemAs<MD::Block>();
            const auto item = holder && holder->items().size() == parent->childCount() ? holder->items().at(block->row()) : block->item();
            if (!item || item->type() == MD::ItemType::Anchor) {
                continue;
            }
            const auto list = parent->itemAs<MD::List>();
            if (!list) {
                doc->appendItem(item);
            } else if (lastItem && together(lastItem, block)) {
                doc->items().last().staticCast<MD::List>()->appendItem(item);
            } else {
                // Items of a list: a list of them.
                auto some = QSharedPointer<MD::List>::create();
                some->setLooseness(list->looseness());
                some->appendItem(item);
                doc->appendItem(some);
            }
            lastItem = list ? block : nullptr;
        }
        QTextStream stream(&markdown);
        MD::SerialiseHelper helper;
        doc->write(stream, &helper);
    });
    return markdown.trimmed();
}

void MDTreeModel::swapText(TreeItem *block, TreeItem *with)
{
    block->swapContent(with);
    if (TreeItem *parent = block->parent()) {
        const int row = block->row();
        if (const auto holder = parent->itemAs<MD::Block>(); holder && row < holder->items().size()) {
            holder->removeItemAt(row);
            holder->insertItem(row, block->item());
        }
        childModified(parent, row, row);
    }
    Q_EMIT block->dataChanged();
}

void MDTreeModel::replaceSelected(TreeItem *old, const QList<TreeItem *> &now)
{
    const qsizetype at = m_selectedBlocksList.indexOf(old);
    if (at < 0) {
        return;
    }
    m_selectedBlocksList.removeAt(at);
    for (qsizetype i = 0; i < now.size(); ++i) {
        m_selectedBlocksList.insert(at + i, now.at(i));
    }
    Q_EMIT selectedIndicesChanged();
    Q_EMIT selectedBlocksChanged();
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
    if (markdown.contains(u"[!"_s)) {
        rememberFolds(); // (a title may have changed)
    }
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
    reveal(block);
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

void MDTreeModel::holdReviewSelection(TreeItem *block, const QString &text, int start, int end)
{
    m_heldSelection = HeldSelection{block, text, start, end};
    Q_EMIT reviewSelectionChanged();
}

bool MDTreeModel::setReviewSelection(TreeItem *block, const QString &text, int start, int end)
{
    m_heldSelection.reset();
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
    if (m_reviewSelection.isEmpty() && !m_heldSelection) {
        return;
    }
    m_heldSelection.reset();
    m_reviewSelection.clear();
    Q_EMIT reviewSelectionChanged();
}

QVariantMap MDTreeModel::reviewSelection()
{
    if (const auto held = std::exchange(m_heldSelection, std::nullopt)) {
        const QSignalBlocker quiet(this); // (that it changed was said when it was held)
        setReviewSelection(held->block, held->text, held->start, held->end);
    }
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
        if (markdownOf({child}).contains(tag)) {
            return i;
        }
    }
    return -1;
}
