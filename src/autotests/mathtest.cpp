// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "math/mathhelper.h"
#include "math/mathrenderer.h"
#include "mdtreemodel/treeitem.h"

#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

/// Formulas in notes (src/math).
class MathTest : public QObject
{
    Q_OBJECT

    static QString htmlOf(const QString &markdown)
    {
        const auto doc = TreeItem::parseMarkdown(markdown, u"/tmp/Note.md"_s);
        QScopedPointer<TreeItem> tree(TreeItem::buildTree(doc, doc));
        for (TreeItem *child : tree->children()) {
            if (child->data().contains(u"html"_s)) {
                return child->data().value(u"html"_s).toString();
            }
        }
        return {};
    }

    static QString render(const QString &html, qreal dpr = 1)
    {
        return MathHelper::renderHtml(html, u"sans-serif"_s, 12, Qt::black, dpr);
    }

    static QString rendered(const QString &html, qreal dpr = 1)
    {
        [&]() {
            QTRY_VERIFY2(render(html, dpr).contains(u"image://math/"_s), qPrintable(render(html, dpr)));
        }();
        return render(html, dpr);
    }

    static QImage picture(const QString &html)
    {
        static const QRegularExpression src(u"src=\"image://math/([^\"]+)\""_s);
        MathImageProvider provider;
        QSize size;
        const QImage image = provider.requestImage(src.match(html).captured(1), &size, {});
        return size == image.size() ? image : QImage();
    }

private Q_SLOTS:
    void formulasBecomePictures()
    {
        const QString html = htmlOf(u"The energy $E = mc^2$ of a mass."_s);
        QVERIFY(MathHelper::hasMath(html));
        // As it is written until it is drawn.
        QVERIFY(render(html).contains(u"$E = mc^2$"_s));
        const QString shown = rendered(html);
        QVERIFY(!shown.contains(u'$'));
        QVERIFY(shown.contains(u"The energy <img"_s) && shown.contains(u"> of a mass."_s));
        const QImage image = picture(shown);
        QVERIFY(!image.isNull());
        int ink = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                ink += qAlpha(image.pixel(x, y)) > 128;
            }
        }
        QVERIFY2(ink > 50 && ink < image.width() * image.height() / 2, qPrintable(QString::number(ink)));
        // In the colour of the text.
        const QString light = MathHelper::renderHtml(html, u"sans-serif"_s, 12, Qt::white, 1);
        const QImage lightImage = picture(light);
        QCOMPARE(lightImage.size(), image.size());
        const QPoint inked = [&]() {
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    if (qAlpha(image.pixel(x, y)) == 255) {
                        return QPoint(x, y);
                    }
                }
            }
            return QPoint();
        }();
        QCOMPARE(image.pixelColor(inked), QColor(Qt::black));
        QCOMPARE(lightImage.pixelColor(inked), QColor(Qt::white));
        // Sharp on a screen with twice the pixels, and as large in the text.
        const QString sharp = rendered(html, 2);
        QVERIFY(picture(sharp).width() > image.width() * 1.8);
        static const QRegularExpression width(u" width=\"(\\d+)\""_s);
        QVERIFY(qAbs(width.match(sharp).captured(1).toInt() - width.match(shown).captured(1).toInt()) <= 1);
    }

    void aloneInTheMiddle()
    {
        const QString shown = rendered(htmlOf(u"$$\n\\frac{a}{b} < c\n$$"_s));
        QVERIFY2(shown.contains(u"<div align=\"center\">&nbsp;<img src=\"image://math/"_s), qPrintable(shown));
    }

    void inBoldTextAndNextToFootnotes()
    {
        const auto count = [](const QString &html, QLatin1StringView what) {
            return html.count(what);
        };
        for (const QString &markdown : {u"**$x$ and** more"_s, u"**so $x$** more"_s, u"**$x$** more"_s}) {
            const QString html = htmlOf(markdown);
            QVERIFY(MathHelper::hasMath(html));
            QVERIFY2(count(html, "<strong>"_L1) == 1 && count(html, "</strong>"_L1) == 1, qPrintable(html));
            QVERIFY2(html.indexOf(u"<strong>"_s) < html.indexOf(u"</strong>"_s), qPrintable(html));
        }
        const QString html = htmlOf(u"One $a$[^1] and $b$.\n\n[^1]: A note with $c$.\n"_s);
        QVERIFY2(count(html, "$a$"_L1) == 1 && count(html, "$b$"_L1) == 1, qPrintable(html));
    }

    void editedAsWritten_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::newRow("on its own lines") << u"$$\n\\frac{a}{b} < c\n$$"_s;
        QTest::newRow("on one line") << u"$$\\frac{a}{b} < c$$"_s;
        QTest::newRow("several lines") << u"$$\n\\begin{aligned}\na &= b \\\\\n  c &= d % why\n\\end{aligned}\n$$"_s;
        QTest::newRow("opened on its first line") << u"$$a\n= b$$"_s;
        QTest::newRow("inside a line") << u"Text $a_1$ and $$b$$ here."_s;
        QTest::newRow("in the middle of text") << u"Text\n$$\nb\n$$\nmore"_s;
        QTest::newRow("prices") << u"From $5 to $6 each."_s;
    }

    void editedAsWritten()
    {
        QFETCH(QString, markdown);
        const auto doc = TreeItem::parseMarkdown(markdown, u"/tmp/Note.md"_s);
        QScopedPointer<TreeItem> tree(TreeItem::buildTree(doc, doc));
        QString md;
        for (TreeItem *child : tree->children()) {
            md += child->data().value(u"md"_s).toString();
        }
        QCOMPARE(md, markdown);
    }

    void whatIsNoFormulaStays()
    {
        QVERIFY(!MathHelper::hasMath(htmlOf(u"From $5 to $6 each."_s)));
        QVERIFY(!MathHelper::hasMath(htmlOf(u"`$x$` in code"_s)));
        const QString prices = htmlOf(u"Now $5/$6 each."_s);
        QCOMPARE(render(prices), prices); // (a digit after it: a price)
        QVERIFY(prices.contains(u"$5/$"_s) && prices.contains(u"6 each"_s));
        // Not valid TeX.
        const QString html = htmlOf(u"So $\\frac{a$ is not."_s);
        QVERIFY(MathHelper::hasMath(html));
        QVERIFY(render(html).contains(u"$\\frac{a$"_s));
        QTRY_VERIFY(MathRenderer::instance()->drawn(MathRenderer::keyOf(u"\\frac{a"_s, false)).has_value());
        QVERIFY2(render(html).contains(u"$\\frac{a$"_s), qPrintable(render(html)));
    }

    void tallBracesHaveAMiddle()
    {
        const auto drawn = [](const QString &tex) {
            [&]() {
                QTRY_VERIFY(MathRenderer::instance()->formula(tex, true).has_value());
            }();
            return MathRenderer::instance()->formula(tex, true)->svg;
        };
        const QByteArray svg = drawn(u"\\begin{cases}1\\\\2\\\\3\\\\4\\\\5\\end{cases}"_s);
        QVERIFY(!svg.isEmpty());
        QCOMPARE(svg.count("<svg"), 1); // Qt draws none inside another
        QVERIFY(svg.count("<path") >= 10); // the numbers, and the parts of the brace
    }
};

QTEST_MAIN(MathTest)
#include "mathtest.moc"
