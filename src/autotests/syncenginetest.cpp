// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../crypto/vaultcrypto.h"
#include "../notehistory.h"
#include "../notesmodel.h"
#include "../sync/localfolderbackend.h"
#include "../sync/syncengine.h"
#include "../sync/textmerge.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QObject>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
using namespace Sync;

/// A destination whose listing can lag behind, as Drive's sometimes does.
class LaggingBackend : public LocalFolderBackend
{
public:
    using LocalFolderBackend::LocalFolderBackend;
    std::optional<QHash<QString, RemoteFile>> frozen;
    bool listAll(QHash<QString, RemoteFile> *out, QString *error) override
    {
        if (frozen) {
            *out = *frozen;
            return true;
        }
        return LocalFolderBackend::listAll(out, error);
    }
    // Looking a file up directly is always current.
    bool stat(const QString &path, const QString &id, RemoteFile *out, bool *exists, QString *error) override
    {
        Q_UNUSED(id)
        QHash<QString, RemoteFile> all;
        if (!LocalFolderBackend::listAll(&all, error)) {
            return false;
        }
        *exists = all.contains(path);
        *out = all.value(path);
        return true;
    }
};

/// Two "devices" (notebook folders A and B) syncing through one destination.
class SyncEngineTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_tmp;
    QString a, b, remote;

    SyncResult syncDevice(const QString &device, const std::function<void(const QString &)> &afterDownload = {})
    {
        LocalFolderBackend backend(remote);
        SyncEngine engine(device, &backend, device + u"/.marknote/sync/test.json"_s);
        engine.afterDownloadForTesting = afterDownload;
        return engine.run();
    }

    SyncResult syncWith(const QString &device, RemoteBackend *backend, const SyncEngine::KeyProvider &keys = {})
    {
        SyncEngine engine(device, backend, device + u"/.marknote/sync/test.json"_s);
        if (keys) {
            engine.setKeyProvider(keys);
        }
        return engine.run();
    }

    static void write(const QString &path, const QByteArray &content)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QFile::WriteOnly | QFile::Truncate));
        f.write(content);
    }

    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QFile::ReadOnly) ? f.readAll() : QByteArray();
    }

    static QStringList files(const QString &root, const QString &nameFilter = u"*"_s)
    {
        QStringList out;
        QDirIterator it(root, {nameFilter}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString rel = QDir(root).relativeFilePath(it.next());
            if (!SyncEngine::isExcluded(rel)) {
                out << rel;
            }
        }
        out.sort();
        return out;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_tmp.isValid());
        NoteHistory::setStoreRoot(m_tmp.filePath(u"history"_s));
    }

    void init()
    {
        QVERIFY(m_tmp.isValid());
        static int n = 0;
        const QString base = m_tmp.filePath(QString::number(++n));
        a = base + u"/deviceA"_s;
        b = base + u"/deviceB"_s;
        remote = base + u"/remote"_s;
        QDir().mkpath(a);
        QDir().mkpath(b);
        QDir().mkpath(remote);
    }

    void testInitialSyncBothDirections()
    {
        write(a + u"/One.md"_s, "one");
        write(a + u"/Folder/Two.md"_s, "two");
        write(a + u"/.directory"_s, "[Desktop Entry]\nIcon=folder-blue\n");
        write(b + u"/Three.md"_s, "three");

        SyncResult r = syncDevice(a);
        QVERIFY2(r.ok(), qPrintable(r.errors.join(u"; "_s)));
        QCOMPARE(r.uploaded, 3);
        r = syncDevice(b);
        QVERIFY(r.ok());
        QCOMPARE(r.uploaded, 1);
        QCOMPARE(r.downloaded, 3);
        r = syncDevice(a);
        QCOMPARE(r.downloaded, 1);

        QCOMPARE(files(a), files(b));
        QCOMPARE(read(b + u"/Folder/Two.md"_s), QByteArray("two"));
        QCOMPARE(read(b + u"/.directory"_s), read(a + u"/.directory"_s));
    }

    void testSecondSyncIsANoOp()
    {
        write(a + u"/One.md"_s, "one");
        QVERIFY(syncDevice(a).ok());
        const SyncResult r = syncDevice(a);
        QVERIFY(r.ok());
        QCOMPARE(r.changes(), 0);
    }

    void testEditsPropagate()
    {
        write(a + u"/Note.md"_s, "v1");
        syncDevice(a);
        syncDevice(b);

        write(a + u"/Note.md"_s, "v2 from A");
        syncDevice(a);
        SyncResult r = syncDevice(b);
        QCOMPARE(r.downloaded, 1);
        QCOMPARE(r.changedLocalPaths, QStringList{u"Note.md"_s});
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("v2 from A"));

        write(b + u"/Note.md"_s, "v3 from B");
        syncDevice(b);
        r = syncDevice(a);
        QCOMPARE(r.downloaded, 1);
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("v3 from B"));
    }

    void testConflictKeepsBothVersions()
    {
        write(a + u"/Note.md"_s, "base");
        syncDevice(a);
        syncDevice(b);

        write(a + u"/Note.md"_s, "edited on A");
        write(b + u"/Note.md"_s, "edited on B");
        syncDevice(a);
        SyncResult r = syncDevice(b);
        QVERIFY(r.ok());
        QCOMPARE(r.conflicts, 1);
        QCOMPARE(r.conflictCopies.size(), 1);
        // B keeps its own edit in place and gets A's as a conflict copy…
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("edited on B"));
        QCOMPARE(read(b + u"/"_s + r.conflictCopies.first()), QByteArray("edited on A"));
        QVERIFY(r.conflictCopies.first().startsWith(u"Note (conflict "_s));
        // The change list names the note and its copy.
        QCOMPARE(r.log.first().kind, SyncChange::Conflict);
        QCOMPARE(r.log.first().path, u"Note.md"_s);
        QCOMPARE(r.log.first().copy, r.conflictCopies.first());

        // …and after another round both devices hold both versions.
        syncDevice(b);
        syncDevice(a);
        QCOMPARE(files(a), files(b));
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("edited on B"));
        QCOMPARE(syncDevice(a).changes(), 0);
        QCOMPARE(syncDevice(b).changes(), 0);
    }

    void testChangeList()
    {
        write(a + u"/One.md"_s, "1");
        write(a + u"/Two.md"_s, "2");
        SyncResult r = syncDevice(a);
        QCOMPARE(r.log.size(), 2);
        for (const SyncChange &c : r.log) {
            QCOMPARE(c.kind, SyncChange::Sent);
        }
        r = syncDevice(b);
        QCOMPARE(r.log.size(), 2);
        QCOMPARE(r.log.at(0).kind, SyncChange::Received);
        QCOMPARE(r.log.at(0).path, u"One.md"_s);

        QFile::remove(a + u"/Two.md"_s);
        r = syncDevice(a);
        QCOMPARE(r.log.size(), 1);
        QCOMPARE(r.log.first().kind, SyncChange::DeletedThere);
        r = syncDevice(b);
        QCOMPARE(r.log.size(), 1);
        QCOMPARE(r.log.first().kind, SyncChange::DeletedHere);
        QCOMPARE(r.log.first().path, u"Two.md"_s);
    }

    void testDeletionsAreRecoverable()
    {
        write(a + u"/Keep.md"_s, "keep");
        write(a + u"/Gone.md"_s, "gone");
        syncDevice(a);
        syncDevice(b);

        QVERIFY(QFile::remove(a + u"/Gone.md"_s));
        SyncResult r = syncDevice(a);
        QCOMPARE(r.deletedRemote, 1);
        QVERIFY(!QFile::exists(remote + u"/Gone.md"_s));
        QCOMPARE(files(remote + u"/.marknote/trash"_s, u"Gone.md"_s).size(), 1);

        r = syncDevice(b);
        QCOMPARE(r.deletedLocal, 1);
        QVERIFY(!QFile::exists(b + u"/Gone.md"_s));
        // Moved into the local trash, not destroyed.
        QDirIterator trash(b + u"/.marknote/trash"_s, {u"Gone.md"_s}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(trash.hasNext());
        QCOMPARE(read(trash.next()), QByteArray("gone"));
        QVERIFY(QFile::exists(b + u"/Keep.md"_s));
    }

    void testEditWinsOverDelete()
    {
        write(a + u"/Note.md"_s, "v1");
        syncDevice(a);
        syncDevice(b);

        QVERIFY(QFile::remove(a + u"/Note.md"_s));
        syncDevice(a); // deleted remotely
        write(b + u"/Note.md"_s, "v2 edited on B");
        SyncResult r = syncDevice(b);
        QCOMPARE(r.uploaded, 1);
        QCOMPARE(r.deletedLocal, 0);
        r = syncDevice(a);
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("v2 edited on B"));
    }

    void testEmptyFoldersAndFolderRemoval()
    {
        QDir().mkpath(a + u"/Empty/Nested"_s);
        syncDevice(a);
        QVERIFY(QFileInfo(remote + u"/Empty/Nested"_s).isDir());
        syncDevice(b);
        QVERIFY(QFileInfo(b + u"/Empty/Nested"_s).isDir());

        QVERIFY(QDir(a + u"/Empty"_s).removeRecursively());
        syncDevice(a);
        QVERIFY(!QFileInfo::exists(remote + u"/Empty"_s));
        syncDevice(b);
        QVERIFY(!QFileInfo::exists(b + u"/Empty"_s));
    }

    // docs/pages.md: renaming or moving a note with sub-pages renames its
    // folder too; the other device ends up with the same files, none left behind.
    void testNoteWithSubPagesRenamedAndMoved()
    {
        write(a + u"/Plan.md"_s, "plan");
        write(a + u"/Plan/Budget.md"_s, "budget");
        write(a + u"/Plan/Venues.md"_s, "venues");
        write(a + u"/Plan/Venues/Lisbon.md"_s, "lisbon");
        write(a + u"/Archive/Old.md"_s, "old");
        QVERIFY(syncDevice(a).ok());
        QVERIFY(syncDevice(b).ok());
        QCOMPARE(files(b), files(a));

        NotesModel model;
        model.setPath(a);
        QVERIFY(!model.renameNote(QUrl::fromLocalFile(a + u"/Plan.md"_s), u"Launch"_s).isEmpty());
        SyncResult r = syncDevice(a);
        QVERIFY2(r.ok(), qPrintable(r.errors.join(u"; "_s)));
        QCOMPARE(r.uploaded, 4);
        QCOMPARE(r.deletedRemote, 4);
        QVERIFY(!QFileInfo::exists(remote + u"/Plan"_s));
        QCOMPARE(read(remote + u"/Launch/Venues/Lisbon.md"_s), QByteArray("lisbon"));

        r = syncDevice(b);
        QVERIFY(r.ok());
        QCOMPARE(files(b), files(a));
        QVERIFY(!QFileInfo::exists(b + u"/Plan"_s));

        QVERIFY(model.moveEntry(QUrl::fromLocalFile(a + u"/Launch.md"_s), QUrl::fromLocalFile(a + u"/Archive"_s)));
        QVERIFY(syncDevice(a).ok());
        QVERIFY(syncDevice(b).ok());
        QCOMPARE(files(b), (QStringList{u"Archive/Launch.md"_s, u"Archive/Launch/Budget.md"_s, u"Archive/Launch/Venues.md"_s,
                                        u"Archive/Launch/Venues/Lisbon.md"_s, u"Archive/Old.md"_s}));
        QVERIFY(!QFileInfo::exists(b + u"/Launch"_s));
        QVERIFY(!QFileInfo::exists(remote + u"/Launch"_s));
    }

    void testSyncStateIsNotSynced()
    {
        write(a + u"/Note.md"_s, "x");
        syncDevice(a);
        QVERIFY(QFile::exists(a + u"/.marknote/sync/test.json"_s));
        QVERIFY(!QFileInfo::exists(remote + u"/.marknote/sync"_s));
    }

    void testLastOpenedNoteStaysOnTheDevice()
    {
        write(a + u"/.directory"_s, "[Desktop Entry]\nX-MarkNote-LastEntry=One.md\nIcon=folder-blue\n");
        syncDevice(a);
        QVERIFY(!read(remote + u"/.directory"_s).contains("LastEntry"));
        syncDevice(b);
        QCOMPARE(read(b + u"/.directory"_s), QByteArray("[Desktop Entry]\nIcon=folder-blue\n"));

        // Each device opens other notes: nothing to sync, no conflicts.
        write(b + u"/.directory"_s, "[Desktop Entry]\nIcon=folder-blue\nX-MarkNote-LastEntry=Two.md\n");
        write(a + u"/.directory"_s, "[Desktop Entry]\nX-MarkNote-LastEntry=Three.md\nIcon=folder-blue\n");
        QCOMPARE(syncDevice(b).changes(), 0);
        QCOMPARE(syncDevice(a).changes(), 0);

        // A real change (the icon) travels, and B keeps its own last note.
        write(a + u"/.directory"_s, "[Desktop Entry]\nX-MarkNote-LastEntry=Three.md\nIcon=folder-red\n");
        QCOMPARE(syncDevice(a).uploaded, 1);
        const SyncResult r = syncDevice(b);
        QCOMPARE(r.downloaded, 1);
        QCOMPARE(r.conflicts, 0);
        const QByteArray onB = read(b + u"/.directory"_s);
        QVERIFY(onB.contains("Icon=folder-red"));
        QVERIFY(onB.contains("X-MarkNote-LastEntry=Two.md"));
        QCOMPARE(syncDevice(b).changes(), 0);
    }

    void testListingFailureChangesNothing()
    {
        write(a + u"/Note.md"_s, "x");
        LocalFolderBackend broken(u"/proc/definitely/not/writable"_s);
        SyncEngine engine(a, &broken, a + u"/.marknote/sync/broken.json"_s);
        const SyncResult r = engine.run();
        QVERIFY(!r.ok());
        QCOMPARE(r.changes(), 0);
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("x"));
    }

    // ---- Merging instead of conflict copies ---------------------------------

    void testNonOverlappingEditsMerge()
    {
        write(a + u"/Note.md"_s, "# Plan\n\nIntro\n\nMiddle\n\nEnd\n");
        syncDevice(a);
        syncDevice(b);

        write(a + u"/Note.md"_s, "# Plan\n\nIntro edited on A\n\nMiddle\n\nEnd\n");
        write(b + u"/Note.md"_s, "# Plan\n\nIntro\n\nMiddle\n\nEnd edited on B\n");
        QVERIFY(syncDevice(a).ok());
        const SyncResult r = syncDevice(b);
        QVERIFY2(r.ok(), qPrintable(r.errors.join(u"; "_s)));
        QCOMPARE(r.conflicts, 0);
        QVERIFY(r.conflictCopies.isEmpty());
        const QByteArray merged = "# Plan\n\nIntro edited on A\n\nMiddle\n\nEnd edited on B\n";
        QCOMPARE(read(b + u"/Note.md"_s), merged);
        QCOMPARE(read(remote + u"/Note.md"_s), merged);
        QCOMPARE(r.changedLocalPaths, QStringList{u"Note.md"_s});
        // B's own text before the merge is in its history.
        const auto versions = NoteHistory::list(b + u"/Note.md"_s, std::nullopt, b);
        QVERIFY(!versions.isEmpty());
        QCOMPARE(*NoteHistory::read(versions.first(), std::nullopt), u"# Plan\n\nIntro\n\nMiddle\n\nEnd edited on B\n"_s);

        QVERIFY(syncDevice(a).ok());
        QCOMPARE(read(a + u"/Note.md"_s), merged);
        QCOMPARE(syncDevice(a).changes(), 0);
        QCOMPARE(syncDevice(b).changes(), 0);
        QCOMPARE(files(a), files(b));
    }

    void testOverlappingEditsKeepOursInPlace()
    {
        write(a + u"/Note.md"_s, "one\ntwo\nthree\n");
        syncDevice(a);
        syncDevice(b);
        write(a + u"/Note.md"_s, "one\ntwo from A\nthree\n");
        write(b + u"/Note.md"_s, "one\ntwo from B\nthree\n");
        syncDevice(a);
        const SyncResult r = syncDevice(b);
        QCOMPARE(r.conflicts, 1);
        // As the banner says: our version stays, theirs is the separate note.
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("one\ntwo from B\nthree\n"));
        QCOMPARE(read(b + u"/"_s + r.conflictCopies.first()), QByteArray("one\ntwo from A\nthree\n"));
        QCOMPARE(read(remote + u"/Note.md"_s), QByteArray("one\ntwo from B\nthree\n"));
    }

    void testReviewDataOnlyDifferencesMerge()
    {
        const QByteArray body = "# Note\n\nText\n";
        write(a + u"/Note.md"_s, body + "\n<!-- marknote-review {\"google\":{\"docId\":\"d1\",\"revision\":\"r1\",\"synced\":\"2026-12-01T10:00:00Z\"}} -->\n");
        syncDevice(a);
        syncDevice(b);
        // A's Google Doc sync records a new revision; B edits the text.
        write(a + u"/Note.md"_s, body + "\n<!-- marknote-review {\"google\":{\"docId\":\"d1\",\"revision\":\"r2\",\"synced\":\"2026-12-01T10:05:00Z\"}} -->\n");
        write(b + u"/Note.md"_s, "# Note\n\nText edited on B\n\n<!-- marknote-review {\"google\":{\"docId\":\"d1\",\"revision\":\"r1\",\"synced\":\"2026-12-01T10:00:00Z\"}} -->\n");
        syncDevice(a);
        const SyncResult r = syncDevice(b);
        QVERIFY(r.ok());
        QCOMPARE(r.conflicts, 0);
        const QString merged = QString::fromUtf8(read(b + u"/Note.md"_s));
        QVERIFY2(merged.contains(u"Text edited on B"_s), qPrintable(merged));
        QVERIFY2(merged.contains(u"\"revision\":\"r2\""_s), qPrintable(merged));
    }

    void testNoBaseKeepsBothVersions()
    {
        // Both new and different: nothing to merge from.
        write(a + u"/Note.md"_s, "from A\n");
        write(b + u"/Note.md"_s, "from B\n");
        syncDevice(a);
        const SyncResult r = syncDevice(b);
        QCOMPARE(r.conflicts, 1);
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("from B\n"));
    }

    // ---- Races and stale listings --------------------------------------------

    void testSaveDuringSyncIsNotOverwritten()
    {
        write(a + u"/Note.md"_s, "line 1\nline 2\nline 3\n");
        syncDevice(a);
        syncDevice(b);
        write(a + u"/Note.md"_s, "line 1 from A\nline 2\nline 3\n");
        syncDevice(a);

        // B saves while its sync is downloading A's version.
        SyncResult r = syncDevice(b, [this](const QString &) {
            write(b + u"/Note.md"_s, "line 1\nline 2\nline 3 saved on B\n");
        });
        QVERIFY(r.ok());
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("line 1\nline 2\nline 3 saved on B\n"));
        QVERIFY(!r.changedLocalPaths.contains(u"Note.md"_s));

        // The next sync merges both.
        r = syncDevice(b);
        QVERIFY(r.ok());
        QCOMPARE(r.conflicts, 0);
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("line 1 from A\nline 2\nline 3 saved on B\n"));
        syncDevice(a);
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("line 1 from A\nline 2\nline 3 saved on B\n"));
    }

    void testSaveDuringSyncIsNotTrashed()
    {
        write(a + u"/Note.md"_s, "v1");
        syncDevice(a);
        syncDevice(b);
        QFile::remove(a + u"/Note.md"_s);
        syncDevice(a);
        // B saves it after its sync scanned the notebook (here: while listing).
        struct EditingBackend : LaggingBackend {
            using LaggingBackend::LaggingBackend;
            QString file;
            bool listAll(QHash<QString, RemoteFile> *out, QString *error) override
            {
                const bool ok = LaggingBackend::listAll(out, error);
                QFile f(file);
                if (f.open(QFile::WriteOnly | QFile::Truncate)) {
                    f.write("v2 saved on B during the sync");
                }
                return ok;
            }
        } editing(remote);
        editing.file = b + u"/Note.md"_s;
        const SyncResult r = syncWith(b, &editing);
        QVERIFY(r.ok());
        QCOMPARE(r.deletedLocal, 0);
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("v2 saved on B during the sync"));
        // Next time it is sent (edits win over the deletion).
        const SyncResult again = syncDevice(b);
        QCOMPARE(again.uploaded, 1);
        QCOMPARE(read(remote + u"/Note.md"_s), QByteArray("v2 saved on B during the sync"));
    }

    void testStaleListingAfterUploadIsNotAChange()
    {
        write(a + u"/Note.md"_s, "v1");
        syncDevice(a);
        LaggingBackend lag(remote);
        QHash<QString, RemoteFile> before;
        QString err;
        QVERIFY(lag.listAll(&before, &err));

        write(a + u"/Note.md"_s, "v2");
        write(a + u"/New.md"_s, "brand new");
        QVERIFY(syncWith(a, &lag).ok());
        QCOMPARE(read(remote + u"/Note.md"_s), QByteArray("v2"));

        // The next listing still shows v1 and no New.md.
        lag.frozen = before;
        const SyncResult r = syncWith(a, &lag);
        QVERIFY(r.ok());
        QCOMPARE(r.changes(), 0);
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("v2"));
        QCOMPARE(read(a + u"/New.md"_s), QByteArray("brand new"));

        // Once the listing catches up, all is quiet too.
        lag.frozen.reset();
        QCOMPARE(syncWith(a, &lag).changes(), 0);
        QCOMPARE(syncWith(a, &lag).changes(), 0);
    }

    void testRealDeletionAfterUploadStillApplies()
    {
        LaggingBackend lagA(remote);
        write(a + u"/Note.md"_s, "v1");
        QVERIFY(syncWith(a, &lagA).ok());
        syncDevice(b);
        QFile::remove(b + u"/Note.md"_s);
        syncDevice(b); // B deletes it a moment after A sent it
        const SyncResult r = syncWith(a, &lagA);
        QCOMPARE(r.deletedLocal, 1);
        QVERIFY(!QFile::exists(a + u"/Note.md"_s));
    }

    void testRealChangeAfterUploadStillArrives()
    {
        write(a + u"/Note.md"_s, "v1");
        syncDevice(a);
        syncDevice(b);
        write(a + u"/Note.md"_s, "v2 from A");
        syncDevice(a);
        syncDevice(b);
        write(b + u"/Note.md"_s, "v3 from B");
        syncDevice(b);
        // A sent v2 a moment ago; v3 is new, not what A replaced: it arrives.
        const SyncResult r = syncDevice(a);
        QCOMPARE(r.downloaded, 1);
        QCOMPARE(read(a + u"/Note.md"_s), QByteArray("v3 from B"));
    }

    void testReceivedVersionsKeepHistory()
    {
        write(a + u"/Note.md"_s, "---\nid: 01JTESTHISTORY0000000000001\n---\nfirst\n");
        syncDevice(a);
        syncDevice(b);
        write(a + u"/Note.md"_s, "---\nid: 01JTESTHISTORY0000000000001\n---\nsecond\n");
        syncDevice(a);
        syncDevice(b);
        QCOMPARE(read(b + u"/Note.md"_s), QByteArray("---\nid: 01JTESTHISTORY0000000000001\n---\nsecond\n"));
        const auto versions = NoteHistory::list(b + u"/Note.md"_s, std::nullopt, b);
        QCOMPARE(versions.size(), 1);
        QCOMPARE(versions.first().reason, u"sync"_s);
        QCOMPARE(*NoteHistory::read(versions.first(), std::nullopt), u"---\nid: 01JTESTHISTORY0000000000001\n---\nfirst\n"_s);
    }

    /// Without its key file an encrypted notebook cannot be read, and would be written as readable text.
    void testLostKeyFileIsPutBack()
    {
        QVERIFY(VaultCrypto::init());
        const VaultCrypto::Key key(QByteArray(32, 'k'));
        const SyncEngine::KeyProvider keys = [key]() {
            return std::optional(key);
        };
        const auto enc = [&key](const char *text) {
            return VaultCrypto::encryptNote(QString::fromUtf8(text), key).toUtf8();
        };
        const auto encrypted = [this](const QString &file) {
            return VaultCrypto::isEncryptedNote(QString::fromUtf8(read(file)));
        };
        const QString vault = u"/.marknote/vault.json"_s;
        write(a + vault, "{}");
        write(a + u"/Secret.md"_s, enc("one\n"));
        write(a + u"/Sub/Other.md"_s, enc("two\n"));
        LocalFolderBackend backendA(remote);
        LocalFolderBackend backendB(remote);
        QVERIFY(syncWith(a, &backendA, keys).ok());
        QVERIFY(syncWith(b, &backendB, keys).ok());
        QVERIFY(QFile::exists(b + vault));

        // Deleted at the destination, by mistake or by someone who wants to read what comes next.
        QVERIFY(QFile::remove(remote + vault));
        write(a + u"/New.md"_s, "written by another app\n");
        const SyncResult there = syncWith(a, &backendA, keys);
        QVERIFY(there.ok());
        QVERIFY(!there.encryptionRemoved);
        QVERIFY(QFile::exists(a + vault));
        QCOMPARE(read(remote + vault), QByteArray("{}"));
        QVERIFY(encrypted(remote + u"/New.md"_s));
        QCOMPARE(syncWith(a, &backendA, keys).changes(), 0);

        // Deleted here: not at the destination too, but fetched again, and nothing readable is sent meanwhile.
        QVERIFY(syncWith(b, &backendB, keys).ok());
        QVERIFY(QFile::remove(b + vault));
        write(b + u"/Newer.md"_s, "written by another app\n");
        const SyncResult here = syncWith(b, &backendB, keys);
        QVERIFY(here.ok());
        QVERIFY(QFile::exists(b + vault));
        QVERIFY(QFile::exists(remote + vault));
        QVERIFY(encrypted(remote + u"/Newer.md"_s));
        QCOMPARE(syncWith(b, &backendB, keys).changes(), 0);
        QVERIFY(syncWith(a, &backendA, keys).ok());

        // The encryption removed on one device: every note readable, then the file goes. The others follow.
        for (const QString &note : {u"/Secret.md"_s, u"/Sub/Other.md"_s, u"/New.md"_s, u"/Newer.md"_s}) {
            write(a + note, VaultCrypto::decryptNote(QString::fromUtf8(read(a + note)), key)->toUtf8());
        }
        QVERIFY(QFile::remove(a + vault));
        QVERIFY(syncWith(a, &backendA).ok());
        QVERIFY(!QFile::exists(remote + vault));
        QVERIFY(!encrypted(remote + u"/Secret.md"_s));
        const SyncResult follows = syncWith(b, &backendB, keys);
        QVERIFY(follows.ok());
        QVERIFY(follows.encryptionRemoved);
        QVERIFY(!QFile::exists(b + vault));
        QCOMPARE(read(b + u"/Sub/Other.md"_s), QByteArray("two\n"));
        QCOMPARE(syncWith(b, &backendB).changes(), 0);
        QCOMPARE(syncWith(a, &backendA).changes(), 0);
    }

    void testEncryptedNotesMergeEncrypted()
    {
        QVERIFY(VaultCrypto::init());
        const VaultCrypto::Key key(QByteArray(32, 'k'));
        const auto keys = [key]() -> std::optional<VaultCrypto::Key> {
            return key;
        };
        for (const QString &device : {a, b}) {
            write(device + u"/.marknote/vault.json"_s, "{}");
        }
        const auto enc = [&key](const char *text) {
            return VaultCrypto::encryptNote(QString::fromUtf8(text), key).toUtf8();
        };
        write(a + u"/Secret.md"_s, enc("alpha\nbeta\ngamma\n"));
        LocalFolderBackend backendA(remote);
        LocalFolderBackend backendB(remote);
        QVERIFY(syncWith(a, &backendA, keys).ok());
        QVERIFY(syncWith(b, &backendB, keys).ok());
        write(a + u"/Secret.md"_s, enc("alpha from A\nbeta\ngamma\n"));
        write(b + u"/Secret.md"_s, enc("alpha\nbeta\ngamma from B\n"));
        QVERIFY(syncWith(a, &backendA, keys).ok());
        const SyncResult r = syncWith(b, &backendB, keys);
        QVERIFY(r.ok());
        QCOMPARE(r.conflicts, 0);
        const QString onDisk = QString::fromUtf8(read(b + u"/Secret.md"_s));
        QVERIFY(VaultCrypto::isEncryptedNote(onDisk));
        QCOMPARE(*VaultCrypto::decryptNote(onDisk, key), u"alpha from A\nbeta\ngamma from B\n"_s);
        QVERIFY(VaultCrypto::isEncryptedNote(QString::fromUtf8(read(remote + u"/Secret.md"_s))));
        // Nothing readable in the merge bases or the history.
        QDirIterator it(b + u"/.marknote/sync"_s, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QVERIFY(!read(it.next()).contains("alpha"));
        }
        const auto versions = NoteHistory::list(b + u"/Secret.md"_s, key, b);
        QVERIFY(!versions.isEmpty());
        QVERIFY(VaultCrypto::isEncryptedNote(QString::fromUtf8(read(versions.first().file))));
        QCOMPARE(*NoteHistory::read(versions.first(), key), u"alpha\nbeta\ngamma from B\n"_s);

        // Locked: no merge (and no plain text anywhere): it waits, both kept.
        write(a + u"/Secret.md"_s, enc("alpha from A\nbeta again\ngamma from B\n"));
        QVERIFY(syncWith(a, &backendA, keys).ok());
        write(b + u"/Secret.md"_s, enc("alpha from A\nbeta\ngamma from B, again\n"));
        const SyncResult locked = syncWith(b, &backendB);
        QCOMPARE(locked.conflicts, 1);
        QVERIFY(VaultCrypto::isEncryptedNote(QString::fromUtf8(read(b + u"/"_s + locked.conflictCopies.first()))));
    }

    // ---- TextMerge ----------------------------------------------------------

    void testTextMerge_data()
    {
        QTest::addColumn<QString>("base");
        QTest::addColumn<QString>("ours");
        QTest::addColumn<QString>("theirs");
        QTest::addColumn<bool>("clean");
        QTest::addColumn<QString>("merged");
        QTest::newRow("different lines") << u"a\nb\nc\n"_s << u"A\nb\nc\n"_s << u"a\nb\nC\n"_s << true << u"A\nb\nC\n"_s;
        QTest::newRow("same line") << u"a\nb\nc\n"_s << u"a\nB1\nc\n"_s << u"a\nB2\nc\n"_s << false << QString();
        QTest::newRow("same change") << u"a\nb\n"_s << u"a\nB\n"_s << u"a\nB\n"_s << true << u"a\nB\n"_s;
        QTest::newRow("insert same place") << u"a\nb\n"_s << u"a\nx\nb\n"_s << u"a\ny\nb\n"_s << false << QString();
        QTest::newRow("inserts apart") << u"a\nb\nc\n"_s << u"x\na\nb\nc\n"_s << u"a\nb\nc\ny\n"_s << true << u"x\na\nb\nc\ny\n"_s;
        QTest::newRow("adjacent lines") << u"a\nb\nc\nd\n"_s << u"a\nB\nc\nd\n"_s << u"a\nb\nC\nd\n"_s << false << QString();
        QTest::newRow("one line apart") << u"a\nb\nc\nd\n"_s << u"A\nb\nc\nd\n"_s << u"a\nb\nC\nd\n"_s << true << u"A\nb\nC\nd\n"_s;
        QTest::newRow("delete and edit apart") << u"a\nb\nc\nd\ne\n"_s << u"a\nc\nd\ne\n"_s << u"a\nb\nc\nd\nE\n"_s << true << u"a\nc\nd\nE\n"_s;
        QTest::newRow("delete vs edit") << u"a\nb\nc\n"_s << u"a\nc\n"_s << u"a\nB\nc\n"_s << false << QString();
        QTest::newRow("no final newline") << u"a\nb\nc"_s << u"A\nb\nc"_s << u"a\nb\nC"_s << true << u"A\nb\nC"_s;
    }

    void testTextMerge()
    {
        QFETCH(QString, base);
        QFETCH(QString, ours);
        QFETCH(QString, theirs);
        QFETCH(bool, clean);
        QFETCH(QString, merged);
        const TextMerge::Result r = TextMerge::mergeLines(base, ours, theirs);
        QCOMPARE(r.clean, clean);
        if (clean) {
            QCOMPARE(r.text, merged);
        }
    }

    void testReviewDataMergesByKey()
    {
        const QString base = u"Text\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"text\":\"hi\"}},\"google\":{\"revision\":\"r1\"}} -->\n"_s;
        const QString ours = u"Text\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"text\":\"hi\"},\"c2\":{\"text\":\"mine\"}},\"google\":{\"revision\":\"r1\"}} -->\n"_s;
        const QString theirs = u"Text\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"text\":\"hi\"}},\"google\":{\"revision\":\"r9\"}} -->\n"_s;
        const TextMerge::Result r = TextMerge::mergeNote(base, ours, theirs);
        QVERIFY(r.clean);
        QVERIFY2(r.text.contains(u"\"c2\""_s) && r.text.contains(u"\"r9\""_s), qPrintable(r.text));
        QVERIFY(r.text.startsWith(u"Text\n"_s));

        // Both recorded a Google Doc sync: the later one's values win.
        const QString b2 = u"Text\n\n<!-- marknote-review {\"google\":{\"base\":\"x\",\"synced\":\"2026-12-01T10:00:00Z\"}} -->\n"_s;
        const QString o2 = u"Text\n\n<!-- marknote-review {\"google\":{\"base\":\"ours\",\"synced\":\"2026-12-01T10:01:00Z\"}} -->\n"_s;
        const QString t2 = u"Text\n\n<!-- marknote-review {\"google\":{\"base\":\"theirs\",\"synced\":\"2026-12-01T10:05:00Z\"}} -->\n"_s;
        const TextMerge::Result r2 = TextMerge::mergeNote(b2, o2, t2);
        QVERIFY(r2.clean);
        QVERIFY2(r2.text.contains(u"\"theirs\""_s) && r2.text.contains(u"10:05"_s), qPrintable(r2.text));
        QVERIFY(TextMerge::mergeNote(b2, t2, o2).text.contains(u"\"theirs\""_s));
    }
};

QTEST_GUILESS_MAIN(SyncEngineTest)
#include "syncenginetest.moc"
