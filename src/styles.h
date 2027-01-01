// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <qqmlregistration.h>

#include <optional>

/// Bold, italic, struck through and code, on and off. The marks go around what is selected
/// line by line, as Markdown has none over several blocks. Text that has them already loses
/// them, also a part of it: the rest keeps its own. A port of web/src/styles.js, checked
/// against the same cases (src/autotests/data/styles.json).
namespace Styles
{
enum Style {
    Bold,
    Italic,
    Strike,
    Code,
};

/// Whether all that is selected, or the text at the caret, has a style.
bool has(const QString &text, int from, int to, Style style);

struct Toggled {
    QString text;
    int from = 0; ///< where the same text (or the caret) is then
    int to = 0;
};
/// Puts a style on the text from @p from to @p to, or takes it off where all of it has it; nothing
/// where no text is (code, a divider …). For a caret: the word it is at, or @p fill, to be typed
/// over; at the end of a text with the style, it only goes behind the marks.
std::optional<Toggled> toggle(const QString &text, int from, int to, Style style, const QString &fill = {});
}

/// For QML.
class StyleHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    enum Style {
        Bold = Styles::Bold,
        Italic = Styles::Italic,
        Strike = Styles::Strike,
        Code = Styles::Code,
    };
    Q_ENUM(Style)

    explicit StyleHelper(QObject *parent = nullptr);

    /// {bold, italic, strike}: what the text from @p from to @p to has.
    Q_INVOKABLE QVariantMap stylesOf(const QString &text, int from, int to) const;
    /// {text, from, to}; empty when nothing changes.
    Q_INVOKABLE QVariantMap toggle(const QString &text, int from, int to, Style style) const;
};
