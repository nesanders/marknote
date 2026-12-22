// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../actionnotes.h"
#include "../notemetadata/notemetadata.h"
#include "../notesmodel.h"

#include <QAbstractItemModelTester>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

/// The note list against the disk: what other programs change shows up, and a
/// save costs a look at the folder it was in, not a walk through the notebook.
class NotesModelTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_tmp;

    /// Written like the app and most others do: a new file renamed over the old one.
    static void write(const QString &path, const QByteArray &content = "# x\n")
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        QVERIFY(f.open(QFile::WriteOnly));
        f.write(content);
        QVERIFY(f.commit());
    }

    static QByteArray note(const QByteArray &id, const QByteArray &tags, const QByteArray &body = "# x\n")
    {
        return "---\nid: " + id + "\ncreated: 2026-11-24T09:12:00\ntags: [" + tags + "]\n---\n\n" + body;
    }

    static QStringList names(const NotesModel &model, const QModelIndex &parent = {})
    {
        QStringList out;
        for (int i = 0; i < model.rowCount(parent); ++i) {
            out << model.data(model.index(i, 0, parent), NotesModel::Name).toString();
        }
        return out;
    }

    /// A notebook with @p folders folders of ten notes each, and one more, "Here", of ten.
    QString notebookOf(int folders)
    {
        static int n = 0;
        const QString nb = m_tmp.filePath(u"size%1"_s.arg(++n));
        for (int i = 0; i < folders * 10; ++i) {
            write(nb + u"/Folder %1/Note %2.md"_s.arg(i / 10).arg(i), note("ID" + QByteArray::number(i), "a"));
        }
        for (int i = 0; i < 10; ++i) {
            write(nb + u"/Here/Mine %1.md"_s.arg(i), note("HERE" + QByteArray::number(i), "a"));
        }
        return nb;
    }

    /// What @p path being saved makes the model look at.
    static int looksOfASave(NotesModel &model, const QString &path)
    {
        const QModelIndex before = model.indexForPath(path);
        const QDateTime modified = model.data(before, NotesModel::Date).toDateTime();
        QTest::qWait(150); // nothing left over from making it
        const int looks = model.looks();
        write(path, note("HERE3", "a", "# saved\n\nagain\n"));
        [&]() {
            QTRY_VERIFY(model.data(model.indexForPath(path), NotesModel::Date).toDateTime() != modified);
        }();
        QTest::qWait(150);
        return model.looks() - looks;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_tmp.isValid());
    }

    /// A name with a "#", "?" or "%" in it is a name like any other.
    void namesThatAreNoAddresses()
    {
        const QString nb = m_tmp.filePath(u"C# 100% ?"_s);
        write(nb + u"/Folder #1/In %23.md"_s);
        NotesModel model;
        model.setPath(nb);
        QVERIFY(model.existsIn(NotesModel::urlOf(nb), u"Folder #1"_s, true));
        QVERIFY(model.existsIn(NotesModel::urlOf(nb + u"/Folder #1"_s), u"In %23"_s, false));
        const QString dated = model.addDatedNoteIn(NotesModel::urlOf(nb + u"/Folder #1"_s));
        QCOMPARE(QFileInfo(dated).absolutePath(), nb + u"/Folder #1"_s);
        QVERIFY(QFile::exists(dated));
        QVERIFY(model.moveEntry(NotesModel::urlOf(nb + u"/Folder #1/In %23.md"_s), NotesModel::urlOf(nb)));
        QVERIFY(QFile::exists(nb + u"/In %23.md"_s));
        QVERIFY(NotesModel::urlOf({}).isEmpty());
    }

    void changesFromOutsideShow()
    {
        const QString nb = m_tmp.filePath(u"outside"_s);
        for (const auto &name : {u"B"_s, u"C"_s, u"D"_s, u"E"_s, u"F"_s}) {
            write(nb + u'/' + name + u".md"_s, note(name.toUtf8(), "old"));
        }
        write(nb + u"/Folder/In.md"_s);
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);
        QCOMPARE(names(model), (QStringList{u"Folder"_s, u"B"_s, u"C"_s, u"D"_s, u"E"_s, u"F"_s}));
        QCOMPARE(model.totalNotesCount(), 6);

        // Several gone and several new at once, not next to each other.
        const QPersistentModelIndex e = model.indexForPath(nb + u"/E.md"_s);
        QVERIFY(QFile::remove(nb + u"/B.md"_s));
        QVERIFY(QFile::remove(nb + u"/C.md"_s));
        QVERIFY(QFile::remove(nb + u"/F.md"_s));
        write(nb + u"/A.md"_s);
        write(nb + u"/G.md"_s);
        QTRY_COMPARE(names(model), (QStringList{u"Folder"_s, u"D"_s, u"E"_s, u"A"_s, u"G"_s}));
        QCOMPARE(e.row(), 2);
        QCOMPARE(model.indexForPath(nb + u"/E.md"_s), QModelIndex(e));
        QCOMPARE(model.indexForPath(nb + u"/G.md"_s).row(), 4);
        QVERIFY(!model.indexForPath(nb + u"/B.md"_s).isValid());
        QCOMPARE(model.totalNotesCount(), 5);

        // Renamed.
        QVERIFY(QFile::rename(nb + u"/D.md"_s, nb + u"/D2.md"_s));
        QTRY_VERIFY(model.indexForPath(nb + u"/D2.md"_s).isValid());
        QVERIFY(!model.indexForPath(nb + u"/D.md"_s).isValid());
        QCOMPARE(model.data(model.indexForPath(nb + u"/D2.md"_s), NotesModel::Name).toString(), u"D2"_s);

        // A folder renamed, and a note put in it under its new name.
        QVERIFY(QDir().rename(nb + u"/Folder"_s, nb + u"/Other"_s));
        QTRY_VERIFY(model.indexForPath(nb + u"/Other/In.md"_s).isValid());
        QVERIFY(!model.indexForPath(nb + u"/Folder"_s).isValid());
        write(nb + u"/Other/Second.md"_s);
        QTRY_VERIFY(model.indexForPath(nb + u"/Other/Second.md"_s).isValid());

        // A folder gone with all in it.
        QVERIFY(QDir(nb + u"/Other"_s).removeRecursively());
        QTRY_VERIFY(!model.indexForPath(nb + u"/Other"_s).isValid());
        QVERIFY(!model.indexForPath(nb + u"/Other/In.md"_s).isValid());
        QCOMPARE(model.totalNotesCount(), 4);
        QCOMPARE(model.totalFoldersCount(), 0);
    }

    void tagsAndIconChangedOutsideShow()
    {
        const QString nb = m_tmp.filePath(u"tags"_s);
        const QString path = nb + u"/Note.md"_s;
        write(path, note("A", "old"));
        NotesModel model;
        model.setPath(nb);
        const QPersistentModelIndex idx = model.indexForPath(path);
        QCOMPARE(model.data(idx, NotesModel::Tags).toStringList(), QStringList{u"old"_s});

        QTest::qWait(20); // (the file system's clock: another time for the next write)
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        const auto told = [&changed]() {
            return std::any_of(changed.cbegin(), changed.cend(), [](const QList<QVariant> &args) {
                return args.at(2).value<QList<int>>().contains(NotesModel::Tags);
            });
        };
        write(path, note("A", "new"));
        QTRY_VERIFY(told());
        QCOMPARE(model.data(idx, NotesModel::Tags).toStringList(), QStringList{u"new"_s});

        // After a sync: told first that the file is another one, then the folder's change is seen.
        changed.clear();
        write(path, note("A", "newer"));
        NoteMetadata::instance()->filesChanged({path});
        QCOMPARE(model.data(idx, NotesModel::Tags).toStringList(), QStringList{u"newer"_s});
        QTRY_VERIFY(told());

        // Only the text changed: the row's tags are left alone.
        changed.clear();
        write(path, note("A", "newer", "# another text\n"));
        QTRY_VERIFY(!changed.isEmpty());
        QVERIFY(!told());
    }

    void aSaveCostsTheSameInALargeNotebook()
    {
        const QString small = notebookOf(3);
        const QString large = notebookOf(12);
        NotesModel a;
        a.setPath(small);
        QCOMPARE(a.totalNotesCount(), 40);
        NotesModel b;
        b.setPath(large);
        QCOMPARE(b.totalNotesCount(), 130);

        const int forSmall = looksOfASave(a, small + u"/Here/Mine 3.md"_s);
        const int forLarge = looksOfASave(b, large + u"/Here/Mine 3.md"_s);
        QVERIFY(forSmall >= 10); // its folder was listed
        // (A save can come in as two changes of the folder.)
        QVERIFY2(forLarge <= 2 * 14, qPrintable(u"%1 looks, %2 in the small notebook"_s.arg(forLarge).arg(forSmall)));
    }

    void openingLooksAtEachFileOnce()
    {
        const QString nb = notebookOf(12);
        NotesModel model;
        model.setPath(nb);
        // 130 notes and 13 folders, each in one listing, and 14 listings.
        QCOMPARE(model.looks(), 130 + 13 + 14);
        const int opened = model.looks();
        for (int i = 0; i < model.rowCount(); ++i) {
            const QModelIndex folder = model.index(i, 0);
            for (int k = 0; k < model.rowCount(folder); ++k) {
                for (const int role : {NotesModel::Name, NotesModel::Date, NotesModel::Created, NotesModel::Tags, NotesModel::Icon}) {
                    QVERIFY(model.data(model.index(k, 0, folder), role).isValid());
                }
            }
        }
        QCOMPARE(model.looks(), opened);
    }

    void theIdMapOutlivesASave()
    {
        const QString nb = notebookOf(3);
        auto *notes = ActionNotes::instance();
        NotesModel model;
        model.setPath(nb);
        const QString path = nb + u"/Here/Mine 3.md"_s;
        QCOMPARE(notes->pathForId(nb, u"HERE3"_s), path);
        const int scans = notes->scanCount();
        const int generation = notes->generation();

        // Saved: the notebook's notes are not all listed again, but lists made from them are out of date.
        QVERIFY(looksOfASave(model, path) > 0);
        QCOMPARE(notes->pathForId(nb, u"HERE3"_s), path);
        QCOMPARE(notes->scanCount(), scans);
        QVERIFY(notes->generation() > generation);

        // Another id in the same file.
        write(path, note("NEWID", "a"));
        QTRY_COMPARE(notes->pathForId(nb, u"NEWID"_s), path);
        QVERIFY(notes->pathForId(nb, u"HERE3"_s).isEmpty());

        // Moved by another program.
        const QString moved = nb + u"/Folder 1/Mine 3.md"_s;
        QVERIFY(QFile::rename(path, moved));
        QTRY_COMPARE(notes->pathForId(nb, u"NEWID"_s), moved);

        // Renamed here.
        QVERIFY(!model.renameNote(QUrl::fromLocalFile(moved), u"Renamed"_s).isEmpty());
        QCOMPARE(notes->pathForId(nb, u"NEWID"_s), nb + u"/Folder 1/Renamed.md"_s);
    }

    void theInboxFollowsItsFile()
    {
        const QString nb = m_tmp.filePath(u"inbox"_s);
        const QString inbox = nb + u"/Inbox.md"_s;
        const QByteArray head = "---\nid: BOX\ninbox: true\n---\n\n# Inbox\n\n<!-- marknote-todo -->\n";
        write(nb + u"/Note.md"_s);
        write(inbox, head);
        NotesModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setPath(nb);
        QCOMPARE(names(model), QStringList{u"Note"_s});
        QCOMPARE(model.totalNotesCount(), 1);

        write(inbox, head + "- [ ] from another computer\n");
        QTRY_COMPARE(names(model), (QStringList{u"Note"_s, u"Inbox"_s}));
        QCOMPARE(model.totalNotesCount(), 2);

        write(inbox, head);
        QTRY_COMPARE(names(model), QStringList{u"Note"_s});
        QCOMPARE(model.totalNotesCount(), 1);
    }
};

QTEST_MAIN(NotesModelTest)
#include "notesmodeltest.moc"
