// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QString>

/// Text with some lines joined, and where a selection (or the caret) is in it.
struct JoinedLines {
    QString text;
    int from = 0;
    int to = 0;
};

/// Ctrl+J: the lines of a paragraph become one (text pasted from a PDF has a line end for every line of the page),
/// or, with something selected, those in the selection. A formula ("$$") keeps its lines, and is on lines of its own. The web app does the same (web/src/joinlines.js; cases in
/// src/autotests/data/joinlines.json).
JoinedLines joinLines(const QString &text, int from, int to);
