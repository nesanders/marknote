// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../navigationcontroller.h"
#include "../notemetadata/notemetadata.h"
#include "../notesmodel.h"

#include <QAbstractItemModelTester>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

/// Sub-pages in the note tree (docs/pages.md).
class SubPagesTest : public QObject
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

    /// Names of the rows under @p parent, sorted.
    static QStringList names(const NotesModel &model, const QModelIndex &parent = {})
    {
        QStringList out;
        for (int i = 0; i < model.rowCount(parent); ++i) {
            out << model.data(model.index(i, 0, parent), NotesModel::Name).toString();
        }
        out.sort();
        return out;
    }

    static QModelIndex find(const NotesModel &model, const QString &path)
    {
        return model.indexForPath(path);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_tmp.isValid());
    }

    void testTree()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);

        // The sub-pages folder is not a row; its contents are the note's children.
        QCOMPARE(names(model), (QStringList{u"Empty parent"_s, u"Folder"_s, u"Launch plan"_s, u"Scratch"_s}));
        const QModelIndex plan = find(model, nb + u"/Launch plan.md"_s);
        QVERIFY(plan.isValid());
        QVERIFY(model.hasChildren(plan));
        QVERIFY(model.data(plan, NotesModel::HasSubPages).toBool());
        QVERIFY(!model.data(plan, NotesModel::IsFolder).toBool());
        QCOMPARE(names(model, plan), (QStringList{u"Budget"_s, u"Venues"_s}));
        const QModelIndex venues = find(model, nb + u"/Launch plan/Venues.md"_s);
        QCOMPARE(venues.parent(), plan);
        QCOMPARE(names(model, venues), QStringList{u"Lisbon"_s});
        QCOMPARE(model.data(venues, NotesModel::SubPagesPath).toString(), nb + u"/Launch plan/Venues"_s);

        // An empty sub-pages folder: no expander.
        const QModelIndex empty = find(model, nb + u"/Empty parent.md"_s);
        QVERIFY(!model.hasChildren(empty));
        QVERIFY(!model.data(empty, NotesModel::HasSubPages).toBool());

        // Folders as before.
        const QModelIndex folder = find(model, nb + u"/Folder"_s);
        QVERIFY(model.data(folder, NotesModel::IsFolder).toBool());
        QCOMPARE(names(model, folder), QStringList{u"Note"_s});

        // Counts: the sub-pages folders are not folders.
        QCOMPARE(model.totalNotesCount(), 7);
        QCOMPARE(model.totalFoldersCount(), 1);
    }


    void testChangesOnDiskShowUp()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);

        // A sub-pages folder made by another program (or a sync).
        write(nb + u"/Folder/Note/Child.md"_s);
        QTRY_VERIFY(model.hasChildren(find(model, nb + u"/Folder/Note.md"_s)));
        QCOMPARE(names(model, find(model, nb + u"/Folder"_s)), QStringList{u"Note"_s});

        // A note appears next to an existing folder: they pair up.
        QDir().mkpath(nb + u"/Ideas/Deep"_s);
        write(nb + u"/Ideas/Deep/One.md"_s);
        QTRY_VERIFY(find(model, nb + u"/Ideas"_s).isValid());
        write(nb + u"/Ideas.md"_s);
        QTRY_VERIFY(find(model, nb + u"/Ideas.md"_s).isValid());
        QTRY_VERIFY(!find(model, nb + u"/Ideas"_s).isValid());
        QCOMPARE(names(model, find(model, nb + u"/Ideas.md"_s)), QStringList{u"Deep"_s});
        QVERIFY(find(model, nb + u"/Ideas/Deep/One.md"_s).isValid());

        // The note goes: the folder is a folder again.
        QVERIFY(QFile::remove(nb + u"/Ideas.md"_s));
        QTRY_VERIFY(find(model, nb + u"/Ideas"_s).isValid());
        QVERIFY(find(model, nb + u"/Ideas/Deep/One.md"_s).isValid());

        // The last sub-page deleted: the empty folder stays, the note has no expander.
        QVERIFY(QFile::remove(nb + u"/Folder/Note/Child.md"_s));
        QTRY_VERIFY(!model.hasChildren(find(model, nb + u"/Folder/Note.md"_s)));
        QVERIFY(QFileInfo(nb + u"/Folder/Note"_s).isDir());
    }


    void testNewSubPage()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        model.setPath(nb);
        const QString created = model.addSubPage(QUrl::fromLocalFile(nb + u"/Scratch.md"_s), u"Child"_s);
        QCOMPARE(created, nb + u"/Scratch/Child.md"_s);
        QVERIFY(QFile::exists(created));
        QCOMPARE(names(model, find(model, nb + u"/Scratch.md"_s)), QStringList{u"Child"_s});
        // The dialog's way: a note in the (not yet existing) folder.
        const QString other = model.addNoteIn(QUrl::fromLocalFile(nb + u"/Folder/Note"_s), u"Two"_s);
        QCOMPARE(other, nb + u"/Folder/Note/Two.md"_s);
        QVERIFY(model.hasChildren(find(model, nb + u"/Folder/Note.md"_s)));
        QCOMPARE(model.freeNoteName(nb, u"Scratch"_s), u"Scratch 2"_s);
        QCOMPARE(model.freeNoteName(nb, u"Folder"_s), u"Folder 2"_s);
        QCOMPARE(model.freeNoteName(nb, u""_s), u"Untitled"_s);
    }


    void testDatedNote()
    {
        // The folder row's New Note button: named by today's date, a second one that day numbered.
        const QString nb = freshNotebook();
        NotesModel model;
        model.setPath(nb);
        const QString today = QDate::currentDate().toString(Qt::ISODate);
        const QString first = model.addDatedNoteIn(QUrl::fromLocalFile(nb + u"/Folder"_s));
        QCOMPARE(first, nb + u"/Folder/"_s + today + u".md"_s);
        QVERIFY(QFile::exists(first));
        const QString second = model.addDatedNoteIn(QUrl::fromLocalFile(nb + u"/Folder"_s));
        QCOMPARE(second, nb + u"/Folder/"_s + today + u" 2.md"_s);
        QCOMPARE(model.addDatedNoteIn(QUrl::fromLocalFile(nb + u"/Folder"_s)), nb + u"/Folder/"_s + today + u" 3.md"_s);
        // In another folder it starts again.
        QCOMPARE(model.addDatedNoteIn(QUrl()), nb + u"/"_s + today + u".md"_s);
    }

    void testRenameTakesTheFolder()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);
        QSignalSpy errors(&model, &NotesModel::errorOccurred);

        const QUrl renamed = model.renameNote(QUrl::fromLocalFile(nb + u"/Launch plan.md"_s), u"Kickoff"_s);
        QCOMPARE(renamed, QUrl::fromLocalFile(nb + u"/Kickoff.md"_s));
        QVERIFY(!QFileInfo::exists(nb + u"/Launch plan"_s));
        QVERIFY(QFile::exists(nb + u"/Kickoff/Venues/Lisbon.md"_s));
        QCOMPARE(names(model, find(model, nb + u"/Kickoff.md"_s)), (QStringList{u"Budget"_s, u"Venues"_s}));

        // Refused when a note or a folder has the name.
        QVERIFY(model.renameNote(QUrl::fromLocalFile(nb + u"/Kickoff.md"_s), u"Folder"_s).isEmpty());
        QVERIFY(model.renameNote(QUrl::fromLocalFile(nb + u"/Kickoff.md"_s), u"Scratch"_s).isEmpty());
        QCOMPARE(errors.size(), 2);
        QVERIFY(QFile::exists(nb + u"/Kickoff.md"_s));
        QVERIFY(QFile::exists(nb + u"/Kickoff/Budget.md"_s));

        // A note without sub-pages, as before.
        QVERIFY(!model.renameNote(QUrl::fromLocalFile(nb + u"/Scratch.md"_s), u"Scratch pad"_s).isEmpty());
        QVERIFY(QFile::exists(nb + u"/Scratch pad.md"_s));
        QVERIFY(!QFileInfo::exists(nb + u"/Scratch pad"_s));
    }


    void testMoveTakesTheFolder()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);

        QVERIFY(model.moveEntry(QUrl::fromLocalFile(nb + u"/Launch plan.md"_s), QUrl::fromLocalFile(nb + u"/Folder"_s)));
        QVERIFY(QFile::exists(nb + u"/Folder/Launch plan.md"_s));
        QVERIFY(QFile::exists(nb + u"/Folder/Launch plan/Venues/Lisbon.md"_s));
        QVERIFY(!QFileInfo::exists(nb + u"/Launch plan"_s));
        QCOMPARE(names(model, find(model, nb + u"/Folder"_s)), (QStringList{u"Launch plan"_s, u"Note"_s}));

        // Not into its own sub-pages.
        QVERIFY(!model.moveEntry(QUrl::fromLocalFile(nb + u"/Folder/Launch plan.md"_s), QUrl::fromLocalFile(nb + u"/Folder/Launch plan/Venues"_s)));
        QVERIFY(!model.moveIntoNote(QUrl::fromLocalFile(nb + u"/Folder/Launch plan.md"_s), QUrl::fromLocalFile(nb + u"/Folder/Launch plan/Venues.md"_s)));
        QVERIFY(!QFileInfo::exists(nb + u"/Folder/Launch plan/Venues/Launch plan.md"_s));

        // Dropped on a note: under it, its folder made.
        QVERIFY(model.moveIntoNote(QUrl::fromLocalFile(nb + u"/Scratch.md"_s), QUrl::fromLocalFile(nb + u"/Folder/Note.md"_s)));
        QVERIFY(QFile::exists(nb + u"/Folder/Note/Scratch.md"_s));
        QCOMPARE(names(model, find(model, nb + u"/Folder/Note.md"_s)), QStringList{u"Scratch"_s});

        // A note with sub-pages, under another note.
        QVERIFY(model.moveIntoNote(QUrl::fromLocalFile(nb + u"/Folder/Launch plan.md"_s), QUrl::fromLocalFile(nb + u"/Empty parent.md"_s)));
        QVERIFY(QFile::exists(nb + u"/Empty parent/Launch plan/Budget.md"_s));
        QCOMPARE(names(model, find(model, nb + u"/Empty parent/Launch plan.md"_s)), (QStringList{u"Budget"_s, u"Venues"_s}));

        // A name already taken at the destination: refused, nothing moved.
        write(nb + u"/Other/Budget.md"_s);
        QVERIFY(!model.moveEntry(QUrl::fromLocalFile(nb + u"/Other/Budget.md"_s), QUrl::fromLocalFile(nb + u"/Empty parent/Launch plan"_s)));
        QVERIFY(QFile::exists(nb + u"/Other/Budget.md"_s));
    }


    void testDeleteTakesTheFolder()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);
        QCOMPARE(model.subPageCount(QUrl::fromLocalFile(nb + u"/Launch plan.md"_s)), 3);
        QCOMPARE(model.subPageCount(QUrl::fromLocalFile(nb + u"/Empty parent.md"_s)), 0);
        QCOMPARE(model.subPageCount(QUrl::fromLocalFile(nb + u"/Scratch.md"_s)), 0);
        model.deleteNote(QUrl::fromLocalFile(nb + u"/Launch plan.md"_s));
        QVERIFY(!QFileInfo::exists(nb + u"/Launch plan.md"_s));
        QVERIFY(!QFileInfo::exists(nb + u"/Launch plan"_s));
        QCOMPARE(names(model), (QStringList{u"Empty parent"_s, u"Folder"_s, u"Scratch"_s}));
    }


    void testManualOrderInsideSubPages()
    {
        const QString nb = freshNotebook();
        NotesModel model;
        model.setPath(nb);
        const QString folder = nb + u"/Launch plan"_s;
        QVERIFY(NoteMetadata::instance()->placeInOrder(folder, u"Venues.md"_s, u"Budget.md"_s, false));
        const QString venues = model.data(find(model, folder + u"/Venues.md"_s), NotesModel::ManualOrder).toString();
        const QString budget = model.data(find(model, folder + u"/Budget.md"_s), NotesModel::ManualOrder).toString();
        QVERIFY2(venues < budget, qPrintable(venues + u" / "_s + budget));
        // A rename keeps the note's place, and its folder's.
        QVERIFY(!model.renameNote(QUrl::fromLocalFile(folder + u"/Venues.md"_s), u"Places"_s).isEmpty());
        QCOMPARE(NoteMetadata::instance()->folderOrder(folder).mid(0, 2), (QStringList{u"Places.md"_s, u"Budget.md"_s}));
    }


    void testOpenNoteFollowsItsParent()
    {
        const QString nb = freshNotebook();
        NavigationController nav;
        nav.setNotebookPath(nb);
        nav.setNotePath(u"Launch plan/Venues/Lisbon.md"_s);
        QCOMPARE(nav.notePath(), u"Launch plan/Venues/Lisbon.md"_s);
        NotesModel model;
        model.setPath(nb);
        const QUrl old = QUrl::fromLocalFile(nb + u"/Launch plan.md"_s);
        const QUrl renamed = model.renameNote(old, u"Kickoff"_s);
        nav.noteRenamed(old, renamed);
        QCOMPARE(nav.notePath(), u"Kickoff/Venues/Lisbon.md"_s);
    }
};

QTEST_MAIN(SubPagesTest)
#include "subpagestest.moc"
