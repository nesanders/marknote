// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "linespacing.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QSignalSpy>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>

using namespace Qt::StringLiterals;

/// The lines of a text field, as high as those of the same text shown.
class LineSpacingTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A long text is laid out once for it, not once for each of its lines.
    void aLongTextAtOnce()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { text: 'one line of it\\n'.repeat(3000) }", QUrl());
        QScopedPointer<QObject> edit(component.create());
        QVERIFY2(edit, qPrintable(component.errorString()));
        auto *holder = edit->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(holder);
        const QTextDocument &document = *holder->textDocument();
        QSignalSpy changes(&document, &QTextDocument::contentsChanged);
        LineSpacing spacing;
        spacing.setPercent(150);
        spacing.setTextDocument(holder);
        QCOMPARE(changes.size(), 1);
        QCOMPARE(document.lastBlock().blockFormat().lineHeight(), 150.0);
        QCOMPARE(document.begin().blockFormat().lineHeight(), 150.0);
    }

    void sameAsShown()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        const QByteArray text = "one two three four five six seven eight nine ten eleven twelve";
        component.setData("import QtQuick\n"
                          "Item {\n"
                          "    property alias shown: shown\n"
                          "    property alias field: field\n"
                          "    TextEdit { id: shown; width: 200; textFormat: Text.RichText; wrapMode: Text.Wrap; text: '<p style=\"line-height:125%;\">"
                              + text
                              + "</p>' }\n"
                                "    TextEdit { id: field; width: 200; wrapMode: Text.Wrap; text: '"
                              + text + "' }\n}\n",
                          QUrl(u"qrc:/test.qml"_s));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto shown = root->property("shown").value<QQuickItem *>();
        auto field = root->property("field").value<QQuickItem *>();
        LineSpacing spacing;
        spacing.setPercent(125);
        spacing.setTextDocument(field->property("textDocument").value<QQuickTextDocument *>());
        const qreal height = field->implicitHeight();
        QCOMPARE(height, shown->implicitHeight());
        spacing.setPercent(100);
        QVERIFY(field->implicitHeight() < height);
        spacing.setPercent(125);
        QCOMPARE(field->implicitHeight(), height);

        // Text set anew, and lines put into it, have it too; the text itself stays.
        field->setProperty("text", u"one\ntwo\nthree"_s);
        const qreal three = field->implicitHeight();
        QMetaObject::invokeMethod(field, "insert", Q_ARG(int, 3), Q_ARG(QString, u"\nmore"_s));
        QCOMPARE(field->property("text").toString(), u"one\nmore\ntwo\nthree"_s);
        QCOMPARE(field->implicitHeight(), three / 3 * 4);
        field->setProperty("text", u"one"_s);
        QCOMPARE(field->implicitHeight(), three / 3);

        // The start of the first line hangs left of the lines under it.
        const auto x = [field](int position) {
            QRectF at;
            QMetaObject::invokeMethod(field, "positionToRectangle", Q_RETURN_ARG(QRectF, at), Q_ARG(int, position));
            return at.x();
        };
        field->setProperty("text", u"## one two three four five six seven eight"_s);
        spacing.setHang(30);
        QCOMPARE(x(0), 0);
        QCOMPARE(x(field->property("text").toString().size() - 20) >= 30, true);
        spacing.setHang(0);
        field->setProperty("text", u"one"_s);
        QCOMPARE(x(0), 0);
    }
};

QTEST_MAIN(LineSpacingTest)
#include "linespacingtest.moc"
