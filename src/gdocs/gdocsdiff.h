// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

/// Text diff and three-way merge for the Google Docs sync (docs/gdocs.md).
/// A port of web/src/gdocs/diff.js.
namespace GDocs
{
struct Hunk {
    int from = 0; ///< replace a[from, to) with text
    int to = 0;
    QString text;
    bool operator==(const Hunk &o) const
    {
        return from == o.from && to == o.to && text == o.text;
    }
};

/// The edits turning a into b: ascending, not touching. By UTF-16 unit, or by
/// word (runs of letters/digits/_, of spaces and tabs, single other units).
QList<Hunk> diff(const QString &a, const QString &b, bool words = false);
/// The text's lines, each with its break.
QStringList lines(const QString &text);
/// The lines (indices) of @p mine that a line diff to @p other does not keep.
QSet<int> unmatched(const QStringList &mine, const QStringList &other);
/// Applies ascending, non-overlapping hunks.
QString patch(const QString &a, const QList<Hunk> &hunks);
/// Three-way merge: their hunks (base → theirs, by word) to apply to ours, in
/// ours' coordinates. Clashing hunks are dropped (ours wins), shared ones skipped.
QList<Hunk> theirsOnto(const QString &base, const QString &ours, const QString &theirs);
}
