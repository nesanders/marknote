// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "actionblock.h"
#include "actionnotes.h"

#include <QObject>
#include <QPointer>

class CommandManager;
class MDTreeModel;
class TreeItem;

/// The to-do blocks of the note being edited as one text, so cards and
/// captures in that note work like those on other notes: its to-do blocks
/// (each as it is in the editor now) with the headings above them. Rebuilt
/// only after the model changed. An edit made on the text is written back to
/// the blocks that changed.
class ActionLive : public QObject
{
    Q_OBJECT

public:
    static ActionLive *of(MDTreeModel *model);

    struct Note {
        QString text;
        QList<TreeItem *> blocks; ///< the to-do blocks, in order
        QStringList mds; ///< their markdown, as in the text
        ActionBlock::IndexPtr index;
    };
    const Note &note();
    /// Writes a new version of note().text back: the blocks that changed (and @p extra blocks with their new markdown) as one undo step.
    bool apply(CommandManager *commands, const QString &newText, const QList<TreeItem *> &extra = {}, const QStringList &extraMds = {});

Q_SIGNALS:
    /// The model changed (to-do blocks may have, too).
    void changed();

private:
    explicit ActionLive(MDTreeModel *model);
    void markDirty();

    QPointer<MDTreeModel> m_model;
    Note m_note;
    bool m_dirty = true;
};

/// What a card (or an /action) does on the notes (docs/todo.md, "Actions"). No
/// UI: the note being edited is a Holder (its file, notebook and live model).
class ActionFlow
{
public:
    struct Holder {
        QString path; ///< the file of the note being edited
        QString notebook;
        MDTreeModel *model = nullptr;
        CommandManager *commands = nullptr;
    };

    struct Resolved {
        enum Status { Ok, NoNote, NoRow, Locked } status = NoNote;
        QString path; ///< the target note's file
        QString title;
        bool inbox = false; ///< the row is in the Inbox's first list
        bool live = false; ///< the target is the note being edited
        QString text; ///< the target's text (live: the to-do blocks as one text)
        ActionBlock::IndexPtr index;
        ActionBlock::RowLoc loc;
        QString place; ///< "Inbox" or "Note title › heading"
    };

    /// Where a row goes: a to-do block of a note, or the Inbox ("path" empty: it does not exist yet).
    struct Dest {
        QString path;
        int block = 0;
        bool inbox = false;
    };

    struct Outcome {
        bool ok = false;
        QString error;
        QString id; ///< the card's new row id and target note id
        QString to;
        QString warning; ///< done, but something is left to look at
    };

    /// What a card points to, read live: a lookup by id, the target parsed once while its file stays the same.
    static Resolved resolve(const Holder &holder, const QString &id, const QString &to);

    /// A card edited its row (tick, due date, text).
    static Outcome edit(const Holder &holder, const QString &id, const QString &to, const ActionBlock::Edit &edit);
    /// Captures a new row; the caller writes the card with the returned id and to when it succeeded.
    static Outcome capture(const Holder &holder, const QString &text, const QString &due, const Dest &dest);
    /// Moves a card's row to another to-do block: the new place first, then the card (@p card, its block in the
    /// note), then the old place, so a failure leaves the row twice, never in none.
    static Outcome move(const Holder &holder, TreeItem *card, const QString &id, const QString &to, const Dest &dest);

    /// The destination list of the notebook, the note being edited as it is now ("Inbox" first).
    /// With a file cache that is up to date this reads nothing.
    static ActionBlock::Destinations destinations(const Holder &holder);
    /// A note's id, made if it has none (the note being edited: its file's front matter).
    static QString ensureNoteId(const QString &path);
};
