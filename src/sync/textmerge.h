// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

/**
 * Three-way merge of note text, used when a note changed on two sides since
 * they last agreed (notebook sync, a file that changed on disk while the
 * editor had unsaved edits).
 *
 * The merge is by line. Changes to different lines merge; changes to the same
 * lines, or to lines next to each other, that differ are a conflict (the rule
 * git uses), and the caller keeps its own version. The review data line
 * (<!-- marknote-review {json} -->, docs/review.md) is merged separately, key
 * by key, and never makes a conflict: where both sides changed the same value
 * differently, the side whose google.synced is newer wins, else ours. The web
 * app merges the same way (web/, docs/sync.md).
 */
namespace TextMerge
{
struct Result {
    bool clean = false; ///< false: a conflict; text is then empty
    QString text;
};

/// Line-based three-way merge of plain text.
Result mergeLines(const QString &base, const QString &ours, const QString &theirs);

/// Three-way merge of a note: its body by line, its review data by key.
Result mergeNote(const QString &base, const QString &ours, const QString &theirs);

/// Three-way merge of JSON objects, key by key (nested objects recursively).
/// Where both sides changed a value differently, ours wins (theirs with @p preferTheirs).
QJsonObject mergeJson(const QJsonObject &base, const QJsonObject &ours, const QJsonObject &theirs, bool preferTheirs = false);

/// A line diff for showing: each entry {kind: ' ', '-' or '+', text}.
struct DiffLine {
    QChar kind;
    QString text;
};
QList<DiffLine> diffLines(const QString &from, const QString &to);
}
