// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QString>
#include <QStringList>

/// A block's Markdown as another kind of block ("Turn into" in its menu), and links to a block. The web app does the
/// same (web/src/turninto.js; cases in src/autotests/data/turninto.json).
namespace TurnInto
{
/// What a block can be turned into, in the menu's order.
QStringList kinds();

/// The kind of a block (its Markdown, not indented); null for one that stays what it is (a table, a card, an image …).
QString kindOf(const QString &markdown);

/// The block as another kind; null when it cannot be one, or is that already.
QString into(const QString &markdown, const QString &kind);

/// What a link to a block ends with: its first words ("shopping-for-the-week"). Empty for one without words.
QString slug(const QString &markdown);
}
