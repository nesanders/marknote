// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "toggletaskitem.h"

ToggleTaskItemCommand::ToggleTaskItemCommand(TreeItem *listItem, MDTreeModel *model, QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_listItem(listItem)
    , m_model(model)
{
    if (auto md = m_listItem->itemAs<MD::ListItem>()) {
        m_wasTask = md->isTaskList();
        m_wasChecked = md->isChecked();
    }
}

void ToggleTaskItemCommand::set(bool task, bool checked)
{
    auto md = m_listItem->itemAs<MD::ListItem>();
    if (!md) {
        return;
    }
    md->setTaskList(task);
    md->setChecked(task && checked);
    if (TreeItem *list = m_listItem->parent()) {
        m_model->childModified(list, m_listItem->row(), m_listItem->row());
    }
}

void ToggleTaskItemCommand::redo()
{
    set(!m_wasTask, false);
}

void ToggleTaskItemCommand::undo()
{
    set(m_wasTask, m_wasChecked);
}
