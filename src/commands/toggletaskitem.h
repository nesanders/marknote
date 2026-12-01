// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

/// Turns one list item into a checklist item ("- [ ]") or back into a plain
/// bullet, keeping its text, nesting and sub-items.
class ToggleTaskItemCommand : public QUndoCommand
{
public:
    ToggleTaskItemCommand(TreeItem *listItem, MDTreeModel *model, QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    void set(bool task, bool checked);

    TreeItem *m_listItem;
    MDTreeModel *m_model;
    bool m_wasTask = false;
    bool m_wasChecked = false;
};
