// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "mdtreemodel/treeitem.h"
#include "typeahead.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

// Keys typed after Enter, before the new block's editor has the focus.
class TypeAheadTest : public QObject
{
    Q_OBJECT

    static void type(QWindow *window, const QString &text)
    {
        for (const QChar c : text) {
            QTest::keyClick(window, c.toLatin1());
        }
    }

private Q_SLOTS:
    void keysWaitForTheEditor()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            Window {
                width: 200; height: 200; visible: true
                Item { objectName: "a"; property QtObject block; TextEdit { objectName: "old"; focus: true } }
                Item { objectName: "b"; property QtObject block; TextEdit { objectName: "new"; property bool returned: false; Keys.onReturnPressed: returned = true } }
                TextInput { objectName: "search" }
            })", QUrl());
        std::unique_ptr<QObject> root(component.create());
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY2(window, qPrintable(component.errorString()));
        const auto item = [&](const QString &name) {
            return window->findChild<QQuickItem *>(name);
        };
        auto doc = QSharedPointer<MD::Document>::create();
        std::unique_ptr<TreeItem> one(TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, doc));
        std::unique_ptr<TreeItem> two(TreeItem::createTreeItem(MDOptions::ElementType::Paragraph, doc));
        item(u"a"_s)->setProperty("block", QVariant::fromValue(one.get()));
        item(u"b"_s)->setProperty("block", QVariant::fromValue(two.get()));
        TypeAhead ahead;
        ahead.setWindow(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        item(u"old"_s)->forceActiveFocus();

        // The editor going away still has the focus: nothing reaches it, nothing is lost.
        ahead.hold(two.get());
        type(window, u"ab"_s);
        QTest::keyClick(window, Qt::Key_Backspace);
        type(window, u"cd"_s);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(item(u"old"_s)->property("text").toString(), QString());
        item(u"new"_s)->forceActiveFocus();
        QTRY_COMPARE(item(u"new"_s)->property("text").toString(), u"acd"_s);
        QVERIFY(item(u"new"_s)->property("returned").toBool());
        type(window, u"e"_s);
        QCOMPARE(item(u"new"_s)->property("text").toString(), u"acde"_s);

        // Already there: at once.
        ahead.hold(two.get());
        type(window, u"f"_s);
        QCOMPARE(item(u"new"_s)->property("text").toString(), u"acdef"_s);

        // A field outside the note took the focus: the keys are its own.
        item(u"search"_s)->forceActiveFocus();
        ahead.hold(one.get());
        type(window, u"s"_s);
        QCOMPARE(item(u"search"_s)->property("text").toString(), u"s"_s);
    }
};

QTEST_MAIN(TypeAheadTest)
#include "typeaheadtest.moc"
