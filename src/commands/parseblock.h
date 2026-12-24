// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef PARSEBLOCK_H
#define PARSEBLOCK_H

#include "mdtreemodel/mdtreemodel.h"
#include <QUndoCommand>

#include <memory>

class ParseBlockCommand : public QUndoCommand
{
public:
    ParseBlockCommand(TreeItem *block, const QString &text, MDTreeModel *model, QUndoCommand *parent = nullptr);
    ~ParseBlockCommand();

    /// The block was not being edited (a picture): the caret does not go there when this is undone.
    void leaveCaret()
    {
        m_caret = false;
    }

    void undo() override;
    void redo() override;

    static constexpr int Id = 1;
    int id() const override;
    /// Whether it parses @p text, just typed in @p block.
    bool parses(const TreeItem *block, const QString &text) const;
    /// This command, already done, for the one that typed the text (EditTextCommand).
    std::unique_ptr<ParseBlockCommand> done() const;

private:
    ParseBlockCommand() = default;

    MDTreeModel *m_model = nullptr;
    QString m_text;
    QString m_unparsedBefore; ///< what was typed in the block and not parsed yet (null: nothing)
    TreeItem *m_originalParent = nullptr;
    int m_originalRow = 0;
    TreeItem *m_originalBlock = nullptr;
    QList<TreeItem *> m_newBlocks;
    /// The text stays text (or a heading one): its block gets what was parsed, instead of a new one in its place.
    bool m_inPlace = false;
    bool m_caret = true;
    bool m_firstTime = true;
};

#endif // PARSEBLOCK_H
