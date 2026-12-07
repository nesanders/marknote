// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

/// Makes the note read @p markdown, replacing only the top-level blocks that
/// differ (the unchanged ones at the start and the end stay as they are, so
/// the view keeps its place); in a list that changed, only its items that
/// differ. Used for review changes (docs/review.md), which can touch several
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
    /// Rows replaced in one parent (the root, or a list whose items change).
    struct Part {
        TreeItem *parent = nullptr;
        int row = 0; ///< first replaced row of parent
        QList<TreeItem *> oldBlocks;
        QList<TreeItem *> newBlocks;
    };
    /// Done in this order (each below the ones before it), undone in reverse.
    QList<Part> m_parts;
};
