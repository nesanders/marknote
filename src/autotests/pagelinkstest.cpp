// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../mdtreemodel/mddatagenerator.h"
#include "../pagelinks.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtTest/QtTest>

#include <md4qt/parser.h>

using namespace Qt::StringLiterals;

/// Page links shown as chips (docs/pages.md).
class PageLinksTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_tmp;

    static void write(const QString &path, const QByteArray &content = "# x\n")
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QFile::WriteOnly | QFile::Truncate));
        f.write(content);
    }

    QString freshNotebook()
    {
        static int n = 0;
        const QString nb = m_tmp.filePath(u"nb%1"_s.arg(++n));
        write(nb + u"/Launch plan.md"_s);
        write(nb + u"/Launch plan/Budget.md"_s);
        write(nb + u"/Launch plan/Venues.md"_s);
        write(nb + u"/Launch plan/Venues/Lisbon.md"_s);
        write(nb + u"/Empty parent.md"_s);
        QDir().mkpath(nb + u"/Empty parent"_s);
        write(nb + u"/Empty parent/.directory"_s, "[Desktop Entry]\n");
        write(nb + u"/Folder/Note.md"_s);
        write(nb + u"/Scratch.md"_s);
        return nb;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_tmp.isValid());
    }

    void testPageLinkTargets()
    {
        QVERIFY(PageLinks::isPageLink(u"Budget.md"_s));
        QVERIFY(PageLinks::isPageLink(u"Launch%20plan/Budget.md"_s));
        QVERIFY(PageLinks::isPageLink(u"../Other.md#goals"_s));
        QVERIFY(PageLinks::isPageLink(u"<Launch plan/Budget.md>"_s));
        QVERIFY(!PageLinks::isPageLink(u"https://example.com/a.md"_s));
        QVERIFY(!PageLinks::isPageLink(u"file:///tmp/a.md"_s));
        QVERIFY(!PageLinks::isPageLink(u"/tmp/a.md"_s));
        QVERIFY(!PageLinks::isPageLink(u"picture.png"_s));
        QVERIFY(!PageLinks::isPageLink(u"marknote://note/Budget"_s));

        const QString nb = freshNotebook();
        QCOMPARE(PageLinks::href(nb + u"/Launch plan.md"_s, nb + u"/Launch plan/Budget.md"_s), u"Launch%20plan/Budget.md"_s);
        QCOMPARE(PageLinks::href(nb + u"/Launch plan/Venues/Lisbon.md"_s, nb + u"/Folder/Note.md"_s), u"../../Folder/Note.md"_s);
        write(nb + u"/A (1)/50% <done>.md"_s);
        QCOMPARE(PageLinks::markdown(nb + u"/Scratch.md"_s, nb + u"/A (1)/50% <done>.md"_s), u"[50% <done>](A%20%281%29/50%25%20%3Cdone%3E.md)"_s);
        // To a block of a note (its first words), and what the link opens.
        const QString link = PageLinks::markdown(nb + u"/Folder/Note.md"_s, nb + u"/Scratch.md"_s, u"Scratch › [Größe] of it"_s, u"größe-of-it"_s);
        QCOMPARE(link, u"[Scratch › Größe of it](../Scratch.md#gr%C3%B6%C3%9Fe-of-it)"_s);
        QVERIFY(PageLinks::isPageLink(u"../Scratch.md#gr%C3%B6%C3%9Fe-of-it"_s));
        QCOMPARE(PageLinks::resolve(u"../Scratch.md#gr%C3%B6%C3%9Fe-of-it"_s, nb + u"/Folder/Note.md"_s), nb + u"/Scratch.md"_s);
        QCOMPARE(PageLinks::markdown(nb + u"/A.md"_s, nb + u"/A.md"_s, u"A"_s, QString()), u"[A](A.md)"_s);
        QCOMPARE(PageLinks::resolve(u"A%20%281%29/50%25%20%3Cdone%3E.md"_s, nb + u"/Scratch.md"_s), nb + u"/A (1)/50% <done>.md"_s);
        QCOMPARE(PageLinks::resolve(u"../Scratch.md"_s, QUrl::fromLocalFile(nb + u"/Folder/Note.md"_s).toString()), nb + u"/Scratch.md"_s);

        PageLinkHelper helper;
        const QVariantList all = helper.notes(nb, nb + u"/Scratch.md"_s, QString());
        QCOMPARE(all.size(), 7); // without Scratch
        const QVariantList some = helper.notes(nb, QString(), u"launch"_s);
        QCOMPARE(some.size(), 4); // the note and its sub-pages, by path
        QCOMPARE(some.at(0).toMap().value(u"title"_s).toString(), u"Launch plan"_s);
        QCOMPARE(some.at(0).toMap().value(u"location"_s).toString(), QString());
        QCOMPARE(some.at(1).toMap().value(u"title"_s).toString(), u"Budget"_s);
        QCOMPARE(some.at(1).toMap().value(u"location"_s).toString(), u"Launch plan"_s);
        // Titles that match come before notes matched by their folder only.
        const QVariantList ven = helper.notes(nb, QString(), u"ven"_s);
        QCOMPARE(ven.size(), 2);
        QCOMPARE(ven.at(0).toMap().value(u"title"_s).toString(), u"Venues"_s);
        QCOMPARE(ven.at(1).toMap().value(u"title"_s).toString(), u"Lisbon"_s);
    }


    void testPageChipsInRenderedBlocks()
    {
        const QString nb = freshNotebook();
        write(nb + u"/Launch plan/Budget.md"_s, "---\nicon: \"💰\"\n---\n\n# Budget\n");
        const QString md = u"See [Budget](Launch%20plan/Budget.md), [Gone](Nope.md) and [web](https://kde.org/x.md).\n"_s;
        QByteArray utf8 = md.toUtf8();
        QTextStream stream(&utf8);
        MD::Parser parser;
        auto doc = parser.parse(stream, nb, u"Launch plan.md"_s);
        QVERIFY(doc->items().size() >= 2);
        const QString html = MDDataGenerator::toHtml(doc->items().at(1), doc);
        QVERIFY2(html.contains(u"href=\"Launch%20plan/Budget.md\""_s), qPrintable(html));

        const QString chips = PageLinks::renderHtml(html, nb + u"/Launch plan.md"_s, u"#123456"_s, u"#999999"_s);
        QVERIFY2(chips.contains(u"💰\u00A0"_s + PageLinks::iconEnd + u"</span>"_s), qPrintable(chips));
        QVERIFY2(chips.contains(u"line-through"_s), qPrintable(chips));
        QVERIFY2(chips.contains(QString(4, PageLinks::iconPlaceholder) + PageLinks::iconEnd + u"</span>"_s), qPrintable(chips));
        QVERIFY(chips.contains(u">web</a>"_s));

        const QString md2 = u"Also [Scratch](Scratch.md) and [Folder note](Folder/Note.md).\n"_s;
        QByteArray utf82 = md2.toUtf8();
        QTextStream stream2(&utf82);
        auto doc2 = parser.parse(stream2, nb, u"Launch plan.md"_s);
        const QString html2 = MDDataGenerator::toHtml(doc2->items().at(1), doc2);
        const QString chips2 = PageLinks::renderHtml(html2, nb + u"/Launch plan.md"_s, u"#123456"_s, u"#999999"_s);
        QVERIFY2(chips2.contains(u"\">Scratch</span></a>"_s), qPrintable(chips2));

        // Links to blocks are chips too, and lead to the note and the block.
        const QString md3 = u"[Note › Größe](Folder/Note.md#gr%C3%B6%C3%9Fe) and [up](../Scratch.md#one-two), [not there](Gone.md#one), [here](#one).\n"_s;
        write(nb + u"/Folder/Deep/X.md"_s);
        for (const auto &[folder, note, link] : {std::tuple(nb, u"/Launch plan.md"_s, u"/Folder/Note.md#gr%C3%B6%C3%9Fe"_s), std::tuple(QString(nb + u"/Folder"_s), u"/Note.md"_s, u"/Scratch.md#one-two"_s)}) {
            QByteArray utf83 = md3.toUtf8();
            QTextStream stream3(&utf83);
            auto doc3 = parser.parse(stream3, folder, note.mid(1));
            const QString html3 = MDDataGenerator::toHtml(doc3->items().at(1), doc3);
            QVERIFY2(html3.contains(u"href=\""_s + nb + link + u'"'), qPrintable(html3));
            QVERIFY2(html3.contains(u"href=\"Gone.md#one\""_s) && html3.contains(u"href=\"#one"_s), qPrintable(html3));
            QVERIFY(PageLinks::isRenderedPageLink(nb + link));
            QCOMPARE(PageLinks::resolve(nb + link, folder + note), nb + link.section(u'#', 0, 0));
            QVERIFY(!PageLinks::renderHtml(html3, folder + note, u"#123456"_s, u"#999999"_s).contains(u"href=\""_s + nb + link + u"\">"_s));
        }
    }

    void testInlineHtml()
    {
        const QString nb = freshNotebook();
        const QString note = nb + u"/Launch plan.md"_s;
        const QString html = PageLinks::inlineHtml(u"See **[Budget](Launch%20plan/Budget.md)** and [Gone](Nope.md)"_s, note);
        QVERIFY2(!html.startsWith(u"<p"_s) && !html.endsWith(u"</p>"_s), qPrintable(html));
        QVERIFY2(html.contains(u"<strong>"_s), qPrintable(html));
        const QString chips = PageLinks::renderHtml(html, note, u"#123456"_s, u"#999999"_s);
        QVERIFY2(chips.contains(u">Budget</span></a>"_s), qPrintable(chips));
        QVERIFY2(chips.contains(u"line-through"_s), qPrintable(chips));
        // Not a paragraph: as written.
        QCOMPARE(PageLinks::inlineHtml(u"1. <b>"_s, note), u"1. &lt;b&gt;"_s);
        QCOMPARE(PageLinks::inlineHtml(u"  "_s, note), QString());
        QCOMPARE(PageLinks::inlineHtml(u"plain"_s, QString()), u"plain"_s);
    }
};

QTEST_MAIN(PageLinksTest)
#include "pagelinkstest.moc"
