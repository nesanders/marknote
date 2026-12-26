// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "linespacing.h"

#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

QQuickTextDocument *LineSpacing::textDocument() const
{
    return m_document;
}

void LineSpacing::setTextDocument(QQuickTextDocument *document)
{
    if (m_document == document) {
        return;
    }
    if (m_document && m_document->textDocument()) {
        disconnect(m_document->textDocument(), nullptr, this, nullptr);
    }
    m_document = document;
    if (m_document && m_document->textDocument()) {
        // A text set anew has none of it; typed lines take it from the one before them.
        connect(m_document->textDocument(), &QTextDocument::contentsChanged, this, &LineSpacing::apply);
    }
    apply();
    Q_EMIT changed();
}

int LineSpacing::percent() const
{
    return m_percent;
}

void LineSpacing::setPercent(int percent)
{
    if (m_percent == percent) {
        return;
    }
    m_percent = percent;
    apply();
    Q_EMIT changed();
}

qreal LineSpacing::hang() const
{
    return m_hang;
}

void LineSpacing::setHang(qreal hang)
{
    if (m_hang == hang) {
        return;
    }
    m_hang = hang;
    apply();
    Q_EMIT changed();
}

void LineSpacing::apply()
{
    QTextDocument *document = m_document ? m_document->textDocument() : nullptr;
    if (!document || m_applying) {
        return;
    }
    m_applying = true;
    QTextBlockFormat format;
    format.setLineHeight(m_percent, QTextBlockFormat::ProportionalHeight);
    format.setLeftMargin(m_hang);
    format.setTextIndent(-m_hang);
    QTextCursor all;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const QTextBlockFormat now = block.blockFormat();
        const qreal height = now.lineHeightType() == QTextBlockFormat::SingleHeight ? 100 : now.lineHeight();
        if (height != m_percent || now.leftMargin() != m_hang) {
            if (all.isNull()) { // laid out once, not after each line (code can have thousands)
                all = QTextCursor(document);
                all.beginEditBlock();
            }
            QTextCursor(block).mergeBlockFormat(format);
        }
    }
    if (!all.isNull()) {
        all.endEditBlock();
    }
    m_applying = false;
}

#include "moc_linespacing.cpp"
