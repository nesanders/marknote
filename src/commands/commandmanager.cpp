// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "commandmanager.h"
#include "attachments.h"
#include "colorhelper.h"
#include "marknotesettings.h"

#include <KLocalizedString>
#include <QScopedValueRollback>
#include <QFileInfo>
#include <QUrl>

#include <algorithm>
#include <functional>

#include <QSignalBlocker>
#include "changelisttypecommand.h"
#include "deindentlistitem.h"
#include "editcelltext.h"
#include "editcode.h"
#include "edittodo.h"
#include "edittext.h"
#include "indentlistitem.h"
#include "insertcolumnintablecommand.h"
#include "insertitems.h"
#include "insertparagraphbelow.h"
#include "insertrowintablecommand.h"
#include "mergewithpreviousblock.h"
#include "moveblockcommand.h"
#include "calloutblock.h"
#include "callouts.h"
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
#include "toggletaskitem.h"
#include "transformtoblockquote.h"
#include "transformtochecklist.h"
#include "transformtolist.h"
#include "mdtreemodel/mddatagenerator.h"
#include "todoblock.h"
#include "joinlines.h"
#include "noteimage.h"
#include "turninto.h"
#include "words.h"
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
    // (While a step is undone or redone the caret moves, and the field it leaves may want to
    // parse its text: a new step then would take the place of those to redo.)
    if ((m_readOnly && !m_bypassReadOnly) || m_travelling) {
        delete command;
        return;
    }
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

bool CommandManager::readOnly() const
{
    return m_readOnly;
}

void CommandManager::setReadOnly(bool readOnly)
{
    if (m_readOnly == readOnly) {
        return;
    }
    m_readOnly = readOnly;
    Q_EMIT readOnlyChanged();
}

void CommandManager::undo()
{
    if (m_readOnly) {
        return;
    }
    if (auto stack = currentUndoStack()) {
        m_model->flushEdits(); // (what was typed just now is what to undo)
        const QScopedValueRollback travelling(m_travelling, true);
        stack->undo();
    }
}

void CommandManager::redo()
{
    if (m_readOnly) {
        return;
    }
    if (auto stack = currentUndoStack()) {
        m_model->flushEdits();
        const QScopedValueRollback travelling(m_travelling, true);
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

bool CommandManager::isInNote(TreeItem *block) const
{
    return block && block->parent() && m_model && block->topmost() == m_model->rootItem();
}

/// How many blocks a block holds. A paragraph holds none: its children are pieces of its text (inline code, links …).
static int blocksIn(const TreeItem *block)
{
    return block->type() == MDOptions::ElementType::Paragraph ? 0 : block->childCount();
}

/// Whether text can be merged into a block, or a block into text.
static bool isText(const TreeItem *block)
{
    return block->type() == MDOptions::ElementType::Paragraph || block->type() == MDOptions::ElementType::Heading;
}

/// Blocks shown as one thing (tables, code, lines, cards): text next to them stays next to them.
static bool isObject(const TreeItem *block)
{
    switch (block->type()) {
    case MDOptions::ElementType::Table:
    case MDOptions::ElementType::Code:
    case MDOptions::ElementType::HorizontalLine:
    case MDOptions::ElementType::Attachment:
    case MDOptions::ElementType::Todo:
    case MDOptions::ElementType::Database:
    case MDOptions::ElementType::Action:
        return true;
    default:
        return false;
    }
}

/// Blocks without text of their own for the caret to be in: what is typed next goes below them.
static bool hasNoText(const TreeItem *block)
{
    switch (block->type()) {
    case MDOptions::ElementType::HorizontalLine:
    case MDOptions::ElementType::Attachment:
    case MDOptions::ElementType::Database:
    case MDOptions::ElementType::Action:
        return true;
    default:
        return false;
    }
}

/// The items of a list, when that is all @p markdown is. (They are the caller's.)
static QList<TreeItem *> listItemsOf(const QString &markdown, const TreeItem *place)
{
    const QList<TreeItem *> parsed = TreeItem::fromMarkdown(markdown, place->doc());
    QList<TreeItem *> items;
    if (parsed.size() == 1 && parsed.first()->type() == MDOptions::ElementType::List) {
        items = parsed.first()->takeChildren(0);
        for (TreeItem *item : std::as_const(items)) {
            item->setParent(nullptr); // (they do not go with their list)
        }
    }
    qDeleteAll(parsed);
    return items;
}

/// A block's text that is to join the text @p before: a heading's "## " is no part of that (unless there is none before).
static QString joinedTo(const QString &before, const QString &text)
{
    static const QRegularExpression headingMark(u"^\\s*#{1,6}(\\s+|$)"_s);
    return before.trimmed().isEmpty() ? text : QString(text).remove(headingMark);
}

void CommandManager::splitBlock(TreeItem *block, const QString &text, int splitIndex)
{
    if (!isInNote(block)) {
        return;
    }
    pushCommand(new SplitBlockCommand(block, text, splitIndex, m_model));
}

void CommandManager::splitCode(TreeItem *block,
                               const QString &oldText,
                               const QString &text,
                               int cursorPosition,
                               const QString &oldLanguage,
                               const QString &language)
{
    if (!isInNote(block)) {
        return;
    }
    pushCommand(new SplitCodeCommand(block, oldText, text, cursorPosition, oldLanguage, language, m_model));
}

QVariantMap CommandManager::joinedLines(const QString &text, int from, int to) const
{
    const JoinedLines joined = joinLines(text, from, to);
    return {{u"text"_s, joined.text}, {u"from"_s, joined.from}, {u"to"_s, joined.to}};
}

void CommandManager::joinLinesOf(const QList<TreeItem *> &blocks)
{
    auto stack = currentUndoStack();
    if (!stack || m_readOnly) {
        return;
    }
    QList<std::pair<TreeItem *, QString>> joined;
    const std::function<void(TreeItem *)> look = [&](TreeItem *block) {
        if (block->type() == MDOptions::ElementType::Paragraph) {
            const QString text = getBlockText(block);
            if (const QString line = joinLines(text, 0, 0).text; line != text) {
                joined.append({block, line});
            }
        }
        const auto children = block->children();
        for (TreeItem *child : children) {
            look(child);
        }
    };
    for (TreeItem *block : blocks) {
        look(block);
    }
    if (joined.isEmpty()) {
        return;
    }
    stack->beginMacro(u"Join lines"_s);
    for (const auto &[block, line] : std::as_const(joined)) {
        parseBlock(block, line);
    }
    stack->endMacro();
}

QVariantMap CommandManager::changedCase(const QString &text, int from, int to, int how, bool markdown) const
{
    const Words::Changed changed = Words::changeCase(text, from, to, Words::Case(std::clamp(how, 0, 2)), markdown ? Words::textMask(text) : text);
    return {{u"text"_s, changed.text}, {u"from"_s, changed.from}, {u"to"_s, changed.to}};
}

QList<std::pair<TreeItem *, QString>> CommandManager::textsIn(const QList<TreeItem *> &blocks) const
{
    // As Markdown, item by item: whatever is in them, only its text changes.
    QList<std::pair<TreeItem *, QString>> texts;
    const std::function<void(TreeItem *)> look = [&](TreeItem *block) {
        const auto type = block->type();
        if (type == MDOptions::ElementType::Paragraph || type == MDOptions::ElementType::Heading) {
            texts.append({block, getBlockText(block)});
            return;
        }
        if (type == MDOptions::ElementType::Code || type == MDOptions::ElementType::Table) {
            texts.append({block, blocksToMarkdown({block})});
            return;
        }
        const auto children = block->children();
        for (TreeItem *child : children) {
            look(child);
        }
    };
    for (TreeItem *block : topmostOf(blocks)) {
        look(block);
    }
    return texts;
}

void CommandManager::changeTexts(const QList<TreeItem *> &blocks, const QString &name, const std::function<QString(const QString &)> &change)
{
    auto stack = currentUndoStack();
    if (!stack || m_readOnly) {
        return;
    }
    m_model->flushEdits();
    QList<std::pair<TreeItem *, QString>> changed;
    for (const auto &[block, text] : textsIn(blocks)) {
        if (const QString other = change(text); other != text) {
            changed.append({block, other});
        }
    }
    if (changed.isEmpty()) {
        return;
    }
    stack->beginMacro(name);
    for (const auto &[block, text] : std::as_const(changed)) {
        parseBlock(block, text);
    }
    stack->endMacro();
}

void CommandManager::changeCaseOf(const QList<TreeItem *> &blocks, int how)
{
    changeTexts(blocks, u"Change case"_s, [&](const QString &text) {
        return changedCase(text, 0, int(text.size()), how, true).value(u"text"_s).toString();
    });
}

QVariantMap CommandManager::lookOf(const QList<TreeItem *> &blocks) const
{
    QVariantMap look{{u"color"_s, QString()}, {u"back"_s, QString()}};
    bool first = true;
    const ColorHelper colors;
    for (const auto &[block, text] : textsIn(blocks)) {
        if (block->type() == MDOptions::ElementType::Code || text.trimmed().isEmpty()) {
            continue;
        }
        const QVariantMap one = colors.lookOf(text, 0, int(text.size()));
        for (const QString &key : {u"color"_s, u"back"_s}) {
            if (first) {
                look.insert(key, one.value(key));
            }
            if (!one.contains(key) || look.value(key) != one.value(key)) {
                look.remove(key);
            }
        }
        first = false;
    }
    return look;
}

void CommandManager::colorOf(const QList<TreeItem *> &blocks, const QVariantMap &look)
{
    const ColorHelper colors;
    if (m_model && !m_readOnly) {
        m_model->flushEdits();
    }
    const QVariantMap how = colors.choose(look, look.isEmpty() ? lookOf(blocks) : QVariantMap());
    changeTexts(blocks, u"Color"_s, [&](const QString &text) {
        return colors.paint(text, 0, int(text.size()), how).value(u"text"_s).toString();
    });
}

QVariantMap CommandManager::pictureOf(const QString &markdown) const
{
    const auto image = markdown.startsWith(u"!["_s) ? NoteImage::parse(markdown) : std::nullopt;
    return image ? QVariantMap{{u"alt"_s, image->alt}, {u"width"_s, image->width}, {u"caption"_s, image->caption}} : QVariantMap();
}

void CommandManager::setPicture(TreeItem *block, int width, const QString &caption)
{
    auto image = isInNote(block) ? NoteImage::parse(getBlockText(block)) : std::nullopt;
    if (!image || m_readOnly) {
        return;
    }
    const QString before = image->markdown();
    image->width = std::clamp(width, 0, NoteImage::MaxWidth);
    image->caption = caption;
    if (image->markdown() != before) {
        auto *command = new ParseBlockCommand(block, image->markdown(), m_model);
        if (m_model->focusedBlock() != block) {
            command->leaveCaret();
        }
        pushCommand(command);
    }
}

int CommandManager::wordsIn(const QString &markdown, int from, int to) const
{
    const QString mask = Words::textMask(markdown);
    return Words::count(QStringView(mask).mid(from, to < 0 ? -1 : to - from));
}

QStringList CommandManager::blockKinds() const
{
    return TurnInto::kinds();
}

QString CommandManager::blockKind(TreeItem *block) const
{
    TreeItem *item = movable(block);
    return isInNote(item) ? TurnInto::kindOf(blocksToMarkdown({item})) : QString();
}

bool CommandManager::turnInto(TreeItem *block, const QString &kind)
{
    TreeItem *item = movable(block);
    auto stack = currentUndoStack();
    if (!isInNote(item) || !stack || m_readOnly) {
        return false;
    }
    m_model->flushEdits();
    const QString made = TurnInto::into(blocksToMarkdown({item}), kind);
    if (made.isNull()) {
        return false;
    }
    stack->beginMacro(u"Turn into %1"_s.arg(kind));
    if (item->type() == MDOptions::ElementType::ListItem && kind.endsWith(u"ist"_s)) {
        // Another kind of list: as the toolbar does it.
        const bool ordered = kind == u"Numbered list";
        const auto md = item->itemAs<MD::ListItem>();
        const bool wasOrdered = md && md->listType() == MD::ListItem::Ordered;
        if (isTaskItem(item) != (kind == u"Checklist")) {
            toggleTaskItem(item);
        }
        if (ordered != wasOrdered && item->childCount() > 0) {
            changeListType(item->child(0), ordered ? 0 : 1);
        }
        stack->endMacro();
        if (isInNote(item)) {
            m_model->requestFocus(item, -1);
        }
        return true;
    }
    QList<TreeItem *> gone{item};
    TreeItem *below = item;
    if (item->type() == MDOptions::ElementType::ListItem) {
        // The list ends above it, and goes on in another one below.
        below = item->parent();
        gone = below->children().mid(item->row());
        const QString rest = blocksToMarkdown(gone.mid(1));
        insertBlockBelow(below, rest);
    }
    if (made.trimmed().isEmpty()) {
        insertParagraphBelow(below, QString());
    } else {
        insertBlockBelow(below, made);
    }
    TreeItem *fresh = below->parent()->child(below->row() + 1);
    removeBlocks(gone);
    stack->endMacro();
    m_model->requestFocus(fresh, -1);
    if (fresh && fresh->isCallout()) {
        m_model->requestFocus(MDTreeModel::edgeTextOf(fresh, false), -1); // (its first text, not the last)
    }
    return true;
}

void CommandManager::duplicateBlocks(const QList<TreeItem *> &blocks, TreeItem *focused, int position)
{
    auto stack = currentUndoStack();
    if (!stack || m_readOnly) {
        return;
    }
    m_model->flushEdits();
    const QList<TreeItem *> top = topmostOf(blocks);
    if (top.isEmpty() || !isInNote(top.last())) {
        return;
    }
    // A comment stays with the text it is on, a suggestion with its author, and a to-do item with its card
    // (docs/todo.md): the copy is a new one.
    static const QRegularExpression comment(uR"(\{==([\s\S]*?)==\}(?:\{#[A-Za-z0-9_-]+\})?)"_s);
    static const QRegularExpression id(uR"(([+-]\}|~~\})\{#[A-Za-z0-9_-]+\})"_s);
    static const QRegularExpression row(uR"(^([ \t>]*[-*+][ \t]+\[[ xX]\][ \t].*?)[ \t]+\^[a-z0-9]{4,8}[ \t]*$)"_s, QRegularExpression::MultilineOption);
    const QString markdown = blocksToMarkdown(top).replace(comment, u"\\1"_s).replace(id, u"\\1"_s).replace(row, u"\\1"_s);
    if (markdown.trimmed().isEmpty()) { // an empty line
        if (focused) {
            m_model->requestFocus(focused, position);
        }
        return;
    }
    // Where the caret is in the block.
    QList<int> rows;
    if (top.size() == 1 && focused && (focused == top.first() || focused->isDescendantOf(top.first()))) {
        for (TreeItem *at = focused; at != top.first(); at = at->parent()) {
            rows.prepend(at->row());
        }
    }
    TreeItem *last = top.last();
    QList<TreeItem *> made;
    stack->beginMacro(u"Duplicate"_s);
    if (last->type() == MDOptions::ElementType::ListItem) {
        made = listItemsOf(markdown, last);
        if (!made.isEmpty()) {
            pushCommand(new InsertItemsCommand(last->parent(), last->row() + 1, made, m_model));
        }
    }
    if (made.isEmpty()) {
        TreeItem *below = blockBelowWhichTextGoes(last);
        TreeItem *parent = below->parent();
        const int from = below->row() + 1;
        const int before = parent->childCount();
        insertBlockBelow(below, markdown);
        for (int i = from; i < from + parent->childCount() - before; ++i) {
            made.append(parent->child(i));
        }
    }
    stack->endMacro();
    if (made.isEmpty()) {
        return;
    }
    if (top.size() > 1) {
        m_model->clearFocus();
        m_model->selectBetween(made.first(), made.last());
        return;
    }
    TreeItem *at = made.first();
    for (const int child : std::as_const(rows)) {
        at = child < at->childCount() ? at->child(child) : at;
    }
    if (hasNoText(at)) {
        m_model->selectBlock(at); // (a caret stays where it is: what is typed next would wait for one in there)
    } else {
        m_model->requestFocus(at, focused ? position : 0);
    }
}

bool CommandManager::moveBlocksBy(const QList<TreeItem *> &blocks, int delta)
{
    const QList<TreeItem *> top = topmostOf(blocks);
    if (top.isEmpty() || delta == 0 || m_readOnly) {
        return false;
    }
    if (top.size() == 1) {
        return moveBlockBy(top.first(), delta);
    }
    TreeItem *parent = top.first()->parent();
    for (qsizetype i = 0; i < top.size(); ++i) {
        if (top.at(i)->parent() != parent || top.at(i)->row() != top.first()->row() + i) {
            return false; // (not next to each other)
        }
    }
    // The one on the other side goes past them all.
    TreeItem *other = delta < 0 ? parent->child(top.first()->row() - 1) : parent->child(top.last()->row() + 1);
    const int index = delta < 0 ? top.last()->row() + 1 : top.first()->row();
    if (!other || (other->item() && other->item()->type() == MD::ItemType::Anchor) || other->type() == MDOptions::ElementType::Review || !isValidMove(other, parent, index)) {
        return false;
    }
    pushCommand(new MoveBlockCommand(other, parent, index, m_model));
    m_model->selectBetween(top.first(), top.last());
    return true;
}

QString CommandManager::blockSlug(TreeItem *block) const
{
    TreeItem *item = movable(block);
    return isInNote(item) ? TurnInto::slug(blocksToMarkdown({item})) : QString();
}

TreeItem *CommandManager::blockOfSlug(const QString &slug) const
{
    if (!m_model || !m_model->rootItem() || slug.isEmpty()) {
        return nullptr;
    }
    const QString want = slug.toLower();
    TreeItem *near = nullptr;
    const std::function<TreeItem *(TreeItem *)> look = [&](TreeItem *block) -> TreeItem * {
        const auto children = block->children();
        if (children.isEmpty()) {
            const QString its = TurnInto::slug(blocksToMarkdown({block}));
            if (its == want) {
                return block;
            }
            if (!near && its.startsWith(want)) {
                near = block;
            }
            return nullptr;
        }
        for (TreeItem *child : children) {
            if (TreeItem *found = look(child)) {
                return found;
            }
        }
        return nullptr;
    };
    TreeItem *found = look(m_model->rootItem());
    return found ? found : near;
}

QString CommandManager::headingText(TreeItem *block) const
{
    static const QRegularExpression mark(uR"(^[ \t]*#{1,6}[ \t])"_s);
    TreeItem *at = movable(block);
    if (at && at->isCallout() && at->childCount() > 0) {
        at = at->child(0);
    }
    const QString text = getBlockText(at);
    return mark.match(text).hasMatch() ? Words::textMask(text).remove(QChar(0)).simplified() : QString();
}

void CommandManager::typeOverBlocks(const QList<TreeItem *> &blocks, const QString &text)
{
    auto stack = currentUndoStack();
    if (blocks.isEmpty() || !stack || m_readOnly) {
        return;
    }
    stack->beginMacro(u"Replace blocks"_s);
    if (TreeItem *item = blocks.last(); item->type() == MDOptions::ElementType::ListItem) {
        // Items of a list: an item with the text.
        const QList<TreeItem *> items = listItemsOf(u"- x"_s, item);
        m_model->setItemMD(items.first()->child(0), text);
        pushCommand(new InsertItemsCommand(item->parent(), item->row() + 1, items, m_model));
        removeBlocks(blocks);
        stack->endMacro();
        m_model->requestFocus(items.first(), int(text.size()));
        return;
    }
    insertParagraphBelow(blocks.last(), text);
    removeBlocks(blocks);
    stack->endMacro();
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

void CommandManager::replaceBlock(TreeItem *block, const QString &markdown, bool showStart)
{
    if (!block || !block->parent() || !m_model || markdown.isEmpty()) {
        return;
    }
    TreeItem *parent = block->parent();
    const int row = block->row();
    if (auto stack = currentUndoStack()) {
        stack->beginMacro(u"Replace block"_s);
    }
    insertBlockBelow(block, markdown);
    removeBlocks({block});
    if (auto stack = currentUndoStack()) {
        stack->endMacro();
    }
    if (showStart && row < parent->childCount()) {
        m_model->requestFocus(parent->child(row), 0);
    }
}

CommandManager::FilePlace CommandManager::filePlace(TreeItem *block, bool upperHalf) const
{
    if (!isInNote(block)) {
        return BelowBlock;
    }
    const auto type = block->type();
    if ((type == MDOptions::ElementType::Paragraph || type == MDOptions::ElementType::Attachment)) {
        const QString text = blocksToMarkdown({block}).trimmed();
        if (text.isEmpty() || Attachments::isEmptyBlock(text)) {
            return IntoBlock;
        }
    }
    // (Not above the first: that is the title.)
    TreeItem *above = upperHalf && block->row() > 0 ? block->parent()->child(block->row() - 1) : nullptr;
    return above && above->type() != MDOptions::ElementType::Anchor ? AboveBlock : BelowBlock;
}

void CommandManager::placeFiles(TreeItem *block, const QString &markdown, FilePlace place)
{
    if (!m_model || markdown.isEmpty()) {
        return;
    }
    m_model->flushEdits(); // (a block with text typed just now is not empty)
    if (!isInNote(block)) {
        block = insertionTarget();
        place = BelowBlock;
    }
    if (place == IntoBlock && filePlace(block, false) != IntoBlock) {
        place = BelowBlock;
    }
    if (place == IntoBlock) {
        replaceBlock(block, markdown);
        return;
    }
    TreeItem *above = place == AboveBlock ? block->parent()->child(block->row() - 1) : nullptr;
    insertBlockBelow(above ? above : block, markdown);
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
    if (!isInNote(block)) {
        return;
    }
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
    if (!isInNote(block)) {
        return;
    }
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
    if (!isInNote(block)) {
        return;
    }
    pushCommand(new EditCellTextCommand(block, row, column, oldText, newText, oldCursorPosition, newCursorPosition, m_model));
}

void CommandManager::parseBlock(TreeItem *block, const QString &text)
{
    if (!isInNote(block)) {
        return;
    }
    pushCommand(new ParseBlockCommand(block, text, m_model));
}

void CommandManager::makeBlock(TreeItem *block, const QString &markdown)
{
    auto stack = currentUndoStack();
    if (!isInNote(block) || !stack) {
        return;
    }
    TreeItem *parent = block->parent();
    const int row = block->row();
    stack->beginMacro(u"Insert block"_s);
    pushCommand(new ParseBlockCommand(block, markdown, m_model));
    TreeItem *made = row < parent->childCount() ? parent->child(row) : nullptr;
    if (made && made->type() == MDOptions::ElementType::Database) {
        m_taking = made;
        Q_EMIT m_model->focusRequested(made, 0); // (what is typed until it is there waits for it)
    } else if (made && hasNoText(made)) {
        TreeItem *below = row + 1 < parent->childCount() ? parent->child(row + 1) : nullptr;
        if (below && below->type() == MDOptions::ElementType::Paragraph && getBlockText(below).trimmed().isEmpty()) {
            m_model->requestFocus(below, 0);
        } else {
            insertParagraphBelow(made, QString());
        }
    } else if (made) {
        m_model->requestFocus(made, made->type() == MDOptions::ElementType::Code ? -1 : 0); // (a diagram starts with an example)
    }
    stack->endMacro();
}

bool CommandManager::takesCaret(TreeItem *block)
{
    if (!block || m_taking != block) {
        return false;
    }
    m_taking = nullptr;
    return true;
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

    // Text cannot merge into a table, code, a line or a card right above it: the
    // first Backspace selects it, the next one removes it.
    if (block->row() > 0 && m_model) {
        TreeItem *above = block->parent()->child(block->row() - 1);
        if (above && isObject(above)) {
            if (!leaveEmptyBlock(block, text, above, true)) {
                removeObject(above, block, 0);
            }
            return;
        }
    }

    TreeItem *target = getPreviousSibling(block);
    if (!target) {
        return;
    }
    if (!isText(target)) {
        // (Code or a table that ends a list or quote.)
        moveToPreviousBlock(block, QString(), 1000000);
        return;
    }
    pushCommand(new MergeWithPreviousBlockCommand(block, joinedTo(getBlockText(target), text), target, m_model));
}

void CommandManager::deleteBlocks(const QList<TreeItem *> &chosen, bool onward)
{
    if (chosen.isEmpty() || !m_model || m_readOnly) {
        return;
    }
    // (Ctrl+K in the text of an item, or in a title, is for all of it.)
    const QList<TreeItem *> blocks = onward ? topmostOf(chosen) : chosen;
    const auto goes = [&blocks](TreeItem *block) {
        return std::ranges::any_of(blocks, [block](TreeItem *gone) {
            return block == gone || block->isDescendantOf(gone);
        });
    };
    TreeItem *above = blocks.first();
    while (above && goes(above)) {
        above = getPreviousSibling(above);
    }
    TreeItem *below = blocks.last();
    while (below && goes(below)) {
        below = getNextSibling(below);
    }
    if (onward) {
        m_model->flushEdits(); // (what was just typed comes back with an undo)
    }
    removeBlocks(blocks);
    using Place = std::pair<TreeItem *, int>;
    for (const auto &[block, position] : onward ? std::array{Place(below, 0), Place(above, -1)} : std::array{Place(above, -1), Place(below, 0)}) {
        if (isInNote(block)) {
            m_model->requestFocus(block, position);
            return;
        }
    }
    if (TreeItem *root = m_model->rootItem(); root && root->childCount() > 0) {
        m_model->requestFocus(root->child(root->childCount() - 1), 0); // the empty line that is left
    }
}

void CommandManager::replaceWithParagraph(TreeItem *block)
{
    auto stack = currentUndoStack();
    if (!isInNote(block) || !stack || m_readOnly) {
        return;
    }
    stack->beginMacro(u"Replace block"_s);
    insertParagraphBelow(block, QString());
    removeBlocks({block});
    stack->endMacro();
}

bool CommandManager::isEmptyAbove(TreeItem *block) const
{
    TreeItem *above = isInNote(block) && block->row() > 0 ? block->parent()->child(block->row() - 1) : nullptr;
    return above && above->type() == MDOptions::ElementType::Paragraph && getBlockText(above).trimmed().isEmpty();
}

void CommandManager::removeObject(TreeItem *object, TreeItem *caretBlock, int cursorPosition)
{
    if (m_readOnly) {
        return;
    }
    if (m_model->isBlockSelected(object)) {
        removeBlocks({object});
        m_model->requestFocus(caretBlock, cursorPosition);
    } else {
        m_model->selectBlock(object);
    }
}

bool CommandManager::leaveEmptyBlock(TreeItem *block, const QString &text, TreeItem *to, bool atEnd)
{
    // An empty line next to code or a table goes, and the caret goes in there.
    const bool table = to->type() == MDOptions::ElementType::Table;
    if (!text.isEmpty() || m_readOnly || block->type() != MDOptions::ElementType::Paragraph || (!table && to->type() != MDOptions::ElementType::Code)) {
        return false;
    }
    m_model->clearSelection();
    removeBlocks({block});
    m_model->requestFocus(to, atEnd ? -1 : 0);
    return true;
}

void CommandManager::transformToBlockquote(TreeItem *block, int level, const QString &text)
{
    pushCommand(new TransformToBlockquoteCommand(block, level, text, m_model));
}

void CommandManager::transformToCallout(TreeItem *block, const QString &word, const QString &fold, const QString &text)
{
    auto stack = currentUndoStack();
    if (!block || !block->parent() || !stack || (m_readOnly && !m_bypassReadOnly)) {
        return;
    }
    const bool foldable = Callouts::kindOf(word) == u"toggle"_s || !fold.isEmpty();
    stack->beginMacro(u"Callout"_s);
    transformToBlockquote(block, 1, text);
    pushCommand(new SetCalloutCommand(block->parent(), word, fold, foldable, false, m_model));
    stack->endMacro();
    m_model->requestFocus(block, 0);
}

void CommandManager::setCalloutType(TreeItem *callout, const QString &word)
{
    if (!callout || callout->type() != MDOptions::ElementType::Blockquote) {
        return;
    }
    const auto item = callout->itemAs<Callouts::Item>();
    pushCommand(new SetCalloutCommand(callout, word, item ? item->fold : QString(), item && item->titled, false, m_model));
}

void CommandManager::setCalloutFoldable(TreeItem *callout, bool on)
{
    const auto item = callout ? callout->itemAs<Callouts::Item>() : nullptr;
    if (!item || on == !item->fold.isEmpty()) {
        return;
    }
    // One that cannot be folded has a title only when there is text for it.
    const bool hasTitle = item->titled && callout->childCount() > 0 && !callout->child(0)->data().value(u"md"_s).toString().trimmed().isEmpty();
    pushCommand(new SetCalloutCommand(callout, item->word, on ? u"-"_s : QString(), on || hasTitle, on && !item->titled, m_model));
}

void CommandManager::removeCallout(TreeItem *callout)
{
    auto stack = currentUndoStack();
    if (!callout || !callout->isCallout() || !stack || (m_readOnly && !m_bypassReadOnly)) {
        return;
    }
    stack->beginMacro(u"Remove callout"_s);
    // (An empty title goes with it, unless there is nothing else.)
    pushCommand(new SetCalloutCommand(callout, QString(), QString(), false, false, m_model));
    pushCommand(new RemoveBlockquoteCommand(callout, callout->child(0), m_model, 0));
    stack->endMacro();
}

TreeItem *CommandManager::calloutOfTitle(TreeItem *block) const
{
    return block && block->isCalloutTitle() ? block->parent() : nullptr;
}

void CommandManager::splitCalloutTitle(TreeItem *block, const QString &text, int splitIndex)
{
    TreeItem *callout = calloutOfTitle(block);
    auto stack = currentUndoStack();
    if (!callout || !stack || (m_readOnly && !m_bypassReadOnly)) {
        return;
    }
    const auto item = callout->itemAs<Callouts::Item>();
    const bool toggle = item->kind == u"toggle"_s;
    static const QRegularExpression headingMark(u"^#{1,6}([ \\t]+|$)"_s);
    const auto heading = headingMark.match(text);
    if (toggle && text.mid(heading.capturedLength()).trimmed().isEmpty()) {
        convertToParagraph(block, 0);
        return;
    }
    if (!callout->folded()) {
        splitBlock(block, text, splitIndex);
        return;
    }
    // Folded: a new one like it below; under a callout, a paragraph.
    const QString rest = text.mid(splitIndex).trimmed();
    const QString mark = heading.hasMatch() && splitIndex >= heading.capturedLength() ? heading.captured(0).trimmed() + u' ' : QString();
    stack->beginMacro(u"New toggle"_s);
    // (What was typed in the title is not parsed yet.)
    pushCommand(new ParseBlockCommand(block, text.left(splitIndex).trimmed(), m_model));
    pushCommand(new InsertParagraphBelowCommand(callout, rest, m_model));
    if (toggle) {
        TreeItem *made = callout->parent()->child(callout->row() + 1);
        transformToCallout(made, item->word, item->fold, mark + rest);
        m_model->requestFocus(made, int(mark.size()));
    }
    stack->endMacro();
}

bool CommandManager::toggleFold(TreeItem *block)
{
    for (TreeItem *at = block ? block->parent() : nullptr; at; at = at->parent()) {
        const auto item = at->itemAs<Callouts::Item>();
        if (item && item->foldable()) {
            m_model->setFolded(at, !at->folded());
            return true;
        }
    }
    return false;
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

bool CommandManager::editBlocks(const QList<TreeItem *> &blocks, const QStringList &markdowns, const QString &label)
{
    if (!m_model || blocks.size() != markdowns.size()) {
        return false;
    }
    for (TreeItem *block : blocks) {
        if (!block || block->blockMarkdown().isNull()) {
            return false;
        }
    }
    bool any = false;
    for (int i = 0; i < blocks.size(); ++i) {
        any = any || blocks.at(i)->blockMarkdown() != markdowns.at(i);
    }
    if (!any) {
        return true;
    }
    auto stack = currentUndoStack();
    if (stack) {
        stack->beginMacro(label.isEmpty() ? u"Edit action"_s : label);
    }
    for (int i = 0; i < blocks.size(); ++i) {
        if (blocks.at(i)->blockMarkdown() != markdowns.at(i)) {
            pushCommand(new EditTodoCommand(blocks.at(i), markdowns.at(i), m_model));
        }
    }
    if (stack) {
        stack->endMacro();
    }
    return true;
}

void CommandManager::beginMacro(const QString &label)
{
    if (auto stack = currentUndoStack()) {
        stack->beginMacro(label);
    }
}

void CommandManager::endMacro()
{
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
    // The paragraph was replaced by what it parsed into: focus that, not the
    // detached paragraph (a later Insert action would otherwise do nothing).
    if (parent && row >= 0 && row < parent->childCount()) {
        focusEndOf(parent->child(row));
    }
    if (auto stack = currentUndoStack()) {
        stack->endMacro();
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
    if (parent->childCount() == 1) {
        // All there is in it: the quote goes.
        return convertToParagraph(block, cursorPosition);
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
    // Viewing mode: comments only.
    static const QStringList commentOps{u"comment"_s, u"reply"_s, u"resolve"_s, u"reopen"_s, u"deleteComment"_s};
    if (m_readOnly && !commentOps.contains(type)) {
        delete command;
        return false;
    }
    m_bypassReadOnly = true;
    pushCommand(command);
    m_bypassReadOnly = false;
    m_model->clearReviewSelection();
    return true;
}

QStringList CommandManager::suggestionsInSelection() const
{
    QStringList refs;
    if (!m_model || !m_model->rootItem()) {
        return refs;
    }
    const auto add = [&](const Review::Mark &m) {
        if (m.type != u"comment"_s && !refs.contains(m.ref)) {
            refs << m.ref;
        }
    };
    if (m_model->hasSelection()) {
        // Whole blocks: their suggestions with ids (positions in a block are not the note's).
        for (const Review::Mark &m : Review::parseMarks(blocksToMarkdown(m_model->selectedBlocks()))) {
            if (!m.id.isEmpty()) {
                add(m);
            }
        }
        return refs;
    }
    const QVariantMap sel = m_model->reviewSelection();
    const int from = sel.value(u"from"_s).toInt();
    const int to = sel.value(u"to"_s).toInt();
    if (!sel.value(u"valid"_s).toBool() || from >= to) {
        return refs;
    }
    const QString snapshot = sel.value(u"snapshot"_s).toString();
    const bool current = snapshot == m_model->toMarkdown(); // else only ids still hold
    for (const Review::Mark &m : Review::parseMarks(snapshot)) {
        if (m.start < to && m.end > from && (current || !m.id.isEmpty())) {
            add(m);
        }
    }
    return refs;
}

bool CommandManager::resolveSuggestions(const QStringList &refs, bool accept)
{
    if (!m_model || !m_model->rootItem() || refs.isEmpty() || m_readOnly) {
        return false;
    }
    // Markers without an id by position, last first (earlier positions stay valid), then the ids.
    QList<int> at;
    QStringList ids;
    for (const QString &ref : refs) {
        if (ref.startsWith(u'@')) {
            at << ref.mid(1).toInt();
        } else {
            ids << ref;
        }
    }
    std::sort(at.begin(), at.end(), std::greater<int>());
    QStringList ordered;
    for (const int a : std::as_const(at)) {
        ordered << u"@"_s + QString::number(a);
    }
    ordered << ids;
    const QString text = m_model->toMarkdown();
    QString out = text;
    for (const QString &ref : std::as_const(ordered)) {
        if (const auto r = Review::apply(out, QJsonObject{{u"type"_s, accept ? u"accept"_s : u"reject"_s}, {u"id"_s, ref}})) {
            out = *r;
        }
    }
    if (out == text) {
        return false;
    }
    m_model->clearFocus();
    auto *command = new ReplaceBlocksCommand(m_model, out);
    if (command->isNoOp()) {
        delete command;
        return false;
    }
    command->setText(accept ? u"Accept suggestions"_s : u"Reject suggestions"_s);
    pushCommand(command);
    m_model->clearReviewSelection();
    m_model->clearSelection();
    return true;
}

CommandManager::ReplaceResult CommandManager::replaceNote(const QString &expected, const QString &markdown, const QString &label, const QSharedPointer<MD::Document> &parsed)
{
    if (!m_model || !m_model->rootItem() || m_model->toMarkdown() != expected) {
        return ReplaceResult::Stale;
    }
    if (markdown == expected) {
        return ReplaceResult::Applied;
    }
    auto *command = new ReplaceBlocksCommand(m_model, markdown, nullptr, parsed);
    if (command->isNoOp()) {
        delete command;
        return ReplaceResult::Applied;
    }
    if (TreeItem *focused = m_model->focusedBlock(); focused && command->replaces(focused)) {
        delete command;
        return ReplaceResult::Busy;
    }
    command->setText(label);
    m_bypassReadOnly = true; // a linked Google Doc syncs in viewing mode too
    pushCommand(command);
    m_bypassReadOnly = false;
    return ReplaceResult::Applied;
}

bool CommandManager::restoreNote(const QString &notePath, const QString &markdown)
{
    if (!m_model || !m_model->rootItem() || !m_model->isLoaded()) {
        return false;
    }
    QString wanted = notePath;
    if (wanted.startsWith(u"file:"_s)) {
        wanted = QUrl(wanted).toLocalFile();
    }
    const QString open = TreeItem::notePath(m_model->rootItem()->doc());
    if (open.isEmpty() || QFileInfo(open).canonicalFilePath() != QFileInfo(wanted).canonicalFilePath()) {
        return false;
    }
    return replaceNote(m_model->toMarkdown(), markdown, i18nc("@action undo", "Restore Version")) == ReplaceResult::Applied;
}

QString CommandManager::blocksToMarkdown(const QList<TreeItem *> &blocks) const
{
    return m_model ? m_model->markdownOf(blocks) : QString();
}

QString CommandManager::copyBlocks(const QList<TreeItem *> &blocks)
{
    if (!m_model) {
        return QString();
    }
    m_model->flushEdits();
    m_copiedBlocks = blocksToMarkdown(blocks);
    return m_copiedBlocks;
}

bool CommandManager::isCopiedBlocks(const QString &markdown) const
{
    return !markdown.isEmpty() && markdown.trimmed() == m_copiedBlocks;
}

void CommandManager::focusEndOf(TreeItem *block)
{
    TreeItem *text = MDTreeModel::edgeTextOf(block, true);
    if (!hasNoText(text)) {
        m_model->requestFocus(text, -1);
        return;
    }
    TreeItem *below = text->row() + 1 < text->parent()->childCount() ? text->parent()->child(text->row() + 1) : nullptr;
    if (below && isText(below)) {
        m_model->requestFocus(below, 0);
    } else {
        insertParagraphBelow(text, QString());
    }
}

bool CommandManager::pasteBlocks(TreeItem *block, const QString &before, const QString &after, const QString &markdown)
{
    auto stack = currentUndoStack();
    if (!isInNote(block) || !stack || m_readOnly || markdown.trimmed().isEmpty() || block->isCalloutTitle()) {
        return false;
    }
    TreeItem *item = block->parent()->type() == MDOptions::ElementType::ListItem && block->row() == 0 ? block->parent() : nullptr;
    if (item) {
        if (const QList<TreeItem *> items = listItemsOf(markdown, block); !items.isEmpty()) {
            // Items into a list: after this one, which goes when there is nothing in it.
            stack->beginMacro(u"Paste"_s);
            const bool empty = before.trimmed().isEmpty() && after.trimmed().isEmpty() && item->childCount() == 1;
            if (!after.trimmed().isEmpty()) {
                pushCommand(new SplitListItemCommand(block, before + after, int(before.size()), m_model));
            }
            pushCommand(new InsertItemsCommand(item->parent(), item->row() + 1, items, m_model));
            if (empty) {
                removeBlocks({item});
            }
            stack->endMacro();
            m_model->requestFocus(MDTreeModel::edgeTextOf(items.last(), true), -1);
            return true;
        }
    }
    // Text around the caret stays around what is pasted.
    QStringList parts;
    for (const QString &part : {before, markdown, after}) {
        if (!part.trimmed().isEmpty()) {
            parts << part.trimmed();
        }
    }
    const int below = after.trimmed().isEmpty() ? 0 : 1;
    TreeItem *parent = block->parent();
    const int row = block->row();
    const int count = parent->childCount();
    stack->beginMacro(u"Paste"_s);
    pushCommand(new ParseBlockCommand(block, parts.join(u"\n\n"_s), m_model));
    const int last = row + (parent->childCount() - count) - below;
    focusEndOf(parent->child(std::max(row, last)));
    stack->endMacro();
    return true;
}

void CommandManager::pasteOverBlocks(const QList<TreeItem *> &blocks, const QString &markdown)
{
    auto stack = currentUndoStack();
    if (blocks.isEmpty() || !isInNote(blocks.last()) || !stack || m_readOnly || markdown.trimmed().isEmpty()) {
        return;
    }
    stack->beginMacro(u"Paste"_s);
    TreeItem *last = blocks.last();
    TreeItem *made = nullptr;
    if (last->type() == MDOptions::ElementType::ListItem) {
        if (const QList<TreeItem *> items = listItemsOf(markdown, last); !items.isEmpty()) {
            pushCommand(new InsertItemsCommand(last->parent(), last->row() + 1, items, m_model));
            made = items.last();
        }
    }
    if (!made) {
        TreeItem *below = blockBelowWhichTextGoes(last);
        const int count = below->parent()->childCount();
        insertBlockBelow(below, markdown);
        made = below->parent()->child(below->row() + below->parent()->childCount() - count); // the last of them
    }
    removeBlocks(blocks);
    if (isInNote(made)) {
        focusEndOf(made);
    }
    stack->endMacro();
}

TreeItem *CommandManager::blockBelowWhichTextGoes(TreeItem *block) const
{
    // A list holds items only: below all of it, then.
    while (block && block->type() == MDOptions::ElementType::ListItem && block->parent()) {
        block = block->parent();
    }
    return block;
}

bool CommandManager::saveFile(const QUrl &fileUrl)
{
    if (!m_model) {
        return false;
    }
    return m_model->saveToFile(fileUrl);
}

TreeItem *CommandManager::movable(TreeItem *block)
{
    if (block && block->parent() && block->parent()->type() == MDOptions::ElementType::ListItem && block->row() == 0) {
        return block->parent();
    }
    // A toggle's title is the toggle.
    if (block && block->isCalloutTitle()) {
        return block->parent();
    }
    return block;
}

void CommandManager::retarget(TreeItem *source, TreeItem *&targetParent, int &targetIndex)
{
    if (source && targetParent && source->type() == MDOptions::ElementType::ListItem && targetParent->type() == MDOptions::ElementType::ListItem
        && targetParent->parent()) {
        targetIndex = targetIndex <= 0 ? targetParent->row() : targetParent->row() + 1;
        targetParent = targetParent->parent();
    }
    // Above the title of a callout or toggle is above all of it, below the one of a folded one below all of it.
    while (targetParent && targetParent->isCallout() && targetParent->parent()) {
        const auto callout = targetParent->itemAs<Callouts::Item>();
        if (callout->titled && targetIndex <= 0) {
            targetIndex = targetParent->row();
        } else if (targetParent->folded()) {
            targetIndex = targetParent->row() + 1;
        } else {
            break;
        }
        targetParent = targetParent->parent();
    }
}

void CommandManager::moveBlock(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex)
{
    sourceBlock = movable(sourceBlock);
    retarget(sourceBlock, targetParent, targetIndex);
    if (!isValidMove(sourceBlock, targetParent, targetIndex)) {
        return;
    }

    pushCommand(new MoveBlockCommand(sourceBlock, targetParent, targetIndex, m_model));
}

void CommandManager::moveListItem(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex, int levelDelta)
{
    TreeItem *item = movable(sourceBlock);
    TreeItem *parent = targetParent;
    int index = targetIndex;
    retarget(item, parent, index);
    const bool move = isValidMove(item, parent, index);
    if (!move && levelDelta == 0) {
        return;
    }
    auto stack = currentUndoStack();
    if (!stack) {
        return;
    }
    stack->beginMacro(u"Move list item"_s);
    if (move) {
        pushCommand(new MoveBlockCommand(item, parent, index, m_model));
    }
    if (item->type() == MDOptions::ElementType::ListItem && item->childCount() > 0) {
        TreeItem *text = item->child(0);
        for (int i = 0; i < levelDelta && canIndentListItem(text); ++i) {
            pushCommand(new IndentListItemCommand(text, m_model, 0));
        }
        for (int i = 0; i < -levelDelta && canDeIndentListItem(text); ++i) {
            pushCommand(new DeIndentListItemCommand(text, m_model, 0));
        }
    }
    stack->endMacro();
}

QList<TreeItem *> CommandManager::topmostOf(const QList<TreeItem *> &blocks)
{
    QList<TreeItem *> items;
    for (TreeItem *b : blocks) {
        TreeItem *m = movable(b);
        if (m && !items.contains(m)) {
            items.append(m);
        }
    }
    QList<TreeItem *> top;
    for (TreeItem *m : items) {
        bool inner = false;
        for (TreeItem *o : items) {
            if (o != m && m->isDescendantOf(o)) {
                inner = true;
            }
        }
        if (!inner) {
            top.append(m);
        }
    }
    const auto path = [](TreeItem *t) {
        QList<int> p;
        for (; t && t->parent(); t = t->parent()) {
            p.prepend(t->row());
        }
        return p;
    };
    std::sort(top.begin(), top.end(), [&](TreeItem *a, TreeItem *b) {
        return path(a) < path(b);
    });
    return top;
}

void CommandManager::moveBlocks(const QList<TreeItem *> &blocks, TreeItem *targetParent, int targetIndex)
{
    const QList<TreeItem *> top = topmostOf(blocks);
    if (top.isEmpty()) {
        return;
    }
    if (top.size() == 1) {
        moveBlock(top.first(), targetParent, targetIndex);
        return;
    }
    retarget(top.first(), targetParent, targetIndex);
    for (TreeItem *m : top) {
        if (targetParent == m || targetParent->isDescendantOf(m)) {
            return; // dropped inside what is being moved
        }
    }
    auto stack = currentUndoStack();
    if (!stack) {
        return;
    }
    stack->beginMacro(u"Move blocks"_s);
    TreeItem *prev = nullptr;
    for (TreeItem *m : top) {
        TreeItem *parent = prev ? prev->parent() : targetParent;
        int index = prev ? prev->row() + 1 : targetIndex;
        if (prev && parent->type() == MDOptions::ElementType::List && parent != targetParent && m->type() != MDOptions::ElementType::ListItem) {
            // Text after items that got a list of their own: below that.
            index = parent->row() + 1;
            parent = parent->parent();
        }
        if (isValidMove(m, parent, index)) {
            pushCommand(new MoveBlockCommand(m, parent, index, m_model));
        }
        prev = m;
    }
    stack->endMacro();
}

bool CommandManager::isValidMove(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex)
{
    sourceBlock = movable(sourceBlock);
    retarget(sourceBlock, targetParent, targetIndex);
    if (!sourceBlock || !targetParent) {
        return false;
    }

    const auto itemType = targetParent->item()->type();
    if (itemType != MD::ItemType::Document && itemType != MD::ItemType::List && itemType != MD::ItemType::Blockquote && itemType != MD::ItemType::ListItem
        && !targetParent->isCallout()) {
        return false;
    }

    if (targetParent->child(targetIndex) == sourceBlock) {
        return false;
    }
    // Right below itself: no change either.
    if (targetIndex > 0 && targetParent->child(targetIndex - 1) == sourceBlock) {
        return false;
    }

    if (targetParent == sourceBlock || targetParent->isDescendantOf(sourceBlock)) {
        return false;
    }

    return true;
}

bool CommandManager::isTaskItem(TreeItem *block) const
{
    TreeItem *item = block && block->type() == MDOptions::ElementType::ListItem ? block : (block ? block->parent() : nullptr);
    if (!item || item->type() != MDOptions::ElementType::ListItem) {
        return false;
    }
    auto md = item->itemAs<MD::ListItem>();
    return md && md->isTaskList();
}

int CommandManager::listKind(TreeItem *block) const
{
    TreeItem *item = block && block->type() == MDOptions::ElementType::ListItem ? block : (block ? block->parent() : nullptr);
    if (!item || item->type() != MDOptions::ElementType::ListItem) {
        return -1;
    }
    const auto md = item->itemAs<MD::ListItem>();
    if (!md) {
        return -1;
    }
    if (md->isTaskList()) {
        return 2;
    }
    return md->listType() == MD::ListItem::Ordered ? 0 : 1;
}

bool CommandManager::moveBlockBy(TreeItem *block, int delta)
{
    TreeItem *item = movable(block);
    TreeItem *parent = item ? item->parent() : nullptr;
    if (!parent || delta == 0) {
        return false;
    }
    const int row = item->row();
    // A target index is the place to insert before: below the next sibling is row + 2.
    const int index = delta < 0 ? row - 1 : row + 2;
    if (index < 0 || (delta > 0 && row + 1 >= parent->childCount())) {
        return false;
    }
    // The document's invisible anchor stays first.
    if (delta < 0 && parent->child(row - 1)->item() && parent->child(row - 1)->item()->type() == MD::ItemType::Anchor) {
        return false;
    }
    if (!isValidMove(item, parent, index)) {
        return false;
    }
    pushCommand(new MoveBlockCommand(item, parent, index, m_model));
    return true;
}

bool CommandManager::toggleTaskItem(TreeItem *block)
{
    TreeItem *item = block && block->type() == MDOptions::ElementType::ListItem ? block : (block ? block->parent() : nullptr);
    if (!item || item->type() != MDOptions::ElementType::ListItem || !m_model) {
        return false;
    }
    pushCommand(new ToggleTaskItemCommand(item, m_model));
    return true;
}

bool CommandManager::mergeWithNextBlock(TreeItem *block, const QString &text)
{
    if (!block || !block->parent() || !m_model || !block->data().contains(u"md"_s)) {
        return false;
    }
    if (TreeItem *callout = calloutOfTitle(block); callout && callout->folded() && callout->childCount() > 1) {
        // The next text is folded away: it is shown first.
        m_model->setFolded(callout, false);
        return true;
    }
    // What is right below, be it in a list or quote.
    TreeItem *below = block;
    while (below->parent() && below->row() == below->parent()->childCount() - 1) {
        below = below->parent();
    }
    below = below->parent() ? below->parent()->child(below->row() + 1) : nullptr;
    if (below && isObject(below)) {
        if (!leaveEmptyBlock(block, text, below, false)) {
            removeObject(below, block, -1);
        }
        return true;
    }
    TreeItem *next = getNextSibling(block);
    if (!next || !next->data().contains(u"md"_s) || !isText(next)) {
        return false;
    }
    const QString nextText = joinedTo(text, next->data().value(u"md"_s).toString());
    auto stack = currentUndoStack();
    if (!stack) {
        return false;
    }
    // The next item (when its text is its first block) goes; what else it holds stays.
    TreeItem *nextItem = next->parent() && next->parent()->type() == MDOptions::ElementType::ListItem && next->row() == 0 ? next->parent() : nullptr;
    TreeItem *parent = block->parent();
    const int row = block->row();
    stack->beginMacro(u"Merge with next block"_s);
    pushCommand(new MergeWithPreviousBlockCommand(next, nextText, block, m_model));
    if (nextItem) {
        TreeItem *merged = parent->child(row);
        TreeItem *home = merged && merged->parent() && merged->parent()->type() == MDOptions::ElementType::ListItem ? merged->parent() : nullptr;
        if (home == nextItem) {
            home = nullptr;
        }
        // Its sub-lists' items: under the item merged into, else where it was.
        while (nextItem->childCount() > 0) {
            TreeItem *child = nextItem->child(0);
            if (child->type() == MDOptions::ElementType::List && child->childCount() > 0) {
                TreeItem *sub = child->child(0);
                if (home) {
                    TreeItem *last = home->childCount() > 0 ? home->child(home->childCount() - 1) : nullptr;
                    if (last && last->type() == MDOptions::ElementType::List) {
                        pushCommand(new MoveBlockCommand(sub, last, last->childCount(), m_model));
                    } else {
                        pushCommand(new MoveBlockCommand(child, home, home->childCount(), m_model));
                    }
                } else {
                    pushCommand(new MoveBlockCommand(sub, nextItem->parent(), nextItem->row(), m_model));
                }
            } else {
                // Other blocks of the item (more paragraphs): after the merged block.
                TreeItem *target = home ? home : parent;
                const int at = home ? home->childCount() : parent->child(row) ? parent->child(row)->row() + 1 : parent->childCount();
                pushCommand(new MoveBlockCommand(child, target, at, m_model));
            }
            if (!nextItem->parent()) {
                break; // removed along with its last child
            }
        }
        if (nextItem->parent() && nextItem->childCount() == 0) {
            pushCommand(new RemoveBlocksCommand({nextItem}, m_model));
        }
    }
    stack->endMacro();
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
    TreeItem *target = getPreviousSibling(block, true);
    if (!target) {
        return;
    }

    if (target->type() == MDOptions::ElementType::Todo) {
        m_model->requestFocus(target, -1); // its last field: "Add item"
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
    TreeItem *target = getNextSibling(block, true);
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

    if (target->type() == MDOptions::ElementType::Todo) {
        m_model->requestFocus(target, currentColumn); // its first item, same column
        return;
    }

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
        moveToPreviousBlock(block, u""_s, 1000000); // the end of its text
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

TreeItem *CommandManager::getPreviousSibling(TreeItem *block, bool orTodo)
{
    TreeItem *current = block;

    while (current) {
        if (current->row() > 0) {
            current = current->parent()->child(current->row() - 1);
            while (blocksIn(current) > 0) {
                current = current->child(current->folded() ? 0 : current->childCount() - 1);
            }
        } else {
            current = current->parent();
        }

        if (current) {
            const auto data = current->data();
            if (data.contains(u"md"_s) || data.contains(u"text"_s) || current->type() == MDOptions::ElementType::Table
                || (orTodo && current->type() == MDOptions::ElementType::Todo)) {
                return current;
            }
        }

        if (current && !current->parent()) {
            break;
        }
    }

    return nullptr;
}

TreeItem *CommandManager::getNextSibling(TreeItem *block, bool orTodo)
{
    TreeItem *current = block;

    while (current) {
        if (blocksIn(current) > 0) {
            current = current->child(0);
        } else {
            // (Of a folded one there is only the title.)
            while (current && current->parent() && (current->row() == current->parent()->childCount() - 1 || current->parent()->folded())) {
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
            if (data.contains(u"md"_s) || data.contains(u"text"_s) || current->type() == MDOptions::ElementType::Table
                || (orTodo && current->type() == MDOptions::ElementType::Todo)) {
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

    // "[!note]" at the start of a quote makes it a callout, "[!toggle]" a toggle.
    TreeItem *quote = block ? block->parent() : nullptr;
    if (quote && quote->type() == MDOptions::ElementType::Blockquote && !quote->isCallout() && block->row() == 0) {
        if (const auto marker = Callouts::parseMarker(textBeforeCursor); marker && marker->title.isEmpty()) {
            if (auto stack = currentUndoStack(); stack && !m_readOnly) {
                stack->beginMacro(u"Callout"_s);
                pushCommand(new ParseBlockCommand(block, remainingText, m_model));
                pushCommand(new SetCalloutCommand(quote, marker->word, marker->fold, marker->foldable(), false, m_model));
                stack->endMacro();
                m_model->requestFocus(quote->child(0), 0);
                return true;
            }
        }
    }
    // A title is one line of text, whatever it begins with.
    if (block && block->isCalloutTitle()) {
        return false;
    }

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
    const auto isLineEnd = [](QChar c) {
        return c == u'\n' || c == QChar::LineSeparator || c == QChar::ParagraphSeparator;
    };
    qsizetype mdIndex = 0;
    const qsizetype limit = std::min<qsizetype>(index, rawString.length());
    for (qsizetype rawIndex = 0; rawIndex < limit; rawIndex++) {
        const QChar c = rawString.at(rawIndex);
        if (isLineEnd(c)) {
            // On to the next line, whatever makes the break ("  " or "\\" before it).
            const qsizetype end = mdString.indexOf(u'\n', mdIndex);
            mdIndex = end < 0 ? mdIndex : end + 1;
            continue;
        }
        while (mdIndex < mdString.length() && c != mdString.at(mdIndex) && !(c == u' ' && isLineEnd(mdString.at(mdIndex)))) {
            mdIndex++;
        }
        mdIndex++;
    }
    return int(std::min<qsizetype>(mdIndex, mdString.length()));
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
    if (!opensWithoutAsking(url)) {
        Q_EMIT linkNeedsConfirmation(url.toDisplayString(), url.isLocalFile() ? QString() : url.scheme());
        return;
    }
    QDesktopServices::openUrl(url);
}

bool CommandManager::opensWithoutAsking(const QUrl &url)
{
    static const QStringList harmless{u"http"_s, u"https"_s, u"mailto"_s, u"tel"_s, u"marknote"_s};
    const QString scheme = url.scheme().toLower();
    if (scheme.isEmpty()) {
        return true; // (no app opens these)
    }
    if (scheme != u"file"_s) {
        return harmless.contains(scheme) || Config::self()->linkSchemes().contains(scheme);
    }
    // Not on another computer ("file://server/share"), and nothing that runs.
    static const QStringList programs{u"desktop"_s, u"sh"_s,  u"bash"_s, u"run"_s, u"bin"_s, u"appimage"_s, u"jar"_s,  u"py"_s,         u"pl"_s,          u"rb"_s,  u"js"_s,
                                      u"exe"_s,     u"msi"_s, u"bat"_s,  u"cmd"_s, u"com"_s, u"scr"_s,      u"ps1"_s,  u"vbs"_s,        u"lnk"_s,         u"reg"_s, u"deb"_s,
                                      u"rpm"_s,     u"apk"_s, u"flatpak"_s, u"flatpakref"_s, u"flatpakrepo"_s, u"kwinscript"_s, u"plasmoid"_s};
    const QFileInfo file(url.toLocalFile());
    return url.host().isEmpty() && file.exists() && (file.isDir() || (!file.isExecutable() && !programs.contains(file.suffix().toLower())));
}

void CommandManager::openLink(const QString &address, bool always)
{
    const QUrl url(address);
    const QString scheme = url.scheme().toLower();
    if (always && !scheme.isEmpty() && scheme != u"file"_s) {
        QStringList schemes = Config::self()->linkSchemes();
        if (!schemes.contains(scheme)) {
            Config::self()->setLinkSchemes(schemes << scheme);
            Config::self()->save();
        }
    }
    QDesktopServices::openUrl(url);
}
