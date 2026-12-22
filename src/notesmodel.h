// SPDX-FileCopyrightText: 2023 Mathis Brüchert <mbb@kaidan.im>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#ifndef NOTESMODEL_H
#define NOTESMODEL_H

#include <QAbstractItemModel>
#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSet>

class QFileSystemWatcher;
class QTimer;

/**
 * The notes and folders of a notebook, as a tree (docs/pages.md).
 *
 * A note "X.md" and a folder "X/" next to it pair up: the folder holds X's
 * sub-pages. The folder is not a row of its own; its contents are the note's
 * children. Folders are watched, so changes made elsewhere (sync, another
 * program) show up.
 */
class NotesModel : public QAbstractItemModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QModelIndex rootIndex READ rootIndex NOTIFY rootIndexChanged)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged REQUIRED)
    Q_PROPERTY(int totalNotesCount READ totalNotesCount NOTIFY totalNotesCountChanged)
    Q_PROPERTY(int totalFoldersCount READ totalFoldersCount NOTIFY totalFoldersCountChanged)

public:
    enum Role {
        FileUrl = Qt::UserRole + 100, // Shifted to prevent collisions with QFileSystemModel roles
        Path,
        Date,
        Month,
        Name,
        Color,
        IsFolder,
        Created, ///< QDateTime: front matter "created", else file birth time
        CreatedText, ///< localized "Today at 09:12" / short date
        CreatedShort, ///< compact "09:12" today, "Nov 20" this year, else short date
        Icon, ///< emoji or icon theme name ("" when unset)
        IconIsEmoji,
        Tags, ///< QStringList
        ManualOrder, ///< sort key for View › Sort Notes › Manual
        HasSubPages, ///< a note whose sub-pages folder has notes or folders
        SubPagesPath, ///< the folder a note's sub-pages live in (whether it exists or not)
    };
    Q_ENUM(Role)

    explicit NotesModel(QObject *parent = nullptr);

    ~NotesModel() override;

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    /// Folders and notes with sub-pages.
    bool hasChildren(const QModelIndex &parent = QModelIndex()) const override;

    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /**
     * @brief Provides the root index for the QML view.
     * Because of the proxy mapping, this returns an invalid index to signal
     * that the notebook path is the top-level item.
     * @return An invalid QModelIndex representing the tree root.
     */
    Q_INVOKABLE QModelIndex rootIndex() const;

    /// The whole notebook is loaded up front; kept for QML (no-op).
    Q_INVOKABLE void fetchMore(const QString &path);
    /// The index of the row for @p path (a note or a visible folder), or invalid.
    QModelIndex indexForPath(const QString &path) const;
    /// Re-read the folders from disk now (changes show up by themselves shortly after).
    Q_INVOKABLE void refresh();

    Q_INVOKABLE QString addNote(const QString &name);
    Q_INVOKABLE QString addFolder(const QString &name);
    /// Create a note/folder inside @p parentFolder (a folder of this notebook). Returns the new path.
    Q_INVOKABLE QString addNoteIn(const QUrl &parentFolder, const QString &name);
    /// A note in the folder named by today's date ("2026-12-18"; a second one that day "2026-12-18 2"). Returns its path, or nothing.
    Q_INVOKABLE QString addDatedNoteIn(const QUrl &parentFolder);
    Q_INVOKABLE QString addFolderIn(const QUrl &parentFolder, const QString &name);
    /// Every folder is loaded already (kept for QML; no-op).
    Q_INVOKABLE void fetchAll();
    /// Create a sub-page of @p note (its folder is made if needed). Returns the new path.
    Q_INVOKABLE QString addSubPage(const QUrl &note, const QString &name);
    /// The folder of @p note's sub-pages ("X.md" → "X"); with @p create, made if missing.
    Q_INVOKABLE QString subPagesFolder(const QUrl &note, bool create = false);
    /// How many notes are under @p note (its sub-pages, theirs, …).
    Q_INVOKABLE int subPageCount(const QUrl &note) const;
    /// A name for a new note in @p folder not used by a note or folder: @p name, "name 2", …
    Q_INVOKABLE QString freeNoteName(const QString &folder, const QString &name) const;

    Q_INVOKABLE void deleteNote(const QUrl &path);
    Q_INVOKABLE void deleteFolder(const QUrl &path);

    Q_INVOKABLE QUrl renameNote(const QUrl &path, const QString &name);
    Q_INVOKABLE void duplicateNote(const QUrl &path);
    Q_INVOKABLE void copyWholeNote(const QUrl &path);

    /**
     * @brief Handles moving a note or folder to a new destination.
     * Validates the operation to prevent moving items into themselves
     * or into non-existent directories. A note's sub-pages folder moves with it.
     * @param source The URL of the file or folder to move.
     * @param destination The URL of the target directory.
     * @return True if the move operation was successful.
     */
    Q_INVOKABLE bool moveEntry(const QUrl &source, const QUrl &destination);
    /// Moves @p source (with its sub-pages) into @p targetNote's sub-pages folder, made if needed.
    Q_INVOKABLE bool moveIntoNote(const QUrl &source, const QUrl &targetNote);

    Q_INVOKABLE bool exportToHtml(const QUrl &path, const QUrl &destination);
    Q_INVOKABLE bool exportToPdf(const QUrl &path, const QUrl &destination);
    Q_INVOKABLE bool exportToOdt(const QUrl &path, const QUrl &destination);

    Q_INVOKABLE bool noteExists(const QString &noteName) const;
    /// Whether a note (or folder) named @p name exists in @p parentFolder (notebook root when empty).
    Q_INVOKABLE bool existsIn(const QUrl &parentFolder, const QString &name, bool isFolder) const;

    /// @p path as an address. ("file://" + path is another file when a name has a "#", "?" or "%" in it.)
    Q_INVOKABLE static QUrl urlOf(const QString &path);

    /// Every tag of the notes in the list: [{name, count}], sorted by name (NoteMetadata::tagsInNotebook without reading the disk).
    Q_INVOKABLE QVariantList tagsInUse() const;

    QString path() const;

    /**
     * @brief Sets the active notebook directory and initializes monitoring.
     * Normalizes the path and resets the internal root index to point
     * to the new local file system location.
     * @param newPath The local path to the notebook folder.
     */
    void setPath(const QString &newPath);

    int totalNotesCount() const;
    int totalFoldersCount() const;

    /// How many files and folders were looked at on disk so far (tests: an autosave must not cost a walk through the notebook).
    int looks() const;

Q_SIGNALS:
    void pathChanged();
    void rootIndexChanged();

    void totalNotesCountChanged();
    void totalFoldersCountChanged();

    void errorOccurred(const QString &errorMessage);

private:
    /// A note or folder as its folder's listing has it: nothing is asked of the file system twice.
    struct Entry {
        QString path;
        bool isDir = false;
        qint64 modified = 0; ///< FrontMatter::fileModified
        qint64 size = -1;
        bool hasSubPagesFolder = false; ///< a note "X.md" with a folder "X" beside it
    };
    enum { NeverRead = -1, OutOfDate = -2 };
    struct Node {
        QString path; ///< absolute path of the note file or folder
        QString name; ///< as shown: the file name, a note's without ".md"
        QString container; ///< the folder its children live in (there or not)
        bool isDir = false;
        qint64 modified = 0; ///< FrontMatter::fileModified
        qint64 size = -1;
        Node *parent = nullptr;
        int row = 0; ///< among its parent's children (a hint: see indexFor)
        QList<Node *> children;
        bool hasContainer = false; ///< the folder of its children exists (and is watched)

        // Read when a view first asks, and again when the file or any metadata changed.
        mutable int detailsRevision = NeverRead; ///< of NoteMetadata, when they were read
        mutable bool detailsUntold = false; ///< read again and found different, no view told yet
        mutable QDateTime created;
        mutable QDateTime createdUtc; ///< the same moment, to sort by (no time zone to look up for each comparison)
        mutable QString icon;
        mutable QStringList tags;
        ~Node()
        {
            qDeleteAll(children);
        }
    };

    void updateColor();
    static QString containerOf(const QString &path, bool isDir);
    QList<Entry> entriesOf(const QString &folder) const;
    Node *newNode(const Entry &entry, Node *parent);
    void populate(Node *node);
    void syncNode(Node *node);
    void setModified(Node *node, qint64 modified, qint64 size);
    void forget(Node *node);
    void scheduleSync(const QString &folder);
    void processPending();
    void retellAll();
    void announceChanges();
    const Node *details(const Node *node) const;
    Node *nodeFor(const QModelIndex &index) const;
    QModelIndex indexFor(const Node *node) const;

    Node *m_root = nullptr;
    QHash<QString, Node *> m_byContainer; ///< folder → the node whose children it holds
    QHash<QString, Node *> m_byPath; ///< every row
    bool m_rowsChanged = false; ///< rows came or went since announceChanges
    QStringList m_changedNotes; ///< notes written since announceChanges
    mutable int m_looks = 0;
    QFileSystemWatcher *m_watcher;
    QTimer *m_syncTimer;
    QSet<QString> m_pending;
    QStringList m_nameFilters;
    QList<QRegularExpression> m_noteNames; ///< the filters, compiled
    QString m_path;
    QString m_color;

    void updateTotalNotesCount();

    int m_totalNotesCount = 0;
    int m_totalFoldersCount = 0;
};

#endif // NOTESMODEL_H
