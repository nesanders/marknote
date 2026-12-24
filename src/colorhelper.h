// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QColor>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

/// Coloured text (colors.h, docs/colors.md), for QML. A look is {color} and/or {back}:
/// names of the palette, or "" for none.
class ColorHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ColorHelper(QObject *parent = nullptr);

    /// The palette, in its order.
    Q_INVOKABLE QStringList names() const;
    /// What a colour of the palette is called ("Red").
    Q_INVOKABLE QString label(const QString &name) const;
    Q_INVOKABLE QColor shade(const QString &name, bool highlight, bool dark) const;
    /// A block's HTML with its coloured spans in the shades of a light or dark theme.
    Q_INVOKABLE QString renderHtml(const QString &html, bool dark) const;
    /// Colours [from, to) of a text, or the word at the caret: {text, from, to}.
    Q_INVOKABLE QVariantMap paint(const QString &text, int from, int to, const QVariantMap &look) const;
    /// The look of [from, to) of a text, or of the word at the caret; without one of the two where it is not all the same.
    Q_INVOKABLE QVariantMap lookOf(const QString &text, int from, int to) const;
    /// [from, to) in parts without half of a coloured span in them, for marks that go around a text: [{from, to}].
    Q_INVOKABLE QVariantList parts(const QString &text, int from, int to) const;
    /// The look used last (it is kept in the settings).
    Q_INVOKABLE QVariantMap lastLook() const;
    Q_INVOKABLE void setLastLook(const QVariantMap &look) const;
    /// @p look, or without one the last one used; that is taken off where @p now has it already.
    Q_INVOKABLE QVariantMap choose(const QVariant &look, const QVariantMap &now) const;
};
