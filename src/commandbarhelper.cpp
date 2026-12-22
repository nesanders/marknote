// SPDX-FileCopyrightText: 2026 Shubham Shinde <shubshinde8381@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "commandbarhelper.h"

#include <KirigamiActionCollection>

#include <QAction>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QIcon>
#include <QSet>
#include <QTimer>

using namespace Qt::StringLiterals;

CommandBarHelper::CommandBarHelper(QObject *parent)
    : QObject(parent)
    , m_noteIcon(QIcon::fromTheme(u"document-edit-symbolic"_s))
{
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(300);
    connect(m_refreshTimer, &QTimer::timeout, this, &CommandBarHelper::updateNoteActions);

    m_storageWatcher = new QFileSystemWatcher(this);
    connect(m_storageWatcher, &QFileSystemWatcher::directoryChanged, this, &CommandBarHelper::scheduleRefresh);
}

CommandBarHelper::~CommandBarHelper() = default;

AbstractKirigamiApplication *CommandBarHelper::application() const
{
    return m_application;
}

void CommandBarHelper::setApplication(AbstractKirigamiApplication *app)
{
    if (m_application == app) {
        return;
    }

    m_application = app;
    m_shownNotes.clear();
    Q_EMIT applicationChanged();

    scheduleRefresh();
}

QString CommandBarHelper::storagePath() const
{
    return m_storagePath;
}

void CommandBarHelper::setStoragePath(const QString &path)
{
    const QString cleanPath = QDir::cleanPath(path);
    if (m_storagePath == cleanPath) {
        return;
    }

    m_storagePath = cleanPath;
    Q_EMIT storagePathChanged();

    m_shownNotes.clear();
    scheduleRefresh();
}

void CommandBarHelper::refreshNoteActions()
{
    scheduleRefresh();
}

QString CommandBarHelper::actionNameForNote(const QString &notebookPath, const QString &notePath)
{
    const QByteArray key = (notebookPath + u'/' + notePath).toUtf8();
    const QByteArray digest = QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex();
    return u"dynamic_note_"_s + QString::fromLatin1(digest);
}

void CommandBarHelper::removeStaleActions(const QSet<QString> &previousNames, const QSet<QString> &currentNames)
{
    KirigamiActionCollection *actionCollection = m_application ? m_application->mainCollection() : nullptr;
    if (!actionCollection) {
        return;
    }

    for (const QString &staleActionName : previousNames - currentNames) {
        if (QAction *staleAction = actionCollection->action(staleActionName)) {
            actionCollection->takeAction(staleAction);
            if (staleAction->parent() == this) {
                staleAction->deleteLater();
            }
        }
    }
}

void CommandBarHelper::updateNoteActions()
{
    if (!m_application) {
        return;
    }

    KirigamiActionCollection *actionCollection = m_application->mainCollection();
    if (!actionCollection) {
        return;
    }

    const QSet<QString> previousActionNames = m_dynamicActionNames;
    QSet<QString> currentActionNames;

    if (m_storagePath.isEmpty()) {
        removeStaleActions(previousActionNames, currentActionNames);
        m_dynamicActionNames.clear();
        return;
    }

    const QDir storageDir(m_storagePath);
    if (!storageDir.exists()) {
        removeStaleActions(previousActionNames, currentActionNames);
        m_dynamicActionNames.clear();
        return;
    }

    // Every save of a note brings us here: first only the names, and nothing else when they are as before.
    constexpr int maxResults = 200;
    QStringList watchDirs{storageDir.absolutePath()};
    QList<std::pair<QString, QStringList>> notebookNotes; // notebook name → its notes, relative to it
    int found = 0;
    const auto notebooks = storageDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &notebook : notebooks) {
        const QString notebookPath = notebook.absoluteFilePath();
        watchDirs << notebookPath;
        QStringList notes;
        QDirIterator it(notebookPath, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo entry = it.nextFileInfo();
            if (entry.isDir()) {
                watchDirs << entry.filePath();
            } else if (entry.fileName().endsWith(u".md"_s, Qt::CaseInsensitive)) {
                notes << entry.filePath().mid(notebookPath.size() + 1);
            }
        }
        notes.sort();
        notes = notes.mid(0, maxResults - found);
        found += int(notes.size());
        if (!notes.isEmpty()) {
            notebookNotes.append({notebook.fileName(), notes});
        }
    }
    watch(watchDirs);
    if (notebookNotes == m_shownNotes && !m_dynamicActionNames.isEmpty()) {
        return;
    }
    m_shownNotes = notebookNotes;

    for (const auto &[notebookName, notes] : std::as_const(notebookNotes)) {
        const QString notebookPath = storageDir.filePath(notebookName);

        for (const QString &notePath : notes) {
            const QFileInfo note(notePath);
            const QString noteName = note.completeBaseName();
            QString actionText = noteName;

            QString location = notebookName;
            const QString subFolder = note.path();
            if (subFolder != u"."_s) {
                location += u'/' + subFolder;
            }
            if (!location.isEmpty()) {
                actionText += u" · "_s + location;
            }

            const QString actionName = actionNameForNote(notebookPath, notePath);
            currentActionNames.insert(actionName);

            if (auto *existingAction = actionCollection->action(actionName)) {
                existingAction->setText(actionText);
                existingAction->setIcon(m_noteIcon);
                existingAction->setVisible(true);
                existingAction->setEnabled(true);
                continue;
            }

            auto *action = new QAction(m_noteIcon, actionText, this);

            const QString capturedNotebookPath = notebookPath;
            const QString capturedNotePath = notePath;
            connect(
                action,
                &QAction::triggered,
                this,
                [this, capturedNotebookPath, capturedNotePath]() {
                    Q_EMIT navigateToNote(capturedNotebookPath, capturedNotePath);
                },
                Qt::QueuedConnection);

            actionCollection->addAction(actionName, action);
        }
    }

    removeStaleActions(previousActionNames, currentActionNames);
    m_dynamicActionNames = currentActionNames;
}

void CommandBarHelper::scheduleRefresh()
{
    if (!m_refreshTimer) {
        return;
    }

    m_refreshTimer->stop();
    m_refreshTimer->start();
}

void CommandBarHelper::watch(const QStringList &directories)
{
    const QStringList before = m_storageWatcher->directories();
    const QSet<QString> had(before.cbegin(), before.cend());
    const QSet<QString> want(directories.cbegin(), directories.cend());
    if (const QSet<QString> gone = had - want; !gone.isEmpty()) {
        m_storageWatcher->removePaths(QStringList(gone.cbegin(), gone.cend()));
    }
    if (const QSet<QString> added = want - had; !added.isEmpty()) {
        m_storageWatcher->addPaths(QStringList(added.cbegin(), added.cend()));
    }
}

#include "moc_commandbarhelper.cpp"
