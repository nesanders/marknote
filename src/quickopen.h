// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

/// Quick open (Ctrl+P): the notes a few letters stand for, the likeliest first. The web app does the same
/// (web/src/quickopen.js; cases in src/autotests/data/quickopen.json).
namespace QuickOpen
{
struct Note {
    QString title;
    QString folder; ///< of its notebook
    QString key;
    bool elsewhere = false; ///< in another notebook than the open one
};

/// How well a note fits what was typed; 0: not at all.
int score(const QString &query, const QString &title, const QString &folder);

/// The notes for what was typed, the best first. @p recent has the keys of the notes opened last, the latest first (its
/// first is the open one: it is last before anything is typed, so that Enter goes back to the one before).
QList<Note> find(const QList<Note> &notes, const QString &query, const QStringList &recent);
}
