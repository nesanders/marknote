// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

/// Makes the note read @p markdown, replacing only the top-level blocks that
/// differ (the ones between two changes stay as they are, so the view keeps
/// its place and little is laid out again); in a list that changed, only its
/// items that differ. In the block being edited only the text changes, where
/// that is enough: its editor and its caret stay. Used for review changes (docs/review.md), which can touch several
/// blocks and the review data line in one undo step, and for Google Docs syncs.
class ReplaceBlocksCommand : public QUndoCommand
{
public:
    /// @p parsed: @p markdown already parsed (TreeItem::parseMarkdown, on a
    /// worker thread), or null to parse it here.
    ReplaceBlocksCommand(MDTreeModel *model, const QString &markdown, QUndoCommand *parent = nullptr, const QSharedPointer<MD::Document> &parsed = {});

    void undo() override;
    void redo() override;

    /// Whether anything changes.
    bool isNoOp() const;
    /// Whether the command replaces this block, or a block holding it (it would go away).
    bool replaces(const TreeItem *block) const;

private:
    MDTreeModel *m_model;
    /// Rows replaced in one parent (the root, or a list whose items change),
    /// or, with @c text, that block's Markdown.
    struct Part {
        TreeItem *parent = nullptr;
        int row = 0; ///< first replaced row of parent
        QList<TreeItem *> oldBlocks = {};
        QList<TreeItem *> newBlocks = {};
        TreeItem *text = nullptr; // the block being edited, when only its text changes
        QString oldText = {}; ///< TreeItem::unparsedMarkdown() before (null: none)
        QString newText = {};
    };
    void compare(TreeItem *parent, int first, const QList<TreeItem *> &fresh);
    void addHunk(TreeItem *parent, int row, QList<TreeItem *> oldBlocks, QList<TreeItem *> newBlocks);
    bool addListItems(TreeItem *list, TreeItem *freshList);
    bool addText(TreeItem *oldBlock, TreeItem *newBlock);
    void setBlockText(TreeItem *block, const QString &text);
    /// Done in this order (each below the ones before it), undone in reverse.
    QList<Part> m_parts;
};
