// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QString>

/// The words of a note, without its Markdown: for the word count, and for changing the case of the text but not
/// of what is around it. The web app does the same (web/src/words.js; cases in src/autotests/data/words.json).
namespace Words
{
/// The text of a note, as long as the note: what is markup is blank.
QString textMask(const QString &markdown);

/// The words in a text mask, or in a part of one.
int count(QStringView mask);

enum class Case {
    Upper,
    Lower,
    Capital, ///< each word's first letter
};

/// Text in another case, and where a selection (or the caret) is in it.
struct Changed {
    QString text;
    int from = 0;
    int to = 0;
};

/// Puts the text from @p from to @p to, or the word at the caret, in another case. @p mask is the text's (its own for code, where all is text).
Changed changeCase(const QString &text, int from, int to, Case how, const QString &mask);
}
