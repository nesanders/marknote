// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../todomodel.h"

#include <QAbstractItemModelTester>
#include <QFileInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QtTest/QtTest>

#include <memory>

using namespace Qt::StringLiterals;

/// The rows of a to-do block: a change of one item is a change of one row, and
/// only the rows near what is seen are made (docs/todo.md).
class TodoModelTest : public QObject
{
    Q_OBJECT

    static QString block(int items)
    {
        QString md = u"<!-- marknote-todo -->"_s;
        for (int i = 0; i < items; ++i) {
            md += u"\n- [ ] Item %1"_s.arg(i);
        }
        return md;
    }

    static QStringList texts(const TodoItems *items)
    {
        QStringList out;
        for (int i = 0; i < items->rowCount(); ++i) {
            out << items->index(i).data(TodoItems::Text).toString();
        }
        return out;
    }

    /// What the views were told of the open items.
    struct Told {
        explicit Told(const TodoItems *items)
            : inserted(items, &QAbstractItemModel::rowsInserted)
            , removed(items, &QAbstractItemModel::rowsRemoved)
            , moved(items, &QAbstractItemModel::rowsMoved)
            , changed(items, &QAbstractItemModel::dataChanged)
            , reset(items, &QAbstractItemModel::modelReset)
        {
        }
        /// {inserted, removed, moved} rows, {resets}
        QList<int> rows() const
        {
            const auto count = [](const QSignalSpy &spy) {
                int n = 0;
                for (const auto &args : spy) {
                    n += args.at(2).toInt() - args.at(1).toInt() + 1;
                }
                return n;
            };
            return {count(inserted), count(removed), count(moved), int(reset.size())};
        }
        /// The rows whose text (not only their line) is another.
        QList<int> texts() const
        {
            QList<int> rows;
            for (const auto &args : changed) {
                if (args.at(2).value<QList<int>>().contains(TodoItems::Text)) {
                    rows << args.at(0).toModelIndex().row();
                }
            }
            return rows;
        }
        QSignalSpy inserted, removed, moved, changed, reset;
    };

    static int line(const TodoModel &todo, int row)
    {
        return todo.open()->index(row).data(TodoItems::Line).toInt();
    }

private Q_SLOTS:
    void oneChangeIsOneRow()
    {
        const TodoHelper helper;
        TodoModel todo;
        QAbstractItemModelTester tester(todo.open(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        QAbstractItemModelTester testerDone(todo.done(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        todo.setMarkdown(block(150));
        QCOMPARE(todo.open()->count(), 150);
        const QPersistentModelIndex last = todo.open()->index(149);

        // Typed.
        {
            const Told told(todo.open());
            todo.setMarkdown(helper.setText(todo.markdown(), line(todo, 3), u"Item 3 and more"_s));
            QCOMPARE(told.rows(), (QList<int>{0, 0, 0, 0}));
            QCOMPARE(told.texts(), QList<int>{3});
            QCOMPARE(todo.open()->index(3).data(TodoItems::Text).toString(), u"Item 3 and more"_s);
        }
        // Enter at the end, and in the middle: the first half stays in its row.
        {
            const Told told(todo.open());
            todo.setMarkdown(helper.splitItem(todo.markdown(), line(todo, 3), 15)[u"markdown"_s].toString());
            QCOMPARE(told.rows(), (QList<int>{1, 0, 0, 0}));
            QCOMPARE(told.inserted.first().at(1).toInt(), 4);
            QCOMPARE(told.texts(), QList<int>());
        }
        {
            const Told told(todo.open());
            todo.setMarkdown(helper.splitItem(todo.markdown(), line(todo, 3), 6)[u"markdown"_s].toString());
            QCOMPARE(texts(todo.open()).mid(3, 3), (QStringList{u"Item 3"_s, u"and more"_s, QString()}));
            QCOMPARE(told.rows(), (QList<int>{1, 0, 0, 0}));
            QCOMPARE(told.inserted.first().at(1).toInt(), 4);
            QCOMPARE(told.texts(), QList<int>{3});
        }
        // Backspace at the start joins it to the one above again, which keeps its row.
        {
            const Told told(todo.open());
            todo.setMarkdown(helper.mergeItem(todo.markdown(), line(todo, 4))[u"markdown"_s].toString());
            QCOMPARE(told.rows(), (QList<int>{0, 1, 0, 0}));
            QCOMPARE(told.removed.first().at(1).toInt(), 4);
            QCOMPARE(told.texts(), QList<int>{3});
        }
        // Ticked: the row goes, one comes in Done. Unticked: the other way round.
        {
            const Told told(todo.open());
            const Told done(todo.done());
            todo.setMarkdown(helper.toggle(todo.markdown(), line(todo, 10)));
            QCOMPARE(told.rows(), (QList<int>{0, 1, 0, 0}));
            QCOMPARE(told.removed.first().at(1).toInt(), 10);
            QCOMPARE(told.texts(), QList<int>());
            QCOMPARE(done.rows(), (QList<int>{1, 0, 0, 0}));
            todo.setMarkdown(helper.toggle(todo.markdown(), todo.done()->index(0).data(TodoItems::Line).toInt()));
            QCOMPARE(told.rows(), (QList<int>{1, 1, 0, 0}));
            QCOMPARE(done.rows(), (QList<int>{1, 1, 0, 0}));
        }
        // Ticked while text typed in another item is not saved yet: both at once, and no row shows another item.
        for (const int typedIn : {5, 40}) {
            const Told told(todo.open());
            const QString typed = helper.setText(todo.markdown(), line(todo, typedIn), u"typed in %1"_s.arg(typedIn));
            todo.setMarkdown(helper.toggle(typed, line(todo, 20)));
            QCOMPARE(told.rows(), (QList<int>{0, 1, 0, 0}));
            QCOMPARE(told.removed.first().at(1).toInt(), 20);
            QCOMPARE(told.texts(), QList<int>{typedIn > 20 ? typedIn - 1 : typedIn});
        }
        // Dragged down and up.
        {
            const Told told(todo.open());
            todo.setMarkdown(helper.moveItem(todo.markdown(), line(todo, 2), 9));
            todo.setMarkdown(helper.moveItem(todo.markdown(), line(todo, 30), 1));
            QCOMPARE(told.rows(), (QList<int>{0, 0, 2, 0}));
            QCOMPARE(told.texts(), QList<int>());
        }
        QCOMPARE(last.data(TodoItems::Text).toString(), u"Item 149"_s);
        QCOMPARE(last.row(), todo.open()->count() - 2); // (the one that was unticked came after it)

        // Sorted by date.
        QSignalSpy sorted(&todo, &TodoModel::sortChanged);
        todo.setMarkdown(helper.setSort(helper.setDue(todo.markdown(), line(todo, 50), u"2026-12-24"_s), u"due"_s));
        QCOMPARE(sorted.size(), 1);
        QCOMPARE(todo.sort(), u"due"_s);
        QCOMPARE(todo.open()->index(0).data(TodoItems::Due).toString(), u"2026-12-24"_s);
        // Not a to-do block any more.
        todo.setMarkdown(u"text"_s);
        QCOMPARE(todo.open()->count(), 0);
        QCOMPARE(todo.done()->count(), 0);
    }

    /// Any number of edits in any order: the rows are the items of the markdown.
    void rowsFollowAnyEdits()
    {
        QRandomGenerator random(20261222);
        const TodoHelper helper;
        TodoModel todo;
        QAbstractItemModelTester tester(todo.open(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        QAbstractItemModelTester testerDone(todo.done(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        QString md = block(6);
        for (int step = 0; step < 1500; ++step) {
            const int open = todo.open()->count();
            const int done = todo.done()->count();
            const auto anyLine = [&]() {
                return open > 0 ? line(todo, random.bounded(open)) : -1;
            };
            switch (random.bounded(9)) {
            case 0:
                md = helper.addItem(md, u"x%1"_s.arg(random.bounded(4))); // (many of the same name)
                break;
            case 1:
                md = helper.toggle(md, anyLine());
                break;
            case 2:
                md = done > 0 ? helper.toggle(md, todo.done()->index(random.bounded(done)).data(TodoItems::Line).toInt()) : md;
                break;
            case 3:
                md = helper.removeItem(md, anyLine());
                break;
            case 4:
                md = open > 0 ? helper.moveItem(md, anyLine(), random.bounded(open)) : md;
                break;
            case 5:
                md = helper.splitItem(md, anyLine(), random.bounded(4))[u"markdown"_s].toString();
                break;
            case 6:
                md = helper.mergeItem(md, anyLine())[u"markdown"_s].toString();
                break;
            case 7:
                md = helper.setDue(helper.setText(md, anyLine(), u"y%1"_s.arg(random.bounded(4))), anyLine(), u"2026-12-1%1"_s.arg(random.bounded(5)));
                break;
            case 8:
                md = helper.setSort(md, random.bounded(4) ? u"manual"_s : u"due"_s);
                break;
            }
            if (random.bounded(3) == 0) {
                continue; // several edits at once (an undo of many, a sync)
            }
            todo.setMarkdown(md);
            const QVariantMap parsed = helper.parse(md);
            for (const auto &[items, key] : {std::pair{todo.open(), u"open"_s}, std::pair{todo.done(), u"done"_s}}) {
                const QVariantList wanted = parsed[key].toList();
                QCOMPARE(items->count(), wanted.size());
                for (int i = 0; i < wanted.size(); ++i) {
                    const QVariantMap item = wanted.at(i).toMap();
                    const QModelIndex row = items->index(i);
                    QCOMPARE(row.data(TodoItems::Line), item[u"line"_s]);
                    QCOMPARE(row.data(TodoItems::Text), item[u"text"_s]);
                    QCOMPARE(row.data(TodoItems::Due), item[u"due"_s]);
                    QCOMPARE(row.data(TodoItems::Done), item[u"done"_s]);
                    QCOMPARE(row.data(TodoItems::Notes), item[u"notes"_s]);
                }
            }
        }
    }

    /// Of a long list only what is near the seen part is made, however long it is.
    void onlyRowsNearAreMade_data()
    {
        QTest::addColumn<int>("items");
        QTest::newRow("150") << 150;
        QTest::newRow("600") << 600;
    }
    void onlyRowsNearAreMade()
    {
        QFETCH(const int, items);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            Flickable {
                id: note
                property int made: 0
                property int gone: 0
                property alias list: rows
                property alias repeater: repeater
                width: 400
                height: 480
                contentHeight: rows.y + rows.height
                NearbyRows {
                    id: rows
                    y: 100
                    width: 400
                    view: note
                    rows: repeater
                    plainHeight: 24
                    Repeater {
                        id: repeater
                        model: 0
                        delegate: NearbyRow {
                            list: rows
                            content: Item {
                                implicitHeight: 24
                                Component.onCompleted: ++note.made
                                Component.onDestruction: ++note.gone
                            }
                        }
                    }
                }
            }
        )",
                          // (Beside the two components, which it finds by that.)
                          QUrl::fromLocalFile(QFileInfo(QFINDTESTDATA("../qml/components/NearbyRows.qml")).absolutePath() + u"/Test.qml"_s));
        QQuickWindow window;
        window.resize(400, 480);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        engine.setIncubationController(window.incubationController());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *note = qobject_cast<QQuickItem *>(object.get());
        note->setParentItem(window.contentItem());
        auto *repeater = note->property("repeater").value<QObject *>();
        auto *list = note->property("list").value<QQuickItem *>();
        const auto made = [note]() {
            return note->property("made").toInt() - note->property("gone").toInt();
        };
        const auto row = [repeater](int index) {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(repeater, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, index));
            return item;
        };
        const auto isMade = [&row](int index) {
            return row(index)->property("item").value<QQuickItem *>() != nullptr;
        };

        // At once: what is seen (20 rows fit). Then, bit by bit, a screen more.
        repeater->setProperty("model", items);
        QVERIFY(note->property("made").toInt() <= 45);
        QTRY_VERIFY(isMade(0) && isMade(15) && isMade(30));
        QCOMPARE(list->height(), items * 24.0); // all have their place
        QTest::qWait(50);
        QVERIFY(made() <= 65);
        QVERIFY(!isMade(items - 1));

        // Scrolled to the end: the rows there are there at once, those at the start go.
        note->setProperty("contentY", 100 + items * 24 - 480);
        QVERIFY(isMade(items - 1));
        QVERIFY(isMade(items - 15));
        QTRY_VERIFY(!isMade(0));
        QTRY_VERIFY(made() <= 65);

        // One that is held (it has the caret) stays, wherever the note is scrolled to.
        QVERIFY(row(items - 1)->setProperty("held", true));
        note->setProperty("contentY", 0);
        QVERIFY(isMade(0));
        QTRY_VERIFY(!isMade(items - 2));
        QVERIFY(isMade(items - 1));
    }
};

QTEST_MAIN(TodoModelTest)
#include "todomodeltest.moc"
