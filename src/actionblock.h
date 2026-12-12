// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "todoblock.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

/// Actions and the Inbox (docs/todo.md, "Actions"): a card in one note that is
/// a live view of a row (a to-do item with an id) in a to-do block of another
/// note. Everything here works on note texts as plain strings, with no UI and
/// no files: a port of web/src/actions.js, checked against the same fixtures
/// (src/autotests/data/action.json).
namespace ActionBlock
{
inline constexpr QStringView inboxName = u"Inbox.md";
inline constexpr QStringView inboxTitle = u"Inbox";

// ---------------------------------------------------------------------------
// Row ids

/// A fresh row id (4 characters of a-z0-9; longer only when a note is nearly
/// full of ids). @p rand gives a number in [0, n) (default: the system's).
QString newRowId(const QSet<QString> &taken = {}, const std::function<int(int)> &rand = {});
bool isRowId(const QString &id);

// ---------------------------------------------------------------------------
// The card line

struct Card {
    QString id; ///< the row's id in the target note
    QString to; ///< the target note's front-matter id
    QJsonObject meta; ///< every key of the line, unknown ones too
    int start = 0; ///< line (0-based, in the body)
    int end = 0;
};

/// The card on a line, or nothing.
std::optional<Card> parseCardLine(const QString &line);
/// The line for a card: keys sorted, no spaces, "<" and ">" escaped.
QString cardLine(const QString &id, const QString &to, const QJsonObject &meta = {});
/// The cards in a body (not in code fences), each one line.
QList<Card> findCards(const QString &body);

/// The text with a card's row id and target changed (other keys stay), or nothing when the card is not there.
std::optional<QString> replaceCard(const QString &text, const QString &id, const QString &to, const QString &nextId, const QString &nextTo, int hint = -1);
/// The text without a card's line (and one of the blank lines around it).
std::optional<QString> removeCard(const QString &text, const QString &id, const QString &to, int hint = -1);

// ---------------------------------------------------------------------------
// Rows by id

struct RowLoc {
    int block = 0; ///< the to-do block's number in the note, from 0
    QString list; ///< "open" or "done"
    int index = 0;
    int line = 0; ///< in the body
    TodoBlock::Item item;
};

/// A note text's to-do blocks and its rows by id.
struct Index {
    QString body;
    QList<TodoBlock::Block> blocks;
    QStringList headings; ///< the nearest heading above each block ("" when none)
    QHash<QString, RowLoc> rows;
};
using IndexPtr = QSharedPointer<const Index>;

/// Parses a note text (nothing is parsed when it has no to-do marker). Counted in parseCount().
IndexPtr buildIndex(const QString &text);
/// How many note texts buildIndex really parsed (for tests).
int parseCount();

std::optional<RowLoc> findRow(const Index &index, const QString &id);

/// A row edited in its note: ticking follows the to-do rules (it moves to Done).
struct Edit {
    enum Type { Toggle, Due, Text } type = Toggle;
    std::optional<bool> checked; ///< Toggle: the new state (unset flips it)
    QString date; ///< Due: YYYY-MM-DD, null to clear
    QString text;
};
std::optional<QString> editRow(const QString &text, const QString &id, const Edit &edit, const QString &today = TodoBlock::localToday());

struct Taken {
    QString text; ///< the note without the row
    TodoBlock::Item row; ///< what putRow takes
};
/// Takes a row (with its notes and sub-items) out of its note.
std::optional<Taken> takeRow(const QString &text, const QString &id, const QString &today = TodoBlock::localToday());

struct Put {
    QString text;
    QString id;
};
/// Puts a row at the bottom of the open list of the @p block th to-do block of a
/// note (a ticked row goes to the top of Done). The row keeps its id unless the
/// note has it already; one without an id gets a fresh one. Nothing when there is no such block.
std::optional<Put> putRow(const QString &text, int block, const TodoBlock::Item &row, const QString &today = TodoBlock::localToday(), const std::function<int(int)> &rand = {});
/// A new open row (text, optional due date, optional fixed id) at the bottom of a block.
std::optional<Put> appendRow(const QString &text, int block, const QString &rowText, const QString &due = {}, const QString &id = {}, const QString &today = TodoBlock::localToday(), const std::function<int(int)> &rand = {});

struct NoteId {
    QString text;
    QString id;
};
/// Adds a note's front-matter id if it has none.
NoteId withNoteId(const QString &text);
/// The text with one more empty to-do block at its end (a note with none).
QString withTodoBlock(const QString &text);

// ---------------------------------------------------------------------------
// The Inbox

/// A new Inbox note: front matter with `inbox: true`, the title and one empty to-do block.
QString newInboxText(const QDateTime &now);
bool isInboxText(const QString &text);
/// An Inbox with nothing in it: no rows, nothing but its title (one heading line) and empty to-do blocks.
bool isEmptyInbox(const QString &text);

// ---------------------------------------------------------------------------
// Destinations: every to-do block of the notebook

struct NoteRef {
    QString id;
    QString title;
    QString path; ///< sort key: the path in the notebook
    QString file; ///< the file (absolute), for the caller
    bool loaded = true; ///< false: locked or not readable (skipped)
    QString text;
    IndexPtr index; ///< when the caller has it already (else built from text)
};

struct Dest {
    QString key; ///< "<note id>#<block>"
    QString noteId; ///< the note's front-matter id; empty for an Inbox that does not exist yet
    int block = 0;
    QString label;
    int open = 0;
    bool inbox = false;
    QString file; ///< the note's file (empty for an Inbox that does not exist yet)
};

struct Destinations {
    QList<Dest> entries;
    int skipped = 0;
};

/// "Inbox" first (the first block of the Inbox note; @p inboxId empty when
/// there is none yet), then every block of every note by path, then block order.
/// With @p inboxFile, the Inbox note is found by its file when it has no id.
Destinations destinations(const QList<NoteRef> &notes, const QString &inboxId, const std::function<IndexPtr(const NoteRef &)> &indexOf = {}, const QString &inboxFile = {});
/// The nearest heading above a block, else "to-do list N" (a heading that is just the note's title does not count).
QString placeName(const QString &title, const Index &index, int block);
/// "Inbox", or "Note title › heading".
QString locationLabel(const QString &title, const Index &index, int block, bool isInbox);

// ---------------------------------------------------------------------------
// Merging appends (docs/sync.md)

/// Whether inserting @p inserted (lines, with their line breaks) at line @p at
/// of @p baseText lands inside or at the end of the open list of a to-do block
/// and the inserted lines are task items.
bool isListAppend(const QString &baseText, int at, const QStringList &inserted);
}
