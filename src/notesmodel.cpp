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

    connect(NoteMetadata::instance(), &NoteMetadata::metadataChanged, this, [this](const QString &path) {
        const QModelIndex idx = indexForPath(path);
        if (idx.isValid()) {
            if (Node *node = nodeFor(idx)) {
                node->modified = QFileInfo(node->path).lastModified();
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

QString NotesModel::containerOf(const Node *node)
{
    if (node->isDir) {
        return node->path;
    }
    QString folder = node->path;
    const qsizetype dot = folder.lastIndexOf(u'.');
    if (dot > folder.lastIndexOf(u'/')) {
        folder.truncate(dot);
    }
    return folder;
}

// What a folder shows: its notes and folders, without hidden ones and
// without the sub-pages folders of its notes (they are the notes' children).
QStringList NotesModel::entriesOf(const QString &folder) const
{
    QDir dir(folder);
    const QFileInfoList infos = dir.entryInfoList(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    QSet<QString> noteBases;
    QStringList notes;
    QStringList dirs;
    for (const QFileInfo &info : infos) {
        if (info.isDir()) {
            dirs << info.fileName();
        } else if (QDir::match(m_nameFilters, info.fileName())) {
            noteBases.insert(info.completeBaseName());
            // The notebook's Inbox is not shown while it is empty (docs/todo.md, "The Inbox").
            if (!ActionNotes::instance()->isHiddenInbox(info.filePath())) {
                notes << info.fileName();
            }
        }
    }
    QStringList out;
    for (const QString &d : std::as_const(dirs)) {
        if (!noteBases.contains(d)) {
            out << folder + u'/' + d;
        }
    }
    for (const QString &n : std::as_const(notes)) {
        out << folder + u'/' + n;
    }
    return out;
}

NotesModel::Node *NotesModel::newNode(const QString &path, Node *parent)
{
    auto *node = new Node;
    node->path = path;
    const QFileInfo info(path);
    node->isDir = info.isDir();
    node->modified = info.lastModified();
    node->parent = parent;
    populate(node);
    return node;
}

// Loads @p node's children (it has none yet) and watches the folder they live in.
void NotesModel::populate(Node *node)
{
    const QString folder = containerOf(node);
    node->hasContainer = QFileInfo(folder).isDir() && (node->isDir || node->path != folder);
    if (!node->hasContainer) {
        return;
    }
    m_byContainer.insert(folder, node);
    m_watcher->addPath(folder);
    const QStringList entries = entriesOf(folder);
    for (const QString &entry : entries) {
        node->children << newNode(entry, node);
    }
}

// Forgets the folders watched for @p node and everything under it.
void NotesModel::forget(Node *node)
{
    for (Node *child : std::as_const(node->children)) {
        forget(child);
    }
    if (node->hasContainer) {
        const QString folder = containerOf(node);
        if (m_byContainer.value(folder) == node) {
            m_byContainer.remove(folder);
            m_watcher->removePath(folder);
        }
    }
}

// Brings @p node's children in line with the disk (rows removed, added, updated).
void NotesModel::syncNode(Node *node)
{
    const QString folder = containerOf(node);
    const bool hasContainer = QFileInfo(folder).isDir() && (node->isDir || node->path != folder);
    const QModelIndex parentIndex = indexFor(node);
    const QStringList entries = hasContainer ? entriesOf(folder) : QStringList();
    const QSet<QString> wanted(entries.cbegin(), entries.cend());

    if (hasContainer != node->hasContainer) {
        if (hasContainer) {
            m_byContainer.insert(folder, node);
            m_watcher->addPath(folder);
        } else if (m_byContainer.value(folder) == node) {
            m_byContainer.remove(folder);
            m_watcher->removePath(folder);
        }
        node->hasContainer = hasContainer;
    }

    // Gone (or a folder that became a note's sub-pages folder, or a note turned into a folder).
    for (int row = node->children.size() - 1; row >= 0; --row) {
        Node *child = node->children.at(row);
        if (wanted.contains(child->path) && child->isDir == QFileInfo(child->path).isDir()) {
            continue;
        }
        beginRemoveRows(parentIndex, row, row);
        forget(child);
        node->children.removeAt(row);
        delete child;
        endRemoveRows();
    }

    QSet<QString> have;
    for (Node *child : std::as_const(node->children)) {
        have.insert(child->path);
        const QDateTime modified = QFileInfo(child->path).lastModified();
        if (modified != child->modified) {
            child->modified = modified;
            const QModelIndex idx = indexFor(child);
            Q_EMIT dataChanged(idx, idx, {Role::Date, Role::Month, Role::Created, Role::CreatedText, Role::CreatedShort});
        }
        // A note whose sub-pages folder appeared or went away.
        if (!child->isDir) {
            const QString childFolder = containerOf(child);
            if (QFileInfo(childFolder).isDir() != child->hasContainer) {
                const bool before = !child->children.isEmpty();
                syncNode(child);
                if (before != !child->children.isEmpty()) {
                    const QModelIndex idx = indexFor(child);
                    Q_EMIT dataChanged(idx, idx, {Role::HasSubPages});
                }
            }
        }
    }

    for (const QString &entry : entries) {
        if (have.contains(entry)) {
            continue;
        }
        const int row = node->children.size();
        beginInsertRows(parentIndex, row, row);
        node->children << newNode(entry, node);
        endInsertRows();
    }
}

void NotesModel::scheduleSync(const QString &folder)
{
    m_pending.insert(QDir::cleanPath(folder));
    m_syncTimer->start();
}

void NotesModel::processPending()
{
    const QSet<QString> pending = std::exchange(m_pending, {});
    bool any = false;
    for (const QString &folder : pending) {
        Node *node = m_byContainer.value(folder);
        if (!node) {
            continue;
        }
        const bool before = !node->children.isEmpty();
        syncNode(node);
        if (!node->isDir && node != m_root && before != !node->children.isEmpty()) {
            const QModelIndex idx = indexFor(node);
            Q_EMIT dataChanged(idx, idx, {Role::HasSubPages});
        }
        // The parent folder decides whether a note has a sub-pages folder; recheck it too.
        if (Node *parent = node->parent) {
            syncNode(parent); // (can delete node)
        }
        any = true;
    }
    if (any) {
        updateTotalNotesCount();
        ActionNotes::instance()->treeChanged(); // cards look their notes up by id again
    }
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
            if (child->isDir || child->hasContainer || QFileInfo(containerOf(child)).isDir()) {
                walk(child);
            }
        }
    };
    walk(m_root);
    updateTotalNotesCount();
}

NotesModel::Node *NotesModel::nodeFor(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return m_root;
    }
    return static_cast<Node *>(index.internalPointer());
}

QModelIndex NotesModel::indexFor(Node *node) const
{
    if (!node || node == m_root || !node->parent) {
        return {};
    }
    return createIndex(node->parent->children.indexOf(node), 0, node);
}

QModelIndex NotesModel::indexForPath(const QString &path) const
{
    if (!m_root) {
        return {};
    }
    const QString clean = QDir::cleanPath(path);
    if (!clean.startsWith(m_path + u'/')) {
        return {};
    }
    Node *node = m_root;
    while (node) {
        Node *next = nullptr;
        for (Node *child : std::as_const(node->children)) {
            if (child->path == clean) {
                return indexFor(child);
            }
            const QString folder = containerOf(child);
            if (clean.startsWith(folder + u'/')) {
                next = child;
            }
        }
        node = next;
    }
    return {};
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
    m_pending.clear();
    delete m_root;
    m_path = cleanPath;
    m_root = new Node;
    m_root->path = m_path;
    m_root->isDir = true;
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

QVariant NotesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};

    const Node *node = nodeFor(index);
    const QString &filePath = node->path;

    switch (role) {
    case Qt::DisplayRole:
    case Role::Name: {
        QString name = QFileInfo(filePath).fileName();
        if (!node->isDir && name.endsWith(u".md"_s)) {
            name.chop(3);
        }
        return name;
    }
    case Role::FileUrl:
        return QUrl::fromLocalFile(filePath);
    case Role::Path:
        return filePath;
    case Role::Date:
        return node->modified;
    case Role::Month:
        return node->modified.toString(u"MMMM yyyy"_s);
    case Role::Color:
        return m_color;
    case Role::IsFolder:
        return node->isDir;
    case Role::Created:
        if (node->isDir) {
            return FrontMatter::fileCreationTime(filePath);
        }
        return NoteMetadata::instance()->createdForFile(filePath);
    case Role::CreatedShort: {
        const QDateTime created = data(index, Role::Created).toDateTime();
        return NoteMetadata::instance()->formatCreatedShort(created);
    }
    case Role::CreatedText: {
        const QDateTime created = data(index, Role::Created).toDateTime();
        return NoteMetadata::instance()->formatCreated(created);
    }
    case Role::Icon:
        if (node->isDir) {
            return NoteMetadata::instance()->folderIconForPath(filePath);
        }
        return NoteMetadata::instance()->metaForFile(filePath).icon;
    case Role::IconIsEmoji:
        return NoteMetadata::isEmoji(data(index, Role::Icon).toString());
    case Role::Tags:
        if (node->isDir) {
            return QStringList();
        }
        return NoteMetadata::instance()->metaForFile(filePath).tags;
    case Role::ManualOrder:
        return NoteMetadata::instance()->manualSortKey(filePath);
    case Role::HasSubPages:
        return !node->isDir && !node->children.isEmpty();
    case Role::SubPagesPath:
        return node->isDir ? QString() : containerOf(node);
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

int NotesModel::totalNotesCount() const
{
    return m_totalNotesCount;
}

int NotesModel::totalFoldersCount() const
{
    return m_totalFoldersCount;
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

    int noteCount = 0;
    int folderCount = 0;

    QDirIterator it(m_path, QDir::AllEntries | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);

    while (it.hasNext()) {
        it.next();
        if (it.fileInfo().isDir()) {
            // A note's sub-pages folder is not shown as a folder.
            if (!QFileInfo::exists(it.filePath() + u".md"_s)) {
                folderCount++;
            }
        } else if (it.fileInfo().suffix() == u"md"_s && !ActionNotes::instance()->isHiddenInbox(it.filePath())) {
            noteCount++;
        }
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
