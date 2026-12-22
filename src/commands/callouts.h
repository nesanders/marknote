// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

/**
 * Makes a quote a callout or toggle, one of these another one, or one a plain
 * quote again (docs/callouts.md). Its blocks stay; it may get an empty title
 * (addTitle), or lose an empty one it does not need any more.
 */
class SetCalloutCommand : public QUndoCommand
{
public:
    /// @p word: its type as it is written ("NOTE", "toggle"), empty for a plain quote.
    /// @p titled: its first block (with @p addTitle: a new one) is its title.
    SetCalloutCommand(TreeItem *quote, const QString &word, const QString &fold, bool titled, bool addTitle, MDTreeModel *model, QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    MDTreeModel *m_model;
    TreeItem *m_quote;
    QSharedPointer<MD::Item> m_old;
    QSharedPointer<MD::Item> m_new;
    int m_oldFold;
    TreeItem *m_added = nullptr;
    bool m_dropTitle = false;
    TreeItem *m_dropped = nullptr;
};
