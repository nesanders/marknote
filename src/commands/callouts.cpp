// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "callouts.h"
#include "calloutblock.h"

using namespace Qt::StringLiterals;

SetCalloutCommand::SetCalloutCommand(TreeItem *quote, const QString &word, const QString &fold, bool titled, bool addTitle, MDTreeModel *model, QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_model(model)
    , m_quote(quote)
    , m_old(quote->item())
    , m_oldFold(quote->foldState())
{
    if (word.isEmpty()) {
        m_new = QSharedPointer<MD::Blockquote>::create();
    } else {
        m_new = QSharedPointer<Callouts::Item>::create(word, fold, titled);
    }
    if (addTitle) {
        m_added = TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, quote->doc());
        m_model->own({m_added});
    }
    const auto was = quote->itemAs<Callouts::Item>();
    m_dropTitle = was && was->titled && !titled && quote->childCount() > 1 && quote->child(0)->data().value(u"md"_s).toString().trimmed().isEmpty();
}

void SetCalloutCommand::redo()
{
    m_model->replaceContainer(m_quote, m_new);
    // Made here: open for whoever makes it.
    m_quote->setFoldState(0);
    if (m_added) {
        m_model->insertItem(m_quote, 0, m_added);
    }
    if (m_dropTitle) {
        m_dropped = m_model->takeItem(m_quote, 0);
    }
}

void SetCalloutCommand::undo()
{
    if (m_dropTitle) {
        m_model->insertItem(m_quote, 0, m_dropped);
    }
    if (m_added) {
        m_model->takeItem(m_quote, 0);
    }
    m_model->replaceContainer(m_quote, m_old);
    m_quote->setFoldState(m_oldFold);
}
