// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "parseblock.h"

ParseBlockCommand::ParseBlockCommand(TreeItem *block, const QString &text, MDTreeModel *model, QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_model(model)
    , m_text(text)
    , m_unparsedBefore(block->unparsedMarkdown())
    , m_originalParent(block->parent())
    , m_originalRow(block->row())
    , m_originalBlock(block)
    , m_firstTime(true)
{
    m_newBlocks = TreeItem::fromMarkdownFor(block, text);
    if (m_newBlocks.empty()) {
        m_newBlocks.append(TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, block->doc()));
    }
    m_model->own(m_newBlocks);
    const auto type = block->type();
    m_inPlace = m_newBlocks.size() == 1 && m_newBlocks.first()->type() == type
        && (type == MDOptions::ElementType::Paragraph || type == MDOptions::ElementType::Heading);
}

ParseBlockCommand::~ParseBlockCommand()
{
}

int ParseBlockCommand::id() const
{
    return Id;
}

bool ParseBlockCommand::parses(const TreeItem *block, const QString &text) const
{
    return block == m_originalBlock && text == m_text;
}

std::unique_ptr<ParseBlockCommand> ParseBlockCommand::done() const
{
    std::unique_ptr<ParseBlockCommand> same(new ParseBlockCommand);
    same->m_model = m_model;
    same->m_text = m_text;
    same->m_unparsedBefore = m_unparsedBefore;
    same->m_originalParent = m_originalParent;
    same->m_originalRow = m_originalRow;
    same->m_originalBlock = m_originalBlock;
    same->m_newBlocks = m_newBlocks;
    same->m_inPlace = m_inPlace;
    same->m_caret = m_caret;
    same->m_firstTime = false;
    return same;
}

void ParseBlockCommand::undo()
{
    if (m_inPlace) {
        m_originalBlock->swapUnparsedMarkdown(m_unparsedBefore);
        m_model->swapText(m_originalBlock, m_newBlocks.first());
        if (m_caret) {
            m_model->requestFocus(m_originalBlock);
        }
        return;
    }
    for (int i = 0; i < m_newBlocks.size(); i++) {
        m_model->takeItem(m_originalParent, m_originalRow);
    }

    m_originalBlock->setUnparsedMarkdown(m_unparsedBefore);
    m_model->insertItem(m_originalParent, m_originalRow, m_originalBlock);

    m_model->requestFocus(m_originalBlock);
}

void ParseBlockCommand::redo()
{
    if (m_inPlace) {
        m_originalBlock->swapUnparsedMarkdown(QString());
        m_model->swapText(m_originalBlock, m_newBlocks.first());
        if (!std::exchange(m_firstTime, false) && m_caret) {
            m_model->requestFocus(m_originalBlock);
        }
        return;
    }
    m_model->takeItem(m_originalParent, m_originalRow);

    int offset = m_originalRow;
    for (auto block : m_newBlocks) {
        m_model->insertItem(m_originalParent, offset++, block);
    }
    m_model->replaceSelected(m_originalBlock, m_newBlocks);

    if (!m_firstTime) {
        m_model->requestFocus(m_newBlocks.first());
    } else {
        m_firstTime = false;
    }
}
