// SPDX-FileCopyrightText: 2023 Mathis Brüchert <mbb@kaidan.im>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "notesmodel.h"

#include "actionnotes.h"
#include "mdtreemodel/mddatagenerator.h"
#include "crypto/vaults.h"
#include "notemetadata/imagelinks.h"
#include "notemetadata/notemetadata.h"
#include "notemetadata/frontmatter.h"
#include <KConfigGroup>
#include <KDesktopFile>
#include <KLocalizedString>
#include <QClipboard>
#include <QGuiApplication>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QDate>
#include <QFile>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QFileInfo>
#include <QImage>
#include <QMimeData>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPdfWriter>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextDocumentWriter>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QTimeZone>
#include <QUrl>

#if __has_include(<md4c-html.h>)
#include <md4c-html.h>
#endif

using namespace Qt::StringLiterals;

NotesModel::NotesModel(QObject *parent)
    : QAbstractItemModel(parent)
    , m_watcher(new QFileSystemWatcher(this))
    , m_syncTimer(new QTimer(this))
{
    QMimeDatabase mimeDb;
    m_nameFilters = mimeDb.mimeTypeForName(u"text/markdown"_s).globPatterns();
    if (m_nameFilters.isEmpty()) {
        m_nameFilters << u"*.md"_s;
    }
    for (const QString &filter : std::as_const(m_nameFilters)) {
        m_noteNames << QRegularExpression::fromWildcard(filter, Qt::CaseInsensitive);
    }

    m_syncTimer->setSingleShot(true);
    m_syncTimer->setInterval(60);
    connect(m_syncTimer, &QTimer::timeout, this, &NotesModel::processPending);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &NotesModel::scheduleSync);

    // The Inbox appears when something is put in it, and goes when it is empty again.
    connect(ActionNotes::instance(), &ActionNotes::inboxMayHaveChanged, this, [this](const QString &path) {
        if (!m_path.isEmpty() && path.startsWith(m_path + u'/')) {
            scheduleSync(QFileInfo(path).absolutePath());
        }
    });

    // A notebook locked or unlocked: what its notes say of themselves (tags, icons, dates, an
    // empty Inbox) goes from the list or comes back. (Later: NoteMetadata forgets it first.)
    connect(Vaults::instance(), &Vaults::changed, this, &NotesModel::retellAll, Qt::QueuedConnection);

    connect(NoteMetadata::instance(), &NoteMetadata::metadataChanged, this, [this](const QString &path) {
        const QModelIndex idx = indexForPath(path);
        if (idx.isValid()) {
            if (Node *node = nodeFor(idx)) {
                const QFileInfo info(node->path);
                node->modified = FrontMatter::fileModified(info);
                node->size = info.size();
                node->detailsUntold = false; // told now
            }
            Q_EMIT dataChanged(idx,
                               idx,
                               {Role::Icon, Role::IconIsEmoji, Role::Tags, Role::Created, Role::CreatedText, Role::CreatedShort, Role::Date, Role::Month});
        }
    });
}

NotesModel::~NotesModel()
{
    delete m_root;
}

QString NotesModel::containerOf(const QString &path, bool isDir)
{
    if (isDir) {
        return path;
    }
    QString folder = path;
    const qsizetype dot = folder.lastIndexOf(u'.');
    if (dot > folder.lastIndexOf(u'/')) {
        folder.truncate(dot);
    }
    return folder;
}

// What a folder shows: its notes and folders, without hidden ones and
// without the sub-pages folders of its notes (they are the notes' children).
// One listing, one look at each file: everything else about them is taken from there.
QList<NotesModel::Entry> NotesModel::entriesOf(const QString &folder) const
{
    const QFileInfoList infos = QDir(folder).entryInfoList(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    m_looks += 1 + int(infos.size());
    const auto isNote = [this](const QString &name) {
        return std::any_of(m_noteNames.cbegin(), m_noteNames.cend(), [&name](const QRegularExpression &re) {
            return re.match(name).hasMatch();
        });
    };
    QSet<QString> folders;
    QSet<QString> noteBases;
    QList<Entry> notes;
    QList<Entry> dirs;
    for (const QFileInfo &info : infos) {
        const QString name = info.fileName();
        if (info.isDir()) {
            folders.insert(name);
            dirs << Entry{folder + u'/' + name, true, FrontMatter::fileModified(info), info.size()};
        } else if (isNote(name)) {
            noteBases.insert(info.completeBaseName());
            // The notebook's Inbox is not shown while it is empty (docs/todo.md, "The Inbox").
            if (!ActionNotes::instance()->isHiddenInbox(info)) {
                notes << Entry{folder + u'/' + name, false, FrontMatter::fileModified(info), info.size()};
            }
        }
    }
    QList<Entry> out;
    const qsizetype prefix = folder.size() + 1;
    for (const Entry &d : std::as_const(dirs)) {
        if (!noteBases.contains(d.path.mid(prefix))) {
            out << d;
        }
    }
    for (Entry &n : notes) {
        n.hasSubPagesFolder = folders.contains(containerOf(n.path, false).mid(prefix));
        out << n;
    }
    return out;
}

NotesModel::Node *NotesModel::newNode(const Entry &entry, Node *parent)
{
    auto *node = new Node;
    node->path = entry.path;
    node->name = entry.path.mid(entry.path.lastIndexOf(u'/') + 1);
    if (!entry.isDir && node->name.endsWith(u".md"_s)) {
        node->name.chop(3);
    }
    node->container = containerOf(entry.path, entry.isDir);
    node->isDir = entry.isDir;
    node->modified = entry.modified;
    node->size = entry.size;
    node->parent = parent;
    node->hasContainer = entry.isDir || entry.hasSubPagesFolder;
    m_byPath.insert(node->path, node);
    populate(node);
    return node;
}

// Loads @p node's children (it has none yet) and watches the folder they live in.
void NotesModel::populate(Node *node)
{
    if (!node->hasContainer) {
        return;
    }
    m_byContainer.insert(node->container, node);
    m_watcher->addPath(node->container);
    const QList<Entry> entries = entriesOf(node->container);
    node->children.reserve(entries.size());
    for (const Entry &entry : entries) {
        node->children << newNode(entry, node);
    }
}

// Forgets @p node and everything under it, and the folders watched for them.
void NotesModel::forget(Node *node)
{
    for (Node *child : std::as_const(node->children)) {
        forget(child);
    }
    if (m_byPath.value(node->path) == node) {
        m_byPath.remove(node->path);
    }
    if (node->hasContainer && m_byContainer.value(node->container) == node) {
        m_byContainer.remove(node->container);
        m_watcher->removePath(node->container);
    }
}

// Brings @p node's children in line with the disk (rows removed, added, updated).
void NotesModel::syncNode(Node *node)
{
    ++m_looks;
    const bool hasContainer = QFileInfo(node->container).isDir() && (node->isDir || node->path != node->container);
    const QModelIndex parentIndex = indexFor(node);
    const QList<Entry> entries = hasContainer ? entriesOf(node->container) : QList<Entry>();
    QHash<QString, const Entry *> wanted;
    wanted.reserve(entries.size());
    for (const Entry &entry : entries) {
        wanted.insert(entry.path, &entry);
    }

    if (hasContainer != node->hasContainer) {
        if (hasContainer) {
            m_byContainer.insert(node->container, node);
            m_watcher->addPath(node->container);
        } else if (m_byContainer.value(node->container) == node) {
            m_byContainer.remove(node->container);
            m_watcher->removePath(node->container);
        }
        node->hasContainer = hasContainer;
    }

    // Gone (or a folder that became a note's sub-pages folder, or a note turned into a folder).
    const auto gone = [&](int row) {
        const Node *child = node->children.at(row);
        const Entry *entry = wanted.value(child->path);
        return !entry || entry->isDir != child->isDir;
    };
    for (int last = int(node->children.size()) - 1; last >= 0; --last) {
        if (!gone(last)) {
            continue;
        }
        int first = last;
        while (first > 0 && gone(first - 1)) {
            --first;
        }
        beginRemoveRows(parentIndex, first, last);
        const QList<Node *> children = node->children.mid(first, last - first + 1);
        node->children.remove(first, children.size());
        for (Node *child : children) {
            forget(child);
            delete child;
        }
        endRemoveRows();
        m_rowsChanged = true;
        last = first;
    }

    for (Node *child : std::as_const(node->children)) {
        const Entry *entry = wanted.take(child->path);
        if (entry->modified != child->modified || entry->size != child->size) {
            setModified(child, entry->modified, entry->size);
        }
        // A note whose sub-pages folder appeared or went away.
        if (!child->isDir && entry->hasSubPagesFolder != child->hasContainer) {
            const bool before = !child->children.isEmpty();
            syncNode(child);
            if (before != !child->children.isEmpty()) {
                const QModelIndex idx = indexFor(child);
                Q_EMIT dataChanged(idx, idx, {Role::HasSubPages});
            }
        }
    }

    // New: what is left, in the folder's order.
    if (!wanted.isEmpty()) {
        QList<Node *> added;
        for (const Entry &entry : entries) {
            if (wanted.contains(entry.path)) {
                added << newNode(entry, node);
            }
        }
        const int row = int(node->children.size());
        beginInsertRows(parentIndex, row, row + int(added.size()) - 1);
        node->children << added;
        endInsertRows();
        m_rowsChanged = true;
    }
}

// The file of @p node was written: its row shows what it says now.
void NotesModel::setModified(Node *node, qint64 modified, qint64 size)
{
    node->modified = modified;
    node->size = size;
    QList<int> roles{Role::Date, Role::Month, Role::Created, Role::CreatedText, Role::CreatedShort};
    if (node->detailsRevision != NeverRead) {
        node->detailsRevision = OutOfDate;
        if (details(node)->detailsUntold) {
            node->detailsUntold = false;
            roles << Role::Icon << Role::IconIsEmoji << Role::Tags;
        }
    }
    if (!node->isDir) {
        m_changedNotes << node->path;
    }
    const QModelIndex idx = indexFor(node);
    Q_EMIT dataChanged(idx, idx, roles);
}

void NotesModel::scheduleSync(const QString &folder)
{
    m_pending.insert(QDir::cleanPath(folder));
    m_syncTimer->start();
}

// Only the folders that changed: a notebook's size does not matter for a save.
void NotesModel::processPending()
{
    const QSet<QString> pending = std::exchange(m_pending, {});
    for (const QString &folder : pending) {
        Node *node = m_byContainer.value(folder);
        if (!node) {
            continue;
        }
        Node *parent = node->parent;
        const bool before = !node->children.isEmpty();
        syncNode(node);
        if (!node->isDir && before != !node->children.isEmpty()) {
            const QModelIndex idx = indexFor(node);
            Q_EMIT dataChanged(idx, idx, {Role::HasSubPages});
        }
        if (!parent) {
            continue;
        }
        if (!node->hasContainer) {
            // The folder itself went away: the one above knows what it is now.
            syncNode(parent); // (can delete node)
        } else if (node->isDir) {
            // A folder's date is that of the last note added to it or taken away.
            ++m_looks;
            const QFileInfo info(node->path);
            if (const qint64 modified = FrontMatter::fileModified(info); modified != node->modified) {
                setModified(node, modified, info.size());
            }
        }
    }
    announceChanges();
}

// Tells the rest of the program what the last syncs found.
void NotesModel::announceChanges()
{
    const bool rowsChanged = std::exchange(m_rowsChanged, false);
    const QStringList notes = std::exchange(m_changedNotes, {});
    if (rowsChanged) {
        updateTotalNotesCount();
        ActionNotes::instance()->treeChanged(); // cards look their notes up by id again
    } else if (!notes.isEmpty()) {
        ActionNotes::instance()->notesChanged(notes);
    }
}

void NotesModel::retellAll()
{
    if (!m_root || !Vaults::instance()->isEncrypted(m_path)) {
        return;
    }
    std::function<void(Node *)> tell = [&](Node *node) {
        if (node->children.isEmpty()) {
            return;
        }
        for (Node *child : std::as_const(node->children)) {
            child->detailsUntold = false; // told now
            tell(child);
        }
        Q_EMIT dataChanged(indexFor(node->children.first()),
                           indexFor(node->children.last()),
                           {Role::Icon, Role::IconIsEmoji, Role::Tags, Role::Created, Role::CreatedText, Role::CreatedShort});
    };
    tell(m_root);
    refresh();
}

void NotesModel::refresh()
{
    if (!m_root) {
        return;
    }
    m_pending.clear();
    m_syncTimer->stop();
    // Every loaded node, parents before children (a parent's sync can remove a child).
    std::function<void(Node *)> walk = [&](Node *node) {
        syncNode(node);
        const QList<Node *> children = node->children;
        for (Node *child : children) {
            if (child->hasContainer) {
                walk(child);
            }
        }
    };
    walk(m_root);
    announceChanges();
}

int NotesModel::looks() const
{
    return m_looks;
}

NotesModel::Node *NotesModel::nodeFor(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return m_root;
    }
    return static_cast<Node *>(index.internalPointer());
}

QModelIndex NotesModel::indexFor(const Node *node) const
{
    if (!node || node == m_root || !node->parent) {
        return {};
    }
    const QList<Node *> &siblings = node->parent->children;
    if (node->row >= siblings.size() || siblings.at(node->row) != node) {
        // Rows moved since: number them all again (not one search for each).
        for (int i = 0; i < siblings.size(); ++i) {
            siblings.at(i)->row = i;
        }
    }
    return createIndex(node->row, 0, node);
}

QModelIndex NotesModel::indexForPath(const QString &path) const
{
    return indexFor(m_byPath.value(QDir::cleanPath(path)));
}

QModelIndex NotesModel::index(int row, int column, const QModelIndex &parent) const
{
    Node *node = nodeFor(parent);
    if (!node || column != 0 || row < 0 || row >= node->children.size()) {
        return {};
    }
    return createIndex(row, column, node->children.at(row));
}

QModelIndex NotesModel::parent(const QModelIndex &child) const
{
    if (!child.isValid()) {
        return {};
    }
    return indexFor(nodeFor(child)->parent);
}

int NotesModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0) {
        return 0;
    }
    Node *node = nodeFor(parent);
    return node ? node->children.size() : 0;
}

int NotesModel::columnCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent)
    return 1;
}

bool NotesModel::hasChildren(const QModelIndex &parent) const
{
    return rowCount(parent) > 0;
}

QModelIndex NotesModel::rootIndex() const
{
    return QModelIndex();
}

QString NotesModel::path() const
{
    return m_path;
}

void NotesModel::setPath(const QString &newPath)
{
    QString cleanPath = QUrl::fromUserInput(newPath).toLocalFile();
    if (cleanPath.isEmpty())
        cleanPath = QDir::cleanPath(newPath);
    cleanPath = QDir::cleanPath(cleanPath);

    if (m_path == cleanPath || cleanPath.isEmpty() || cleanPath == u"/"_s)
        return;

    beginResetModel();
    if (!m_watcher->directories().isEmpty()) {
        m_watcher->removePaths(m_watcher->directories());
    }
    m_byContainer.clear();
    m_byPath.clear();
    m_pending.clear();
    m_rowsChanged = false;
    m_changedNotes.clear();
    delete m_root;
    m_path = cleanPath;
    m_root = new Node;
    m_root->path = m_path;
    m_root->container = m_path;
    m_root->isDir = true;
    m_root->hasContainer = QFileInfo(m_path).isDir();
    populate(m_root);
    updateColor();
    endResetModel();

    updateTotalNotesCount();

    Q_EMIT pathChanged();
    Q_EMIT rootIndexChanged();
}

void NotesModel::fetchMore(const QString &path)
{
    Q_UNUSED(path)
}

// Icon, tags and creation time, read once: views and their sorting ask over and over.
const NotesModel::Node *NotesModel::details(const Node *node) const
{
    const NoteMetadata *metadata = NoteMetadata::instance();
    if (node->detailsRevision == metadata->revision()) {
        return node;
    }
    const bool known = node->detailsRevision != NeverRead;
    const QString icon = std::exchange(node->icon, {});
    const QStringList tags = std::exchange(node->tags, {});
    node->detailsRevision = metadata->revision();
    if (node->isDir) {
        node->icon = metadata->folderIconForPath(node->path);
        node->created = FrontMatter::fileCreationTime(node->path);
    } else {
        const FrontMatter::Meta meta = metadata->metaForFile(node->path, node->modified, node->size);
        node->icon = meta.icon;
        node->tags = meta.tags;
        node->created = meta.created.isValid() ? meta.created : FrontMatter::fileCreationTime(node->path);
    }
    node->createdUtc = {};
    if (known && (node->icon != icon || node->tags != tags)) {
        node->detailsUntold = true;
    }
    return node;
}

QVariant NotesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};

    const Node *node = nodeFor(index);
    const QString &filePath = node->path;

    switch (role) {
    case Qt::DisplayRole:
    case Role::Name:
        return node->name;
    case Role::FileUrl:
        return QUrl::fromLocalFile(filePath);
    case Role::Path:
        return filePath;
    case Role::Date: // in UTC: the list is sorted by it (see FrontMatter::fileModified)
        return QDateTime::fromMSecsSinceEpoch(node->modified, QTimeZone::UTC);
    case Role::Month:
        return QDateTime::fromMSecsSinceEpoch(node->modified).toString(u"MMMM yyyy"_s);
    case Role::Color:
        return m_color;
    case Role::IsFolder:
        return node->isDir;
    case Role::Created:
        if (details(node); !node->createdUtc.isValid()) {
            node->createdUtc = node->created.toUTC();
        }
        return node->createdUtc;
    case Role::CreatedShort:
        return NoteMetadata::instance()->formatCreatedShort(details(node)->created);
    case Role::CreatedText:
        return NoteMetadata::instance()->formatCreated(details(node)->created);
    case Role::Icon:
        return details(node)->icon;
    case Role::IconIsEmoji:
        return NoteMetadata::isEmoji(details(node)->icon);
    case Role::Tags:
        return details(node)->tags;
    case Role::ManualOrder:
        return NoteMetadata::instance()->manualSortKey(filePath);
    case Role::HasSubPages:
        return !node->isDir && !node->children.isEmpty();
    case Role::SubPagesPath:
        return node->isDir ? QString() : node->container;
    }

    return {};
}

QHash<int, QByteArray> NotesModel::roleNames() const
{
    auto roles = QAbstractItemModel::roleNames();
    roles[Role::Date] = "date";
    roles[Role::Path] = "path";
    roles[Role::FileUrl] = "fileUrl";
    roles[Role::Name] = "name";
    roles[Role::Color] = "color";
    roles[Role::Month] = "month";
    roles[Role::IsFolder] = "isFolder";
    roles[Role::Created] = "created";
    roles[Role::CreatedText] = "createdText";
    roles[Role::CreatedShort] = "createdShort";
    roles[Role::Icon] = "noteIcon";
    roles[Role::IconIsEmoji] = "noteIconIsEmoji";
    roles[Role::Tags] = "tags";
    roles[Role::ManualOrder] = "manualOrder";
    roles[Role::HasSubPages] = "hasSubPages";
    roles[Role::SubPagesPath] = "subPagesPath";
    return roles;
}

QString NotesModel::addNote(const QString &name)
{
    return addNoteIn(QUrl::fromLocalFile(m_path), name).isEmpty() ? QString() : name;
}

QString NotesModel::addDatedNoteIn(const QUrl &parentFolder)
{
    const QString parent = parentFolder.isEmpty() ? m_path : parentFolder.toLocalFile();
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    QString name = today;
    for (int n = 2; QFile::exists(parent + u'/' + name + u".md"_s); ++n) {
        name = today + u' ' + QString::number(n);
    }
    return addNoteIn(parentFolder, name);
}

QString NotesModel::addNoteIn(const QUrl &parentFolder, const QString &name)
{
    const QString parent = parentFolder.isEmpty() ? m_path : parentFolder.toLocalFile();
    if (parent.isEmpty() || !(parent == m_path || parent.startsWith(m_path + u'/'))) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create note outside of the notebook."));
        return {};
    }
    const QString path = parent + u'/' + name + u".md"_s;

    if (QFile::exists(path)) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create note. A note already exists with the same name."));
        return {};
    }

    // A new sub-page: its folder is made with it.
    if (!QFileInfo(parent).isDir() && !QDir().mkpath(parent)) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create folder: %1", parent));
        return {};
    }

    // Encrypted when the notebook is (NoteIO refuses while it is locked).
    QString writeError;
    if (!NoteIO::write(path, FrontMatter::join(FrontMatter::initialRaw(QDateTime::currentDateTime()), u"# "_s + name), &writeError)) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create note: %1", writeError));
        return {};
    }

    refresh();
    return path;
}

QString NotesModel::addFolder(const QString &name)
{
    return addFolderIn(QUrl::fromLocalFile(m_path), name).isEmpty() ? QString() : name;
}

QString NotesModel::addFolderIn(const QUrl &parentFolder, const QString &name)
{
    const QString parent = parentFolder.isEmpty() ? m_path : parentFolder.toLocalFile();
    if (parent.isEmpty() || !(parent == m_path || parent.startsWith(m_path + u'/'))) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create folder outside of the notebook."));
        return {};
    }
    const QString path = parent + u'/' + name;

    QDir dir;
    if (!dir.mkdir(path)) {
        if (QFileInfo::exists(path)) {
            Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create folder. A folder already exists with the same name."));
        } else {
            Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create folder: %1", path));
        }
        return {};
    }

    refresh();
    return path;
}

void NotesModel::fetchAll()
{
}

QString NotesModel::subPagesFolder(const QUrl &note, bool create)
{
    const QString path = note.isLocalFile() ? note.toLocalFile() : note.toString();
    const QFileInfo info(path);
    if (path.isEmpty() || info.isDir()) {
        return {};
    }
    const QString folder = info.absolutePath() + u'/' + info.completeBaseName();
    if (create && !QFileInfo(folder).isDir() && !QDir().mkpath(folder)) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to create the folder for sub-pages: %1", folder));
        return {};
    }
    return folder;
}

QString NotesModel::addSubPage(const QUrl &note, const QString &name)
{
    const QString folder = subPagesFolder(note, true);
    if (folder.isEmpty()) {
        return {};
    }
    return addNoteIn(QUrl::fromLocalFile(folder), name);
}

int NotesModel::subPageCount(const QUrl &note) const
{
    const QString path = note.isLocalFile() ? note.toLocalFile() : note.toString();
    const QFileInfo info(path);
    const QString folder = info.absolutePath() + u'/' + info.completeBaseName();
    if (info.isDir() || !QFileInfo(folder).isDir()) {
        return 0;
    }
    int count = 0;
    QDirIterator it(folder, m_nameFilters, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++count;
    }
    return count;
}

QString NotesModel::freeNoteName(const QString &folder, const QString &name) const
{
    const QString dir = QUrl::fromUserInput(folder).isLocalFile() ? QUrl::fromUserInput(folder).toLocalFile() : folder;
    const QString base = name.trimmed().isEmpty() ? i18nc("@item a new note's name", "Untitled") : name.trimmed();
    QString candidate = base;
    for (int n = 2; QFileInfo::exists(dir + u'/' + candidate + u".md"_s) || QFileInfo::exists(dir + u'/' + candidate); ++n) {
        candidate = base + u' ' + QString::number(n);
    }
    return candidate;
}

void NotesModel::deleteNote(const QUrl &path)
{
    if (path.isLocalFile()) {
        const QString file = path.toLocalFile();
        const QString folder = subPagesFolder(path, false);
        QFile::remove(file);
        // Its sub-pages go with it.
        if (!folder.isEmpty() && QFileInfo(folder).isDir()) {
            QDir(folder).removeRecursively();
        }
    }
    refresh();
}

void NotesModel::deleteFolder(const QUrl &path)
{
    if (path.isLocalFile()) {
        QDir(path.toLocalFile()).removeRecursively();
    }
    refresh();
}

QUrl NotesModel::renameNote(const QUrl &path, const QString &name)
{
    QFileInfo info(path.toLocalFile());
    QString cleanName = name;

    if (info.isDir()) {
        QString newPath = info.absolutePath() + u'/' + cleanName;
        if (QFile::exists(newPath) || QFile::exists(newPath + u".md"_s)) {
            Q_EMIT errorOccurred(i18nc("@info:status",
                                       "Unable to rename folder. A folder already "
                                       "exists with the same name."));
            return {};
        }
        if (!QFile::rename(path.toLocalFile(), newPath)) {
            Q_EMIT errorOccurred(i18nc("@info:status", "Failed to rename folder."));
            return {};
        }
        NoteMetadata::instance()->renameInOrder(info.absolutePath(), info.fileName(), cleanName);
        refresh();
        return QUrl::fromLocalFile(newPath);
    }

    if (cleanName.endsWith(u".md"_s))
        cleanName.chop(3);

    const QString newPath = info.absolutePath() + u'/' + cleanName + u".md"_s;
    const QString oldFolder = info.absolutePath() + u'/' + info.completeBaseName();
    const QString newFolder = info.absolutePath() + u'/' + cleanName;
    const bool hasFolder = QFileInfo(oldFolder).isDir();

    // The new name must be free for the note and for its sub-pages folder
    // (a folder of that name would become its sub-pages).
    if (QFile::exists(newPath) || (QFileInfo::exists(newFolder) && newFolder != oldFolder)) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to rename note. A note or folder already exists with the same name."));
        return {};
    }
    if (!QFile::rename(path.toLocalFile(), newPath)) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Failed to rename note."));
        return {};
    }
    if (hasFolder && oldFolder != newFolder && !QFile::rename(oldFolder, newFolder)) {
        QFile::rename(newPath, path.toLocalFile()); // keep them together
        Q_EMIT errorOccurred(i18nc("@info:status", "Failed to rename note."));
        return {};
    }
    NoteMetadata::instance()->renameInOrder(info.absolutePath(), info.fileName(), QFileInfo(newPath).fileName());
    if (hasFolder) {
        NoteMetadata::instance()->renameInOrder(info.absolutePath(), info.completeBaseName(), cleanName);
    }
    refresh();
    return QUrl::fromLocalFile(newPath);
}

void NotesModel::duplicateNote(const QUrl &path)
{
    const QString originalFilePath = path.toLocalFile();
    if (!QFile::exists(originalFilePath)) {
        Q_EMIT errorOccurred(tr("Original note file does not exist."));
        return;
    }

    const QFileInfo originalInfo(originalFilePath);
    const QDir dir = originalInfo.absoluteDir();

    const QString suffix = originalInfo.suffix();

    const QString copyBase = originalInfo.completeBaseName() % QLatin1String(" Copy");
    QString finalFileName = copyBase + u'.' + suffix;

    int counter = 1;
    while (dir.exists(finalFileName)) {
        finalFileName = copyBase + u' ' + QString::number(counter) + u'.' + suffix;
        counter++;
    }

    QString finalFilePath = dir.filePath(finalFileName);

    if (!QFile::copy(originalFilePath, finalFilePath)) {
        Q_EMIT errorOccurred(tr("Failed to copy the note file."));
    } else {
        // A duplicate is a new note: give it its own id and creation time, keep icon and tags.
        QFile copy(finalFilePath);
        if (copy.open(QFile::ReadOnly)) {
            FrontMatter::Split parts = FrontMatter::split(QString::fromUtf8(copy.readAll()));
            copy.close();
            QString raw = FrontMatter::setValue(parts.raw, u"id"_s, FrontMatter::newId());
            QDateTime now = QDateTime::currentDateTime();
            now.setTime(QTime(now.time().hour(), now.time().minute(), now.time().second()));
            raw = FrontMatter::setValue(raw, u"created"_s, QVariant(now));
            if (copy.open(QFile::WriteOnly | QFile::Truncate)) {
                copy.write(FrontMatter::join(raw, parts.body).toUtf8());
            }
        }
    }

    refresh();
}

void NotesModel::copyWholeNote(const QUrl &path)
{
    QString text;
    if (NoteIO::read(path.toLocalFile(), &text) != NoteIO::Status::Ok)
        return;

    const QString markdown = FrontMatter::split(text).body;

    QTextDocument doc;
    doc.setMarkdown(markdown);
    // Pasted elsewhere, note-relative images need absolute paths.
    const QString html = MDDataGenerator::resolveImageLinks(doc.toHtml(), QFileInfo(path.toLocalFile()).absolutePath());

    QMimeData *mime = new QMimeData();
    mime->setText(markdown);
    mime->setHtml(html);
    mime->setData(QStringLiteral("text/markdown"), markdown.toUtf8());
    mime->setData(QStringLiteral("text/plain"), markdown.toUtf8());

    QGuiApplication::clipboard()->setMimeData(mime);
}

bool NotesModel::moveEntry(const QUrl &source, const QUrl &destination)
{
    QFileInfo sourceInfo(source.toLocalFile());
    QFileInfo destInfo(destination.toLocalFile());

    if (!sourceInfo.exists() || !destInfo.isDir()) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Invalid move operation."));
        return false;
    }

    const QString srcPath = sourceInfo.absoluteFilePath();
    const QString destPath = destInfo.absoluteFilePath();
    // A note moves with its sub-pages folder.
    const QString srcFolder = sourceInfo.isDir() ? srcPath : sourceInfo.absolutePath() + u'/' + sourceInfo.completeBaseName();
    const bool hasFolder = !sourceInfo.isDir() && QFileInfo(srcFolder).isDir();

    if ((sourceInfo.isDir() || hasFolder) && (destPath == srcFolder || destPath.startsWith(srcFolder + u'/'))) {
        Q_EMIT errorOccurred(sourceInfo.isDir() ? i18nc("@info:status", "Cannot move a folder into itself.")
                                                : i18nc("@info:status", "Cannot move a note into its own sub-pages."));
        return false;
    }
    if (sourceInfo.absolutePath() == destPath) {
        return true; // already there
    }

    const QString newPath = destPath + u'/' + sourceInfo.fileName();
    const QString newFolder = destPath + u'/' + QFileInfo(srcFolder).fileName();
    if (QFileInfo::exists(newPath) || (hasFolder && QFileInfo::exists(newFolder))) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Unable to move: “%1” already exists there.", sourceInfo.completeBaseName()));
        return false;
    }

    // Open editors save first; relative image links are fixed up afterwards.
    NoteMetadata::instance()->beginRewrite();
    bool success = QFile::rename(srcPath, newPath);
    ImageLinks::Report report;
    if (!success) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Failed to move file."));
    } else {
        report = sourceInfo.isDir() ? ImageLinks::folderMoved(srcPath, newPath, m_path, m_path)
                                    : (newPath.endsWith(u".md"_s) ? ImageLinks::noteMoved(srcPath, newPath, m_path, m_path) : ImageLinks::Report());
        if (hasFolder) {
            if (QFile::rename(srcFolder, newFolder)) {
                report.add(ImageLinks::folderMoved(srcFolder, newFolder, m_path, m_path));
            } else {
                Q_EMIT errorOccurred(i18nc("@info:status", "Failed to move the sub-pages of “%1”.", sourceInfo.completeBaseName()));
            }
        }
    }
    NoteMetadata::instance()->endRewrite(report.changedNotes);
    refresh();

    return success;
}

bool NotesModel::moveIntoNote(const QUrl &source, const QUrl &targetNote)
{
    const QString src = QDir::cleanPath(source.toLocalFile());
    const QString target = QDir::cleanPath(targetNote.toLocalFile());
    if (src == target) {
        return false;
    }
    const QFileInfo srcInfo(src);
    const QString srcFolder = srcInfo.isDir() ? src : srcInfo.absolutePath() + u'/' + srcInfo.completeBaseName();
    if (target.startsWith(srcFolder + u'/')) {
        Q_EMIT errorOccurred(i18nc("@info:status", "Cannot move a note into its own sub-pages."));
        return false;
    }
    const QString folder = subPagesFolder(targetNote, false);
    if (folder.isEmpty()) {
        return false;
    }
    const bool existed = QFileInfo(folder).isDir();
    if (!existed && subPagesFolder(targetNote, true).isEmpty()) {
        return false;
    }
    const bool ok = moveEntry(source, QUrl::fromLocalFile(folder));
    if (!ok && !existed) {
        QDir().rmdir(folder);
        refresh();
    }
    return ok;
}

void NotesModel::updateColor()
{
    const QString dotDirectory = m_path + u'/' + u".directory"_s;
    if (QFile::exists(dotDirectory)) {
        m_color = KDesktopFile(dotDirectory).desktopGroup().readEntry("X-MarkNote-Color");
    } else {
        m_color = u"#00000000"_s;
    }
}

static void cleanupImageInDocument(QTextDocument &doc, bool setHeight = false)
{
    QSet<int> cursorPositionsToSkip;
    QTextBlock currentBlock = doc.begin();
    QTextBlock::iterator it;
    while (currentBlock.isValid()) {
        for (it = currentBlock.begin(); !it.atEnd(); ++it) {
            QTextFragment fragment = it.fragment();
            if (fragment.isValid()) {
                QTextImageFormat imageFormat = fragment.charFormat().toImageFormat();
                if (imageFormat.isValid()) {
                    int pos = fragment.position();
                    if (!cursorPositionsToSkip.contains(pos)) {
                        QTextCursor cursor(&doc);
                        cursor.setPosition(pos);
                        cursor.setPosition(pos + 1, QTextCursor::KeepAnchor);
                        cursor.removeSelectedText();

                        int width = 620;
                        QImage image(imageFormat.name());
                        if (image.width() < width) {
                            width = image.width();
                        }

                        if (setHeight) {
                            const int height = double(image.height()) / double(image.width()) * double(width);
                            cursor.insertHtml(u"<img width=\"" + QString::number(width) + u"\" height=\"" + QString::number(height) + u"\" src=\""_s
                                              + imageFormat.name() + u"\"\\>"_s);
                        } else {
                            cursor.insertHtml(u"<img width=\"" + QString::number(width) + u"\" src=\""_s + imageFormat.name() + u"\"\\>"_s);
                        }
                        cursorPositionsToSkip.insert(pos);
                    }
                }
            }
        }
        currentBlock = currentBlock.next();
    }
}

bool NotesModel::exportToPdf(const QUrl &path, const QUrl &destination)
{
    if (!QFile::exists(path.toLocalFile()))
        return false;
    QString text;
    if (NoteIO::read(path.toLocalFile(), &text) != NoteIO::Status::Ok)
        return false;

    // Metadata stays out of exports.
    QByteArray data = FrontMatter::split(text).body.toUtf8();
    QPdfWriter writer(destination.toLocalFile());
    writer.setTitle(path.toLocalFile().split(QLatin1Char('/')).constLast());

    QTextDocument doc;
    // Relative image links are relative to the note.
    doc.setBaseUrl(QUrl::fromLocalFile(QFileInfo(path.toLocalFile()).absolutePath() + u'/'));
    doc.setMarkdown(QString::fromUtf8(data));

    cleanupImageInDocument(doc);
    doc.print(&writer);
    return true;
}

bool NotesModel::exportToHtml(const QUrl &path, const QUrl &destination)
{
    if (!QFile::exists(path.toLocalFile()))
        return false;
    QString text;
    if (NoteIO::read(path.toLocalFile(), &text) != NoteIO::Status::Ok)
        return false;

    // Metadata stays out of exports.
    QByteArray data = FrontMatter::split(text).body.toUtf8();
    QByteArray output;

#if __has_include(<md4c-html.h>)
    md_html(
        data.constData(),
        data.size(),
        [](const MD_CHAR *data, MD_SIZE size, void *output) {
            auto out = static_cast<QByteArray *>(output);
            *out += QByteArray(data, size);
        },
        &output,
        MD_FLAG_TASKLISTS | MD_FLAG_STRIKETHROUGH | MD_FLAG_LATEXMATHSPANS | MD_FLAG_TABLES | MD_FLAG_COLLAPSEWHITESPACE,
        0);
#else
    QTextDocument doc;
    // Relative image links are relative to the note.
    doc.setBaseUrl(QUrl::fromLocalFile(QFileInfo(path.toLocalFile()).absolutePath() + u'/'));
    doc.setMarkdown(QString::fromUtf8(data));
    output = doc.toHtml().toUtf8();
#endif

    // The HTML file is saved elsewhere: make note-relative images absolute.
    output = MDDataGenerator::resolveImageLinks(QString::fromUtf8(output), QFileInfo(path.toLocalFile()).absolutePath()).toUtf8();

    QFile exportFile(destination.toLocalFile());
    if (!exportFile.open(QFile::WriteOnly))
        return false;

    exportFile.write(output);
    return true;
}

bool NotesModel::exportToOdt(const QUrl &path, const QUrl &destination)
{
    if (!QFile::exists(path.toLocalFile()))
        return false;
    QString text;
    if (NoteIO::read(path.toLocalFile(), &text) != NoteIO::Status::Ok)
        return false;

    // Metadata stays out of exports.
    QByteArray data = FrontMatter::split(text).body.toUtf8();

    QTextDocument doc;
    // Relative image links are relative to the note.
    doc.setBaseUrl(QUrl::fromLocalFile(QFileInfo(path.toLocalFile()).absolutePath() + u'/'));
    doc.setMarkdown(QString::fromUtf8(data));
    cleanupImageInDocument(doc, true);

    QTextDocumentWriter writer(destination.toLocalFile(), "odf");
    writer.write(&doc);
    return true;
}

bool NotesModel::noteExists(const QString &noteName) const
{
    if (m_path.isEmpty() || noteName.isEmpty()) {
        return false;
    }

    QString fileName = noteName;
    if (!fileName.endsWith(QStringLiteral(".md"))) {
        fileName += QStringLiteral(".md");
    }

    return QFile::exists(m_path + u'/' + fileName);
}

bool NotesModel::existsIn(const QUrl &parentFolder, const QString &name, bool isFolder) const
{
    const QString parent = parentFolder.isEmpty() ? m_path : parentFolder.toLocalFile();
    if (parent.isEmpty() || name.isEmpty()) {
        return false;
    }
    QString fileName = name;
    if (!isFolder && !fileName.endsWith(u".md"_s)) {
        fileName += u".md"_s;
    }
    return QFileInfo::exists(parent + u'/' + fileName);
}

QUrl NotesModel::urlOf(const QString &path)
{
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

int NotesModel::totalNotesCount() const
{
    return m_totalNotesCount;
}

int NotesModel::totalFoldersCount() const
{
    return m_totalFoldersCount;
}

QVariantList NotesModel::tagsInUse() const
{
    QMap<QString, int> counts;
    std::function<void(const Node *)> count = [&](const Node *node) {
        for (const Node *child : node->children) {
            if (!child->isDir) {
                for (const QString &tag : std::as_const(details(child)->tags)) {
                    ++counts[tag];
                }
            }
            count(child);
        }
    };
    if (m_root) {
        count(m_root);
    }
    QVariantList tags;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        tags << QVariantMap{{u"name"_s, it.key()}, {u"count"_s, it.value()}};
    }
    return tags;
}

void NotesModel::updateTotalNotesCount()
{
    if (m_path.isEmpty()) {
        if (m_totalNotesCount != 0 || m_totalFoldersCount != 0) {
            m_totalNotesCount = 0;
            m_totalFoldersCount = 0;
            Q_EMIT totalNotesCountChanged();
            Q_EMIT totalFoldersCountChanged();
        }
        return;
    }

    // What the list shows: no empty Inbox, and a note's sub-pages folder is not a folder.
    int noteCount = 0;
    int folderCount = 0;
    std::function<void(const Node *)> count = [&](const Node *node) {
        for (const Node *child : node->children) {
            if (child->isDir) {
                ++folderCount;
            } else if (child->path.endsWith(u".md"_s)) {
                ++noteCount;
            }
            count(child);
        }
    };
    if (m_root) {
        count(m_root);
    }

    if (m_totalNotesCount != noteCount) {
        m_totalNotesCount = noteCount;
        Q_EMIT totalNotesCountChanged();
    }

    if (m_totalFoldersCount != folderCount) {
        m_totalFoldersCount = folderCount;
        Q_EMIT totalFoldersCountChanged();
    }
}

#include "moc_notesmodel.cpp"
