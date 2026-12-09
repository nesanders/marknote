// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "crypto/vaultcrypto.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

#include <functional>
#include <optional>

/**
 * Local version history of notes (Version History…).
 *
 * Before a note file is overwritten with different text (a save, a sync
 * bringing in another device's version, a merge, a restore, a Google Doc
 * sync), its previous text is kept in
 * "<AppDataLocation>/history/<notebook hash>/<note key>/<time>_<reason>.md".
 * The note key is the note's front matter id, so history follows renames and
 * moves; notes without one use a hash of their path in the notebook.
 *
 * Notes of an encrypted notebook stay encrypted: a version is kept as the
 * file's encrypted envelope, and a plain note in an encrypted notebook is
 * encrypted with the notebook key first (or not kept while it is locked).
 *
 * Per note at most MaxVersions are kept; versions older than MaxAgeDays go,
 * except the newest KeepAlways. A version identical to the newest one is not
 * kept again. Saves while typing keep at most one version per EditInterval.
 *
 * Thread safe (the notebook sync runs on a worker thread).
 */
namespace NoteHistory
{
constexpr int MaxVersions = 50;
constexpr int MaxAgeDays = 30;
constexpr int KeepAlways = 5;
constexpr int EditIntervalSecs = 10 * 60;

/// Why a version was kept (shown as a hint in the dialog).
namespace Reason
{
constexpr auto Edit = "edit"; ///< saved over while editing
constexpr auto Sync = "sync"; ///< replaced by a sync with another device
constexpr auto Merge = "merge"; ///< merged with another device's changes
constexpr auto Conflict = "conflict";
constexpr auto Restore = "restore"; ///< replaced by restoring an earlier version
constexpr auto GoogleDocs = "gdocs"; ///< changed by its Google Doc
}

struct Entry {
    QString file; ///< absolute path of the stored version
    QDateTime time; ///< UTC, when it was replaced
    QString reason;
    qint64 size = 0;
};

struct Options {
    QString reason = QString::fromLatin1(Reason::Edit);
    /// The notebook key, for an encrypted notebook.
    std::optional<VaultCrypto::Key> key;
    /// The notebook folder; found from the path when empty.
    QString notebook;
    /// Keep at most one version per EditIntervalSecs (saves while typing).
    bool throttle = false;
    /// The note's id when the caller knows it (saves the decryption).
    QString id;
    /// When; now if invalid (tests).
    QDateTime at;
};

/// "<AppDataLocation>/history" unless set (tests).
QString storeRoot();
void setStoreRoot(const QString &path);

/// The notebook folder of a note: its encrypted notebook, else the folder
/// below the notes storage folder, else the note's own folder.
QString notebookOf(const QString &notePath);
bool isEncryptedNotebook(const QString &notebook);

/// Keep @p previousRaw (the note file's bytes as they are on disk) as a
/// version of the note at @p notePath. True if kept (false: skipped or failed).
bool snapshot(const QString &notePath, const QByteArray &previousRaw, const Options &options = {});
/// Keep the file's current content (if it exists).
bool snapshotFile(const QString &notePath, const Options &options = {});

/// Versions of a note, newest first. @p key: to read the id of an encrypted note.
QList<Entry> list(const QString &notePath, const std::optional<VaultCrypto::Key> &key = std::nullopt, const QString &notebook = {});
/// A version's text, decrypted with @p key when it is encrypted.
std::optional<QString> read(const Entry &entry, const std::optional<VaultCrypto::Key> &key, QString *error = nullptr);
/// Rewrite every version kept of a notebook's notes with @p convert (when a
/// notebook is encrypted or decrypted, so its history matches). A version
/// convert returns nothing for is deleted. Also drops the sync merge bases
/// kept in the notebook ("<notebook>/.marknote/sync/*.base"). The number rewritten.
int rewriteNotebook(const QString &notebook, const std::function<std::optional<QByteArray>(const QByteArray &)> &convert);

/// Plain text of note bytes (decrypting an envelope with @p key).
std::optional<QString> plainText(const QByteArray &raw, const std::optional<VaultCrypto::Key> &key, QString *error = nullptr);
}
