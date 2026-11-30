// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "gdocsapi.h"

#include <QJsonObject>
#include <QString>

#include <functional>

/// Publishing a note as a Google Doc and syncing the two (docs/gdocs.md). A
/// port of web/src/gdocs/sync.js. Blocking (it calls the Api): run it on a
/// worker thread.
namespace GDocs
{
struct SyncOptions {
    std::function<QString()> now; ///< default: Review::now
    bool publishing = false;
};

struct SyncResult {
    bool ok = true; ///< false: Google could not be reached or refused (note unchanged)
    ApiError error;
    QString text; ///< the note body (with its review data line)
    QString status; ///< synced, pending (the Doc changed meanwhile) or unlinked
    bool noteChanged = false;
    bool docChanged = false;
};

/// Creates the Doc for a note body, links it and syncs.
SyncResult publish(const QString &text, const QString &title, Api &api, const SyncOptions &opts = {});
/// One sync of a linked note body with its Doc.
SyncResult syncNote(const QString &text, Api &api, const SyncOptions &opts = {});
/// Removes the link (the Doc stays).
QString unlink(const QString &text);
/// The link of a note body ({docId, base, …}), empty when it has none.
QJsonObject linkOf(const QString &text);
QString docUrl(const QString &docId);
}
