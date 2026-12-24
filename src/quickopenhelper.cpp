// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "quickopenhelper.h"

#include "actionblock.h"
#include "crypto/vaults.h"
#include "notemetadata/notemetadata.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
QString localPath(const QString &pathOrUrl)
{
    return pathOrUrl.isEmpty() ? QString() : QDir::cleanPath(pathOrUrl.startsWith(u"file:"_s) ? QUrl(pathOrUrl).toLocalFile() : pathOrUrl);
}

KConfigGroup state()
{
    return KSharedConfig::openStateConfig()->group(u"QuickOpen"_s);
}

/// The notebook's Inbox is not shown while there is nothing in it (docs/todo.md).
bool isEmptyInbox(const QFileInfo &file)
{
    QString text;
    return file.size() < 2000 && NoteIO::read(file.filePath(), &text) == NoteIO::Status::Ok && ActionBlock::isEmptyInbox(text);
}
}

QuickOpenHelper::QuickOpenHelper(QObject *parent)
    : QObject(parent)
    , m_recent(state().readEntry("Recent", QStringList()))
{
}

void QuickOpenHelper::look(const QString &storage, const QString &notebook)
{
    m_notes.clear();
    const QString here = localPath(notebook);
    const auto add = [&](const QString &root, bool elsewhere) {
        const QDir dir(root);
        // (Hidden folders, with the state of the sync and the trash, are left out.)
        QDirIterator it(root, {u"*.md"_s}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo file = it.nextFileInfo();
            const QString folder = QFileInfo(dir.relativeFilePath(file.filePath())).path();
            const bool top = folder == u"."_s;
            if (top && file.fileName() == u"Inbox.md"_s && isEmptyInbox(file)) {
                continue;
            }
            const QString location = elsewhere ? dir.dirName() + (top ? QString() : u'/' + folder) : top ? QString() : folder;
            m_notes.append({file.completeBaseName(), location, file.filePath(), elsewhere});
        }
    };
    if (!here.isEmpty()) {
        add(here, false);
    }
    const QString root = localPath(storage);
    const QStringList notebooks = root.isEmpty() ? QStringList() : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : notebooks) {
        if (const QString path = root + u'/' + name; path != here) {
            add(path, true);
        }
    }
}

QVariantList QuickOpenHelper::find(const QString &query, int max) const
{
    QVariantList out;
    const QList<QuickOpen::Note> found = QuickOpen::find(m_notes, query, m_recent);
    for (const QuickOpen::Note &note : found.first(std::min<qsizetype>(max, found.size()))) {
        const QString icon = NoteMetadata::instance()->metaForFile(note.key).icon;
        out << QVariantMap{{u"title"_s, note.title}, {u"path"_s, note.key}, {u"location"_s, note.folder}, {u"icon"_s, icon}, {u"isEmoji"_s, NoteMetadata::isEmoji(icon)}};
    }
    return out;
}

void QuickOpenHelper::opened(const QString &path)
{
    const QString note = localPath(path);
    if (note.isEmpty() || (!m_recent.isEmpty() && m_recent.first() == note)) {
        return;
    }
    m_recent.removeAll(note);
    m_recent.prepend(note);
    m_recent = m_recent.first(std::min<qsizetype>(50, m_recent.size()));
    auto group = state();
    group.writeEntry("Recent", m_recent);
    group.sync();
}
