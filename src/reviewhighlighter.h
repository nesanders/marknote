// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSyntaxHighlighter>
#include <QtQmlIntegration/qqmlintegration.h>

/// Styles comment and suggestion markers (docs/review.md) in the raw text of
/// a block being edited: insertions underlined, deletions struck through, both
/// in the suggestion colour; anchors tinted; the marker syntax ({++, ++}{#id}…)
/// hidden (no width at all; the block editor) or dimmed.
class ReviewHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *textDocument READ textDocument WRITE setTextDocument NOTIFY changed)
    Q_PROPERTY(bool hideSyntax READ hideSyntax WRITE setHideSyntax NOTIFY changed)
    Q_PROPERTY(QColor insertColor MEMBER m_insert NOTIFY changed)
    Q_PROPERTY(QColor deleteColor MEMBER m_delete NOTIFY changed)
    Q_PROPERTY(QColor anchorColor MEMBER m_anchor NOTIFY changed)
    Q_PROPERTY(QColor syntaxColor MEMBER m_syntax NOTIFY changed)
    /// Which shades coloured text (docs/colors.md) has; its tags are hidden like the markers.
    Q_PROPERTY(bool dark MEMBER m_dark NOTIFY changed)

public:
    explicit ReviewHighlighter(QObject *parent = nullptr);

    QQuickTextDocument *textDocument() const;
    void setTextDocument(QQuickTextDocument *document);
    bool hideSyntax() const;
    void setHideSyntax(bool hide);

Q_SIGNALS:
    void changed();

protected:
    void highlightBlock(const QString &text) override;

private:
    QPointer<QQuickTextDocument> m_document;
    /// Adds a format to those there are.
    void add(int from, int length, const QTextCharFormat &format);

    bool m_hide = true;
    bool m_dark = false;
    QColor m_insert = QColor(0x1d, 0x83, 0x48);
    QColor m_delete = QColor(0xc0, 0x39, 0x2b);
    QColor m_anchor = QColor(246, 191, 38, 70);
    QColor m_syntax = QColor(0x80, 0x80, 0x80);
};
