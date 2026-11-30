// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

/// Makes the note read @p markdown, replacing only the top-level blocks that
/// differ (the unchanged ones at the start and the end stay as they are, so
/// the view keeps its place). Used for review changes (docs/review.md), which
/// can touch several blocks and the review data line in one undo step.
class ReplaceBlocksCommand : public QUndoCommand
{
public:
    ReplaceBlocksCommand(MDTreeModel *model, const QString &markdown, QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

    /// Whether anything changes.
    bool isNoOp() const;
    /// Whether the command replaces this block (it would go away).
    bool replaces(const TreeItem *block) const;

private:
    MDTreeModel *m_model;
    int m_row = 0; ///< first replaced row of the root
    QList<TreeItem *> m_oldBlocks;
    QList<TreeItem *> m_newBlocks;
};
