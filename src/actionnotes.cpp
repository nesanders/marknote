// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "actionnotes.h"

#include "crypto/vaults.h"
#include "notemetadata/frontmatter.h"
#include "notemetadata/notemetadata.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
bool isConflictCopy(const QString &path)
{
    static const QRegularExpression re(u" \\(conflict \\d{4}-\\d{2}-\\d{2} \\d{4}( \\d+)?\\)\\.md$"_s);
    return re.match(path).hasMatch();
}
}

ActionNotes::ActionNotes(QObject *parent)
    : QObject(parent)
{
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
        fileChanged(path);
        // Saved by renaming a new file over it: the watcher lost the old one.
        if (QFileInfo::exists(path) && !m_watcher.files().contains(path) && m_watched.contains(path)) {
            m_watcher.addPath(path);
        }
    });
    connect(NoteMetadata::instance(), &NoteMetadata::revisionChanged, this, &ActionNotes::treeChanged);
}

ActionNotes *ActionNotes::instance()
{
    static ActionNotes *notes = new ActionNotes(qApp);
    return notes;
}

ActionNotes::Info ActionNotes::load(const QString &path, const Info *previous)
{
    Info n;
    n.path = path;
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        return n;
    }
    n.modified = fi.lastModified().toMSecsSinceEpoch();
    n.size = fi.size();
    QString text;
    const NoteIO::Status status = NoteIO::read(path, &text);
    if (status == NoteIO::Status::Locked) {
        n.state = Info::Locked;
        n.title = fi.completeBaseName();
        return n;
    }
    if (status != NoteIO::Status::Ok) {
        return n;
    }
    n.state = Info::Ok;
    n.title = fi.completeBaseName();
    const auto parts = FrontMatter::split(text);
    const FrontMatter::Meta meta = FrontMatter::parse(parts.raw);
    n.id = meta.id;
    n.inbox = meta.inbox;
    const bool todos = text.contains(u"marknote-todo"_s);
    if (todos || n.inbox) {
        n.text = text;
    }
    if (todos) {
        // The same text again (the file was only touched): the same parse.
        n.index = previous && previous->text == text && previous->index ? previous->index : ActionBlock::buildIndex(text);
    }
    if (n.inbox) {
        n.emptyInbox = ActionBlock::isEmptyInbox(text);
    }
    return n;
}

ActionNotes::Info ActionNotes::info(const QString &path)
{
    const QFileInfo fi(path);
    const qint64 modified = fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : 0;
    const qint64 size = fi.exists() ? fi.size() : -1;
    Info previous;
    bool hadPrevious = false;
    {
        QMutexLocker lock(&m_mutex);
        const auto it = m_notes.constFind(path);
        if (it != m_notes.cend()) {
            if (it->modified == modified && it->size == size && it->state == Info::Ok) {
                return *it;
            }
            previous = *it;
            hadPrevious = true;
        }
    }
    Info n = load(path, hadPrevious ? &previous : nullptr);
    QMutexLocker lock(&m_mutex);
    if (n.state == Info::Ok) {
        m_notes.insert(path, n);
    } else {
        m_notes.remove(path); // locked: read again when unlocked
    }
    return n;
}

QString ActionNotes::noteId(const QString &path)
{
    const QFileInfo fi(path);
    const qint64 modified = fi.lastModified().toMSecsSinceEpoch();
    const qint64 size = fi.size();
    {
        QMutexLocker lock(&m_mutex);
        const auto h = m_heads.constFind(path);
        if (h != m_heads.cend() && h->modified == modified && h->size == size) {
            return h->id;
        }
    }
    Head head;
    head.modified = modified;
    head.size = size;
    if (Vaults::instance()->isEncrypted(path)) {
        const Info n = info(path);
        head.id = n.id;
        head.inbox = n.inbox;
    } else {
        const FrontMatter::Meta meta = FrontMatter::parse(FrontMatter::readRawFromFile(path));
        head.id = meta.id;
        head.inbox = meta.inbox;
    }
    QMutexLocker lock(&m_mutex);
    m_heads.insert(path, head);
    return head.id;
}

void ActionNotes::scan(const QString &notebook)
{
    // Called with the mutex not held; reads the files' heads outside the lock.
    QStringList paths;
    QDirIterator it(notebook, {u"*.md"_s}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString p = it.next();
        // Not the hidden folders (".trash", ".marknote-…").
        if (p.mid(notebook.size()).contains(u"/."_s)) {
            continue;
        }
        paths << p;
    }
    std::sort(paths.begin(), paths.end(), [](const QString &a, const QString &b) {
        return a.toLower() < b.toLower();
    });
    Notebook nb;
    nb.valid = true;
    nb.paths = paths;
    for (const QString &p : std::as_const(paths)) {
        if (isConflictCopy(p)) {
            continue;
        }
        const QFileInfo fi(p);
        const qint64 modified = fi.lastModified().toMSecsSinceEpoch();
        const qint64 size = fi.size();
        Head head;
        bool known = false;
        {
            QMutexLocker lock(&m_mutex);
            const auto h = m_heads.constFind(p);
            if (h != m_heads.cend() && h->modified == modified && h->size == size) {
                head = *h;
                known = true;
            }
        }
        if (!known) {
            head.modified = modified;
            head.size = size;
            if (Vaults::instance()->isEncrypted(p)) {
                const Info n = info(p); // the head is encrypted too
                head.id = n.id;
                head.inbox = n.inbox;
            } else {
                const FrontMatter::Meta meta = FrontMatter::parse(FrontMatter::readRawFromFile(p));
                head.id = meta.id;
                head.inbox = meta.inbox;
            }
            QMutexLocker lock(&m_mutex);
            m_heads.insert(p, head);
        }
        if (!head.id.isEmpty() && !nb.byId.contains(head.id)) {
            nb.byId.insert(head.id, p);
        }
        if (head.inbox && nb.inbox.isEmpty()) {
            nb.inbox = p;
        }
    }
    QMutexLocker lock(&m_mutex);
    m_notebooks.insert(notebook, nb);
    ++m_scans;
}

QStringList ActionNotes::notePaths(const QString &notebook)
{
    {
        QMutexLocker lock(&m_mutex);
        const auto it = m_notebooks.constFind(notebook);
        if (it != m_notebooks.cend() && it->valid) {
            return it->paths;
        }
    }
    scan(notebook);
    QMutexLocker lock(&m_mutex);
    return m_notebooks.value(notebook).paths;
}

QString ActionNotes::pathForId(const QString &notebook, const QString &id)
{
    notePaths(notebook); // builds the map when it is not there
    QMutexLocker lock(&m_mutex);
    return m_notebooks.value(notebook).byId.value(id);
}

QString ActionNotes::inboxPath(const QString &notebook)
{
    notePaths(notebook);
    QMutexLocker lock(&m_mutex);
    return m_notebooks.value(notebook).inbox;
}

bool ActionNotes::isHiddenInbox(const QString &path)
{
    if (!path.endsWith(u".md"_s) || isConflictCopy(path)) {
        return false;
    }
    // The front matter first (cheap, remembered): most notes are no Inbox.
    {
        QMutexLocker lock(&m_mutex);
        const QFileInfo fi(path);
        const auto h = m_heads.constFind(path);
        if (h != m_heads.cend() && h->modified == fi.lastModified().toMSecsSinceEpoch() && h->size == fi.size() && !h->inbox) {
            return false;
        }
    }
    if (!Vaults::instance()->isEncrypted(path)) {
        const FrontMatter::Meta meta = FrontMatter::parse(FrontMatter::readRawFromFile(path));
        const QFileInfo fi(path);
        {
            QMutexLocker lock(&m_mutex);
            m_heads.insert(path, Head{fi.lastModified().toMSecsSinceEpoch(), fi.size(), meta.id, meta.inbox});
        }
        if (!meta.inbox) {
            return false;
        }
    }
    const Info n = info(path);
    return n.state == Info::Ok && n.inbox && n.emptyInbox;
}

QString ActionNotes::freeInboxPath(const QString &notebook)
{
    QString path = notebook + u"/Inbox.md"_s;
    for (int n = 2; QFileInfo::exists(path); ++n) {
        path = notebook + u"/Inbox %1.md"_s.arg(n);
    }
    return path;
}

void ActionNotes::treeChanged()
{
    {
        QMutexLocker lock(&m_mutex);
        m_notebooks.clear();
    }
    ++m_generation;
    Q_EMIT treeChangedSignal();
}

int ActionNotes::generation() const
{
    return m_generation.load();
}

int ActionNotes::scanCount() const
{
    QMutexLocker lock(&m_mutex);
    return m_scans;
}

void ActionNotes::setWriteHook(const std::function<bool(const QString &, const QString &)> &hook)
{
    m_writeHook = hook;
}

bool ActionNotes::write(const QString &path, const QString &text, QString *error)
{
    const bool existed = QFileInfo::exists(path);
    const Info previous = existed ? info(path) : Info();
    const QString before = previous.id;
    const bool wasInbox = previous.inbox;
    if (m_writeHook) {
        if (!m_writeHook(path, text)) {
            if (error) {
                *error = u"Could not write %1"_s.arg(path);
            }
            return false;
        }
    } else if (!NoteIO::write(path, text, error)) {
        return false;
    }
    {
        QMutexLocker lock(&m_mutex);
        m_notes.remove(path);
        m_heads.remove(path);
    }
    const Info now = info(path); // read back: what is on disk is what cards show
    if (!existed || now.id != before) {
        treeChanged();
    }
    // Open editors drop what they remember of this file and show the new text (merged with unsaved edits).
    ++m_generation;
    Q_EMIT NoteMetadata::instance()->notesRewritten({QUrl::fromLocalFile(path)});
    Q_EMIT noteChanged(path);
    if (now.inbox || wasInbox) {
        Q_EMIT inboxMayHaveChanged(path);
    }
    return true;
}

void ActionNotes::watch(const QString &path)
{
    if (++m_watched[path] == 1) {
        m_watcher.addPath(path);
    }
}

void ActionNotes::unwatch(const QString &path)
{
    const auto it = m_watched.find(path);
    if (it == m_watched.end()) {
        return;
    }
    if (--(*it) <= 0) {
        m_watched.erase(it);
        m_watcher.removePath(path);
    }
}

void ActionNotes::fileChanged(const QString &path)
{
    bool wasInbox = false;
    {
        QMutexLocker lock(&m_mutex);
        // What we wrote ourselves is remembered already (the watcher reports it a moment later).
        const QFileInfo fi(path);
        const auto it = m_notes.constFind(path);
        if (it != m_notes.cend() && fi.exists() && it->modified == fi.lastModified().toMSecsSinceEpoch() && it->size == fi.size()) {
            return;
        }
        wasInbox = it != m_notes.cend() && it->inbox;
        m_notes.remove(path);
        m_heads.remove(path);
    }
    ++m_generation;
    Q_EMIT noteChanged(path);
    if (wasInbox) {
        Q_EMIT inboxMayHaveChanged(path);
    }
}

void ActionNotes::clear()
{
    QMutexLocker lock(&m_mutex);
    m_notes.clear();
    m_heads.clear();
    m_notebooks.clear();
}
