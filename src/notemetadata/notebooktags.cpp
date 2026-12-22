// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "notebooktags.h"
#include "notemetadata.h"

#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

NotebookTags::NotebookTags(QObject *parent)
    : QObject(parent)
{
    connect(NoteMetadata::instance(), &NoteMetadata::revisionChanged, this, &NotebookTags::refresh);
}

QString NotebookTags::notebook() const
{
    return m_notebook;
}

void NotebookTags::setNotebook(const QString &notebook)
{
    if (m_notebook == notebook) {
        return;
    }
    m_notebook = notebook;
    Q_EMIT notebookChanged();
    refresh();
    // The last notebook's stay for the moment it takes, but no longer.
    QTimer::singleShot(300, this, [this]() {
        if (m_of != m_notebook) {
            set({});
        }
    });
}

QVariantList NotebookTags::tags() const
{
    return m_tags;
}

void NotebookTags::set(const QVariantList &tags)
{
    if (m_tags != tags) {
        m_tags = tags;
        Q_EMIT tagsChanged();
    }
}

void NotebookTags::refresh()
{
    if (m_running) {
        m_again = true;
        return;
    }
    m_running = true;
    auto *watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, notebook = m_notebook]() {
        watcher->deleteLater();
        m_running = false;
        if (notebook == m_notebook) {
            m_of = notebook;
            set(watcher->result());
        }
        if (std::exchange(m_again, false)) {
            refresh();
        }
    });
    watcher->setFuture(QtConcurrent::run([notebook = m_notebook, metadata = NoteMetadata::instance()]() {
        return notebook.isEmpty() ? QVariantList() : metadata->tagsInNotebook(notebook);
    }));
}

#include "moc_notebooktags.cpp"
