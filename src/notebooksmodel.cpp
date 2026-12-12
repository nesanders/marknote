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

using namespace Qt::StringLiterals;

NoteBooksModel::NoteBooksModel(QObject *parent)
    : QAbstractListModel(parent)
{
    // The Inbox shows in the note count when something is put in it, and goes when it is empty again.
    connect(ActionNotes::instance(), &ActionNotes::inboxMayHaveChanged, this, [this](const QString &path) {
        if (!m_directory) {
            return;
        }
        const auto entries = m_directory->entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot);
        for (int i = 0; i < entries.count(); ++i) {
            if (path.startsWith(QDir::cleanPath(entries.at(i).filePath()) + u'/')) {
                const auto idx = index(i, 0);
                Q_EMIT dataChanged(idx, idx, {Role::NoteCount});
                break;
            }
        }
    });

    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &path) {
        if (!m_directory)
            return;

        QString cleanChangedPath = QDir::cleanPath(path);

        // Dynamically watch any newly created subdirectories
        QDir dir(cleanChangedPath);
        const auto newDirs = dir.entryList(QDir::AllDirs | QDir::NoDotAndDotDot);
        for (const auto &d : newDirs) {
            QString newDirPath = QDir::cleanPath(cleanChangedPath + u'/' + d);
            if (!m_watcher.directories().contains(newDirPath)) {
                m_watcher.addPath(newDirPath);
            }
        }

        // Identify the parent notebook and trigger a UI refresh for its NoteCount
        const auto entries = m_directory->entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot);
        for (int i = 0; i < entries.count(); ++i) {
            QString notebookPath = QDir::cleanPath(entries.at(i).filePath());

            // Match the exact notebook directory, or any nested subdirectory within it
            if (cleanChangedPath == notebookPath || cleanChangedPath.startsWith(notebookPath + u'/')) {
                const auto idx = index(i, 0);
                Q_EMIT dataChanged(idx, idx, {Role::NoteCount});
                break;
            }
        }
    });
}

int NoteBooksModel::rowCount(const QModelIndex &index) const
{
    return index.isValid() || !m_directory ? 0 : m_directory->entryList(QDir::AllDirs | QDir::NoDotAndDotDot).count();
}

QVariant NoteBooksModel::data(const QModelIndex &index, int role) const
{
    Q_ASSERT(m_directory);

    const auto entry = m_directory->entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot).at(index.row());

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
    case Role::NoteCount: {
        QDirIterator it(entry.filePath(), QStringList{QStringLiteral("*.md")}, QDir::Files, QDirIterator::Subdirectories);

        int noteCount = 0;

        while (it.hasNext()) {
            it.next();
            // The notebook's Inbox does not count while it is empty (docs/todo.md).
            if (!ActionNotes::instance()->isHiddenInbox(it.filePath())) {
                ++noteCount;
            }
        }
        return noteCount;
    }

    case Role::Name:
    case Qt::DisplayRole:
        return m_directory->entryList(QDir::AllDirs | QDir::NoDotAndDotDot).at(index.row());
    }

    return {};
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

    const QStringList currentDirs = m_directory->entryList(QDir::AllDirs | QDir::NoDotAndDotDot);
    int insertRow = currentDirs.count();

    for (int i = 0; i < currentDirs.count(); ++i) {
        if (QString::compare(name, currentDirs.at(i), Qt::CaseInsensitive) < 0) {
            insertRow = i;
            break;
        }
    }

    beginInsertRows(QModelIndex(), insertRow, insertRow);

    m_directory->mkdir(name);
    m_watcher.addPath(QDir::cleanPath(m_directory->path() + u'/' + name));
    const QString dotDirectory = QDir::cleanPath(m_directory->path() + u'/' + name + u"/.directory"_s);

    KConfig desktopFile(dotDirectory, KConfig::SimpleConfig);
    auto desktopEntry = desktopFile.group(u"Desktop Entry"_s);
    desktopEntry.writeEntry("Icon", icon);
    desktopEntry.writeEntry("X-MarkNote-Color", color);
    desktopFile.sync();

    endInsertRows();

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
        const QStringList currentDirs = m_directory->entryList(QDir::AllDirs | QDir::NoDotAndDotDot);
        int oldIndex = currentDirs.indexOf(oldName);

        if (oldIndex >= 0) {
            QStringList simulatedDirs = currentDirs;
            simulatedDirs.removeAt(oldIndex);

            int newIndex = simulatedDirs.count();
            for (int i = 0; i < simulatedDirs.count(); ++i) {
                if (QString::compare(name, simulatedDirs.at(i), Qt::CaseInsensitive) < 0) {
                    newIndex = i;
                    break;
                }
            }

            QDir dir(m_directory->path());

            if (oldIndex != newIndex) {
                int destIndex = newIndex > oldIndex ? newIndex + 1 : newIndex;

                beginMoveRows(QModelIndex(), oldIndex, oldIndex, QModelIndex(), destIndex);
                dir.rename(oldName, name);
                endMoveRows();
            } else {
                dir.rename(oldName, name);
            }

            m_watcher.removePath(path);
            m_watcher.addPath(QDir::cleanPath(m_directory->path() + u'/' + name));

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
        if (!NoteIO::write(newPath, plaintext, &error)) {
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
                if (!NoteIO::write(newSubPages + u'/' + it.key(), it.value(), &error)) {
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
    const auto dirName = path.split(QLatin1Char('/')).constLast();
    const auto entries = m_directory->entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot);
    int i = 0;
    for (const auto &entry : entries) {
        if (entry.fileName() == dirName) {
            return index(i, 0);
        }
        i++;
    }

    return {};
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
    endResetModel();
    updateWatches();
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
