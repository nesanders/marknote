// SPDX-FileCopyrightText: 2024 Carl Schwan <carl@carlschwan.eu>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../notebooksmodel.h"
#include <QAbstractItemModelTester>
#include <QObject>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

class NotebooksModelTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + u"/.qttest/Notes";
        QDir(dir).removeRecursively();
    }

    void testNoteBookPath()
    {
        NoteBooksModel model;
        model.setStoragePath(dir);

        auto tester = new QAbstractItemModelTester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        tester->setUseFetchMore(false);

        QCOMPARE(model.rowCount({}), 0);

        // Add
        model.addNoteBook(u"Test"_s, u"none"_s, u"#3f3f3f"_s);
        QCOMPARE(model.rowCount({}), 1);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Name).toString(), u"Test"_s);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Color).toString(), u"#3f3f3f"_s);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Icon).toString(), u"none"_s);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Path).toString(), dir + u"/Test"_s);

        // Edit
        QSignalSpy spy(&model, &NoteBooksModel::noteBookRenamed);

        model.editNoteBook(dir + u"/Test"_s, u"NewTest"_s, u"none2"_s, u"#3f3f3a"_s);
        QCOMPARE(model.rowCount({}), 1);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Name).toString(), u"NewTest"_s);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Color).toString(), u"#3f3f3a"_s);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Icon).toString(), u"none2"_s);
        QCOMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::Path).toString(), dir + u"/NewTest"_s);

        QCOMPARE(spy.count(), 1);
        QList<QVariant> arguments = spy.takeFirst();
        QCOMPARE(arguments.at(0).toString(), u"Test"_s);
        QCOMPARE(arguments.at(1).toString(), u"NewTest"_s);
        QCOMPARE(arguments.at(2).toString(), dir + u"/NewTest"_s);

        // Delete
        model.deleteNoteBook(dir + u"/NewTest"_s);
        QCOMPARE(model.rowCount({}), 0);
    }

    // Notebooks made and removed by something else (a sync, a file manager).
    void testChangesFromOutside()
    {
        NoteBooksModel model;
        model.setStoragePath(dir);
        auto tester = new QAbstractItemModelTester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        tester->setUseFetchMore(false);
        model.addNoteBook(u"B"_s, u"none"_s, u"#3f3f3f"_s);
        const auto names = [&model]() {
            QStringList out;
            for (int i = 0; i < model.rowCount({}); ++i) {
                out << model.data(model.index(i, 0), NoteBooksModel::Role::Name).toString();
            }
            return out;
        };
        QCOMPARE(names(), QStringList{u"B"_s});
        QVERIFY(QDir(dir).mkdir(u"A"_s) && QDir(dir).mkdir(u"C"_s));
        QCOMPARE(names(), QStringList{u"B"_s}); // no row without a signal
        QTRY_COMPARE(names(), (QStringList{u"A"_s, u"B"_s, u"C"_s}));
        // One added here right after another one outside.
        QVERIFY(QDir(dir).mkdir(u"D"_s));
        model.addNoteBook(u"E"_s, u"none"_s, u"#3f3f3f"_s);
        QCOMPARE(names(), (QStringList{u"A"_s, u"B"_s, u"C"_s, u"D"_s, u"E"_s}));
        QVERIFY(QDir(dir + u"/A"_s).removeRecursively());
        QVERIFY(!model.data(model.index(0, 0), NoteBooksModel::Role::Name).isNull());
        QTRY_COMPARE(names(), (QStringList{u"B"_s, u"C"_s, u"D"_s, u"E"_s}));
        // The number of notes, counted once for all that is written.
        QSignalSpy counted(&model, &QAbstractItemModel::dataChanged);
        for (int i = 0; i < 20; ++i) {
            QFile f(dir + u"/B/Note %1.md"_s.arg(i));
            QVERIFY(f.open(QFile::WriteOnly));
            QTest::qWait(5);
        }
        QTRY_COMPARE(model.data(model.index(0, 0), NoteBooksModel::Role::NoteCount).toInt(), 20);
        QTRY_VERIFY(!counted.isEmpty());
        QTest::qWait(1200);
        QVERIFY(counted.size() <= 2);
        QDir(dir).removeRecursively();
    }

private:
    QString dir;
};

QTEST_MAIN(NotebooksModelTest)
#include "notebooksmodeltest.moc"
