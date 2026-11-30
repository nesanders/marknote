// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "replaceblocks.h"

#include <algorithm>

#include <QTextStream>

namespace
{
QString itemMarkdown(TreeItem *item)
{
    auto doc = QSharedPointer<MD::Document>::create();
    if (item && item->item()) {
        doc->appendItem(item->item());
    }
    QString markdown;
    QTextStream stream(&markdown);
    MD::SerialiseHelper helper;
    doc->write(stream, &helper);
    return markdown.trimmed();
}
}

ReplaceBlocksCommand::ReplaceBlocksCommand(MDTreeModel *model, const QString &markdown, QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_model(model)
{
    TreeItem *root = model->rootItem();
    // The anchor item (the note's path, for images) is not content: skip it.
    int first = 0;
    while (first < root->childCount() && root->child(first)->item() && root->child(first)->item()->type() == MD::ItemType::Anchor) {
        ++first;
    }
    QList<TreeItem *> old;
    for (int i = first; i < root->childCount(); ++i) {
        old << root->child(i);
    }
    const QList<TreeItem *> fresh = TreeItem::fromMarkdown(markdown, root->doc());

    QStringList oldMd;
    for (TreeItem *b : std::as_const(old)) {
        oldMd << (b->unparsedMarkdown().isNull() ? itemMarkdown(b) : QString()); // a block being typed in is always replaced
    }
    QStringList newMd;
    for (TreeItem *b : fresh) {
        newMd << itemMarkdown(b);
    }
    int prefix = 0;
    while (prefix < old.size() && prefix < fresh.size() && !oldMd.at(prefix).isNull() && oldMd.at(prefix) == newMd.at(prefix)) {
        ++prefix;
    }
    int suffix = 0;
    while (suffix < old.size() - prefix && suffix < fresh.size() - prefix && !oldMd.at(old.size() - 1 - suffix).isNull()
           && oldMd.at(old.size() - 1 - suffix) == newMd.at(fresh.size() - 1 - suffix)) {
        ++suffix;
    }
    m_row = first + prefix;
    m_oldBlocks = old.mid(prefix, old.size() - prefix - suffix);
    m_newBlocks = fresh.mid(prefix, fresh.size() - prefix - suffix);
    for (int i = 0; i < fresh.size(); ++i) {
        if (i < prefix || i >= fresh.size() - suffix) {
            delete fresh.at(i);
        }
    }
}

bool ReplaceBlocksCommand::isNoOp() const
{
    return m_oldBlocks.isEmpty() && m_newBlocks.isEmpty();
}

bool ReplaceBlocksCommand::replaces(const TreeItem *block) const
{
    return std::any_of(m_oldBlocks.cbegin(), m_oldBlocks.cend(), [block](const TreeItem *b) {
        return b == block;
    });
}

void ReplaceBlocksCommand::redo()
{
    if (!m_oldBlocks.isEmpty()) {
        m_model->takeItems(m_model->rootItem(), m_row, m_oldBlocks.size());
    }
    if (!m_newBlocks.isEmpty()) {
        m_model->insertItems(m_model->rootItem(), m_row, m_newBlocks);
    }
    m_model->refreshReview();
}

void ReplaceBlocksCommand::undo()
{
    if (!m_newBlocks.isEmpty()) {
        m_model->takeItems(m_model->rootItem(), m_row, m_newBlocks.size());
    }
    if (!m_oldBlocks.isEmpty()) {
        m_model->insertItems(m_model->rootItem(), m_row, m_oldBlocks);
    }
    m_model->refreshReview();
}
