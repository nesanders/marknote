// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "removeblockscommand.h"

RemoveBlocksCommand::RemoveBlocksCommand(const QList<TreeItem *> &blocks, MDTreeModel *model, QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_model(model)
    , m_blocksToRemove(blocks)
    , m_firstTime(true)
{
}

RemoveBlocksCommand::~RemoveBlocksCommand()
{
}

void RemoveBlocksCommand::redo()
{
    if (m_firstTime) {
        m_firstTime = false;

        QList<TreeItem *> topLevelBlocks;
        for (TreeItem *block : m_blocksToRemove) {
            bool hasAncestor = false;
            for (TreeItem *other : m_blocksToRemove) {
                if (block != other && block->isDescendantOf(other)) {
                    hasAncestor = true;
                    break;
                }
            }
            // (The note's anchor is no block: its links and pictures are found from there.)
            if (!hasAncestor && !topLevelBlocks.contains(block) && block->item() && block->item()->type() != MD::ItemType::Anchor) {
                topLevelBlocks.append(block);
            }
        }

        m_model->clearSelection();

        TreeItem *focused = m_model->focusedBlock();
        if (focused) {
            for (TreeItem *b : topLevelBlocks) {
                if (focused == b || focused->isDescendantOf(b)) {
                    m_model->clearFocus();
                    break;
                }
            }
        }

        for (TreeItem *block : topLevelBlocks) {
            TreeItem *current = block;
            while (current && current->parent()) {
                TreeItem *parent = current->parent();
                int index = current->row();

                Removal r;
                r.item = m_model->takeItem(parent, index);
                r.parent = parent;
                r.index = index;
                m_removals.append(r);

                if (parent->type() == MDOptions::ElementType::List) {
                    m_model->updateListNumbers(parent, false);
                }

                if (parent->childCount() == 0 && parent->parent()) {
                    current = parent;
                } else {
                    break;
                }
            }
        }
    } else {
        m_model->clearSelection();
        for (int i = 0; i < m_removals.size(); ++i) {
            const Removal &r = m_removals[i];
            m_model->takeItem(r.parent, r.index);
            if (r.parent->type() == MDOptions::ElementType::List) {
                m_model->updateListNumbers(r.parent, false);
            }
        }
    }
    // Nothing is left: an empty line to type in.
    TreeItem *root = m_model->rootItem();
    if (root && (m_emptyLine || m_model->isEmpty())) {
        if (!m_emptyLine) {
            m_emptyLine = TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, root->doc());
            m_model->own({m_emptyLine});
        }
        m_model->insertItem(root, root->childCount(), m_emptyLine);
    }
}

void RemoveBlocksCommand::undo()
{
    if (m_emptyLine && m_emptyLine->parent()) {
        m_model->takeItem(m_emptyLine->parent(), m_emptyLine->row());
    }
    for (int i = m_removals.size() - 1; i >= 0; --i) {
        const Removal &r = m_removals[i];
        m_model->insertItem(r.parent, r.index, r.item);
        if (r.parent->type() == MDOptions::ElementType::List) {
            m_model->updateListNumbers(r.parent, false);
        }
    }
    // The caret was in the empty line that is gone again, or other blocks are selected, with these in between perhaps.
    if (const TreeItem *focused = m_model->focusedBlock(); m_model->hasSelection() || (m_emptyLine && focused == m_emptyLine)) {
        m_model->clearFocus();
        for (const Removal &r : std::as_const(m_removals)) {
            m_model->requestFocus(r.item, 0);
            if (m_model->focusedBlock()) {
                break;
            }
        }
    }
}
