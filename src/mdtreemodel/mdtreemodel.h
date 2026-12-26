// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef MDTREEMODEL_H
#define MDTREEMODEL_H

#include <QJsonObject>
#include "mdoptions/mdoptions.h"
#include "treeitem.h"
#include <QAbstractItemModel>
#include <QPointer>
#include <QtQmlIntegration/qqmlintegration.h>
#include <md4qt/doc.h>
#include <memory>
#include <optional>

class MDTreeModel : public QAbstractItemModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QVariantList selectedIndices READ selectedIndices WRITE setSelectedIndices NOTIFY selectedIndicesChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY hasSelectionChanged)
    Q_PROPERTY(TreeItem *searchMatchedBlock READ searchMatchedBlock NOTIFY searchMatchedBlockChanged)
    /// The current Find match in searchMatchedBlock: {term, occurrence (in the block), mdStart, mdEnd}.
    Q_PROPERTY(QVariantMap searchMatch READ searchMatch NOTIFY searchMatchedBlockChanged)
    /// Comments and suggested edits (docs/review.md): the last text selection in
    /// a block being edited, as offsets into toMarkdown(): {valid, from, to, quote, snapshot}.
    Q_PROPERTY(QVariantMap reviewSelection READ reviewSelection NOTIFY reviewSelectionChanged)
    /// Ids of the note's resolved comment threads (their anchors are not highlighted).
    Q_PROPERTY(QStringList resolvedComments READ resolvedComments NOTIFY reviewChanged)

public:
    enum Roles {
        BlockRole = Qt::UserRole + 1,
        BlockTypeRole,
    };

    explicit MDTreeModel(QObject *parent = nullptr);

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex indexFromItem(TreeItem *item) const;

    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void markDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight);
    void setDocument(const QSharedPointer<MD::Document> &document);
    /// Whether a document was set (an async load has finished).
    bool isLoaded() const { return m_loaded; }
    bool isEmpty() const;

public:
    void childAddBegin(TreeItem *parent, int row);
    void childAddBegin(TreeItem *parent, int rowStart, int rowEnd);
    void childAddEnd();
    void childRemoveBegin(TreeItem *parent, int row);
    void childRemoveBegin(TreeItem *parent, int rowStart, int rowEnd);
    void childRemoveEnd();
    void childMoveBegin(TreeItem *parent, int rowStart, int rowEnd, TreeItem *newParent, int newRowStart);
    void childMoveEnd();
    void childModified(TreeItem *parent, int rowStart, int rowEnd);
    Q_INVOKABLE void setItemMD(TreeItem *block, const QString &md);
    Q_INVOKABLE void setItemTableMD(TreeItem *block, int row, int col, const QString &md);
    Q_INVOKABLE void setTableCellMD(TreeItem *block, int row, int col, const QString &markdown);
    void setTodoMD(TreeItem *block, const QString &markdown);
    Q_INVOKABLE void setItemCode(TreeItem *block, const QString &code, const QString &lang);

    void insertRowInTable(TreeItem *block, int row, QSharedPointer<MD::TableRow> rowToInsert = nullptr, const QList<QString> &unparsedRowData = {});
    void insertColInTable(TreeItem *block, int col, const QList<QSharedPointer<MD::TableCell>> &colToInsert = {}, const QList<QString> &unparsedColData = {});
    void removeRowFromTable(TreeItem *block, int row);
    void removeColFromTable(TreeItem *block, int col);

    void insertItem(TreeItem *parent, int row, TreeItem *child);
    /// Blocks made for a step of the undo history, which may never be shown (a text that was only parsed,
    /// a step that was not needed after all): they go with the note's blocks, instead of never.
    void own(const QList<TreeItem *> &blocks);
    void insertItems(TreeItem *parent, int row, const QList<TreeItem *> &children);
    void removeItem(TreeItem *parent, int row);
    void removeItems(TreeItem *parent, int row, int count);
    void moveItem(TreeItem *item, TreeItem *newParent, int targetRow);
    void moveItems(TreeItem *sourceParent, int sourceRow, int count, TreeItem *destinationParent, int destinationChild);
    TreeItem *takeItem(TreeItem *parent, int row);
    QList<TreeItem *> takeItems(TreeItem *parent, int row, int count);
    /// The number of the first item of a numbered list; -1 for anything else.
    static int firstNumber(TreeItem *list);
    /// Numbers the items of a numbered list from @p first (firstNumber() before a change) on.
    void numberList(TreeItem *list, int first);
    void updateListNumbers(TreeItem *list, bool reset = false);

    /// Puts @p item in the place of the document's item of @p block, which holds the same blocks (a quote that becomes a callout).
    void replaceContainer(TreeItem *block, const QSharedPointer<MD::Item> &item);

    /// Folds or opens a toggle, or a callout that can be folded (docs/callouts.md). No edit:
    /// it is remembered for the note on this device.
    Q_INVOKABLE void setFolded(TreeItem *callout, bool folded);
    /// Opens what is folded around @p block.
    Q_INVOKABLE void reveal(TreeItem *block);
    /// Opens what is folded around the comment or suggestion @p id.
    Q_INVOKABLE void revealReviewId(const QString &id);
    /// While true, callouts put in come from elsewhere (a sync) and are folded as they were left, or as the file
    /// says; others are made here, and open.
    void setFoldsFromElsewhere(bool on) { m_foldsFromElsewhere = on; }

    Q_INVOKABLE void requestFocus(TreeItem *block, int cursorPos = -1);
    Q_INVOKABLE void requestFocusOnTable(TreeItem *block, int row, int column, int cursorPos = -1);
    Q_INVOKABLE void setFocusedBlock(TreeItem *block, int cursorPos);
    Q_INVOKABLE void setFocusedBlockToTable(TreeItem *block, int row, int column, int cursorPos);
    Q_INVOKABLE TreeItem *focusedBlock() const;
    Q_INVOKABLE int focusedBlockCursorPos() const;
    Q_INVOKABLE int focusedTableRow() const;
    Q_INVOKABLE int focusedTableColumn() const;

    QVariantList selectedIndices() const;
    void setSelectedIndices(const QVariantList &indices);
    Q_INVOKABLE QList<TreeItem *> selectedBlocks() const;
    Q_INVOKABLE void selectBlock(TreeItem *block);
    /// Shift+click on a block's handle: selects the items from the selection's
    /// first one to this one (list items: whole items, same list).
    Q_INVOKABLE void extendSelection(TreeItem *block);
    /// A drag with the mouse: selects what is between two blocks, them included. Of a list, quote or callout
    /// that is only partly in between, those of its items or blocks that are.
    Q_INVOKABLE void selectBetween(TreeItem *from, TreeItem *to);
    /// Ctrl+click on a block's handle: adds it to the selection or takes it out.
    Q_INVOKABLE void toggleSelection(TreeItem *block);
    /// Whether the block, or a block holding it (its list item), is selected.
    Q_INVOKABLE bool isInSelection(TreeItem *block) const;
    Q_INVOKABLE void selectAll(bool includeTitle = false);
    /// The row of the top-level block holding @p block (-1 if none).
    Q_INVOKABLE int topLevelRow(TreeItem *block) const;
    /// What Shift and the arrows go over, one after the other: the blocks, of a list its items, of a quote or
    /// callout what is in it. The number of the first (or last) one that @p block is, or has in it (-1 if none).
    Q_INVOKABLE int lineOf(TreeItem *block, bool last = false) const;
    Q_INVOKABLE TreeItem *lineAt(int number) const;
    /// The first or last line that is selected.
    Q_INVOKABLE TreeItem *selectedLine(bool last) const;
    /// Selects from @p anchor to the line that is @p steps on from @p cursor (or the note's first or last), or to the
    /// next one that changes what is selected (an item is selected with those under it). Returns that line.
    Q_INVOKABLE TreeItem *extendLines(TreeItem *anchor, TreeItem *cursor, int steps);
    /// The first or last block with text in a block (itself, if it has text).
    static TreeItem *edgeTextOf(TreeItem *item, bool last);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void clearFocus();

    bool hasSelection() const;
    Q_INVOKABLE bool isBlockSelected(TreeItem *block) const;

    Q_INVOKABLE TreeItem *searchMatchedBlock() const;
    void setSearchMatchedBlock(TreeItem *block);
    QVariantMap searchMatch() const;
    /// Sets the matched block and the match in it (notifies even for the same block).
    void setSearchMatch(TreeItem *block, const QVariantMap &match);

    Q_INVOKABLE QString toMarkdown() const;
    Q_INVOKABLE bool saveToFile(const QUrl &fileUrl);
    bool saveToFile(const QString &filePath, QString *error = nullptr);
    TreeItem *rootItem() const;

    /// Remembers a selection (@p start to @p end in @p text, the markdown of
    /// @p block as typed) as offsets into the whole note. False when it cannot be placed.
    Q_INVOKABLE bool setReviewSelection(TreeItem *block, const QString &text, int start, int end);
    /// The same later, when it is asked for (reviewSelection): it writes out the note twice, and the caret moves often.
    Q_INVOKABLE void holdReviewSelection(TreeItem *block, const QString &text, int start, int end);
    Q_INVOKABLE void clearReviewSelection();
    QVariantMap reviewSelection();
    /// Asks the block being edited to report its selection now (before a review action).
    Q_INVOKABLE void flushReviewSelection();
    /// Text typed in the last moments, not in the model yet, goes in (editsFlushRequested).
    void flushEdits();
    /// The Markdown of blocks as they are now (what was typed in them and is not parsed yet, too), in the
    /// order of the note. Blocks in others among them, or no longer in the note, are left out.
    QString markdownOf(const QList<TreeItem *> &blocks) const;
    /// Puts what @p with holds (text of the same kind) in @p block, and the other way round: the block stays,
    /// and so does what points at it (a selection, a menu, its text field).
    void swapText(TreeItem *block, TreeItem *with);
    /// Another block is in the place of a selected one.
    void replaceSelected(TreeItem *old, const QList<TreeItem *> &now);
    QStringList resolvedComments() const;
    /// The review data line's text (empty when the note has none).
    Q_INVOKABLE QString reviewData() const;
    /// Suggesting mode: who made suggestion @p id, typed in a block being edited
    /// (its markers are in that block's text). Part of the note's review data from
    /// now on (toMarkdown, reviewData), without rebuilding the review block.
    Q_INVOKABLE void addPendingSuggestion(const QString &id, const QString &author, const QString &time);
    /// Re-reads the review data (after the review block changed).
    Q_INVOKABLE void refreshReview();
    /// The row of the top-level block holding the markers with @p id, or -1.
    Q_INVOKABLE int rowOfReviewId(const QString &id) const;

Q_SIGNALS:
    void modelEmpty();
    void focusRequested(TreeItem *block, int cursorPosition);
    void focusRequestedOnTable(TreeItem *block, int row, int column, int cursorPosition);
    void selectedIndicesChanged();
    void hasSelectionChanged();
    void selectedBlocksChanged();
    void searchMatchedBlockChanged();
    void reviewSelectionChanged();
    void reviewChanged();
    void reviewSelectionFlushRequested();
    /// The block being edited puts what was just typed into the model now.
    void editsFlushRequested();

private:
    bool m_loaded = false;
    QJsonObject m_pendingSuggestions; ///< id → {author, time} (addPendingSuggestion)
    QJsonObject withPending(QJsonObject data) const;
    std::unique_ptr<TreeItem> m_rootItem;
    TreeItem *m_focusedBlock = nullptr;
    int m_focusedBlockCursorPos = -1;
    int m_focusedTableRow = -1;
    int m_focusedTableColumn = -1;

    TreeItem *m_searchMatchedBlock = nullptr;
    QVariantMap m_searchMatch;
    QList<TreeItem *> m_selectedBlocksList;
    QVariantMap m_reviewSelection;
    struct HeldSelection {
        QPointer<TreeItem> block;
        QString text;
        int start = 0;
        int end = 0;
    };
    std::optional<HeldSelection> m_heldSelection;
    QStringList m_resolvedComments;

    /// Settles what is folded of @p items (all of the note's when it is shown): as remembered, or as the file says.
    void settleFolds(const QList<TreeItem *> &items);
    void rememberFolds();
    /// The callouts of the note that can be folded, with what each is remembered by.
    QList<std::pair<TreeItem *, QString>> foldables() const;
    QHash<QString, bool> m_folds; ///< what is folded, by those keys
    bool m_foldsFromElsewhere = false;
};

#endif // MDTREEMODEL_H
