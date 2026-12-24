// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QVariant>
#include <QtQmlIntegration/qqmlintegration.h>

/**
 * Page links (docs/pages.md): a relative link to a note (target ending in
 * ".md") is shown as a chip with the note's icon and the link text; one to a
 * note that does not exist is struck through. The Markdown stays a plain link.
 */
namespace PageLinks
{
/// Whether a link target is a page link: relative, to a ".md" file.
bool isPageLink(const QString &href);

/// A page link as it appears in a rendered block: the parser makes targets
/// that name an existing file absolute, so absolute ".md" paths count too.
bool isRenderedPageLink(const QString &href);

/// The note a page link in @p notePath points to (absolute, cleaned).
QString resolve(const QString &href, const QString &notePath);

/// The link target from the note @p fromNote to the note @p toNote (relative,
/// only what breaks a Markdown link encoded: % ( ) space < >).
QString href(const QString &fromNote, const QString &toNote);

/// "[title](href)" for a link from @p fromNote to @p toNote, its file name as the title.
QString markdown(const QString &fromNote, const QString &toNote);
/// The same with another text, and to a block of the note (its first words, turninto.h; may be empty).
QString markdown(const QString &fromNote, const QString &toNote, const QString &label, const QString &slug);

/// Where the chip's icon goes when it is not an emoji: no-break spaces (rich
/// text keeps them) the view draws the icon over.
inline constexpr QChar iconPlaceholder = QChar(0x00A0);
inline constexpr int iconPlaceholderWidth = 3;
/// Ends a chip's icon (emoji or placeholder, then a no-break space) in the
/// rendered text: a word joiner, which takes no room and rich text keeps.
inline constexpr QChar iconEnd = QChar(0x2060);

/**
 * Block HTML with its page links as chips: the note's emoji (or a
 * placeholder for its icon) before the text, no underline; a missing note
 * in @p mutedColor, struck through.
 */
QString renderHtml(const QString &html, const QString &notePath, const QString &linkColor, const QString &mutedColor);

/// One line of inline Markdown (a database cell, a to-do item) as HTML, parsed
/// like the note @p notePath's own blocks; text that is not a paragraph
/// ("1. a", "# a") is shown as written.
QString inlineHtml(const QString &markdown, const QString &notePath);
}

/// Page links for QML: chips in rendered blocks, and the `/page` picker.
class PageLinkHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit PageLinkHelper(QObject *parent = nullptr);

    /// Whether a link in a rendered block is a page link (isRenderedPageLink).
    Q_INVOKABLE bool isPageLink(const QString &href) const;
    /// The note a link points to (absolute path); @p note is the note it is in (path or URL).
    Q_INVOKABLE QString resolve(const QString &href, const QString &note) const;
    Q_INVOKABLE bool exists(const QString &href, const QString &note) const;
    Q_INVOKABLE QString renderHtml(const QString &html, const QString &note, const QString &linkColor, const QString &mutedColor) const;
    /// One line of inline Markdown as HTML (PageLinks::inlineHtml), for renderHtml.
    Q_INVOKABLE QString inlineHtml(const QString &markdown, const QString &note) const;
    /// "[Title](relative/path.md)" from @p fromNote to @p toNote.
    Q_INVOKABLE QString markdownLink(const QString &fromNote, const QString &toNote) const;
    /// "[label](relative/path.md#slug)".
    Q_INVOKABLE QString blockLink(const QString &fromNote, const QString &toNote, const QString &label, const QString &slug) const;
    /**
     * The notes of @p notebook other than @p exclude, matching @p filter (title
     * or path): [{title, path, location, icon, isEmoji}], by title, at most @p max.
     */
    Q_INVOKABLE QVariantList notes(const QString &notebook, const QString &exclude, const QString &filter, int max = 200) const;
};

/**
 * Finds the page chips in a rendered block (a read-only TextEdit's document),
 * so the view can draw their rounded backgrounds and icons.
 */
class PageChips : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *textDocument READ textDocument WRITE setTextDocument NOTIFY textDocumentChanged)
    Q_PROPERTY(QString notePath READ notePath WRITE setNotePath NOTIFY notePathChanged)
    /// [{start, end, iconEnd, href, missing, placeholder, icon}]: positions in the document;
    /// placeholder: the view draws the icon (a theme icon, or the plain note square when "").
    Q_PROPERTY(QVariantList chips READ chips NOTIFY chipsChanged)

public:
    explicit PageChips(QObject *parent = nullptr);

    QQuickTextDocument *textDocument() const;
    void setTextDocument(QQuickTextDocument *document);
    QString notePath() const;
    void setNotePath(const QString &path);
    QVariantList chips() const;

    /// The rendered @p text without the chips' icons, and @p index in it: {text, index}.
    Q_INVOKABLE QVariantMap withoutIcons(const QString &text, int index) const;

Q_SIGNALS:
    void textDocumentChanged();
    void notePathChanged();
    void chipsChanged();

private:
    void update();
    QPointer<QQuickTextDocument> m_document;
    QString m_notePath;
    QVariantList m_chips;
};
