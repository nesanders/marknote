// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "mddatagenerator.h"
#include "math/mathhelper.h"
#include "noteimage.h"
#include "mdoptions/mdoptions.h"
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>
#include <QUrl>
#include <md4qt/html.h>
using namespace Qt::StringLiterals;

namespace MDDataGenerator
{
namespace
{
constexpr int maxImageWidth = 512;

// The folder of the note a document was parsed from. md4qt puts an anchor
// labelled with the note's path first in every document.
QString noteDirectory(const QSharedPointer<MD::Document> &doc)
{
    if (!doc || doc->items().isEmpty() || doc->items().first()->type() != MD::ItemType::Anchor) {
        return {};
    }
    const QString label = static_cast<MD::Anchor *>(doc->items().first().get())->label();
    if (label.isEmpty()) {
        return {};
    }
    const QFileInfo info(label);
    return info.isDir() ? info.absoluteFilePath() : info.absolutePath();
}

// Images are linked relative to the note (as in Obsidian, on GitHub and in the
// web app); the rich text view needs absolute file URLs to load them.
QString resolveImageSources(const QString &html, const QString &baseDir)
{
    static const QRegularExpression imgSrcRe(u"(<img\\b[^>]*?\\bsrc=\")([^\"]*)(\")"_s);
    QString result;
    qsizetype last = 0;
    auto it = imgSrcRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        QString src = m.captured(2);
        src.replace(u"&amp;"_s, u"&"_s);
        QString resolved;
        const QUrl url(src);
        if (!url.scheme().isEmpty() && url.scheme().size() > 1) {
            continue; // file:, http(s):, data:, qrc: … as written
        }
        const QString path = QUrl::fromPercentEncoding(src.toUtf8());
        if (QDir::isAbsolutePath(path)) {
            resolved = QUrl::fromLocalFile(QDir::cleanPath(path)).toString(QUrl::FullyEncoded);
        } else if (!baseDir.isEmpty()) {
            resolved = QUrl::fromLocalFile(QDir::cleanPath(QDir(baseDir).filePath(path))).toString(QUrl::FullyEncoded);
        } else {
            continue;
        }
        result += QStringView(html).mid(last, m.capturedStart(2) - last);
        result += resolved.toHtmlEscaped();
        last = m.capturedEnd(2);
    }
    result += QStringView(html).mid(last);
    return result;
}

// The width an image is written with (docs/images.md) is not of its description. And Qt rich text stretches
// wide images to the full width of the text: cap their size and keep the aspect ratio.
QString capImageWidth(const QString &html)
{
    static const QRegularExpression imgRe(u"<img\\b[^>]*>"_s);
    static const QRegularExpression srcRe(u"\\bsrc=\"([^\"]*)\""_s);
    static const QRegularExpression altRe(u"\\balt=\"([^\"]*)\""_s);

    QString result;
    qsizetype last = 0;
    auto it = imgRe.globalMatch(html);
    while (it.hasNext()) {
        const auto match = it.next();
        QString tag = match.captured();
        const auto srcMatch = srcRe.match(tag);
        if (!srcMatch.hasMatch()) {
            continue;
        }
        const auto altMatch = altRe.match(tag);
        QString alt = altMatch.captured(1);
        const int width = NoteImage::takeWidth(alt);
        if (width > 0) {
            tag.replace(altMatch.capturedStart(1), altMatch.capturedLength(1), alt);
        }

        const QUrl url(srcMatch.captured(1));
        const QSize size = url.isLocalFile() ? QImageReader(url.toLocalFile()).size() : QSize();
        const int shown = width > 0 ? width : size.width() > maxImageWidth ? maxImageWidth : 0;
        if (shown == 0) {
            continue;
        }

        result += QStringView(html).mid(last, match.capturedStart() - last);
        result += u"<img width=\"%1\""_s.arg(shown);
        if (size.width() > 0) {
            result += u" height=\"%1\""_s.arg(qRound(size.height() * double(shown) / size.width()));
        }
        result += QStringView(tag).mid(4);
        last = match.capturedEnd();
    }
    result += QStringView(html).mid(last);
    return result;
}
}

void applyIntermediateData(QSharedPointer<MD::Document> to, QSharedPointer<MD::Document> from)
{
    if (!from) {
        return;
    }

    if ((to->items().isEmpty() || to->items().first()->type() != MD::ItemType::Anchor) && !from->items().isEmpty()
        && from->items().at(0)->type() == MD::ItemType::Anchor) {
        to->insertItem(0, from->items().at(0));
    }

    to->setAuxLabelsMap(from->auxLabelsMap());
    to->setFootnotesMap(from->footnotesMap());
    to->setLabeledHeadings(from->labeledHeadings());
    to->setLabeledLinks(from->labeledLinks());
}

QString resolveImageLinks(const QString &html, const QString &noteDir)
{
    return resolveImageSources(html, noteDir);
}

/// The usual HTML, with the lines of a paragraph as they are in the note (text pasted from a PDF has many),
/// and formulas marked: "$" alone does not tell one from a price.
class NoteHtml : public MD::details::HtmlVisitor
{
protected:
    void onAddLineEnding() override
    {
        // (Not twice after a line break that is written as one.)
        if (justCollectFootnoteRefs() || m_inHeading || html().endsWith(u"<br />"_s) || html().endsWith(u"<br>"_s)) {
            HtmlVisitor::onAddLineEnding();
        } else {
            html() += u"<br />"_s;
        }
    }

    using HtmlVisitor::onHeading;
    void onHeading(MD::Heading *heading) override
    {
        m_inHeading = true; // (edited as one line)
        HtmlVisitor::onHeading(heading);
        m_inHeading = false;
    }

    // A link to a block of another note ("Note.md#its-first-words", docs/pages.md) is one to a heading for the
    // parser, in its own notation ("#its-first-words//folder/Note.md"), of which the HTML had only the words.
    void onLink(MD::Link *link) override
    {
        static const QRegularExpression blockRe(u"^#([^/]+)/(/.*\\.md)$"_s, QRegularExpression::CaseInsensitiveOption);
        const QString url = link->url();
        const auto match = blockRe.match(url);
        const auto &items = doc()->items();
        const bool own = !items.isEmpty() && items.first()->type() == MD::ItemType::Anchor && static_cast<MD::Anchor *>(items.first().get())->label() == match.captured(2);
        if (match.hasMatch() && !own) {
            link->setUrl(match.captured(2) + u'#' + match.captured(1));
        }
        HtmlVisitor::onLink(link);
        link->setUrl(url);
    }

    void onMath(MD::Math *math) override
    {
        if (justCollectFootnoteRefs()) {
            return;
        }
        const QString dollars = math->isInline() ? u"$"_s : u"$$"_s;
        const QString tex = math->expr();
        const QString text = dollars + tex.toHtmlEscaped() + dollars;
        // "From $5 to $6" is no formula: as in the web app, one has no space just inside its dollars.
        const bool price = math->isInline() && (tex.isEmpty() || tex.front().isSpace() || tex.back().isSpace());
        openStyle(math->openStyles());
        html() += price ? text : MathHelper::mark(text, !math->isInline());
        closeStyle(math->closeStyles());
    }

private:
    bool m_inHeading = false;
};

QString toHtml(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> fullDoc)
{
    auto doc = QSharedPointer<MD::Document>::create();
    doc->appendItem(item);
    applyIntermediateData(doc, fullDoc);

    return capImageWidth(resolveImageSources(MD::toHtml<NoteHtml>(doc, false, {}, false), noteDirectory(fullDoc)));
}

QString toMd(const QSharedPointer<MD::Item> &item)
{
    if (!item) {
        return QString();
    }

    QString md;
    QTextStream stream(&md);
    MD::SerialiseHelper helper;
    item->write(stream, &helper);

    while (md.endsWith(u'\n')) {
        md.chop(1);
    }

    return md;
}

/// A heading as it is edited: "## Title", also one written with a line of "---"
/// or "===" under it (which would be edited along with the title, and lost).
QString headingMd(const QString &md, int level)
{
    const QString text = md.trimmed();
    static const QRegularExpression underline(u"\\n[ \\t]*(=+|-+)[ \\t]*$"_s);
    const auto match = underline.match(text);
    if (text.startsWith(u'#') || !match.hasMatch()) {
        return md;
    }
    QStringList lines = text.left(match.capturedStart()).split(u'\n');
    for (QString &line : lines) {
        line = line.trimmed();
    }
    return QString(level, u'#') + u' ' + lines.join(u' ');
}

QVariantMap fromHeading(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> fullDoc)
{
    QVariantMap map;

    const auto heading = item.dynamicCast<MD::Heading>();

    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Heading);
    map[u"level"_s] = heading->level();
    map[u"html"_s] = toHtml(item, fullDoc);
    map[u"md"_s] = headingMd(toMd(item), heading->level());

    return map;
}

QVariantMap fromParagraph(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> fullDoc)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Paragraph);
    map[u"html"_s] = toHtml(item, fullDoc);
    map[u"md"_s] = toMd(item);

    return map;
}

QVariantMap fromBlockquote(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Blockquote);
    return map;
}

QVariantMap fromCallout(const Callouts::Item &item)
{
    QVariantMap map = fromBlockquote({});
    map[u"callout"_s] = item.kind;
    map[u"name"_s] = Callouts::nameOf(item.kind);
    map[u"word"_s] = item.word;
    map[u"fold"_s] = item.fold;
    map[u"foldable"_s] = item.foldable();
    map[u"titled"_s] = item.titled;
    return map;
}

QVariantMap fromListItem(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::ListItem);

    const auto listItem = item.dynamicCast<MD::ListItem>();
    if (listItem->isTaskList()) {
        map[u"listType"_s] = QVariant::fromValue(MDOptions::ListType::TaskList);
        map[u"isChecked"_s] = QVariant::fromValue(listItem->isChecked());
    } else {
        if (listItem->listType() == MD::ListItem::Ordered) {
            map[u"listType"_s] = QVariant::fromValue(MDOptions::ListType::OrderedList);
            map[u"listIndex"_s] = QVariant::fromValue(listItem->startNumber());
        } else {
            map[u"listType"_s] = QVariant::fromValue(MDOptions::ListType::UnorderedList);
        }
    }

    return map;
}

QVariantMap fromList(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::List);
    return map;
}

QVariantMap fromCodeBlock(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Code);

    const auto code = item.dynamicCast<MD::Code>();

    map[u"lang"_s] = QVariant::fromValue(code->syntax());
    map[u"text"_s] = QVariant::fromValue(code->text());

    return map;
}

QVariantMap fromTable(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> fullDoc)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Table);

    auto table = item.dynamicCast<MD::Table>();

    map[u"rowCount"_s] = QVariant::fromValue(table->rows().size());
    map[u"columnCount"_s] = QVariant::fromValue(table->columnsCount());

    QList<QVariantList> htmlData;
    QList<QVariantList> mdData;

    for (const auto &row : table->rows()) {
        QVariantList rowHtmlData;
        QVariantList rowMdData;

        for (const auto &cell : row->cells()) {
            // toHtml does not work for tableCells
            // so we need a paragraph instead
            auto p = QSharedPointer<MD::Paragraph>::create();

            for (const auto &item : cell->items()) {
                p->appendItem(item);
            }

            rowHtmlData.append(toHtml(p, fullDoc));
            rowMdData.append(toMd(p));
        }

        htmlData.append(rowHtmlData);
        mdData.append(rowMdData);
    }

    map[u"htmlData"_s] = QVariant::fromValue(htmlData);
    map[u"mdData"_s] = QVariant::fromValue(mdData);

    return map;
}

QVariantMap fromFootnote(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Footnote);
    return map;
}

QVariantMap fromDocument(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Document);
    return map;
}

QVariantMap fromPageBreak(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::PageBreak);
    return map;
}

QVariantMap fromAnchor(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::Anchor);
    return map;
}

QVariantMap fromHorizontalLine(const QSharedPointer<MD::Item> &item)
{
    QVariantMap map;
    map[u"type"_s] = QVariant::fromValue(MDOptions::ElementType::HorizontalLine);
    return map;
}
};
