// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "insertitems.h"

InsertItemsCommand::InsertItemsCommand(TreeItem *list, int row, const QList<TreeItem *> &items, MDTreeModel *model, QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_model(model)
    , m_list(list)
    , m_row(row)
    , m_items(items)
{
    m_model->own(m_items);
    const auto like = list->childCount() > 0 ? list->child(0)->itemAs<MD::ListItem>() : nullptr;
    for (TreeItem *item : items) {
        // (A checkbox stays one.)
        if (const auto listItem = item->itemAs<MD::ListItem>(); like && listItem) {
            listItem->setListType(like->listType());
            listItem->setSymbol(like->symbol());
        }
    }
}

void InsertItemsCommand::undo()
{
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        m_model->takeItem(m_list, m_row);
    }
    m_model->updateListNumbers(m_list, false);
    if (TreeItem *above = m_list->child(m_row - 1)) {
        m_model->requestFocus(above, -1);
    }
}

void InsertItemsCommand::redo()
{
    m_model->insertItems(m_list, m_row, m_items);
    m_model->updateListNumbers(m_list, false);
    m_model->requestFocus(MDTreeModel::edgeTextOf(m_items.last(), true), -1);
}
