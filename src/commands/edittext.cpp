// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "edittext.h"

EditTextCommand::EditTextCommand(TreeItem *block,
                                 const QString &oldText,
                                 const QString &newText,
                                 int oldCursorPosition,
                                 int newCursorPosition,
                                 MDTreeModel *model,
                                 QUndoCommand *parent)
    : QUndoCommand(parent)
    , m_model(model)
    , m_block(block)
    , m_oldText(oldText)
    , m_newText(newText)
    , m_oldCursorPosition(oldCursorPosition)
    , m_newCursorPosition(newCursorPosition)
    , m_isFirstTime(true)
{
}

EditTextCommand::~EditTextCommand()
{
}

int EditTextCommand::id() const
{
    return ParseBlockCommand::Id;
}

bool EditTextCommand::mergeWith(const QUndoCommand *other)
{
    const auto *parse = dynamic_cast<const ParseBlockCommand *>(other);
    if (!parse || m_parse || !parse->parses(m_block, m_newText)) {
        return false;
    }
    m_parse = parse->done();
    return true;
}

void EditTextCommand::undo()
{
    if (m_parse) {
        m_parse->undo();
    }
    m_model->setItemMD(m_block, m_oldText);
    m_model->requestFocus(m_block, m_oldCursorPosition);
}

void EditTextCommand::redo()
{
    m_model->setItemMD(m_block, m_newText);

    if (!m_isFirstTime) {
        m_model->requestFocus(m_block, m_newCursorPosition);
    }
    if (m_parse) {
        m_parse->redo();
    }

    m_isFirstTime = false;
}
