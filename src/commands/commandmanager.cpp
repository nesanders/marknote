// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "commandmanager.h"

#include <QSignalBlocker>
#include "changelisttypecommand.h"
#include "deindentlistitem.h"
#include "editcelltext.h"
#include "editcode.h"
#include "edittodo.h"
#include "edittext.h"
#include "indentlistitem.h"
#include "insertcolumnintablecommand.h"
#include "insertparagraphbelow.h"
#include "insertrowintablecommand.h"
#include "mergewithpreviousblock.h"
#include "moveblockcommand.h"
#include "moveoutsideblockquote.h"
#include "parseblock.h"
#include "removeblockquote.h"
#include "removeblockscommand.h"
#include "replaceblocks.h"
#include "reviewblock.h"
#include <QJsonObject>
#include "removecolumnfromtablecommand.h"
#include "removefromlist.h"
#include "removerowfromtablecommand.h"
#include "splitblock.h"
#include "splitcode.h"
#include "splitlistitem.h"
#include "togglecheckboxcommand.h"
#include "transformtoblockquote.h"
#include "transformtochecklist.h"
#include "transformtolist.h"
#include "mdtreemodel/mddatagenerator.h"
#include "todoblock.h"
#include <QDesktopServices>
#include <QRegularExpression>
#include <QUrl>

using namespace Qt::StringLiterals;

CommandManager::CommandManager(QObject *parent)
    : QObject(parent)
    , m_model(nullptr)
{
}

QUndoStack *CommandManager::currentUndoStack() const
{
    return m_undoStacks.value(m_model, nullptr);
}

void CommandManager::pushCommand(QUndoCommand *command)
{
    if (auto stack = currentUndoStack()) {
        stack->push(command);
    } else {
        delete command;
    }
}

CommandManager::~CommandManager()
{
}

MDTreeModel *CommandManager::model() const
{
    return m_model;
}

void CommandManager::setModel(MDTreeModel *model)
{
    if (m_model != model) {
        if (m_model) {
            QUndoStack *oldStack = m_undoStacks.value(m_model);
            if (oldStack) {
                disconnect(oldStack, &QUndoStack::canUndoChanged, this, &CommandManager::canUndoChanged);
                disconnect(oldStack, &QUndoStack::canRedoChanged, this, &CommandManager::canRedoChanged);
                disconnect(oldStack, &QUndoStack::indexChanged, this, &CommandManager::contentChanged);
            }
        }

        m_model = model;

        if (m_model) {
            if (!m_undoStacks.contains(m_model)) {
                QUndoStack *newStack = new QUndoStack(m_model);
                m_undoStacks.insert(m_model, newStack);
                // A new document (opening a note, reloading after sync) frees the
                // old blocks, which the old undo steps point to: drop those steps.
                connect(m_model, &QAbstractItemModel::modelAboutToBeReset, this, [this, newStack]() {
                    if (newStack->count() == 0) {
                        return;
                    }
                    {
                        const QSignalBlocker blocker(newStack); // no autosave for this
                        newStack->clear();
                    }
                    if (currentUndoStack() == newStack) {
                        Q_EMIT canUndoChanged();
                        Q_EMIT canRedoChanged();
                    }
                });
                connect(m_model, &QObject::destroyed, this, [this, model]() {
                    m_undoStacks.remove(model);
                    if (m_model == model) {
                        m_model = nullptr;
                        Q_EMIT canUndoChanged();
                        Q_EMIT canRedoChanged();
                        Q_EMIT modelChanged();
                    }
                });
            }
            QUndoStack *stack = m_undoStacks.value(m_model);
            connect(stack, &QUndoStack::canUndoChanged, this, &CommandManager::canUndoChanged);
            connect(stack, &QUndoStack::canRedoChanged, this, &CommandManager::canRedoChanged);
            connect(stack, &QUndoStack::indexChanged, this, &CommandManager::contentChanged);
        }

        Q_EMIT canUndoChanged();
        Q_EMIT canRedoChanged();
        Q_EMIT modelChanged();
    }
}

void CommandManager::undo()
{
    if (auto stack = currentUndoStack()) {
        stack->undo();
    }
}

void CommandManager::redo()
{
    if (auto stack = currentUndoStack()) {
        stack->redo();
    }
}

bool CommandManager::canUndo() const
{
    if (auto stack = currentUndoStack()) {
        return stack->canUndo();
    }
    return false;
}

bool CommandManager::canRedo() const
{
    if (auto stack = currentUndoStack()) {
        return stack->canRedo();
    }
    return false;
}

void CommandManager::splitBlock(TreeItem *block, const QString &text, int splitIndex)
{
    pushCommand(new SplitBlockCommand(block, text, splitIndex, m_model));
}

void CommandManager::splitCode(TreeItem *block,
                               const QString &oldText,
                               const QString &text,
                               int cursorPosition,
                               const QString &oldLanguage,
                               const QString &language)
{
    pushCommand(new SplitCodeCommand(block, oldText, text, cursorPosition, oldLanguage, language, m_model));
}

void CommandManager::insertParagraphBelow(TreeItem *block, const QString &text)
{
    pushCommand(new InsertParagraphBelowCommand(block, text, m_model));
}

TreeItem *CommandManager::insertionTarget() const
{
    if (!m_model) {
        return nullptr;
    }
    if (TreeItem *focused = m_model->focusedBlock(); focused && focused->parent()) {
        return focused;
    }
    const QList<TreeItem *> selected = m_model->selectedBlocks();
    if (!selected.isEmpty() && selected.last()->parent()) {
        return selected.last();
    }
    TreeItem *root = m_model->rootItem();
    if (!root || root->childCount() == 0) {
        return nullptr;
    }
    // The hidden review data line stays last (docs/review.md).
    int last = root->childCount() - 1;
    if (last > 0 && root->child(last)->type() == MDOptions::ElementType::Review) {
        --last;
    }
    return root->child(last);
}

void CommandManager::replaceBlock(TreeItem *block, const QString &markdown)
{
    if (!block || !block->parent() || !m_model || markdown.isEmpty()) {
        return;
    }
    if (auto stack = currentUndoStack()) {
        stack->beginMacro(u"Replace block"_s);
    }
    insertBlockBelow(block, markdown);
    removeBlocks({block});
    if (auto stack = currentUndoStack()) {
        stack->endMacro();
    }
}

void CommandManager::focusEndOfDocument()
{
    if (!m_model || !m_model->rootItem() || m_model->rootItem()->childCount() == 0) {
        return;
    }
    TreeItem *root = m_model->rootItem();
    TreeItem *last = root->child(root->childCount() - 1);
    // The hidden review data line stays last (docs/review.md).
    if (root->childCount() > 1 && last->type() == MDOptions::ElementType::Review) {
        last = root->child(root->childCount() - 2);
    }
    if (last->type() == MDOptions::ElementType::Paragraph && blocksToMarkdown({last}).trimmed().isEmpty()) {
        m_model->requestFocus(last, -1);
        return;
    }
    insertParagraphBelow(last, QString());
}

void CommandManager::editText(TreeItem *block, const QString &oldText, const QString &newText, int oldCursorPosition, int newCursorPosition)
{
    pushCommand(new EditTextCommand(block, oldText, newText, oldCursorPosition, newCursorPosition, m_model));
}

void CommandManager::editCode(TreeItem *block,
                              const QString &oldText,
                              const QString &newText,
                              int oldCursorPosition,
                              int newCursorPosition,
                              const QString &oldLanguage,
                              const QString &newLanguage)
{
    pushCommand(new EditCodeCommand(block, oldText, newText, oldCursorPosition, newCursorPosition, oldLanguage, newLanguage, m_model));
}

void CommandManager::editTableCellText(TreeItem *block,
                                       int row,
                                       int column,
                                       const QString &oldText,
                                       const QString &newText,
                                       int oldCursorPosition,
                                       int newCursorPosition)
{
    pushCommand(new EditCellTextCommand(block, row, column, oldText, newText, oldCursorPosition, newCursorPosition, m_model));
}

void CommandManager::parseBlock(TreeItem *block, const QString &text)
{
    pushCommand(new ParseBlockCommand(block, text, m_model));
}

void CommandManager::insertRowInTable(TreeItem *block, int index)
{
    pushCommand(new InsertRowInTableCommand(block, index, m_model));
}

void CommandManager::insertColInTable(TreeItem *block, int index)
{
    pushCommand(new InsertColumnInTableCommand(block, index, m_model));
}

void CommandManager::deleteRowInTable(TreeItem *block, int row)
{
    pushCommand(new RemoveRowFromTableCommand(block, row, m_model));
}

void CommandManager::deleteColumnInTable(TreeItem *block, int col)
{
    pushCommand(new RemoveColumnFromTableCommand(block, col, m_model));
}

void CommandManager::mergeWithPreviousBlock(TreeItem *block, const QString &text)
{
    if (!block || !block->parent()) {
        return;
    }

    // Text cannot merge into a card right above it (an attachment, a to-do
    // block): the first Backspace selects the card, the next one removes it.
    if (block->row() > 0 && m_model) {
        TreeItem *above = block->parent()->child(block->row() - 1);
        if (above && (above->type() == MDOptions::ElementType::Attachment || above->type() == MDOptions::ElementType::Todo
                      || above->type() == MDOptions::ElementType::Database)) {
            if (m_model->isBlockSelected(above)) {
                removeBlocks({above});
                m_model->requestFocus(block, 0);
            } else {
                m_model->selectBlock(above);
            }
            return;
        }
    }

    TreeItem *target = getPreviousSibling(block);

    if (target) {
        pushCommand(new MergeWithPreviousBlockCommand(block, text, target, m_model));
    }
}

void CommandManager::transformToBlockquote(TreeItem *block, int level, const QString &text)
{
    pushCommand(new TransformToBlockquoteCommand(block, level, text, m_model));
}

void CommandManager::transformToList(TreeItem *block, bool isOrdered, int startNumber, const QString &text)
{
    pushCommand(new TransformToListCommand(block, isOrdered, startNumber, text, m_model));
}

void CommandManager::transformToChecklist(TreeItem *block, bool isChecked, const QString &text)
{
    pushCommand(new TransformToChecklistCommand(block, isChecked, text, m_model));
}

void CommandManager::toggleCheckbox(TreeItem *block)
{
    if (!block || !m_model) {
        return;
    }
    pushCommand(new ToggleCheckboxCommand(block, m_model));
}

void CommandManager::editTodo(TreeItem *block, const QString &markdown)
{
    if (!block || !m_model || block->todoMarkdown().isNull() || block->todoMarkdown() == markdown) {
        return;
    }
    pushCommand(new EditTodoCommand(block, markdown, m_model));
}

void CommandManager::editDatabase(TreeItem *block, const QString &markdown)
{
    if (!block || !m_model || block->databaseMarkdown().isNull() || block->databaseMarkdown() == markdown) {
        return;
    }
    pushCommand(new EditTodoCommand(block, markdown, m_model));
}

void CommandManager::editTodos(TreeItem *first, const QString &firstMarkdown, TreeItem *second, const QString &secondMarkdown)
{
    if (!first || !second || first == second) {
        return;
    }
    if (auto stack = currentUndoStack()) {
        stack->beginMacro(u"Move to-do item"_s);
    }
    editTodo(first, firstMarkdown);
    editTodo(second, secondMarkdown);
    if (auto stack = currentUndoStack()) {
        stack->endMacro();
    }
}

TreeItem *CommandManager::checklistForTodo(TreeItem *block) const
{
    // A to-do block lives at the top level of the note, like its marker.
    TreeItem *list = block;
    while (list && list->parent() && list->parent()->parent()) {
        list = list->parent();
    }
    if (!list || !list->parent() || list->item()->type() != MD::ItemType::List || list->childCount() == 0) {
        return nullptr;
    }
    for (TreeItem *child : list->children()) {
        const auto listItem = child->itemAs<MD::ListItem>();
        // To-do blocks are bulleted checklists ("- [ ]"); numbered ones are not offered.
        if (!listItem || !listItem->isTaskList() || listItem->listType() == MD::ListItem::Ordered) {
            return nullptr;
        }
    }
    return list;
}

void CommandManager::makeTodoBlock(TreeItem *block)
{
    TreeItem *list = checklistForTodo(block);
    if (!list || !m_model) {
        return;
    }
    QString markdown;
    list->withUnparsedApplied([&]() {
        markdown = MDDataGenerator::toMd(list->item());
    });
    const auto todo = TodoBlock::makeBlock(markdown, 0);
    if (!todo) {
        return;
    }
    m_model->clearSelection();
    pushCommand(new ParseBlockCommand(list, *todo, m_model));
}

void CommandManager::insertBlockBelow(TreeItem *block, const QString &markdown)
{
    if (!block || !block->parent() || !m_model || markdown.isEmpty()) {
        return;
    }
    // One undo step: the new paragraph and what it is parsed into.
    if (auto stack = currentUndoStack()) {
        stack->beginMacro(u"Insert block"_s);
    }
    insertParagraphBelow(block, QString());
    TreeItem *paragraph = m_model->focusedBlock();
    const int row = paragraph ? paragraph->row() : -1;
    TreeItem *parent = paragraph ? paragraph->parent() : nullptr;
    if (paragraph && paragraph != block) {
        pushCommand(new ParseBlockCommand(paragraph, markdown, m_model));
    }
    if (auto stack = currentUndoStack()) {
        stack->endMacro();
    }
    // The paragraph was replaced by what it parsed into: focus that, not the
    // detached paragraph (a later Insert action would otherwise do nothing).
    if (parent && row >= 0 && row < parent->childCount()) {
        m_model->requestFocus(parent->child(row), -1);
    }
}

void CommandManager::splitListItem(TreeItem *block, const QString &text, int splitIndex)
{
    if (!block->parent() || block->parent()->type() != MDOptions::ElementType::ListItem) {
        return;
    }

    pushCommand(new SplitListItemCommand(block, text, splitIndex, m_model));
}

void CommandManager::changeListType(TreeItem *block, int listType)
{
    pushCommand(new ChangeListTypeCommand(block, static_cast<MDOptions::ListType>(listType), m_model));
}

bool CommandManager::isListItem(TreeItem *block) const
{
    if (!block) {
        return false;
    }
    TreeItem *parent = block->parent();
    return parent && parent->type() == MDOptions::ElementType::ListItem;
}

bool CommandManager::canDeIndentListItem(TreeItem *block) const
{
    if (!block)
        return false;
    const auto listItem = block->parent();
    if (!listItem || listItem->type() != MDOptions::ElementType::ListItem) {
        return false;
    }

    const auto curList = listItem->parent();
    if (!curList || curList->type() != MDOptions::ElementType::List) {
        return false;
    }

    const auto parentListItem = curList->parent();
    if (!parentListItem || parentListItem->type() != MDOptions::ElementType::ListItem) {
        return false;
    }

    const auto parentList = parentListItem->parent();
    if (!parentList || parentList->type() != MDOptions::ElementType::List) {
        return false;
    }

    return true;
}

bool CommandManager::deIndentListItem(TreeItem *block, int cursorPosition)
{
    if (!canDeIndentListItem(block)) {
        return false;
    }

    pushCommand(new DeIndentListItemCommand(block, m_model, cursorPosition));
    return true;
}

bool CommandManager::canIndentListItem(TreeItem *block) const
{
    if (!block)
        return false;
    const auto listItem = block->parent();
    if (!listItem || listItem->type() != MDOptions::ElementType::ListItem) {
        return false;
    }

    const auto curList = listItem->parent();
    if (!curList || curList->type() != MDOptions::ElementType::List) {
        return false;
    }

    if (listItem->row() <= 0) {
        return false;
    }

    return true;
}

void CommandManager::indentListItem(TreeItem *block, int cursorPosition)
{
    if (!canIndentListItem(block)) {
        return;
    }

    pushCommand(new IndentListItemCommand(block, m_model, cursorPosition));
}

bool CommandManager::convertToParagraph(TreeItem *block, int cursorPosition)
{
    TreeItem *node = block;
    TreeItem *parent = block->parent();

    while (parent && parent->type() != MDOptions::ElementType::Document) {
        if (node->row() != 0) {
            return false;
        }

        if (parent->type() == MDOptions::ElementType::Blockquote) {
            return removeBlockquoteIfAtStart(parent, block, cursorPosition);
        } else if (parent->type() == MDOptions::ElementType::ListItem) {
            return removeFromListIfAtStart(block, cursorPosition);
        }

        node = parent;
        parent = parent->parent();
    }

    return false;
}

bool CommandManager::moveOutsideBlockquote(TreeItem *block, int cursorPosition)
{
    TreeItem *parent = block->parent();
    if (!parent || parent->type() != MDOptions::ElementType::Blockquote) {
        return false;
    }

    if (block->row() != parent->childCount() - 1) {
        return false;
    }

    pushCommand(new MoveOutsideBlockquoteCommand(block, m_model, cursorPosition));
    return true;
}

void CommandManager::removeBlocks(const QList<TreeItem *> &blocks)
{
    if (blocks.isEmpty()) {
        return;
    }

    pushCommand(new RemoveBlocksCommand(blocks, m_model));
}

bool CommandManager::applyReview(const QVariantMap &op)
{
    if (!m_model || !m_model->rootItem()) {
        return false;
    }
    const QString text = m_model->toMarkdown();
    QJsonObject o = QJsonObject::fromVariantMap(op);
    const QString type = o.value(u"type"_s).toString();
    if (type == u"comment"_s || type == u"suggest"_s) {
        const QVariantMap selection = m_model->reviewSelection();
        if (!selection.value(u"valid"_s).toBool() || selection.value(u"snapshot"_s).toString() != text) {
            return false;
        }
        o.insert(u"from"_s, selection.value(u"from"_s).toInt());
        o.insert(u"to"_s, selection.value(u"to"_s).toInt());
    }
    const auto result = Review::apply(text, o);
    if (!result) {
        return false;
    }
    if (*result == text) {
        return true;
    }
    m_model->clearFocus();
    auto *command = new ReplaceBlocksCommand(m_model, *result);
    if (command->isNoOp()) {
        delete command;
        return true;
    }
    command->setText(u"Review"_s);
    pushCommand(command);
    m_model->clearReviewSelection();
    return true;
}

CommandManager::ReplaceResult CommandManager::replaceNote(const QString &expected, const QString &markdown, const QString &label)
{
    if (!m_model || !m_model->rootItem() || m_model->toMarkdown() != expected) {
        return ReplaceResult::Stale;
    }
    if (markdown == expected) {
        return ReplaceResult::Applied;
    }
    auto *command = new ReplaceBlocksCommand(m_model, markdown);
    if (command->isNoOp()) {
        delete command;
        return ReplaceResult::Applied;
    }
    if (TreeItem *focused = m_model->focusedBlock(); focused && command->replaces(focused)) {
        delete command;
        return ReplaceResult::Busy;
    }
    command->setText(label);
    pushCommand(command);
    return ReplaceResult::Applied;
}

QString CommandManager::blocksToMarkdown(const QList<TreeItem *> &blocks) const
{
    auto doc = QSharedPointer<MD::Document>::create();

    for (TreeItem *block : blocks) {
        if (block && block->item()) {
            doc->appendItem(block->item());
        }
    }

    QString markdown;
    QTextStream stream(&markdown);
    MD::SerialiseHelper helper;
    doc->write(stream, &helper);
    return markdown.trimmed();
}

bool CommandManager::saveFile(const QUrl &fileUrl)
{
    if (!m_model) {
        return false;
    }
    return m_model->saveToFile(fileUrl);
}

void CommandManager::moveBlock(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex)
{
    if (!isValidMove(sourceBlock, targetParent, targetIndex)) {
        return;
    }

    pushCommand(new MoveBlockCommand(sourceBlock, targetParent, targetIndex, m_model));
}

bool CommandManager::isValidMove(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex)
{
    if (!sourceBlock || !targetParent) {
        return false;
    }

    const auto itemType = targetParent->item()->type();
    if (itemType != MD::ItemType::Document && itemType != MD::ItemType::List && itemType != MD::ItemType::Blockquote && itemType != MD::ItemType::ListItem) {
        return false;
    }

    if (targetParent->child(targetIndex) == sourceBlock) {
        return false;
    }

    if (targetParent == sourceBlock || targetParent->isDescendantOf(sourceBlock)) {
        return false;
    }

    return true;
}

bool CommandManager::removeBlockquoteIfAtStart(TreeItem *bqBlock, TreeItem *block, int cursorPosition)
{
    pushCommand(new RemoveBlockquoteCommand(bqBlock, block, m_model, cursorPosition));
    return true;
}

bool CommandManager::removeFromListIfAtStart(TreeItem *block, int cursorPosition)
{
    pushCommand(new RemoveFromListCommand(block, m_model, cursorPosition));
    return true;
}

QString CommandManager::getBlockText(TreeItem *block) const
{
    if (!block) {
        return QString();
    }

    const auto data = block->data();
    if (data.contains(u"md"_s)) {
        return data[u"md"_s].value<QString>();
    } else if (data.contains(u"text"_s)) {
        return data[u"text"_s].value<QString>();
    }

    return QString();
}

void CommandManager::moveToPreviousBlock(TreeItem *block, const QString &currentText, int cursorPosition)
{
    TreeItem *target = getPreviousSibling(block);
    if (!target) {
        return;
    }

    if (target->type() == MDOptions::ElementType::Table) {
        int rowCount = target->data()[u"rowCount"_s].toInt();
        int columnCount = target->data()[u"columnCount"_s].toInt();
        m_model->requestFocusOnTable(target, rowCount - 1, columnCount - 1, -1);
        return;
    }

    int currentNewline = -1;
    if (cursorPosition > 0) {
        currentNewline = currentText.lastIndexOf(u'\n', cursorPosition - 1);
    }
    int currentColumn = cursorPosition - currentNewline - 1;

    QString targetText = getBlockText(target);
    int lastNewline = targetText.lastIndexOf(u'\n');
    int targetPos = 0;

    if (lastNewline != -1) {
        int lastLineLength = targetText.length() - lastNewline - 1;
        targetPos = lastNewline + 1 + qMin(currentColumn, lastLineLength);
    } else {
        targetPos = qMin(currentColumn, static_cast<int>(targetText.length()));
    }

    m_model->requestFocus(target, targetPos);
}

void CommandManager::moveToNextBlock(TreeItem *block, const QString &currentText, int cursorPosition)
{
    TreeItem *target = getNextSibling(block);
    if (!target) {
        return;
    }

    if (target->type() == MDOptions::ElementType::Table) {
        m_model->requestFocusOnTable(target, 0, 0, 0);
        return;
    }

    int currentNewline = -1;
    if (cursorPosition > 0) {
        currentNewline = currentText.lastIndexOf(u'\n', cursorPosition - 1);
    }
    int currentColumn = cursorPosition - currentNewline - 1;

    QString targetText = getBlockText(target);
    int firstNewline = targetText.indexOf(u'\n');
    int targetPos = 0;

    if (firstNewline != -1) {
        targetPos = qMin(currentColumn, firstNewline);
    } else {
        targetPos = qMin(currentColumn, static_cast<int>(targetText.length()));
    }

    m_model->requestFocus(target, targetPos);
}

void CommandManager::moveToLeftTableCell(TreeItem *block, int row, int column)
{
    if (column > 0) {
        m_model->requestFocusOnTable(block, row, column - 1, -1);
    } else if (row > 0) {
        int columnCount = block->data()[u"columnCount"_s].toInt();
        m_model->requestFocusOnTable(block, row - 1, columnCount - 1, -1);
    } else {
        moveToPreviousBlock(block, u""_s, 0);
    }
}

void CommandManager::moveToRightTableCell(TreeItem *block, int row, int column)
{
    int columnCount = block->data()[u"columnCount"_s].toInt();
    int rowCount = block->data()[u"rowCount"_s].toInt();

    if (column < columnCount - 1) {
        m_model->requestFocusOnTable(block, row, column + 1, 0);
    } else if (row < rowCount - 1) {
        m_model->requestFocusOnTable(block, row + 1, 0, 0);
    } else {
        moveToNextBlock(block, u""_s, 0);
    }
}

void CommandManager::moveToTopTableCell(TreeItem *block, int row, int column, int cursorPosition)
{
    if (row > 0) {
        m_model->requestFocusOnTable(block, row - 1, column, cursorPosition);
    } else {
        moveToPreviousBlock(block, u""_s, cursorPosition);
    }
}

void CommandManager::moveToBottomTableCell(TreeItem *block, int row, int column, int cursorPosition, bool createParagraphBelow)
{
    int rowCount = block->data()[u"rowCount"_s].toInt();

    if (row < rowCount - 1) {
        m_model->requestFocusOnTable(block, row + 1, column, cursorPosition);
    } else {
        TreeItem *next = getNextSibling(block);
        if (next) {
            moveToNextBlock(block, u""_s, cursorPosition);
        } else if (createParagraphBelow) {
            pushCommand(new InsertParagraphBelowCommand(block, QString(), m_model));
        }
    }
}

TreeItem *CommandManager::getPreviousSibling(TreeItem *block)
{
    TreeItem *current = block;

    while (current) {
        if (current->row() > 0) {
            current = current->parent()->child(current->row() - 1);
            while (current->childCount() > 0) {
                current = current->child(current->childCount() - 1);
            }
        } else {
            current = current->parent();
        }

        if (current) {
            const auto data = current->data();
            if (data.contains(u"md"_s) || data.contains(u"text"_s) || current->type() == MDOptions::ElementType::Table) {
                return current;
            }
        }

        if (current && !current->parent()) {
            break;
        }
    }

    return nullptr;
}

TreeItem *CommandManager::getNextSibling(TreeItem *block)
{
    TreeItem *current = block;

    while (current) {
        if (current->childCount() > 0) {
            current = current->child(0);
        } else {
            while (current && current->parent() && current->row() == current->parent()->childCount() - 1) {
                current = current->parent();
            }
            if (current && current->parent()) {
                current = current->parent()->child(current->row() + 1);
            } else {
                current = nullptr;
            }
        }

        if (current) {
            const auto data = current->data();
            if (data.contains(u"md"_s) || data.contains(u"text"_s) || current->type() == MDOptions::ElementType::Table) {
                return current;
            }
        }
    }

    return nullptr;
}

bool CommandManager::autoTransform(TreeItem *block, const QString &text, int cursorPosition, int index)
{
    QString textBeforeCursor = text.left(cursorPosition);
    QString remainingText = text.mid(cursorPosition);

    // Check blockquote
    QRegularExpression matchBlockquote(u"^>+$"_s);
    QRegularExpressionMatch bqMatch = matchBlockquote.match(textBeforeCursor);
    if (bqMatch.hasMatch()) {
        int count = bqMatch.captured(0).length();
        transformToBlockquote(block, count, remainingText);
        return true;
    }

    bool isFirstChildOfListItem = (block->parent() && block->parent()->type() == MDOptions::ElementType::ListItem && index == 0);

    if (isFirstChildOfListItem) {
        // Check checklist
        QRegularExpression matchChecklist(u"^\\[([ x])\\]$"_s);
        QRegularExpressionMatch clMatch = matchChecklist.match(textBeforeCursor);
        if (clMatch.hasMatch()) {
            bool isChecked = (clMatch.captured(1) == u"x"_s);
            transformToChecklist(block, isChecked, remainingText);
            return true;
        }
    } else {
        // Check unordered list
        QRegularExpression matchUnordered(u"^[-+*]$"_s);
        if (matchUnordered.match(textBeforeCursor).hasMatch()) {
            transformToList(block, false, 0, remainingText);
            return true;
        }

        // Check ordered list
        QRegularExpression matchOrdered(u"^(\\d+)[.)]$"_s);
        QRegularExpressionMatch olMatch = matchOrdered.match(textBeforeCursor);
        if (olMatch.hasMatch()) {
            int startNumber = olMatch.captured(1).toInt();
            transformToList(block, true, startNumber, remainingText);
            return true;
        }
    }

    return false;
}

int CommandManager::getCursorInMdString(const QString &rawString, const QString &mdString, int index)
{
    int mdIndex = 0;
    QString cleanedMdString = mdString;
    cleanedMdString.replace(QRegularExpression(u"(\\r\\n|\\n|\\r)"_s), u" "_s);

    int limit = qMin(index, static_cast<int>(rawString.length()));

    for (int rawIndex = 0; rawIndex < limit; rawIndex++) {
        while (mdIndex < cleanedMdString.length() && rawString.at(rawIndex) != cleanedMdString.at(mdIndex)) {
            mdIndex++;
        }

        mdIndex++;
    }

    return qMin(mdIndex, static_cast<int>(cleanedMdString.length()));
}

void CommandManager::handleLink(const QString &linkString)
{
    QUrl url(linkString);
    if (url.scheme() == "marknote"_L1) {
        const QString prefix = u"marknote://note/"_s;
        if (linkString.startsWith(prefix)) {
            QString encodedName = linkString.mid(prefix.length());
            QString noteName = QUrl::fromPercentEncoding(encodedName.toUtf8());
            if (!noteName.isEmpty()) {
                Q_EMIT internalLinkActivated(noteName);
                return;
            }
        }
    }
    QDesktopServices::openUrl(url);
}