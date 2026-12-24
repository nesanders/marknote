// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "pagelinks.h"

#include "notemetadata/imagelinks.h"
#include "mdtreemodel/mddatagenerator.h"
#include "notemetadata/notemetadata.h"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextStream>
#include <QUrl>

#include <md4qt/parser.h>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace PageLinks
{
namespace
{
QString localPath(const QString &pathOrUrl)
{
    if (pathOrUrl.startsWith(u"file:"_s)) {
        return QUrl(pathOrUrl).toLocalFile();
    }
    return pathOrUrl;
}

// The target without "#heading" or "?query".
QString withoutFragment(const QString &href)
{
    QString t = href.trimmed();
    if (t.startsWith(u'<') && t.endsWith(u'>')) {
        t = t.mid(1, t.size() - 2);
    }
    const qsizetype cut = t.indexOf(QRegularExpression(u"[#?]"_s));
    return cut >= 0 ? t.left(cut) : t;
}
}

bool isPageLink(const QString &href)
{
    const QString t = withoutFragment(href);
    if (t.isEmpty() || !t.endsWith(u".md"_s, Qt::CaseInsensitive)) {
        return false;
    }
    static const QRegularExpression scheme(u"^[a-zA-Z][a-zA-Z0-9+.-]+:"_s);
    if (scheme.match(t).hasMatch()) {
        return false; // web links, file: URLs
    }
    return ImageLinks::isRelative(t);
}

bool isRenderedPageLink(const QString &href)
{
    if (isPageLink(href)) {
        return true;
    }
    const QString t = withoutFragment(href);
    return t.endsWith(u".md"_s, Qt::CaseInsensitive) && QDir::isAbsolutePath(QUrl::fromPercentEncoding(t.toUtf8()));
}

QString resolve(const QString &href, const QString &notePath)
{
    return ImageLinks::resolve(withoutFragment(href), QFileInfo(localPath(notePath)).absolutePath());
}

QString href(const QString &fromNote, const QString &toNote)
{
    return ImageLinks::relativeLink(QFileInfo(localPath(fromNote)).absolutePath(), localPath(toNote));
}

QString markdown(const QString &fromNote, const QString &toNote)
{
    return markdown(fromNote, toNote, QFileInfo(localPath(toNote)).completeBaseName(), QString());
}

QString markdown(const QString &fromNote, const QString &toNote, const QString &label, const QString &slug)
{
    const QString text = QString(label).remove(u'[').remove(u']');
    const QString block = slug.isEmpty() ? QString() : u'#' + QString::fromLatin1(QUrl::toPercentEncoding(slug));
    return u"["_s + text + u"]("_s + href(fromNote, toNote) + block + u")"_s;
}

QString renderHtml(const QString &html, const QString &notePath, const QString &linkColor, const QString &mutedColor)
{
    if (!html.contains(u"<a "_s)) {
        return html;
    }
    static const QRegularExpression anchor(u"<a href=\"([^\"]*)\"([^>]*)>(.*?)</a>"_s, QRegularExpression::DotMatchesEverythingOption);
    QString out;
    qsizetype last = 0;
    auto it = anchor.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        QString target = m.captured(1);
        target.replace(u"&amp;"_s, u"&"_s);
        if (!isRenderedPageLink(target)) {
            continue;
        }
        const QString note = resolve(target, notePath);
        const bool missing = !QFileInfo(note).isFile();
        const QString icon = missing ? QString() : NoteMetadata::instance()->metaForFile(note).icon;
        const QString iconText = NoteMetadata::isEmoji(icon) ? icon.toHtmlEscaped() : QString(iconPlaceholderWidth, iconPlaceholder);
        const QString plain = u"color:%1;text-decoration:none;"_s.arg(missing ? mutedColor : linkColor);
        const QString style = u"color:%1;text-decoration:%2;"_s.arg(missing ? mutedColor : linkColor, missing ? u"line-through"_s : u"none"_s);
        out += QStringView(html).mid(last, m.capturedStart() - last);
        out += u"<a href=\"%1\"%2 style=\"%3\"><span style=\"%3\">%4</span><span style=\"%5\">%6</span></a>"_s.arg(m.captured(1),
                                                                                                                         m.captured(2),
                                                                                                                         plain,
                                                                                                                         iconText + QChar(0x00A0) + iconEnd,
                                                                                                                         style,
                                                                                                                         m.captured(3));
        last = m.capturedEnd();
    }
    out += QStringView(html).mid(last);
    return out;
}
}

namespace PageLinks
{
QString inlineHtml(const QString &markdown, const QString &notePath)
{
    const QString line = QString(markdown).replace(u'\n', u' ');
    if (line.trimmed().isEmpty()) {
        return QString();
    }
    // Parsed as the note's own blocks are (existing link targets made absolute).
    QString text = line;
    QTextStream stream(&text);
    MD::Parser parser;
    const QFileInfo note(localPath(notePath));
    const auto doc = parser.parse(stream, notePath.isEmpty() ? QString() : note.absolutePath(), notePath.isEmpty() ? QString() : note.fileName());
    for (const auto &item : doc->items()) {
        if (item->type() == MD::ItemType::Anchor) {
            continue;
        }
        if (item->type() != MD::ItemType::Paragraph) {
            break; // "1. a", "# a"…: shown as written
        }
        QString html = MDDataGenerator::toHtml(item, doc).trimmed();
        static const QRegularExpression wrapper(u"^<p[^>]*>|</p>$"_s);
        return html.remove(wrapper).trimmed();
    }
    return line.toHtmlEscaped();
}
}

PageLinkHelper::PageLinkHelper(QObject *parent)
    : QObject(parent)
{
}

bool PageLinkHelper::isPageLink(const QString &href) const
{
    return PageLinks::isRenderedPageLink(href);
}

QString PageLinkHelper::resolve(const QString &href, const QString &note) const
{
    return PageLinks::resolve(href, note);
}

bool PageLinkHelper::exists(const QString &href, const QString &note) const
{
    return QFileInfo(PageLinks::resolve(href, note)).isFile();
}

QString PageLinkHelper::renderHtml(const QString &html, const QString &note, const QString &linkColor, const QString &mutedColor) const
{
    return PageLinks::renderHtml(html, note, linkColor, mutedColor);
}

QString PageLinkHelper::inlineHtml(const QString &markdown, const QString &note) const
{
    return PageLinks::inlineHtml(markdown, note);
}

QString PageLinkHelper::blockLink(const QString &fromNote, const QString &toNote, const QString &label, const QString &slug) const
{
    return PageLinks::markdown(fromNote, toNote, label, slug);
}

QString PageLinkHelper::markdownLink(const QString &fromNote, const QString &toNote) const
{
    return PageLinks::markdown(fromNote, toNote);
}

QVariantList PageLinkHelper::notes(const QString &notebook, const QString &exclude, const QString &filter, int max) const
{
    const QString root = QDir::cleanPath(notebook.startsWith(u"file:"_s) ? QUrl(notebook).toLocalFile() : notebook);
    const QString skip = QDir::cleanPath(exclude.startsWith(u"file:"_s) ? QUrl(exclude).toLocalFile() : exclude);
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        return {};
    }
    const QString q = filter.trimmed().toLower();
    struct Item {
        QString title, path, location;
        bool byPath = false; ///< matched by its folder only: after the title matches
    };
    QList<Item> items;
    // Hidden folders (.marknote: sync state, trash) are skipped.
    QDirIterator it(root, {u"*.md"_s}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (path == skip) {
            continue;
        }
        const QString rel = QDir(root).relativeFilePath(path);
        const QString title = QFileInfo(path).completeBaseName();
        if (!q.isEmpty() && !title.toLower().contains(q) && !rel.toLower().contains(q)) {
            continue;
        }
        const QString folder = QFileInfo(rel).path();
        items.append({title, path, folder == u"."_s ? QString() : folder, !q.isEmpty() && !title.toLower().contains(q)});
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::sort(items.begin(), items.end(), [&](const Item &a, const Item &b) {
        if (a.byPath != b.byPath) {
            return b.byPath;
        }
        const int c = collator.compare(a.title, b.title);
        return c != 0 ? c < 0 : a.path < b.path;
    });
    QVariantList out;
    for (const Item &i : std::as_const(items)) {
        if (out.size() >= max) {
            break;
        }
        const QString icon = NoteMetadata::instance()->metaForFile(i.path).icon;
        out << QVariantMap{{u"title"_s, i.title},
                           {u"path"_s, i.path},
                           {u"location"_s, i.location},
                           {u"icon"_s, icon},
                           {u"isEmoji"_s, NoteMetadata::isEmoji(icon)}};
    }
    return out;
}

PageChips::PageChips(QObject *parent)
    : QObject(parent)
{
}

QQuickTextDocument *PageChips::textDocument() const
{
    return m_document;
}

void PageChips::setTextDocument(QQuickTextDocument *document)
{
    if (m_document == document) {
        return;
    }
    if (m_document && m_document->textDocument()) {
        disconnect(m_document->textDocument(), nullptr, this, nullptr);
    }
    m_document = document;
    if (m_document && m_document->textDocument()) {
        connect(m_document->textDocument(), &QTextDocument::contentsChanged, this, &PageChips::update);
    }
    Q_EMIT textDocumentChanged();
    update();
}

QString PageChips::notePath() const
{
    return m_notePath;
}

void PageChips::setNotePath(const QString &path)
{
    if (m_notePath == path) {
        return;
    }
    m_notePath = path;
    Q_EMIT notePathChanged();
    update();
}

QVariantList PageChips::chips() const
{
    return m_chips;
}

void PageChips::update()
{
    QVariantList chips;
    QTextDocument *doc = m_document ? m_document->textDocument() : nullptr;
    if (doc) {
        int start = -1;
        int end = -1;
        QString href;
        const auto flush = [&]() {
            if (start < 0) {
                return;
            }
            const QString text = doc->toRawText().mid(start, end - start);
            const int iconEndAt = text.indexOf(PageLinks::iconEnd);
            const QString note = PageLinks::resolve(href, m_notePath);
            const bool missing = !QFileInfo(note).isFile();
            // A theme icon, or the plain note square when "": drawn over the placeholder.
            const bool placeholder = iconEndAt >= 0 && text.at(0) == PageLinks::iconPlaceholder;
            const QString icon = placeholder && !missing ? NoteMetadata::instance()->metaForFile(note).icon : QString();
            chips << QVariantMap{{u"start"_s, start},
                                 {u"end"_s, end},
                                 {u"iconEnd"_s, iconEndAt >= 0 ? start + iconEndAt + 1 : start},
                                 {u"href"_s, href},
                                 {u"missing"_s, missing},
                                 {u"placeholder"_s, placeholder},
                                 {u"icon"_s, icon}};
            start = -1;
        };
        for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment f = it.fragment();
                const QTextCharFormat format = f.charFormat();
                const QString target = format.isAnchor() ? format.anchorHref() : QString();
                if (!target.isEmpty() && PageLinks::isRenderedPageLink(target)) {
                    if (start >= 0 && target == href && f.position() == end) {
                        end = f.position() + f.length();
                        continue;
                    }
                    flush();
                    start = f.position();
                    end = f.position() + f.length();
                    href = target;
                } else {
                    flush();
                }
            }
            flush();
        }
    }
    if (chips != m_chips) {
        m_chips = chips;
        Q_EMIT chipsChanged();
    }
}

QVariantMap PageChips::withoutIcons(const QString &text, int index) const
{
    QString out = text;
    int at = index;
    // Last first: earlier positions stay valid.
    for (auto it = m_chips.crbegin(); it != m_chips.crend(); ++it) {
        const QVariantMap chip = it->toMap();
        const int start = chip.value(u"start"_s).toInt();
        const int iconEnd = chip.value(u"iconEnd"_s).toInt();
        if (iconEnd <= start || iconEnd > out.size()) {
            continue;
        }
        out.remove(start, iconEnd - start);
        if (at >= iconEnd) {
            at -= iconEnd - start;
        } else if (at > start) {
            at = start;
        }
    }
    return {{u"text"_s, out}, {u"index"_s, at}};
}

#include "moc_pagelinks.cpp"
