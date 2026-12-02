// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "reviewhighlighter.h"
#include "reviewblock.h"

#include <QTextDocument>

using namespace Qt::Literals::StringLiterals;

ReviewHighlighter::ReviewHighlighter(QObject *parent)
    : QSyntaxHighlighter(parent)
{
    connect(this, &ReviewHighlighter::changed, this, &QSyntaxHighlighter::rehighlight);
}

QQuickTextDocument *ReviewHighlighter::textDocument() const
{
    return m_document;
}

void ReviewHighlighter::setTextDocument(QQuickTextDocument *document)
{
    if (m_document == document) {
        return;
    }
    m_document = document;
    setDocument(document ? document->textDocument() : nullptr);
    Q_EMIT changed();
}

bool ReviewHighlighter::hideSyntax() const
{
    return m_hide;
}

void ReviewHighlighter::setHideSyntax(bool hide)
{
    if (m_hide != hide) {
        m_hide = hide;
        Q_EMIT changed();
    }
}

void ReviewHighlighter::highlightBlock(const QString &text)
{
    if (!text.contains(u'{')) {
        return;
    }
    QTextCharFormat syntax;
    if (m_hide) {
        // Hidden: no width at all (a tiny font whose glyphs take no room,
        // measured to leave the line exactly as wide as without the syntax),
        // so the line reads like the rendered note; the caret steps over it.
        syntax.setForeground(Qt::transparent);
        syntax.setFontPointSize(0.01);
        syntax.setFontLetterSpacingType(QFont::PercentageSpacing);
        syntax.setFontLetterSpacing(0);
    } else {
        syntax.setForeground(m_syntax);
        const qreal base = document() ? document()->defaultFont().pointSizeF() : -1;
        if (base > 0) {
            syntax.setFontPointSize(base * 0.75);
        }
    }
    QTextCharFormat ins;
    ins.setForeground(m_insert);
    ins.setFontUnderline(true);
    QTextCharFormat del;
    del.setForeground(m_delete);
    del.setFontStrikeOut(true);
    QTextCharFormat anchor;
    anchor.setBackground(m_anchor);
    for (const Review::Mark &m : Review::parseMarks(text)) {
        if (m.type == u"comment"_s) {
            setFormat(m.from, m.to - m.from, anchor);
        } else {
            QTextCharFormat f = m.type == u"insert"_s ? ins : del;
            if (!m.parent.isEmpty()) {
                f.setBackground(m_anchor);
            }
            setFormat(m.from, m.to - m.from, f);
        }
        setFormat(m.start, m.from - m.start, syntax);
        setFormat(m.to, m.end - m.to, syntax);
    }
}
