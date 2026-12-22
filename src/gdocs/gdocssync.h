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
class PictureSource;

struct SyncOptions {
    std::function<QString()> now; ///< default: Review::now
    bool publishing = false;
    PictureSource *pictures = nullptr; ///< where the note's pictures come from; without it they are sent as their descriptions
};

struct SyncResult {
    bool ok = true; ///< false: Google could not be reached or refused (note unchanged)
    ApiError error; ///< also with ok, when a later call failed: the result holds what was sent before it
    QString text; ///< the note body (with its review data line)
    QString status; ///< synced, pending (the Doc changed meanwhile) or unlinked
    bool noteChanged = false;
    bool docChanged = false;
    /// For the sync trace (MARKNOTE_GDOCS_TRACE): the note's and the Doc's committed text lengths,
    /// and where they first differ (empty when they agree).
    int noteLength = 0;
    int docLength = 0;
    QString divergence;
};

/// Creates the Doc for a note body, links it and syncs.
SyncResult publish(const QString &text, const QString &title, Api &api, const SyncOptions &opts = {});
/// One sync of a linked note body with its Doc.
SyncResult syncNote(const QString &text, Api &api, const SyncOptions &opts = {});
/// A sync result for a note that changed while the sync ran: @p input is the text the sync
/// started from, @p result what it made of it, @p current the note now. Returns the result's
/// changes (the Doc's edits, the new link state) on top of @p current. It is never dropped:
/// its base would then be stale and the next sync would read our own pushed edits as the
/// Doc's, doubling them.
QString rebaseResult(const QString &input, const QString &result, const QString &current);
/// The first place two texts differ: position and up to 40 characters of context from each side, escaped.
QString firstDifference(const QString &doc, const QString &note);
/// Appends a JSON line to the sync trace (gdocs-trace.log in the app data folder) when
/// MARKNOTE_GDOCS_TRACE is set. Never holds tokens or titles.
bool traceEnabled();
void trace(const QJsonObject &line);
/// Removes the link (the Doc stays).
QString unlink(const QString &text);
/// The link of a note body ({docId, base, …}), empty when it has none.
QJsonObject linkOf(const QString &text);
QString docUrl(const QString &docId);
}
