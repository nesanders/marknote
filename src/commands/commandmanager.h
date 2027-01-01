// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef COMMANDMANAGER_H
#define COMMANDMANAGER_H

#include "mdtreemodel/mdtreemodel.h"
#include <QHash>
#include <functional>
#include <QObject>
#include <QPointer>
#include <QUndoStack>
#include <QtQmlIntegration/qqmlintegration.h>

class CommandManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(MDTreeModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY canUndoChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY canRedoChanged)
    /// Viewing mode: edits are refused (comments still go through applyReview,
    /// and a linked Google Doc still syncs through replaceNote).
    Q_PROPERTY(bool readOnly READ readOnly WRITE setReadOnly NOTIFY readOnlyChanged)

public:
    CommandManager(QObject *parent = nullptr);
    ~CommandManager();

    MDTreeModel *model() const;
    Q_INVOKABLE void setModel(MDTreeModel *model);

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    bool canUndo() const;
    bool canRedo() const;
    bool readOnly() const;
    void setReadOnly(bool readOnly);

    Q_INVOKABLE void editText(TreeItem *block, const QString &oldText, const QString &newText, int oldCursorPosition, int newCursorPosition);
    Q_INVOKABLE void editCode(TreeItem *block,
                              const QString &oldText,
                              const QString &newText,
                              int oldCursorPosition,
                              int newCursorPosition,
                              const QString &oldLanguage,
                              const QString &newLanguage);
    Q_INVOKABLE void
    editTableCellText(TreeItem *block, int row, int column, const QString &oldText, const QString &newText, int oldCursorPosition, int newCursorPosition);
    Q_INVOKABLE void parseBlock(TreeItem *block, const QString &text);
    /// Makes an empty paragraph into another kind of block, with the caret where typing goes on: in the block, or below
    /// one without text.
    Q_INVOKABLE void makeBlock(TreeItem *block, const QString &markdown);
    /// Whether @p block was just made so (once: the block asks when it is drawn, to take the caret).
    Q_INVOKABLE bool takesCaret(TreeItem *block);

    Q_INVOKABLE void insertRowInTable(TreeItem *block, int index = -1);
    Q_INVOKABLE void insertColInTable(TreeItem *block, int index = -1);
    Q_INVOKABLE void deleteRowInTable(TreeItem *block, int row);
    Q_INVOKABLE void deleteColumnInTable(TreeItem *block, int col);

    Q_INVOKABLE void splitBlock(TreeItem *block, const QString &text, int splitIndex);
    Q_INVOKABLE void
    splitCode(TreeItem *block, const QString &oldText, const QString &text, int cursorPosition, const QString &oldLanguage, const QString &language);
    Q_INVOKABLE void insertParagraphBelow(TreeItem *block, const QString &text);
    /// For a click below the last block: focus it if it is an empty paragraph, else add one after it.
    Q_INVOKABLE void focusEndOfDocument();
    /// Where Insert menu blocks go: below the focused block, else the last selected one, else the last block.
    Q_INVOKABLE TreeItem *insertionTarget() const;
    /// Whether a block is (still) in the open note. A text field can outlive its block for a moment (it was
    /// merged, split or synced away, or the note reloaded): what it does then is no edit of the note.
    Q_INVOKABLE bool isInNote(TreeItem *block) const;
    /// Ctrl+J in the text of a block (joinlines.h): {text, from, to}.
    Q_INVOKABLE QVariantMap joinedLines(const QString &text, int from, int to) const;
    /// Makes one line of the lines of each paragraph in some blocks.
    Q_INVOKABLE void joinLinesOf(const QList<TreeItem *> &blocks);
    /// Another case (0 upper, 1 lower, 2 each word's first letter) for text, or for the word at the caret (words.h): {text, from, to}.
    /// @p markdown: what is no text in it stays (all of it is in code).
    Q_INVOKABLE QVariantMap changedCase(const QString &text, int from, int to, int how, bool markdown) const;
    Q_INVOKABLE void changeCaseOf(const QList<TreeItem *> &blocks, int how);
    /// Colours all of the text in some blocks (docs/colors.md). @p look: {color} and/or {back}, a name of the palette or "" for none; empty: the one used last, or none where it is that already.
    Q_INVOKABLE void colorOf(const QList<TreeItem *> &blocks, const QVariantMap &look);
    /// The look of all of the text in some blocks (ColorHelper::lookOf).
    Q_INVOKABLE QVariantMap lookOf(const QList<TreeItem *> &blocks) const;
    /// The picture a text is (docs/images.md): {alt, width (0: its own), caption}; empty when it is anything else.
    Q_INVOKABLE QVariantMap pictureOf(const QString &markdown) const;
    /// Another width and caption for the picture a block is. One undo step.
    Q_INVOKABLE void setPicture(TreeItem *block, int width, const QString &caption);
    /// The words of a text (words.h), or of a part of it.
    Q_INVOKABLE int wordsIn(const QString &markdown, int from = 0, int to = -1) const;
    /// What can be made of a block with turnInto (turninto.h), and what it is of that (empty: it stays what it is).
    Q_INVOKABLE QStringList blockKinds() const;
    Q_INVOKABLE QString blockKind(TreeItem *block) const;
    /// Makes another kind of block of a block (a list item: of the item). One undo step.
    Q_INVOKABLE bool turnInto(TreeItem *block, const QString &kind);
    /// Puts a copy of blocks below them, with the caret at @p position in that of @p focused, or with the copies selected.
    Q_INVOKABLE void duplicateBlocks(const QList<TreeItem *> &blocks, TreeItem *focused, int position);
    /// Moves blocks next to each other one place up (delta < 0) or down (> 0) among their siblings. They stay selected.
    Q_INVOKABLE bool moveBlocksBy(const QList<TreeItem *> &blocks, int delta);
    /// A link to a block: its first words (turninto.h), and the block they are of, or null.
    Q_INVOKABLE QString blockSlug(TreeItem *block) const;
    Q_INVOKABLE TreeItem *blockOfSlug(const QString &slug) const;
    /// The text of a heading, without Markdown; empty for any other block.
    Q_INVOKABLE QString headingText(TreeItem *block) const;
    /// A paragraph with @p text in place of blocks.
    Q_INVOKABLE void typeOverBlocks(const QList<TreeItem *> &blocks, const QString &text);
    /// Removes blocks, and puts the caret at the end of the text above them (or in what is below); with
    /// @p onward (Ctrl+K, as in Kate) in what is below first.
    Q_INVOKABLE void deleteBlocks(const QList<TreeItem *> &blocks, bool onward = false);
    /// An empty paragraph in place of a block, with the caret in it.
    Q_INVOKABLE void replaceWithParagraph(TreeItem *block);
    /// Whether the block right above is an empty line (Backspace removes that, not the heading below it).
    Q_INVOKABLE bool isEmptyAbove(TreeItem *block) const;
    Q_INVOKABLE void mergeWithPreviousBlock(TreeItem *block, const QString &text);
    Q_INVOKABLE void transformToBlockquote(TreeItem *block, int level, const QString &text);
    /// Callouts and toggles (docs/callouts.md). Puts @p block, with @p text, in a new one of type @p word
    /// ("NOTE", "toggle"): a toggle has it for its title. @p fold: "-", "+" or empty.
    Q_INVOKABLE void transformToCallout(TreeItem *block, const QString &word, const QString &fold, const QString &text);
    /// Another type for a callout, or for a quote to become one.
    Q_INVOKABLE void setCalloutType(TreeItem *callout, const QString &word);
    /// Whether a callout can be folded (it gets a title then).
    Q_INVOKABLE void setCalloutFoldable(TreeItem *callout, bool on);
    /// Takes the box or the toggle away; what is in it stays.
    Q_INVOKABLE void removeCallout(TreeItem *callout);
    /// The callout or toggle @p block is the title of, or null.
    Q_INVOKABLE TreeItem *calloutOfTitle(TreeItem *block) const;
    /// Enter in a title: on to the content; in a folded toggle to a new one below; an empty toggle goes.
    Q_INVOKABLE void splitCalloutTitle(TreeItem *block, const QString &text, int splitIndex);
    /// Folds or opens the innermost one around @p block that can be; false when there is none.
    Q_INVOKABLE bool toggleFold(TreeItem *block);
    Q_INVOKABLE void transformToList(TreeItem *block, bool isOrdered, int startNumber, const QString &text);
    Q_INVOKABLE void transformToChecklist(TreeItem *block, bool isChecked, const QString &text);
    Q_INVOKABLE void toggleCheckbox(TreeItem *block);
    /// Replace a to-do block's markdown (docs/todo.md), undoably.
    Q_INVOKABLE void editTodo(TreeItem *block, const QString &markdown);
    /// Replace a database block's markdown (docs/database.md), undoably.
    Q_INVOKABLE void editDatabase(TreeItem *block, const QString &markdown);
    /// Replace two to-do blocks' markdown (an item dragged from one to the other), as one undo step.
    Q_INVOKABLE void editTodos(TreeItem *first, const QString &firstMarkdown, TreeItem *second, const QString &secondMarkdown);
    /// Replace the markdown of several to-do blocks and action cards (docs/todo.md, "Actions") as one undo step.
    /// Blocks whose markdown is the same already are left alone. False when something does not apply (nothing is changed then).
    Q_INVOKABLE bool editBlocks(const QList<TreeItem *> &blocks, const QStringList &markdowns, const QString &label = QString());
    /// Several edits (including blocks inserted meanwhile) as one undo step.
    Q_INVOKABLE void beginMacro(const QString &label);
    Q_INVOKABLE void endMacro();
    /// The top-level checklist @p block is in, if it can become a to-do block.
    Q_INVOKABLE TreeItem *checklistForTodo(TreeItem *block) const;
    /// Turn the checklist @p block is in into a to-do block.
    Q_INVOKABLE void makeTodoBlock(TreeItem *block);
    /// Insert @p markdown (e.g. an attachment paragraph) as new block(s) below @p block, as one undo step.
    Q_INVOKABLE void insertBlockBelow(TreeItem *block, const QString &markdown);
    Q_INVOKABLE void splitListItem(TreeItem *block, const QString &text, int splitIndex);
    Q_INVOKABLE void changeListType(TreeItem *block, int listType);
    Q_INVOKABLE bool isListItem(TreeItem *block) const;
    Q_INVOKABLE bool canDeIndentListItem(TreeItem *block) const;
    Q_INVOKABLE bool deIndentListItem(TreeItem *block, int cursorPosition);
    Q_INVOKABLE bool canIndentListItem(TreeItem *block) const;
    Q_INVOKABLE void indentListItem(TreeItem *block, int cursorPosition);
    Q_INVOKABLE bool convertToParagraph(TreeItem *block, int cursorPosition);
    Q_INVOKABLE bool moveOutsideBlockquote(TreeItem *block, int cursorPosition);
    Q_INVOKABLE void moveBlock(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex);
    /// Moves a list item (or its text) to targetParent/targetIndex, then
    /// indents (levelDelta > 0) or outdents it: one undo step.
    Q_INVOKABLE void moveListItem(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex, int levelDelta);
    /// Moves several blocks (list items: whole items) together, in document
    /// order, to targetParent/targetIndex: one undo step.
    Q_INVOKABLE void moveBlocks(const QList<TreeItem *> &blocks, TreeItem *targetParent, int targetIndex);
    /// Forward Delete at the end of a block: pulls the next text block up into
    /// it (a list item's sub-items move under this one). False if there is none.
    Q_INVOKABLE bool mergeWithNextBlock(TreeItem *block, const QString &text);
    /// Turns the list item of @p block into a checklist item or back into a bullet.
    Q_INVOKABLE bool toggleTaskItem(TreeItem *block);
    /// Whether the list item of @p block is a checklist item.
    Q_INVOKABLE bool isTaskItem(TreeItem *block) const;
    /// The kind of list the text block @p block is in: -1 none, 0 numbered,
    /// 1 bulleted, 2 checklist (a task item, however its list is marked).
    Q_INVOKABLE int listKind(TreeItem *block) const;
    /// Moves @p block (a list item: the whole item) one place up (delta < 0) or
    /// down (delta > 0) among its siblings: one undo step. False at the first
    /// or last place.
    Q_INVOKABLE bool moveBlockBy(TreeItem *block, int delta);
    Q_INVOKABLE bool isValidMove(TreeItem *sourceBlock, TreeItem *targetParent, int targetIndex);

    /// Applies a review operation (docs/review.md: comment, reply, resolve,
    /// reopen, deleteComment, suggest, accept, reject, acceptAll, rejectAll) to
    /// the note, as one undo step. comment and suggest take their range from
    /// the model's reviewSelection. Returns false when it does not apply.
    Q_INVOKABLE bool applyReview(const QVariantMap &op);
    /// The suggestions (their refs: ids, or "@" and the start for one without
    /// an id) whose markers overlap the selection: the selected blocks, else
    /// the text selected in the block being edited (reviewSelection).
    Q_INVOKABLE QStringList suggestionsInSelection() const;
    /// Accepts or rejects these suggestions (suggestionsInSelection) as one undo step.
    Q_INVOKABLE bool resolveSuggestions(const QStringList &refs, bool accept);

    enum class ReplaceResult {
        Applied,
        Stale, ///< the note is no longer @p expected
        Busy, ///< it would replace the block being edited: try again later
    };
    /// Replaces the whole note (toMarkdown()) with @p markdown as one undo step,
    /// if it still is @p expected, only re-creating the blocks that changed.
    /// @p parsed: @p markdown parsed beforehand (TreeItem::parseMarkdown, off the main thread), or null.
    ReplaceResult replaceNote(const QString &expected, const QString &markdown, const QString &label, const QSharedPointer<MD::Document> &parsed = {});
    /// Version History: replace the open note @p notePath with @p markdown as
    /// one undo step. False if that note is not the one open here (or a block
    /// being edited is in the way); the caller then rewrites the file.
    Q_INVOKABLE bool restoreNote(const QString &notePath, const QString &markdown);

    Q_INVOKABLE void removeBlocks(const QList<TreeItem *> &blocks);
    /// Replace @p block with @p markdown (parsed into blocks), as one undo step.
    /// @p showStart: the caret at its start, so that a long one is not shown from its end.
    Q_INVOKABLE void replaceBlock(TreeItem *block, const QString &markdown, bool showStart = false);
    Q_INVOKABLE QString blocksToMarkdown(const QList<TreeItem *> &blocks) const;
    /// The Markdown of blocks to copy; pasted again (isCopiedBlocks) they are blocks, not text.
    Q_INVOKABLE QString copyBlocks(const QList<TreeItem *> &blocks);
    Q_INVOKABLE bool isCopiedBlocks(const QString &markdown) const;
    /// Blocks into the text of @p block, between @p before and @p after; false where only text can go.
    Q_INVOKABLE bool pasteBlocks(TreeItem *block, const QString &before, const QString &after, const QString &markdown);
    /// Blocks in place of blocks.
    Q_INVOKABLE void pasteOverBlocks(const QList<TreeItem *> &blocks, const QString &markdown);
    Q_INVOKABLE bool saveFile(const QUrl &fileUrl);

    Q_INVOKABLE void moveToPreviousBlock(TreeItem *block, const QString &currentText, int cursorPosition);
    Q_INVOKABLE void moveToNextBlock(TreeItem *block, const QString &currentText, int cursorPosition);

    Q_INVOKABLE void moveToLeftTableCell(TreeItem *block, int row, int column);
    Q_INVOKABLE void moveToRightTableCell(TreeItem *block, int row, int column);
    Q_INVOKABLE void moveToTopTableCell(TreeItem *block, int row, int column, int cursorPosition);
    Q_INVOKABLE void moveToBottomTableCell(TreeItem *block, int row, int column, int cursorPosition, bool createParagraphBelow = false);

    Q_INVOKABLE bool autoTransform(TreeItem *block, const QString &text, int cursorPosition, int index);

    Q_INVOKABLE int getCursorInMdString(const QString &rawString, const QString &mdString, int index);

    /// Where files dropped at a block go: a new one with nothing in it becomes them.
    enum FilePlace {
        AboveBlock,
        BelowBlock,
        IntoBlock,
    };
    Q_ENUM(FilePlace)
    Q_INVOKABLE FilePlace filePlace(TreeItem *block, bool upperHalf) const;
    /// Blocks for the files dropped there, as one step to undo.
    Q_INVOKABLE void placeFiles(TreeItem *block, const QString &markdown, FilePlace place);
    Q_INVOKABLE void handleLink(const QString &linkString);
    /// Whether a link opens without asking: web and mail addresses, the kinds the user allowed, and files that
    /// are not programs. A note can come from someone else, and any app can have its own kind of address.
    static bool opensWithoutAsking(const QUrl &url);
    /// Open a link the user was asked about; @p always: its kind from now on without asking.
    Q_INVOKABLE void openLink(const QString &address, bool always = false);

Q_SIGNALS:
    void modelChanged();
    void canUndoChanged();
    void canRedoChanged();
    void readOnlyChanged();
    /// The note was edited (or an edit undone/redone): time to save.
    void contentChanged();
    void internalLinkActivated(const QString &noteName);
    /// @p scheme: the kind of address, empty when only this one can be allowed (a file).
    void linkNeedsConfirmation(const QString &address, const QString &scheme);

private:
    // With @p orTodo, a to-do block is a stop too (the caret moves into its items).
    TreeItem *blockBelowWhichTextGoes(TreeItem *block) const;
    /// The caret at the end of the text of @p block, or of what is in it; below it when that has none (a line, a file's card …).
    void focusEndOf(TreeItem *block);
    /// Backspace or Delete next to a table, code, a line or a card: selects it, or removes it once it is selected.
    void removeObject(TreeItem *object, TreeItem *caretBlock, int cursorPosition);
    /// Backspace or Delete in an empty line next to code or a table: the line goes, the caret goes in there.
    bool leaveEmptyBlock(TreeItem *block, const QString &text, TreeItem *to, bool atEnd);
    TreeItem *getPreviousSibling(TreeItem *block, bool orTodo = false);
    TreeItem *getNextSibling(TreeItem *block, bool orTodo = false);
    /// Whole items, each once, none inside another, in document order.
    static QList<TreeItem *> topmostOf(const QList<TreeItem *> &blocks);
    /// The texts in some blocks, item by item: [text, code or table, its Markdown].
    QList<std::pair<TreeItem *, QString>> textsIn(const QList<TreeItem *> &blocks) const;
    /// Changes the texts in some blocks, in one step to undo.
    void changeTexts(const QList<TreeItem *> &blocks, const QString &name, const std::function<QString(const QString &)> &change);
    /// A list item's first text block stands for the whole item (moves take its checkbox and sub-items).
    static TreeItem *movable(TreeItem *block);
    /// A list item dropped onto another item's text goes before/after that item in its list.
    static void retarget(TreeItem *source, TreeItem *&targetParent, int &targetIndex);

    bool removeBlockquoteIfAtStart(TreeItem *bqBlock, TreeItem *block, int cursorPosition);
    bool removeFromListIfAtStart(TreeItem *block, int cursorPosition);

    QString getBlockText(TreeItem *block) const;

    QUndoStack *currentUndoStack() const;
    void pushCommand(QUndoCommand *command);

    QHash<MDTreeModel *, QUndoStack *> m_undoStacks;
    MDTreeModel *m_model;
    QPointer<TreeItem> m_taking; ///< the database just made, which takes the caret once it is drawn
    bool m_readOnly = false;
    QString m_copiedBlocks;
    bool m_travelling = false; ///< undoing or redoing
    bool m_bypassReadOnly = false; ///< set while a push that viewing mode allows is made
};

#endif // COMMANDMANAGER_H