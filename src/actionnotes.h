// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "actionblock.h"

#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QMutex>
#include <QObject>

#include <atomic>
#include <functional>

/// The notes that actions point to (docs/todo.md, "Actions"), read from disk
/// and remembered: a note is read and parsed once, then again only when its
/// file changed (path, modification time, size), however many cards point at
/// it. Also the notebook's map of front-matter ids to files and its Inbox.
/// Reading is thread safe (the destination list is built off the GUI thread).
class ActionNotes : public QObject
{
    Q_OBJECT

public:
    explicit ActionNotes(QObject *parent = nullptr);
    static ActionNotes *instance();

    struct Info {
        enum State { Missing, Locked, Ok } state = Missing;
        QString path;
        QString id; ///< front-matter id, or empty
        QString title; ///< the file name without ".md"
        bool inbox = false; ///< front matter says `inbox: true`
        bool emptyInbox = false; ///< an Inbox with nothing in it (hidden)
        QString text; ///< the whole note, kept for notes with to-do blocks and Inboxes
        ActionBlock::IndexPtr index; ///< its to-do blocks and rows (null when it has none)
        qint64 modified = 0;
        qint64 size = -1;
    };

    /// A note, from the cache when its file did not change.
    Info info(const QString &path);

    /// A note's front-matter id (only its head is read), or empty.
    QString noteId(const QString &path);

    /// The notes of a notebook (every .md file in it, folders and sub-pages included), by path.
    QStringList notePaths(const QString &notebook);
    /// The file of the note with front-matter id @p id (a conflict copy never counts), or empty.
    QString pathForId(const QString &notebook, const QString &id);
    /// The notebook's Inbox: the first note by path with `inbox: true`, or empty.
    QString inboxPath(const QString &notebook);
    /// Whether @p path is an Inbox with nothing in it (hidden from the note list).
    bool isHiddenInbox(const QString &path);
    /// The same for a file of a folder's listing: what the listing knows is not asked for again.
    bool isHiddenInbox(const QFileInfo &file);
    /// A file name for a new Inbox at the notebook root ("Inbox.md", "Inbox 2.md", …).
    static QString freeInboxPath(const QString &notebook);

    /// The notebook's files or folders changed (a note added, moved, renamed): the id map is rebuilt when next needed.
    void treeChanged();
    /// These notes changed on disk, but none came or went: the id map stays unless an id is another one now.
    void notesChanged(const QStringList &paths);
    /// Bumped whenever a note or the tree changed here: lists built from the notes are good until it differs.
    int generation() const;
    /// Counts the times a notebook's notes were listed (for tests).
    int scanCount() const;

    /// Writes a note (encrypted when its notebook is), remembers it, tells the cards and the open editors.
    bool write(const QString &path, const QString &text, QString *error = nullptr);
    /// Tests: called instead of writing; false makes the write fail.
    void setWriteHook(const std::function<bool(const QString &path, const QString &text)> &hook);

    /// Cards on a note's file are shown: its changes by other programs reach them.
    void watch(const QString &path);
    void unwatch(const QString &path);
    /// A note changed on disk (sync, another program): forget it and tell the cards.
    void fileChanged(const QString &path);

    /// Drops everything remembered (tests).
    void clear();

Q_SIGNALS:
    /// A note was added, removed, renamed or its id changed: cards look their target up again.
    void treeChangedSignal();
    /// The text of a note changed (written here, or on disk).
    void noteChanged(const QString &path);
    /// The Inbox of a notebook may have become empty or filled: the note list re-reads that folder.
    void inboxMayHaveChanged(const QString &path);

private:
    Info load(const QString &path, const Info *previous);
    void scan(const QString &notebook);

    struct Head {
        QString id;
        bool inbox = false;
    };
    struct Notebook {
        bool valid = false;
        QStringList paths; ///< sorted by path, case-insensitively
        QHash<QString, Head> heads; ///< what each path's front matter said
        QHash<QString, QString> byId;
        QString inbox;
    };

    mutable QMutex m_mutex;
    QHash<QString, Info> m_notes;
    QHash<QString, Notebook> m_notebooks;
    QFileSystemWatcher m_watcher;
    QHash<QString, int> m_watched;
    std::function<bool(const QString &, const QString &)> m_writeHook;
    int m_scans = 0;
    std::atomic<int> m_generation{0};
};
