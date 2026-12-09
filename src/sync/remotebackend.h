// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

namespace Sync
{

/// A file or folder on a sync destination, addressed by its path relative to
/// the notebook root ("Folder/Note.md", always '/'-separated).
struct RemoteFile {
    QString path;
    QString id; ///< backend-specific handle (Drive file id, absolute path, …)
    QByteArray md5; ///< hex MD5 of the content; empty for folders
    QDateTime modified;
    bool isFolder = false;
};

/// An earlier version the destination keeps of a file (Drive's revisions).
struct RemoteRevision {
    QString id;
    QDateTime modified;
    QString author; ///< display name of who saved it, if known
    qint64 size = -1;
};

/**
 * A place a notebook syncs to.
 *
 * The interface is deliberately blocking: the sync engine runs on a worker
 * thread and calls these one after another. Implementations report failures
 * by returning false and filling @p error with a user-readable message.
 */
class RemoteBackend
{
public:
    virtual ~RemoteBackend() = default;

    /// Short user-visible name, e.g. "Google Drive".
    virtual QString displayName() const = 0;

    /// The destination's own id for the notebook folder, if it has one.
    virtual QString rootId() const
    {
        return {};
    }

    /// Every file and folder under the destination root, keyed by relative path.
    virtual bool listAll(QHash<QString, RemoteFile> *out, QString *error) = 0;

    virtual bool download(const RemoteFile &file, QByteArray *data, QString *error) = 0;

    /// Create or replace the file at @p path (parent folders are created as
    /// needed). @p existing is the current remote entry when replacing.
    virtual bool upload(const QString &path, const QByteArray &data, const RemoteFile *existing, RemoteFile *result, QString *error) = 0;

    virtual bool createFolder(const QString &path, RemoteFile *result, QString *error) = 0;

    /// Delete recoverably where the destination supports it (Drive: trash).
    virtual bool remove(const RemoteFile &file, QString *error) = 0;

    /// Delete the earlier versions the destination keeps of a file (Drive's
    /// version history), leaving the current one. Used after encrypting a
    /// notebook so no readable version remains. Default: none are kept.
    virtual bool deleteOldVersions(const RemoteFile &file, int *deleted, QString *error)
    {
        Q_UNUSED(file)
        Q_UNUSED(deleted)
        Q_UNUSED(error)
        return true;
    }

    /// Look a file up directly by its id, bypassing the listing (which can lag
    /// behind on Drive). @p exists false: deleted or in the trash. Returns false
    /// if the destination cannot do this (its listing is then always current).
    virtual bool stat(const QString &path, const QString &id, RemoteFile *out, bool *exists, QString *error)
    {
        Q_UNUSED(path)
        Q_UNUSED(id)
        Q_UNUSED(out)
        Q_UNUSED(exists)
        Q_UNUSED(error)
        return false;
    }

    /// The versions the destination keeps of a file, oldest first (the last
    /// one is the current content). Default: none are kept.
    virtual bool listRevisions(const RemoteFile &file, QList<RemoteRevision> *out, QString *error)
    {
        Q_UNUSED(file)
        Q_UNUSED(out)
        Q_UNUSED(error)
        return true;
    }

    /// The content of one of those versions.
    virtual bool downloadRevision(const RemoteFile &file, const QString &revisionId, QByteArray *data, QString *error)
    {
        Q_UNUSED(file)
        Q_UNUSED(revisionId)
        Q_UNUSED(data)
        *error = QStringLiteral("This destination keeps no earlier versions");
        return false;
    }

    /// Permanently delete what remove() put in this destination's trash (only
    /// this notebook's files). Default: nothing is kept.
    virtual bool emptyTrash(int *deleted, QString *error)
    {
        Q_UNUSED(deleted)
        Q_UNUSED(error)
        return true;
    }
};

} // namespace Sync
