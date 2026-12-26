// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "syncengine.h"

#include "../notehistory.h"
#include "textmerge.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Sync
{

// ---- SyncState ----------------------------------------------------------

SyncState SyncState::load(const QString &filePath)
{
    SyncState state;
    QFile file(filePath);
    if (!file.open(QFile::ReadOnly)) {
        return state;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject files = root.value(u"files"_s).toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        state.files.insert(it.key(), it.value().toString().toLatin1());
    }
    for (const QJsonValue &v : root.value(u"folders"_s).toArray()) {
        state.folders.insert(v.toString());
    }
    const QJsonObject ids = root.value(u"ids"_s).toObject();
    for (auto it = ids.begin(); it != ids.end(); ++it) {
        state.ids.insert(it.key(), it.value().toString());
    }
    const QJsonObject sent = root.value(u"sent"_s).toObject();
    for (auto it = sent.begin(); it != sent.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        state.sent.insert(it.key(), {o.value(u"was"_s).toString().toLatin1(), QDateTime::fromString(o.value(u"at"_s).toString(), Qt::ISODate)});
    }
    return state;
}

bool SyncState::save(const QString &filePath) const
{
    QJsonObject files;
    for (auto it = this->files.cbegin(); it != this->files.cend(); ++it) {
        files.insert(it.key(), QString::fromLatin1(it.value()));
    }
    QStringList sortedFolders(folders.cbegin(), folders.cend());
    sortedFolders.sort();
    QJsonObject ids;
    for (auto it = this->ids.cbegin(); it != this->ids.cend(); ++it) {
        ids.insert(it.key(), it.value());
    }
    QJsonObject sent;
    for (auto it = this->sent.cbegin(); it != this->sent.cend(); ++it) {
        sent.insert(it.key(), QJsonObject{{u"was"_s, QString::fromLatin1(it->was)}, {u"at"_s, it->at.toUTC().toString(Qt::ISODate)}});
    }
    QJsonObject root{
        {u"version"_s, 1},
        {u"files"_s, files},
        {u"folders"_s, QJsonArray::fromStringList(sortedFolders)},
        {u"ids"_s, ids},
    };
    if (!sent.isEmpty()) {
        root.insert(u"sent"_s, sent);
    }
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QSaveFile out(filePath);
    if (!out.open(QFile::WriteOnly)) {
        return false;
    }
    out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return out.commit();
}

// ---- SyncEngine ---------------------------------------------------------

SyncEngine::SyncEngine(const QString &localRoot, RemoteBackend *backend, const QString &statePath)
    : m_root(QDir::cleanPath(localRoot))
    , m_backend(backend)
    , m_statePath(statePath)
{
}

QByteArray SyncEngine::md5Hex(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex();
}

bool SyncEngine::isExcluded(const QString &relativePath)
{
    return relativePath == u".marknote/sync"_s || relativePath.startsWith(u".marknote/sync/"_s) || relativePath == u".marknote/trash"_s
        || relativePath.startsWith(u".marknote/trash/"_s);
}

QString SyncEngine::absolute(const QString &relativePath) const
{
    return m_root + u'/' + relativePath;
}

QString SyncEngine::conflictCopyPathFor(const QString &absolutePath)
{
    const QFileInfo info(absolutePath);
    const QString root = info.absolutePath();
    SyncEngine engine(root, nullptr, {});
    return root + u'/' + engine.conflictCopyPath(info.fileName());
}

QString SyncEngine::baseFile(const QString &relativePath, const QByteArray &md5) const
{
    const QString key = QString::fromLatin1(QCryptographicHash::hash(relativePath.toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
    return m_statePath + u".base/"_s + key + u'-' + QString::fromLatin1(md5);
}

namespace
{
bool mergeable(const QString &relativePath)
{
    return relativePath.endsWith(u".md"_s);
}
constexpr qint64 MaxBaseSize = 4 * 1024 * 1024;
}

void SyncEngine::storeBase(const QString &relativePath, const QByteArray &data)
{
    if (m_statePath.isEmpty() || !mergeable(relativePath) || data.size() > MaxBaseSize) {
        return;
    }
    const QString file = baseFile(relativePath, md5Hex(data));
    if (QFile::exists(file)) {
        return;
    }
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    if (out.open(QFile::WriteOnly)) {
        out.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        out.write(data); // as synced: an encrypted note stays encrypted
        out.commit();
    }
}

std::optional<QByteArray> SyncEngine::loadBase(const QString &relativePath, const QByteArray &md5) const
{
    QFile f(baseFile(relativePath, md5));
    if (!f.open(QFile::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray data = f.readAll();
    if (md5Hex(data) != md5) {
        return std::nullopt;
    }
    return data;
}

void SyncEngine::pruneBases(const SyncState &state)
{
    if (m_statePath.isEmpty()) {
        return;
    }
    QSet<QString> keep;
    for (auto it = state.files.cbegin(); it != state.files.cend(); ++it) {
        if (mergeable(it.key())) {
            keep.insert(QFileInfo(baseFile(it.key(), it.value())).fileName());
        }
    }
    QDir dir(m_statePath + u".base"_s);
    const QStringList names = dir.entryList(QDir::Files);
    for (const QString &name : names) {
        if (!keep.contains(name)) {
            dir.remove(name);
        }
    }
}

QString SyncEngine::conflictCopyPath(const QString &relativePath) const
{
    const QFileInfo info(relativePath);
    const QString dir = info.path() == u"."_s ? QString() : info.path() + u'/';
    const QString suffix = info.suffix().isEmpty() ? QString() : u'.' + info.suffix();
    const QString stamp = QDateTime::currentDateTime().toString(u"yyyy-MM-dd HHmm"_s);
    QString candidate = dir + info.completeBaseName() + u" (conflict "_s + stamp + u')' + suffix;
    for (int n = 2; QFileInfo::exists(absolute(candidate)); ++n) {
        candidate = dir + info.completeBaseName() + u" (conflict "_s + stamp + u' ' + QString::number(n) + u')' + suffix;
    }
    return candidate;
}

namespace
{
bool isDirectoryFile(const QString &relativePath)
{
    return relativePath == u".directory"_s || relativePath.endsWith(u"/.directory"_s);
}

bool isDeviceLocalLine(const QByteArray &line)
{
    return line.trimmed().startsWith("X-MarkNote-LastEntry=");
}
} // namespace

QByteArray SyncEngine::syncedContent(const QString &relativePath, const QByteArray &localData)
{
    if (!isDirectoryFile(relativePath) || !localData.contains("X-MarkNote-LastEntry=")) {
        return localData;
    }
    QByteArray out;
    for (const QByteArray &line : localData.split('\n')) {
        if (!isDeviceLocalLine(line)) {
            out += line + '\n';
        }
    }
    out.chop(1); // split() added one line for the final newline
    return out;
}

QByteArray SyncEngine::withLocalKeys(const QString &relativePath, const QByteArray &incoming, const QByteArray &currentLocal)
{
    if (!isDirectoryFile(relativePath)) {
        return incoming;
    }
    QByteArrayList keep;
    for (const QByteArray &line : currentLocal.split('\n')) {
        if (isDeviceLocalLine(line)) {
            keep << line.trimmed();
        }
    }
    if (keep.isEmpty()) {
        return incoming;
    }
    QByteArrayList lines = incoming.split('\n');
    const qsizetype group = lines.indexOf("[Desktop Entry]");
    if (group < 0) {
        lines.prepend("[Desktop Entry]");
    }
    const qsizetype at = (group < 0 ? 0 : group) + 1;
    for (qsizetype i = 0; i < keep.size(); ++i) {
        lines.insert(at + i, keep.at(i));
    }
    return lines.join('\n');
}

bool SyncEngine::writeLocal(const QString &relativePath, const QByteArray &data, QString *error)
{
    const QString path = absolute(relativePath);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        *error = u"Cannot create folder for %1"_s.arg(relativePath);
        return false;
    }
    QSaveFile out(path);
    if (!out.open(QFile::WriteOnly)) {
        *error = u"Cannot write %1: %2"_s.arg(relativePath, out.errorString());
        return false;
    }
    out.write(data);
    if (!out.commit()) {
        *error = u"Cannot write %1: %2"_s.arg(relativePath, out.errorString());
        return false;
    }
    return true;
}

bool SyncEngine::trashLocal(const QString &relativePath, QString *error)
{
    if (m_trashStamp.isEmpty()) {
        m_trashStamp = QDateTime::currentDateTime().toString(u"yyyyMMdd-HHmmss"_s);
    }
    const QString target = absolute(u".marknote/trash/"_s + m_trashStamp + u'/' + relativePath);
    QDir().mkpath(QFileInfo(target).absolutePath());
    if (!QFile::rename(absolute(relativePath), target)) {
        *error = u"Cannot move %1 to the trash"_s.arg(relativePath);
        return false;
    }
    // Folders it leaves empty go too (a folder renamed or moved elsewhere, a
    // note's sub-pages folder: docs/pages.md); they are only tracked while empty.
    QString folder = QFileInfo(relativePath).path();
    while (!folder.isEmpty() && folder != u"."_s && QDir(absolute(folder)).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
        if (!QDir().rmdir(absolute(folder))) {
            break;
        }
        folder = QFileInfo(folder).path();
    }
    return true;
}

void SyncEngine::setKeyProvider(const KeyProvider &provider)
{
    m_keyProvider = provider;
}

void SyncEngine::setPurgeReadable(bool purge)
{
    m_purgeReadable = purge;
}

SyncResult SyncEngine::run(const Progress &progress)
{
    SyncResult result;
    auto report = [&progress](const QString &message) {
        if (progress) {
            progress(message);
        }
    };

    const SyncState base = SyncState::load(m_statePath);
    SyncState next = base;

    // Local side.
    report(u"Scanning notebook…"_s);
    QHash<QString, QByteArray> localFiles;
    QSet<QString> localFolders;
    QDirIterator it(m_root, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString abs = it.next();
        const QString rel = QDir(m_root).relativeFilePath(abs);
        if (isExcluded(rel)) {
            continue;
        }
        const QFileInfo info = it.fileInfo();
        if (info.isDir()) {
            localFolders.insert(rel);
        } else if (info.isFile()) {
            QFile f(abs);
            if (f.open(QFile::ReadOnly)) {
                localFiles.insert(rel, md5Hex(syncedContent(rel, f.readAll())));
            } else {
                result.errors << u"Cannot read %1"_s.arg(rel);
            }
        }
    }

    // Remote side.
    report(u"Listing %1…"_s.arg(m_backend->displayName()));
    QHash<QString, RemoteFile> remote;
    QString error;
    if (!m_backend->listAll(&remote, &error)) {
        result.errors << error;
        return result; // nothing can be decided without the remote listing
    }
    QHash<QString, RemoteFile> remoteFiles;
    QSet<QString> remoteFolders;
    for (auto r = remote.cbegin(); r != remote.cend(); ++r) {
        if (isExcluded(r.key())) {
            continue;
        }
        if (r->isFolder) {
            remoteFolders.insert(r.key());
        } else {
            remoteFiles.insert(r.key(), r.value());
        }
    }

    // Files: every path seen on either side or at the last sync.
    QSet<QString> paths;
    for (auto k = localFiles.keyBegin(); k != localFiles.keyEnd(); ++k) paths.insert(*k);
    for (auto k = remoteFiles.keyBegin(); k != remoteFiles.keyEnd(); ++k) paths.insert(*k);
    for (auto k = base.files.keyBegin(); k != base.files.keyEnd(); ++k) paths.insert(*k);
    QStringList ordered(paths.cbegin(), paths.cend());
    ordered.sort();

    const QString vaultPath = u".marknote/vault.json"_s;
    // Notes here that cannot be read without the vault file.
    auto encryptedNotesLeft = [&]() {
        QDirIterator notes(m_root, {u"*.md"_s}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (notes.hasNext()) {
            QFile f(notes.next());
            if (!isExcluded(QDir(m_root).relativeFilePath(f.fileName())) && f.open(QFile::ReadOnly) && VaultCrypto::isEncryptedNote(QString::fromUtf8(f.readAll()))) {
                return true;
            }
        }
        return false;
    };
    // The vault file is gone on one side. Removing the encryption of a notebook
    // does that, after it made every note readable. While a note is still
    // encrypted it is a mistake, or someone else's doing: without the file the
    // notes are lost, and what is typed next would be sent readable. So look at
    // it last, when all notes are as on the other side, and then put it back.
    const bool vaultGone = base.files.contains(vaultPath) && localFiles.contains(vaultPath) != remoteFiles.contains(vaultPath);
    const bool vaultLostHere = vaultGone && !localFiles.contains(vaultPath) && encryptedNotesLeft();
    if (vaultGone) {
        ordered.removeOne(vaultPath);
        ordered.append(vaultPath);
    }
    // Encrypted notebook (its vault may arrive during this very sync).
    auto isEncryptedNotebook = [&]() {
        return vaultLostHere || QFile::exists(absolute(vaultPath));
    };
    // A plain note in an encrypted notebook: must be encrypted before it leaves.
    auto isPlainNoteInVault = [&](const QString &path, const QByteArray &data) {
        return path.endsWith(u".md"_s) && isEncryptedNotebook() && !VaultCrypto::isEncryptedNote(QString::fromUtf8(data));
    };
    auto readLocal = [this](const QString &path) {
        QFile f(absolute(path));
        return f.open(QFile::ReadOnly) ? f.readAll() : QByteArray();
    };
    // Would sending this path need a key we do not have?
    auto mustHold = [&](const QString &path) {
        if (!isPlainNoteInVault(path, readLocal(path))) {
            return false;
        }
        return !(m_keyProvider && m_keyProvider());
    };
    auto hold = [&](const QString &path) {
        result.heldBack << path;
    };
    QHash<QString, RemoteFile> uploadedFiles;
    QHash<QString, QString> createdFolders;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    next.sent.clear(); // kept below only while they matter

    auto upload = [&](const QString &path, const RemoteFile *existing) -> bool {
        QFile f(absolute(path));
        if (!f.open(QFile::ReadOnly)) {
            result.errors << u"Cannot read %1"_s.arg(path);
            return false;
        }
        QByteArray data = syncedContent(path, f.readAll());
        f.close();
        if (isPlainNoteInVault(path, data)) {
            const auto key = m_keyProvider ? m_keyProvider() : std::nullopt;
            if (!key) {
                hold(path);
                return false;
            }
            // Encrypt it here too, so this device and the destination agree.
            data = VaultCrypto::encryptNote(QString::fromUtf8(data), *key, {}).toUtf8();
            QString err;
            if (!writeLocal(path, data, &err)) {
                result.errors << err;
                return false;
            }
            result.changedLocalPaths << path;
        }
        RemoteFile uploaded;
        QString err;
        if (!m_backend->upload(path, data, existing, &uploaded, &err)) {
            result.errors << err;
            return false;
        }
        next.files.insert(path, md5Hex(data));
        next.sent.insert(path, {existing ? existing->md5 : QByteArray(), now});
        storeBase(path, data);
        uploadedFiles.insert(path, uploaded);
        ++result.uploaded;
        result.log.append({SyncChange::Sent, path, {}});
        return true;
    };
    auto key = [this]() -> std::optional<VaultCrypto::Key> {
        return m_keyProvider ? m_keyProvider() : std::nullopt;
    };
    // Does the local file still hold what the scan read? (Not saved meanwhile.)
    auto unchangedSinceScan = [&](const QString &path, const QByteArray &scanned) {
        QFile f(absolute(path));
        if (!f.open(QFile::ReadOnly)) {
            return scanned.isEmpty() && !f.exists();
        }
        return !scanned.isEmpty() && md5Hex(syncedContent(path, f.readAll())) == scanned;
    };
    auto fetch = [&](const RemoteFile &rf, QByteArray *data) -> bool {
        QString err;
        if (!m_backend->download(rf, data, &err)) {
            result.errors << err;
            return false;
        }
        if (afterDownloadForTesting) {
            afterDownloadForTesting(rf.path);
        }
        return true;
    };
    // Write @p data at @p targetPath, if the file there is still as scanned
    // (@p scanned: its md5 then, empty if there was none). What it replaces
    // goes to the note's history.
    auto place = [&](const QString &targetPath, QByteArray data, const QByteArray &scanned, const char *reason) -> bool {
        QFile current(absolute(targetPath));
        QByteArray before;
        if (current.open(QFile::ReadOnly)) {
            before = current.readAll();
            current.close();
            if (scanned.isEmpty() || md5Hex(syncedContent(targetPath, before)) != scanned) {
                return false; // changed here meanwhile: the next sync looks again
            }
            data = withLocalKeys(targetPath, data, before);
        } else if (!scanned.isEmpty() || QFileInfo::exists(absolute(targetPath))) {
            return false;
        }
        if (mergeable(targetPath) && !before.isEmpty() && before != data) {
            NoteHistory::Options options;
            options.reason = QString::fromLatin1(reason);
            options.notebook = m_root;
            options.key = key();
            NoteHistory::snapshot(absolute(targetPath), before, options);
        }
        QString err;
        if (!writeLocal(targetPath, data, &err)) {
            result.errors << err;
            return false;
        }
        result.changedLocalPaths << targetPath;
        return true;
    };
    auto download = [&](const RemoteFile &rf, const QString &targetPath, const QByteArray &scanned) -> bool {
        QByteArray data;
        if (!fetch(rf, &data)) {
            return false;
        }
        if (!place(targetPath, data, scanned, NoteHistory::Reason::Sync)) {
            return false;
        }
        storeBase(targetPath, data);
        return true;
    };
    // Both sides changed a note: merge it with the version both had. True if
    // merged (and sent); false: keep both versions.
    auto merge = [&](const QString &path, const RemoteFile &rf, const QByteArray &theirs, const QByteArray &baseMd5, const QByteArray &scanned) -> bool {
        if (!mergeable(path)) {
            return false;
        }
        const std::optional<QByteArray> baseData = loadBase(path, baseMd5);
        if (!baseData) {
            return false;
        }
        QFile f(absolute(path));
        if (!f.open(QFile::ReadOnly)) {
            return false;
        }
        const QByteArray ours = f.readAll();
        f.close();
        if (md5Hex(ours) != scanned) {
            return false;
        }
        const auto k = key();
        const auto b = NoteHistory::plainText(*baseData, k);
        const auto o = NoteHistory::plainText(ours, k);
        const auto t = NoteHistory::plainText(theirs, k);
        if (!b || !o || !t) {
            return false; // encrypted and locked
        }
        const TextMerge::Result merged = TextMerge::mergeNote(*b, *o, *t);
        if (!merged.clean) {
            return false;
        }
        QByteArray out = merged.text.toUtf8();
        if (merged.text == *t) {
            out = theirs;
        } else if (isEncryptedNotebook()) {
            if (!k) {
                return false;
            }
            out = VaultCrypto::encryptNote(merged.text, *k, {}).toUtf8();
        }
        if (merged.text != *o) {
            if (!place(path, out, scanned, NoteHistory::Reason::Merge)) {
                return false;
            }
            ++result.downloaded;
            result.log.append({SyncChange::Received, path, {}});
        }
        storeBase(path, theirs);
        next.files.insert(path, md5Hex(theirs)); // in case the upload fails: theirs is in
        if (merged.text != *t) {
            upload(path, &rf);
        }
        return true;
    };
    // Did this device just send what the listing still shows replaced (or
    // does not show yet)? Asked of the file itself, not the listing.
    auto staleListing = [&](const QString &path, const QByteArray &listed, bool listedAtAll) {
        const auto it = base.sent.constFind(path);
        if (it == base.sent.cend() || !it->at.isValid() || it->at.secsTo(now) > StaleListingSecs || it->at > now.addSecs(60)) {
            return false;
        }
        if (listedAtAll && listed != it->was) {
            return false; // not what this device replaced: a real change
        }
        RemoteFile actual;
        bool exists = false;
        QString err;
        if (!m_backend->stat(path, base.ids.value(path), &actual, &exists, &err)) {
            return false; // cannot tell: the listing it is
        }
        return exists && actual.md5 == base.files.value(path);
    };

    for (const QString &path : std::as_const(ordered)) {
        report(path);
        const bool hasLocal = localFiles.contains(path);
        const bool hasRemote = remoteFiles.contains(path);
        const bool hasBase = base.files.contains(path);
        const QByteArray l = localFiles.value(path);
        const QByteArray b = base.files.value(path);
        const RemoteFile rf = remoteFiles.value(path);
        const QByteArray r = rf.md5;
        const bool keep = vaultGone && path == vaultPath && encryptedNotesLeft();

        if (hasLocal && hasRemote) {
            if (l == r) {
                next.files.insert(path, l); // identical
                if (mergeable(path) && !QFile::exists(baseFile(path, l))) {
                    QFile f(absolute(path));
                    if (f.open(QFile::ReadOnly)) {
                        const QByteArray data = syncedContent(path, f.readAll());
                        if (md5Hex(data) == l) {
                            storeBase(path, data);
                        }
                    }
                }
            } else if (hasBase && l == b && staleListing(path, r, true)) {
                // The listing still shows what this device replaced: not a change.
                next.sent.insert(path, base.sent.value(path));
            } else if (hasBase && l == b) {
                if (download(rf, path, l)) { // only the remote changed
                    next.files.insert(path, r);
                    ++result.downloaded;
                    result.log.append({SyncChange::Received, path, {}});
                }
            } else if (hasBase && r == b) {
                upload(path, &rf); // only the local copy changed
            } else if (mustHold(path)) {
                hold(path); // decide once it can be encrypted: no conflict copy now
            } else {
                // Both changed (or both new and different).
                QByteArray theirs;
                if (!fetch(rf, &theirs)) {
                    continue;
                }
                if (md5Hex(theirs) == l) {
                    next.files.insert(path, l); // the listing was behind: the same after all
                    storeBase(path, theirs);
                    continue;
                }
                if (hasBase && merge(path, rf, theirs, b, l)) {
                    continue;
                }
                if (!unchangedSinceScan(path, l)) {
                    continue; // saved meanwhile: the next sync looks again
                }
                // Overlapping changes: keep both. Ours stays in place.
                const QString copy = conflictCopyPath(path);
                if (place(copy, theirs, {}, NoteHistory::Reason::Conflict)) {
                    result.conflictCopies << copy;
                    ++result.conflicts;
                    result.log.append({SyncChange::Conflict, path, copy});
                    // The copy is uploaded on the next sync like any new file.
                    upload(path, &rf);
                }
            }
        } else if (hasLocal) {
            if (hasBase && l == b && staleListing(path, {}, false)) {
                // Just sent, and not listed yet: not deleted there.
                next.sent.insert(path, base.sent.value(path));
            } else if (hasBase && l == b && !keep) {
                // Deleted on the destination, unchanged here: delete here too (recoverably).
                if (!unchangedSinceScan(path, l)) {
                    continue; // edited meanwhile: the next sync sends it
                }
                QString err;
                if (trashLocal(path, &err)) {
                    next.files.remove(path);
                    result.encryptionRemoved = result.encryptionRemoved || path == vaultPath;
                    result.changedLocalPaths << path;
                    ++result.deletedLocal;
                    result.log.append({SyncChange::DeletedHere, path, {}});
                } else {
                    result.errors << err;
                }
            } else {
                // New here, or edited here after being deleted there: edits win.
                upload(path, nullptr);
            }
        } else if (hasRemote) {
            if (hasBase && r == b && !keep) {
                // Deleted here, unchanged there: delete there (destination trash).
                QString err;
                if (m_backend->remove(rf, &err)) {
                    next.files.remove(path);
                    ++result.deletedRemote;
                    result.log.append({SyncChange::DeletedThere, path, {}});
                } else {
                    result.errors << err;
                }
            } else if (download(rf, path, {})) {
                // New there, or edited there after being deleted here.
                next.files.insert(path, r);
                ++result.downloaded;
                result.log.append({SyncChange::Received, path, {}});
            }
        } else {
            next.files.remove(path); // gone on both sides
        }
    }

    // Folders, after files so emptiness is known. Parents before children for
    // creation, children before parents for removal.
    QSet<QString> folderPaths = localFolders;
    folderPaths.unite(remoteFolders);
    folderPaths.unite(base.folders);
    QStringList folders(folderPaths.cbegin(), folderPaths.cend());
    std::sort(folders.begin(), folders.end());

    auto hasSyncedContent = [&](const QString &folder) {
        const QString prefix = folder + u'/';
        for (auto k = next.files.keyBegin(); k != next.files.keyEnd(); ++k) {
            if (k->startsWith(prefix)) {
                return true;
            }
        }
        for (const QString &f : std::as_const(folders)) {
            if (f.startsWith(prefix) && next.folders.contains(f)) {
                return true;
            }
        }
        return false;
    };

    for (auto i = folders.crbegin(); i != folders.crend(); ++i) {
        const QString &folder = *i;
        const bool inLocal = localFolders.contains(folder) && QFileInfo(absolute(folder)).isDir();
        const bool inRemote = remoteFolders.contains(folder);
        const bool inBase = base.folders.contains(folder);
        if (inLocal && inRemote) {
            next.folders.insert(folder);
        } else if (inLocal && inBase && !hasSyncedContent(folder)) {
            // Removed on the destination and now empty here: remove the empty folder.
            QDir().rmdir(absolute(folder));
            next.folders.remove(folder);
        } else if (inRemote && inBase && !hasSyncedContent(folder)) {
            QString err;
            if (m_backend->remove(remote.value(folder), &err)) {
                next.folders.remove(folder);
            } else {
                result.errors << err;
            }
        } else if (!inLocal && !inRemote) {
            next.folders.remove(folder);
        }
    }
    for (const QString &folder : std::as_const(folders)) {
        const bool inLocal = QFileInfo(absolute(folder)).isDir();
        const bool inRemote = remoteFolders.contains(folder);
        if (next.folders.contains(folder) || (inLocal && inRemote)) {
            continue;
        }
        if (inLocal && !base.folders.contains(folder)) {
            RemoteFile created;
            QString err;
            if (m_backend->createFolder(folder, &created, &err)) {
                next.folders.insert(folder);
                createdFolders.insert(folder, created.id);
            } else {
                result.errors << err;
            }
        } else if (inRemote && !base.folders.contains(folder)) {
            if (QDir().mkpath(absolute(folder))) {
                next.folders.insert(folder);
            }
        } else if (inLocal || inRemote) {
            // Folder exists on one side and still has content: keep it on both.
            if (inLocal) {
                RemoteFile created;
                QString err;
                if (m_backend->createFolder(folder, &created, &err)) {
                    next.folders.insert(folder);
                    createdFolders.insert(folder, created.id);
                }
            } else if (QDir().mkpath(absolute(folder))) {
                next.folders.insert(folder);
            }
        }
    }

    // After encrypting: remove readable leftovers at the destination.
    if (m_purgeReadable) {
        report(u"Deleting earlier versions…"_s);
        for (auto it = next.files.cbegin(); it != next.files.cend(); ++it) {
            const QString &path = it.key();
            if (!path.endsWith(u".md"_s)) {
                continue;
            }
            const RemoteFile rf = uploadedFiles.contains(path) ? uploadedFiles.value(path) : remoteFiles.value(path);
            QString err;
            if (!rf.id.isEmpty() && !m_backend->deleteOldVersions(rf, &result.oldVersionsDeleted, &err)) {
                result.errors << err;
            }
        }
        QString err;
        if (!m_backend->emptyTrash(&result.trashDeleted, &err)) {
            result.errors << err;
        }
    }

    // Remember where everything is at the destination (for links to it).
    next.ids.clear();
    if (!m_backend->rootId().isEmpty()) {
        next.ids.insert(QString(), m_backend->rootId());
    }
    for (auto it = next.files.cbegin(); it != next.files.cend(); ++it) {
        const QString id = uploadedFiles.contains(it.key()) ? uploadedFiles.value(it.key()).id : remoteFiles.value(it.key()).id;
        if (!id.isEmpty()) {
            next.ids.insert(it.key(), id);
        }
    }
    for (const QString &folder : std::as_const(next.folders)) {
        const QString id = remote.value(folder).id.isEmpty() ? createdFolders.value(folder) : remote.value(folder).id;
        if (!id.isEmpty()) {
            next.ids.insert(folder, id);
        }
    }

    pruneBases(next);
    if (!next.save(m_statePath)) {
        result.errors << u"Cannot save the sync state"_s;
    }
    report(result.ok() ? u"Done"_s : u"Finished with errors"_s);
    return result;
}

} // namespace Sync
