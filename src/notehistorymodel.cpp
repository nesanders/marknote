// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "notehistorymodel.h"

#include "crypto/vaults.h"
#include "notemetadata/frontmatter.h"
#include "notemetadata/notemetadata.h"
#include "sync/googledrivebackend.h"
#include "sync/syncmanager.h"
#include "sync/textmerge.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMutex>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
QMutex s_sourceMutex;
NoteHistoryModel::RemoteSource s_source;

std::unique_ptr<Sync::RemoteBackend> defaultSource(const QString &notePath, QString *fileId)
{
    Sync::SyncManager *sync = Sync::SyncManager::instance();
    if (!sync || !sync->syncsToGoogle(notePath)) {
        return {};
    }
    *fileId = sync->googleDriveId(notePath);
    if (fileId->isEmpty() || !sync->google()->signedIn()) {
        return {};
    }
    // Revisions are addressed by file id: the root folder path is not used.
    return std::make_unique<Sync::GoogleDriveBackend>(QString(), sync->google()->tokenProvider(), sync->google()->endpoints().apiBase);
}

std::unique_ptr<Sync::RemoteBackend> remoteFor(const QString &notePath, QString *fileId)
{
    QMutexLocker lock(&s_sourceMutex);
    return s_source ? s_source(notePath, fileId) : defaultSource(notePath, fileId);
}

QString reasonText(const QString &reason)
{
    if (reason == QLatin1String(NoteHistory::Reason::Sync)) {
        return i18nc("@info a version of a note", "Replaced by a sync");
    }
    if (reason == QLatin1String(NoteHistory::Reason::Merge)) {
        return i18nc("@info a version of a note", "Before merging changes from another device");
    }
    if (reason == QLatin1String(NoteHistory::Reason::Conflict)) {
        return i18nc("@info a version of a note", "Changed on two devices at once");
    }
    if (reason == QLatin1String(NoteHistory::Reason::Restore)) {
        return i18nc("@info a version of a note", "Before restoring a version");
    }
    if (reason == QLatin1String(NoteHistory::Reason::GoogleDocs)) {
        return i18nc("@info a version of a note", "Before changes from its Google Doc");
    }
    if (reason == u"drive"_s) {
        return i18nc("@info a version of a note", "Saved on Google Drive");
    }
    return i18nc("@info a version of a note", "Before editing");
}
} // namespace

NoteHistoryModel::NoteHistoryModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

NoteHistoryModel::~NoteHistoryModel() = default;

void NoteHistoryModel::setRemoteSourceForTesting(const RemoteSource &source)
{
    QMutexLocker lock(&s_sourceMutex);
    s_source = source;
}

int NoteHistoryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QHash<int, QByteArray> NoteHistoryModel::roleNames() const
{
    return {
        {TimeRole, "time"},
        {TimeTextRole, "timeText"},
        {SourceRole, "source"},
        {SourceTextRole, "sourceText"},
        {ReasonRole, "reason"},
        {ReasonTextRole, "reasonText"},
        {LoadedRole, "loaded"},
    };
}

QVariant NoteHistoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size()) {
        return {};
    }
    const Item &item = m_items.at(index.row());
    switch (role) {
    case TimeRole:
        return item.time;
    case TimeTextRole: {
        const QDateTime local = item.time.toLocalTime();
        const QDate today = QDate::currentDate();
        const QString time = QLocale().toString(local.time(), QLocale::ShortFormat);
        if (local.date() == today) {
            return i18nc("@info %1 a time", "Today, %1", time);
        }
        if (local.date() == today.addDays(-1)) {
            return i18nc("@info %1 a time", "Yesterday, %1", time);
        }
        return QLocale().toString(local, QLocale::ShortFormat);
    }
    case SourceRole:
        return item.source;
    case SourceTextRole:
        if (item.source == u"drive"_s) {
            return item.author.isEmpty() ? i18nc("@info where a version is kept", "Google Drive")
                                         : i18nc("@info where a version is kept, %1 a person", "Google Drive · %1", item.author);
        }
        return i18nc("@info where a version is kept", "This computer");
    case ReasonRole:
        return item.reason;
    case ReasonTextRole:
        return reasonText(item.reason);
    case LoadedRole:
        return item.loaded;
    }
    return {};
}

QString NoteHistoryModel::notePath() const
{
    return m_notePath;
}

void NoteHistoryModel::setNotePath(const QString &path)
{
    QString clean = path;
    if (clean.startsWith(u"file://"_s)) {
        clean = QUrl(clean).toLocalFile();
    }
    if (clean == m_notePath) {
        return;
    }
    m_notePath = clean;
    Q_EMIT notePathChanged();
    reload();
}

bool NoteHistoryModel::loadingRemote() const
{
    return m_loadingRemote;
}

QString NoteHistoryModel::error() const
{
    return m_error;
}

QString NoteHistoryModel::remoteError() const
{
    return m_remoteError;
}

void NoteHistoryModel::setError(const QString &error)
{
    if (m_error != error) {
        m_error = error;
        Q_EMIT errorChanged();
    }
}

QString NoteHistoryModel::notebook() const
{
    return NoteHistory::notebookOf(m_notePath);
}

std::optional<VaultCrypto::Key> NoteHistoryModel::key() const
{
    const QString vault = Vaults::notebookOf(m_notePath);
    if (vault.isEmpty()) {
        return std::nullopt;
    }
    return Vaults::instance()->keyFor(vault);
}

void NoteHistoryModel::sortItems()
{
    std::stable_sort(m_items.begin(), m_items.end(), [](const Item &a, const Item &b) {
        return a.time > b.time;
    });
}

void NoteHistoryModel::reload()
{
    ++m_generation;
    beginResetModel();
    m_items.clear();
    m_remoteError.clear();
    setError({});
    if (!m_notePath.isEmpty()) {
        if (!Vaults::notebookOf(m_notePath).isEmpty() && !key()) {
            setError(i18nc("@info", "Unlock the notebook to see the versions of this note."));
        } else {
            for (const NoteHistory::Entry &e : NoteHistory::list(m_notePath, key())) {
                Item item;
                item.time = e.time;
                item.source = u"local"_s;
                item.reason = e.reason;
                item.localFile = e.file;
                m_items.append(item);
            }
        }
    }
    endResetModel();
    Q_EMIT countChanged();
    if (m_error.isEmpty() && !m_notePath.isEmpty()) {
        fetchRemoteList();
    }
}

void NoteHistoryModel::fetchRemoteList()
{
    QString fileId;
    std::shared_ptr<Sync::RemoteBackend> backend = remoteFor(m_notePath, &fileId);
    if (!backend || fileId.isEmpty()) {
        return;
    }
    m_remoteFileId = fileId;
    m_loadingRemote = true;
    Q_EMIT loadingChanged();
    const int generation = m_generation;
    QPointer<NoteHistoryModel> self(this);
    Sync::RemoteFile file;
    file.id = fileId;
    file.path = QFileInfo(m_notePath).fileName();
    auto future = QtConcurrent::run([backend, file]() {
        QList<Sync::RemoteRevision> revisions;
        QString error;
        const bool ok = backend->listRevisions(file, &revisions, &error);
        return std::make_pair(ok ? revisions : QList<Sync::RemoteRevision>(), ok ? QString() : error);
    });
    future.then(this, [self, generation](const std::pair<QList<Sync::RemoteRevision>, QString> &result) {
        if (!self || generation != self->m_generation) {
            return;
        }
        self->m_loadingRemote = false;
        Q_EMIT self->loadingChanged();
        if (!result.second.isEmpty()) {
            self->m_remoteError = i18nc("@info", "Could not read the versions on Google Drive: %1", result.second);
            Q_EMIT self->errorChanged();
            return;
        }
        QList<Sync::RemoteRevision> revisions = result.first;
        if (!revisions.isEmpty()) {
            revisions.removeLast(); // the current content
        }
        if (revisions.isEmpty()) {
            return;
        }
        self->beginResetModel();
        for (const Sync::RemoteRevision &rev : std::as_const(revisions)) {
            Item item;
            item.time = rev.modified.toUTC();
            item.source = u"drive"_s;
            item.author = rev.author;
            item.reason = u"drive"_s;
            item.revisionId = rev.id;
            self->m_items.append(item);
        }
        self->sortItems();
        self->endResetModel();
        Q_EMIT self->countChanged();
    });
}

void NoteHistoryModel::fetchRemoteText(int row)
{
    Item &item = m_items[row];
    if (item.loading) {
        return;
    }
    QString fileId;
    std::shared_ptr<Sync::RemoteBackend> backend = remoteFor(m_notePath, &fileId);
    if (!backend) {
        return;
    }
    item.loading = true;
    const int generation = m_generation;
    const QString revisionId = item.revisionId;
    QPointer<NoteHistoryModel> self(this);
    Sync::RemoteFile file;
    file.id = fileId;
    file.path = QFileInfo(m_notePath).fileName();
    auto future = QtConcurrent::run([backend, file, revisionId]() {
        QByteArray data;
        QString error;
        const bool ok = backend->downloadRevision(file, revisionId, &data, &error);
        return std::make_pair(ok ? data : QByteArray(), ok ? QString() : error);
    });
    future.then(this, [self, generation, revisionId](const std::pair<QByteArray, QString> &result) {
        if (!self || generation != self->m_generation) {
            return;
        }
        for (int i = 0; i < self->m_items.size(); ++i) {
            Item &it = self->m_items[i];
            if (it.revisionId != revisionId) {
                continue;
            }
            it.loading = false;
            if (!result.second.isEmpty()) {
                self->m_remoteError = i18nc("@info", "Could not read this version from Google Drive: %1", result.second);
                Q_EMIT self->errorChanged();
                return;
            }
            QString err;
            const auto text = NoteHistory::plainText(result.first, self->key(), &err);
            if (!text) {
                self->m_remoteError = i18nc("@info", "Could not decrypt this version: %1", err);
                Q_EMIT self->errorChanged();
                return;
            }
            it.text = *text;
            it.loaded = true;
            Q_EMIT self->dataChanged(self->index(i), self->index(i), {LoadedRole});
            Q_EMIT self->textLoaded(i);
            return;
        }
    });
}

QString NoteHistoryModel::currentText() const
{
    QString text;
    return NoteIO::read(m_notePath, &text) == NoteIO::Status::Ok ? text : QString();
}

QString NoteHistoryModel::text(int row)
{
    if (row < 0 || row >= m_items.size()) {
        return {};
    }
    Item &item = m_items[row];
    if (item.loaded) {
        return item.text;
    }
    if (item.source == u"local"_s) {
        NoteHistory::Entry entry;
        entry.file = item.localFile;
        QString err;
        const auto text = NoteHistory::read(entry, key(), &err);
        if (!text) {
            setError(i18nc("@info", "Could not read this version: %1", err));
            return {};
        }
        item.text = *text;
        item.loaded = true;
        return item.text;
    }
    fetchRemoteText(row);
    return {};
}

QString NoteHistoryModel::body(int row)
{
    return FrontMatter::split(text(row)).body;
}

QVariantList NoteHistoryModel::diff(int row)
{
    if (row < 0 || row >= m_items.size() || !m_items.at(row).loaded) {
        text(row);
        if (row < 0 || row >= m_items.size() || !m_items.at(row).loaded) {
            return {};
        }
    }
    QVariantList out;
    const QString current = FrontMatter::split(currentText()).body;
    for (const TextMerge::DiffLine &line : TextMerge::diffLines(current, body(row))) {
        out.append(QVariantMap{{u"kind"_s, QString(line.kind)}, {u"text"_s, line.text}});
    }
    return out;
}

QVariantMap NoteHistoryModel::diffStats(int row)
{
    int added = 0;
    int removed = 0;
    for (const QVariant &v : diff(row)) {
        const QString kind = v.toMap().value(u"kind"_s).toString();
        added += kind == u"+"_s;
        removed += kind == u"-"_s;
    }
    return {{u"added"_s, added}, {u"removed"_s, removed}};
}

bool NoteHistoryModel::snapshotCurrent()
{
    NoteMetadata::instance()->beginRewrite(); // open editors write pending edits first
    NoteHistory::Options options;
    options.reason = QString::fromLatin1(NoteHistory::Reason::Restore);
    options.key = key();
    return NoteHistory::snapshotFile(m_notePath, options);
}

bool NoteHistoryModel::restore(int row)
{
    if (row < 0 || row >= m_items.size() || !m_items.at(row).loaded) {
        return false;
    }
    QString current;
    if (NoteIO::read(m_notePath, &current) != NoteIO::Status::Ok) {
        setError(i18nc("@info", "Could not read the note."));
        return false;
    }
    snapshotCurrent();
    const FrontMatter::Split now = FrontMatter::split(current);
    const QString restored = FrontMatter::join(now.present ? now.raw : QString(), body(row));
    NoteMetadata::instance()->beginRewrite(); // open editors save first
    QString err;
    if (!NoteIO::write(m_notePath, restored, &err)) {
        setError(i18nc("@info", "Could not restore the version: %1", err));
        return false;
    }
    NoteMetadata::instance()->endRewrite({m_notePath});
    Q_EMIT noteRewritten(m_notePath);
    reload();
    return true;
}

QString NoteHistoryModel::saveAsCopy(int row)
{
    if (row < 0 || row >= m_items.size() || !m_items.at(row).loaded) {
        return {};
    }
    const Item &item = m_items.at(row);
    const QFileInfo info(m_notePath);
    const QString stamp = item.time.toLocalTime().toString(u"yyyy-MM-dd HHmm"_s);
    const QString base = info.completeBaseName() + u" (version "_s + stamp;
    QString path = info.absolutePath() + u'/' + base + u").md"_s;
    for (int n = 2; QFileInfo::exists(path); ++n) {
        path = info.absolutePath() + u'/' + base + u' ' + QString::number(n) + u").md"_s;
    }
    // A copy is a new note: its own id (history follows ids).
    const FrontMatter::Split parts = FrontMatter::split(item.text);
    QString raw = parts.present ? parts.raw : FrontMatter::initialRaw(QDateTime::currentDateTime());
    raw = FrontMatter::setValue(raw, u"id"_s, FrontMatter::newId());
    QDateTime created = QDateTime::currentDateTime();
    created.setTime(QTime(created.time().hour(), created.time().minute(), created.time().second()));
    raw = FrontMatter::setValue(raw, u"created"_s, QVariant(created));
    QString err;
    if (!NoteIO::write(path, FrontMatter::join(raw, parts.body), &err)) {
        setError(i18nc("@info", "Could not save the copy: %1", err));
        return {};
    }
    return path;
}
