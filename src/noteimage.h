// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QString>

#include <optional>

/// An image's width and caption (docs/images.md): ![description|300](image.png "caption"). The web app does the same
/// (web/src/images.js; cases in src/autotests/data/images.json).
struct NoteImage {
    QString alt;
    int width = 0; ///< 0: its own
    QString dest; ///< as written
    QString caption;

    static constexpr int MinWidth = 32;
    static constexpr int MaxWidth = 4000;

    /// The image a text is, if it is nothing else.
    static std::optional<NoteImage> parse(const QString &markdown);
    /// Takes the width off a description ("description|300"); 0 when there is none.
    static int takeWidth(QString &alt);
    QString markdown() const;
};
