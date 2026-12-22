// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QColor>
#include <QObject>
#include <QQmlEngine>
#include <QQuickImageProvider>

/// Formulas in the text of a note's blocks (README.md).
class MathHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /// Another one when formulas asked for are there: render the HTML again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

public:
    explicit MathHelper(QObject *parent = nullptr);
    int revision() const;

    /// Around a formula in the HTML of a block: "$…$" stays readable without this class.
    static QString mark(const QString &html, bool display);
    Q_INVOKABLE static bool hasMath(const QString &html);
    /// The HTML with pictures for the formulas that are drawn, in text of this font and colour.
    Q_INVOKABLE static QString renderHtml(const QString &html, const QString &fontFamily, qreal pointSize, const QColor &color, qreal devicePixelRatio);

Q_SIGNALS:
    void revisionChanged();

private:
    int m_revision = 0;
};

/// "image://math/…": addresses made by MathHelper::renderHtml.
class MathImageProvider : public QQuickImageProvider
{
public:
    MathImageProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
