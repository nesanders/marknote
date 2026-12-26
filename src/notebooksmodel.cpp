// SPDX-FileCopyrightText: 2023 Mathis Brüchert <mbb@kaidan.im>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "notebooksmodel.h"
#include "actionnotes.h"
#include "notemetadata/imagelinks.h"
#include "notemetadata/notemetadata.h"
#include "vaults.h"
#include <QDebug>
#include <QDirIterator>
#include <QFile>
#include <QStandardPaths>

#include <KConfigGroup>
#include <KLocalizedString>
#include <KDesktopFile>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

NoteBooksModel::NoteBooksModel(QObject *parent)
    : QAbstractListModel(parent)
{
    NoteMetadata::instance(); // (made here, not on the thread that counts)
    // The Inbox shows in the note count when something is put in it, and goes when it is empty again.
    connect(ActionNotes::instance(), &ActionNotes::inboxMayHaveChanged, this, [this](const QString &path) {
        if (!m_directory) {
            return;
        }
        forget(QFileInfo(path).absolutePath());
        for (int i = 0; i < m_names.count(); ++i) {
            if (path.startsWith(pathOf(i) + u'/')) {
                const auto idx = index(i, 0);
                Q_EMIT dataChanged(idx, idx, {Role::NoteCount});
                break;
            }
        }
    });

    // Whether an encrypted notebook's Inbox is empty shows only while it is unlocked.
    connect(Vaults::instance(), &Vaults::changed, this, [this]() {
        forget();
        if (!m_names.isEmpty()) {
            Q_EMIT dataChanged(index(0, 0), index(int(m_names.count()) - 1, 0), {Role::NoteCount});
        }
    });

    // Once for all the folders a sync changes.
    m_countTimer.setSingleShot(true);
    m_countTimer.setInterval(1000);
    connect(&m_countTimer, &QTimer::timeout, this, [this]() {
        const QSet<QString> changed = std::exchange(m_changed, {});
        checkNames();
        for (int i = 0; i < m_names.count(); ++i) {
            const QString notebookPath = pathOf(i);
            for (const QString &path : changed) {
                if (path == notebookPath || path.startsWith(notebookPath + u'/')) {
                    const auto idx = index(i, 0);
                    Q_EMIT dataChanged(idx, idx, {Role::NoteCount});
                    break;
                }
            }
        }
    });

    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &path) {
        if (!m_directory)
            return;

        QString cleanChangedPath = QDir::cleanPath(path);
        forget(cleanChangedPath); // counted again when next asked for

        // Dynamically watch any newly created subdirectories, and let go of what went
        // away (a renamed folder is still watched under its old name, with all in it).
        const QStringList dirs = QDir(cleanChangedPath).entryList(QDir::AllDirs | QDir::Hidden | QDir::NoDotAndDotDot);
        const QSet<QString> names(dirs.cbegin(), dirs.cend());
        const QString prefix = cleanChangedPath + u'/';
        QSet<QString> watched;
        QStringList gone;
        const QStringList directories = m_watcher.directories();
        for (const QString &directory : directories) {
            if (!directory.startsWith(prefix)) {
                continue;
            }
            const QString name = directory.mid(prefix.size()).section(u'/', 0, 0);
            if (names.contains(name)) {
                watched.insert(directory);
            } else {
                gone << directory;
                forget(directory);
            }
        }
        if (!gone.isEmpty()) {
            m_watcher.removePaths(gone);
        }
        for (const QString &name : dirs) {
            if (!name.startsWith(u'.') && !watched.contains(prefix + name)) {
                m_watcher.addPath(prefix + name);
            }
        }

        m_changed.insert(cleanChangedPath);
        if (!m_countTimer.isActive()) {
            m_countTimer.start();
        }
    });
}

int NoteBooksModel::rowCount(const QModelIndex &index) const
{
    return index.isValid() ? 0 : int(m_names.count());
}

QStringList NoteBooksModel::namesOnDisk() const
{
    return m_directory ? m_directory->entryList(QDir::AllDirs | QDir::NoDotAndDotDot) : QStringList();
}

QString NoteBooksModel::pathOf(int row) const
{
    return QDir::cleanPath(m_directory->path() + u'/' + m_names.at(row));
}

void NoteBooksModel::checkNames()
{
    if (const QStringList names = namesOnDisk(); names != m_names) {
        beginResetModel();
        m_names = names;
        endResetModel();
    }
}

QVariant NoteBooksModel::data(const QModelIndex &index, int role) const
{
    if (!m_directory || index.row() < 0 || index.row() >= m_names.count()) {
        return {};
    }

    const QFileInfo entry(pathOf(index.row()));

    switch (role) {
    case Role::Path:
        return entry.filePath();

    case Role::Icon: {
        const QString dotDirectory = entry.filePath() % u'/' % QStringLiteral(".directory");
        if (QFile::exists(dotDirectory)) {
            return KDesktopFile(dotDirectory).readIcon();
        } else {
            return QStringLiteral("addressbook-details");
        }
    }
    case Role::Color: {
        const QString dotDirectory = entry.filePath() % u'/' % QStringLiteral(".directory");
        if (QFile::exists(dotDirectory)) {
            return KDesktopFile(dotDirectory).desktopGroup().readEntry("X-MarkNote-Color");
        } else {
            return QStringLiteral("#00000000");
        }
    }
    case Role::NoteCount:
        return notesIn(entry.filePath());

    case Role::Name:
    case Qt::DisplayRole:
        return m_names.at(index.row());
    }

    return {};
}

int NoteBooksModel::notesIn(const QString &notebook) const
{
    int notes = 0;
    QStringList folders{notebook};
    while (!folders.isEmpty()) {
        const auto it = m_folders.constFind(folders.takeLast());
        if (it == m_folders.cend()) {
            count(notebook);
            return m_counts.value(notebook, -1); // the last known one meanwhile
        }
        notes += it->notes;
        folders += it->folders;
    }
    m_counts.insert(notebook, notes);
    return notes;
}

/// The folders of a notebook that are not in @p known. (On another thread.)
QHash<QString, NoteBooksModel::Folder> NoteBooksModel::readFolders(const QString &notebook, const QHash<QString, Folder> &known)
{
    QHash<QString, Folder> out;
    QStringList folders{notebook};
    while (!folders.isEmpty()) {
        const QString path = folders.takeLast();
        if (const auto it = known.constFind(path); it != known.cend()) {
            folders += it->folders;
            continue;
        }
        Folder found;
        found.modified = QFileInfo(path).lastModified();
        const QFileInfoList entries = QDir(path).entryInfoList(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Unsorted);
        for (const QFileInfo &info : entries) {
            if (info.isDir()) {
                if (!info.isSymLink()) {
                    found.folders << info.filePath();
                }
            } else if (info.fileName().endsWith(u".md"_s, Qt::CaseInsensitive) && !ActionNotes::instance()->isHiddenInbox(info)) {
                ++found.notes; // (The notebook's Inbox does not count while it is empty, docs/todo.md.)
            }
        }
        out.insert(path, found);
        folders += found.folders;
    }
    return out;
}

/// Looks at every note for an empty Inbox, which can take long for many of them: not on the thread that shows the window.
void NoteBooksModel::count(const QString &notebook) const
{
    if (m_counting.contains(notebook)) {
        return;
    }
    m_counting.insert(notebook);
    auto *self = const_cast<NoteBooksModel *>(this);
    auto *watcher = new QFutureWatcher<QHash<QString, Folder>>(self);
    connect(watcher, &QFutureWatcherBase::finished, self, [self, watcher, notebook]() {
        watcher->deleteLater();
        const QHash<QString, Folder> read = watcher->result();
        self->m_counting.remove(notebook);
        for (auto it = read.cbegin(); it != read.cend(); ++it) {
            self->m_watcher.addPath(it.key());
            // Not what changed since it was read: that is counted again.
            if (!self->m_forgotten.contains(it.key()) && !self->m_forgotten.contains(QString()) && QFileInfo(it.key()).lastModified() == it->modified) {
                self->m_folders.insert(it.key(), *it);
            }
        }
        if (self->m_counting.isEmpty()) {
            self->m_forgotten.clear();
        }
        for (int i = 0; self->m_directory && i < self->m_names.count(); ++i) {
            if (self->pathOf(i) == notebook) {
                const auto idx = self->index(i, 0);
                Q_EMIT self->dataChanged(idx, idx, {Role::NoteCount});
            }
        }
    });
    watcher->setFuture(QtConcurrent::run(&NoteBooksModel::readFolders, notebook, m_folders));
}

void NoteBooksModel::forget(const QString &folder)
{
    if (folder.isEmpty()) {
        m_folders.clear();
    } else {
        m_folders.remove(folder);
    }
    if (!m_counting.isEmpty()) {
        m_forgotten.insert(folder);
    }
}

QHash<int, QByteArray> NoteBooksModel::roleNames() const
{
    return {
        {Role::Icon, "iconName"},
        {Role::Path, "path"},
        {Role::Name, "name"},
        {Role::Color, "color"},
        {Role::NoteCount, "noteCount"},
    };
}

QString NoteBooksModel::addNoteBook(const QString &name, const QString &icon, const QString &color)
{
    Q_ASSERT(m_directory);

    checkNames();
    m_directory->mkdir(name);
    const QStringList names = namesOnDisk();
    const int row = int(names.indexOf(name));
    const bool added = row >= 0 && !m_names.contains(name);
    if (added) {
        beginInsertRows(QModelIndex(), row, row);
    }

    m_watcher.addPath(QDir::cleanPath(m_directory->path() + u'/' + name));
    const QString dotDirectory = QDir::cleanPath(m_directory->path() + u'/' + name + u"/.directory"_s);

    KConfig desktopFile(dotDirectory, KConfig::SimpleConfig);
    auto desktopEntry = desktopFile.group(u"Desktop Entry"_s);
    desktopEntry.writeEntry("Icon", icon);
    desktopEntry.writeEntry("X-MarkNote-Color", color);
    desktopFile.sync();

    if (added) {
        m_names = names;
        endInsertRows();
    }

    return QDir::cleanPath(m_directory->path() + u'/' + name);
}

void NoteBooksModel::editNoteBook(const QString &path, const QString &name, const QString &icon, const QString &color)
{
    Q_ASSERT(m_directory);

    const auto oldName = path.split(QLatin1Char('/')).constLast();

    const QString dotDirectory = QDir::cleanPath(m_directory->path() + u'/' + oldName + u"/.directory"_s);
    KConfig desktopFile(dotDirectory, KConfig::SimpleConfig);
    auto desktopEntry = desktopFile.group(u"Desktop Entry"_s);
    desktopEntry.writeEntry("Icon", icon);
    desktopEntry.writeEntry("X-MarkNote-Color", color);
    desktopFile.sync();

    if (oldName != name) {
        checkNames();
        const int oldIndex = int(m_names.indexOf(oldName));
        if (oldIndex >= 0 && QDir(m_directory->path()).rename(oldName, name)) {
            const QStringList names = namesOnDisk();
            const int newIndex = int(names.indexOf(name));
            if (newIndex != oldIndex) {
                beginMoveRows(QModelIndex(), oldIndex, oldIndex, QModelIndex(), newIndex > oldIndex ? newIndex + 1 : newIndex);
                m_names = names;
                endMoveRows();
            } else {
                m_names = names;
            }

            m_watcher.removePath(path);
            m_watcher.addPath(QDir::cleanPath(m_directory->path() + u'/' + name));
            m_counts.insert(pathOf(newIndex), m_counts.value(QDir::cleanPath(path), -1));

            const QModelIndex changedIdx = index(newIndex, 0);
            Q_EMIT dataChanged(changedIdx, changedIdx);
        }

        Q_EMIT noteBookRenamed(oldName, name, QDir::cleanPath(m_directory->path() + u'/' + name));
        return;
    }

    const auto idx = indexForPath(path);
    if (idx.isValid()) {
        Q_EMIT dataChanged(idx, idx);
    }
}

void NoteBooksModel::deleteNoteBook(const QString &path)
{
    const auto idx = indexForPath(path);
    if (!idx.isValid()) {
        return;
    }

    beginRemoveRows({}, idx.row(), idx.row());

    m_watcher.removePath(path);

    QDir directory(path);
    // TODO(carl): Move to trash instead
    directory.removeRecursively();
    m_names.removeAt(idx.row());
    endRemoveRows();
}

void NoteBooksModel::moveNote(const QString &noteUri, const QString &notebookPath)
{
    const QString notePath = QUrl(noteUri).toLocalFile();

    if (notePath.isEmpty()) {
        qWarning() << "Invalid note URI:" << noteUri;
        return;
    }

    if (!QFile::exists(notePath)) {
        qWarning() << "Source note does not exist:" << notePath;
        return;
    }

    const QString fileName = QFileInfo(notePath).fileName();
    const QString newPath = QDir::cleanPath(QDir(notebookPath).filePath(fileName));

    if (QFile::exists(newPath)) {
        qWarning() << "Target note already exists:" << newPath;
        return;
    }

    // Its sub-pages folder goes with it (docs/pages.md).
    const QString subPages = QFileInfo(notePath).absolutePath() + u'/' + QFileInfo(notePath).completeBaseName();
    const bool hasSubPages = QFileInfo(subPages).isDir();
    const QString newSubPages = QDir::cleanPath(QDir(notebookPath).filePath(QFileInfo(subPages).fileName()));
    if (hasSubPages && QFileInfo::exists(newSubPages)) {
        Vaults::instance()->reportError(i18n("“%1” already exists in that notebook.", QFileInfo(subPages).fileName()));
        return;
    }

    // Between notebooks with different encryption the note is re-written:
    // decrypted from the old notebook, encrypted (or not) for the new one.
    // Both need to be unlocked, so nothing is left unreadable.
    const QString fromVault = Vaults::notebookOf(notePath);
    const QString toVault = Vaults::notebookOf(QDir(notebookPath).filePath(fileName));
    QString plaintext;
    const bool reencrypt = fromVault != toVault;
    QHash<QString, QString> subPageTexts; // relative path in the folder → plain text
    if (reencrypt) {
        QString error;
        if ((!toVault.isEmpty() && Vaults::instance()->isLocked(toVault)) || NoteIO::read(notePath, &plaintext, &error) != NoteIO::Status::Ok) {
            Vaults::instance()->reportError(i18n("Unlock both notebooks before moving a note between them."));
            return;
        }
        if (hasSubPages) {
            QDirIterator it(subPages, {u"*.md"_s}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString path = it.next();
                QString text;
                if (NoteIO::read(path, &text, &error) != NoteIO::Status::Ok) {
                    Vaults::instance()->reportError(i18n("Unlock both notebooks before moving a note between them."));
                    return;
                }
                subPageTexts.insert(QDir(subPages).relativeFilePath(path), text);
            }
        }
    }

    // The note's own images go with it; links to other images are rewritten
    // (or the images copied, since they are in another notebook now).
    NoteMetadata::instance()->beginRewrite();
    if (!QFile::rename(notePath, newPath)) {
        qWarning() << "Failed to move note from" << notePath << "to" << newPath;
        NoteMetadata::instance()->endRewrite({});
        return;
    }
    if (reencrypt) {
        QString error;
        if (!NoteIO::write(newPath, plaintext, &error, NoteIO::OverEncrypted::Replace)) {
            qWarning() << "Failed to re-encrypt moved note" << newPath << error;
        }
    }
    QString oldNotebook;
    if (m_directory) {
        const QString rel = QDir(m_directory->path()).relativeFilePath(notePath);
        oldNotebook = QDir(m_directory->path()).filePath(rel.section(u'/', 0, 0));
    }
    auto report = ImageLinks::noteMoved(notePath, newPath, oldNotebook, QDir::cleanPath(notebookPath));
    if (hasSubPages) {
        if (QFile::rename(subPages, newSubPages)) {
            for (auto it = subPageTexts.cbegin(); it != subPageTexts.cend(); ++it) {
                QString error;
                if (!NoteIO::write(newSubPages + u'/' + it.key(), it.value(), &error, NoteIO::OverEncrypted::Replace)) {
                    qWarning() << "Failed to re-encrypt moved sub-page" << it.key() << error;
                }
            }
            report.add(ImageLinks::folderMoved(subPages, newSubPages, oldNotebook, QDir::cleanPath(notebookPath)));
        } else {
            qWarning() << "Failed to move the sub-pages of" << notePath;
        }
    }
    NoteMetadata::instance()->endRewrite(report.changedNotes);
}

QString NoteBooksModel::iconNameForPath(const QString &path) const
{
    const auto idx = indexForPath(path);
    if (idx.isValid()) {
        return data(idx, Role::Icon).toString();
    }
    return QStringLiteral("addressbook-details");
}

QString NoteBooksModel::colorForPath(const QString &path) const
{
    const auto idx = indexForPath(path);
    if (idx.isValid()) {
        return data(idx, Role::Color).toString();
    }
    return QStringLiteral("#ffffff");
}

QModelIndex NoteBooksModel::indexForPath(const QString &path) const
{
    const int row = int(m_names.indexOf(path.split(QLatin1Char('/')).constLast()));
    return row < 0 ? QModelIndex() : index(row, 0);
}

QString NoteBooksModel::storagePath() const
{
    return m_storagePath;
}

void NoteBooksModel::setStoragePath(const QString &storagePath)
{
    if (m_storagePath == storagePath) {
        return;
    }
    m_storagePath = storagePath;
    beginResetModel();
    m_directory = QDir(m_storagePath);
    m_directory->mkpath(QStringLiteral("."));
    m_names = namesOnDisk();
    forget();
    m_counts.clear();
    updateWatches();
    endResetModel();
    Q_EMIT storagePathChanged();
}

void NoteBooksModel::updateWatches()
{
    const QStringList files = m_watcher.files();
    if (!files.isEmpty()) {
        m_watcher.removePaths(files);
    }

    const QStringList dirs = m_watcher.directories();
    if (!dirs.isEmpty()) {
        m_watcher.removePaths(dirs);
    }

    if (!m_directory) {
        return;
    }

    // Watch the root storage directory (to detect new top-level notebooks)
    m_watcher.addPath(m_directory->path());

    // Recursively add all notebooks and their deep subfolders to the watcher
    QDirIterator it(m_directory->path(), QDir::AllDirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        m_watcher.addPath(it.next());
    }
}

#include "moc_notebooksmodel.cpp"
