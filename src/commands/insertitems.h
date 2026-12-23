// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

/// Items into a list; they become bullets or numbers as it has.
class InsertItemsCommand : public QUndoCommand
{
public:
    InsertItemsCommand(TreeItem *list, int row, const QList<TreeItem *> &items, MDTreeModel *model, QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    MDTreeModel *m_model;
    TreeItem *m_list;
    int m_row;
    QList<TreeItem *> m_items;
};
