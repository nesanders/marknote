// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../crypto/vaults.h"
#include "../notehistory.h"
#include "../notehistorymodel.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

/// Version History: the local store (docs: Version History) and its model.
class NoteHistoryTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_tmp;
    QString m_notebook;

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

    NoteHistory::Options at(const QDateTime &time, const char *reason = NoteHistory::Reason::Sync)
    {
        NoteHistory::Options o;
        o.notebook = m_notebook;
        o.at = time;
        o.reason = QString::fromLatin1(reason);
        return o;
    }

    /// Everything stored, as one blob (to look for plain text).
    QByteArray allStored() const
    {
        QByteArray out;
        QDirIterator it(NoteHistory::storeRoot(), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            out += read(it.next());
        }
        return out;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_tmp.isValid());
        QVERIFY(VaultCrypto::init());
        NoteHistoryModel::setRemoteSourceForTesting([](const QString &, QString *) {
            return std::unique_ptr<Sync::RemoteBackend>();
        });
    }

    void init()
    {
        static int n = 0;
        ++n;
        NoteHistory::setStoreRoot(m_tmp.filePath(u"history%1"_s.arg(n)));
        m_notebook = m_tmp.filePath(u"notebook%1"_s.arg(n));
        QDir().mkpath(m_notebook);
    }

    void testSnapshotAndList()
    {
        const QString note = m_notebook + u"/Note.md"_s;
        const QDateTime t0 = QDateTime::currentDateTimeUtc().addSecs(-3600);
        QVERIFY(NoteHistory::snapshot(note, "first", at(t0)));
        QVERIFY(NoteHistory::snapshot(note, "second", at(t0.addSecs(60), NoteHistory::Reason::Edit)));
        write(note, "third");
        const auto versions = NoteHistory::list(note, std::nullopt, m_notebook);
        QCOMPARE(versions.size(), 2);
        QCOMPARE(*NoteHistory::read(versions.at(0), std::nullopt), u"second"_s); // newest first
        QCOMPARE(versions.at(0).reason, u"edit"_s);
        QCOMPARE(*NoteHistory::read(versions.at(1), std::nullopt), u"first"_s);
        QCOMPARE(versions.at(1).time.toSecsSinceEpoch(), t0.toSecsSinceEpoch());
        // Nothing for empty text, and other notes are separate.
        QVERIFY(!NoteHistory::snapshot(note, QByteArray(), at(t0)));
        QCOMPARE(NoteHistory::list(m_notebook + u"/Other.md"_s, std::nullopt, m_notebook).size(), 0);
    }

    void testIdenticalTextIsKeptOnce()
    {
        const QString note = m_notebook + u"/Note.md"_s;
        const QDateTime t0 = QDateTime::currentDateTimeUtc().addSecs(-3600);
        QVERIFY(NoteHistory::snapshot(note, "same", at(t0)));
        QVERIFY(!NoteHistory::snapshot(note, "same", at(t0.addSecs(10))));
        QVERIFY(NoteHistory::snapshot(note, "different", at(t0.addSecs(20))));
        QVERIFY(NoteHistory::snapshot(note, "same", at(t0.addSecs(30)))); // not the newest any more
        QCOMPARE(NoteHistory::list(note, std::nullopt, m_notebook).size(), 3);
    }

    void testSavesWhileTypingAreThrottled()
    {
        const QString note = m_notebook + u"/Note.md"_s;
        const QDateTime t0 = QDateTime::currentDateTimeUtc().addSecs(-3600);
        NoteHistory::Options o = at(t0, NoteHistory::Reason::Edit);
        o.throttle = true;
        QVERIFY(NoteHistory::snapshot(note, "a", o));
        o.at = t0.addSecs(30);
        QVERIFY(!NoteHistory::snapshot(note, "ab", o)); // typing on
        o.at = t0.addSecs(NoteHistory::EditIntervalSecs + 1);
        QVERIFY(NoteHistory::snapshot(note, "abc", o));
        // A sync is always kept.
        QVERIFY(NoteHistory::snapshot(note, "abcd", at(t0.addSecs(NoteHistory::EditIntervalSecs + 2))));
        QCOMPARE(NoteHistory::list(note, std::nullopt, m_notebook).size(), 3);
    }

    void testPrune()
    {
        const QString note = m_notebook + u"/Note.md"_s;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        // 10 old versions (40 days ago), then 60 recent ones.
        for (int i = 0; i < 10; ++i) {
            QVERIFY(NoteHistory::snapshot(note, "old " + QByteArray::number(i), at(now.addDays(-40).addSecs(i))));
        }
        // Pruned on each snapshot, relative to its time: all ten were recent then.
        QCOMPARE(NoteHistory::list(note, std::nullopt, m_notebook).size(), 10);
        QVERIFY(NoteHistory::snapshot(note, "today", at(now)));
        auto versions = NoteHistory::list(note, std::nullopt, m_notebook);
        QCOMPARE(versions.size(), NoteHistory::KeepAlways); // today and the newest old ones
        QCOMPARE(*NoteHistory::read(versions.first(), std::nullopt), u"today"_s);
        for (int i = 0; i < 60; ++i) {
            QVERIFY(NoteHistory::snapshot(note, "recent " + QByteArray::number(i), at(now.addSecs(i + 1))));
        }
        versions = NoteHistory::list(note, std::nullopt, m_notebook);
        QCOMPARE(versions.size(), NoteHistory::MaxVersions);
        QCOMPARE(*NoteHistory::read(versions.first(), std::nullopt), u"recent 59"_s);
    }

    void testHistoryFollowsTheNoteId()
    {
        const QString note = m_notebook + u"/Plan.md"_s;
        const QByteArray v1 = "---\nid: 01JHISTORYFOLLOWS000000001\n---\nversion one\n";
        QVERIFY(NoteHistory::snapshot(note, v1, at(QDateTime::currentDateTimeUtc().addSecs(-60))));
        // Renamed and moved: same id, same history.
        const QString moved = m_notebook + u"/Archive/Launch.md"_s;
        write(moved, "---\nid: 01JHISTORYFOLLOWS000000001\n---\nversion two\n");
        const auto versions = NoteHistory::list(moved, std::nullopt, m_notebook);
        QCOMPARE(versions.size(), 1);
        QCOMPARE(*NoteHistory::read(versions.first(), std::nullopt), QString::fromUtf8(v1));
    }

    void testSavesKeepThePreviousText()
    {
        // NoteIO::write keeps what it replaces (the editor's saves go through it).
        const QString note = m_notebook + u"/Saved.md"_s;
        QVERIFY(NoteIO::write(note, u"one"_s));
        QCOMPARE(NoteHistory::list(note).size(), 0); // nothing replaced yet
        QVERIFY(NoteIO::write(note, u"two"_s));
        QVERIFY(NoteIO::write(note, u"three"_s)); // within the interval: not again
        QVERIFY(NoteIO::write(note, u"three"_s));
        const auto versions = NoteHistory::list(note);
        QCOMPARE(versions.size(), 1);
        QCOMPARE(*NoteHistory::read(versions.first(), std::nullopt), u"one"_s);
    }

    void testEncryptedNotebook()
    {
        const QString note = m_notebook + u"/Secret.md"_s;
        QVERIFY(NoteIO::write(note, u"---\nid: 01JSECRET00000000000000001\n---\nplain before encryption\n"_s));
        QVERIFY(NoteIO::write(note, u"---\nid: 01JSECRET00000000000000001\n---\nsecond plain\n"_s));
        QVERIFY(allStored().contains("plain before encryption"));

        // Encrypting the notebook encrypts its history too.
        QVERIFY(!Vaults::instance()->encryptNotebook(m_notebook, u"correct horse"_s).isEmpty());
        QVERIFY(!allStored().contains("plain"));
        const auto key = Vaults::instance()->keyFor(m_notebook);
        QVERIFY(key);

        // Saves keep encrypted versions.
        QVERIFY(NoteIO::write(note, u"---\nid: 01JSECRET00000000000000001\n---\nthird, secret\n"_s));
        NoteHistory::Options o;
        o.key = key;
        o.reason = QString::fromLatin1(NoteHistory::Reason::Sync);
        QVERIFY(NoteHistory::snapshotFile(note, o));
        QVERIFY(!allStored().contains("secret"));
        QVERIFY(!allStored().contains("plain"));
        // A plain note in the encrypted notebook is encrypted before it is kept…
        QVERIFY(NoteHistory::snapshot(note, "---\nid: 01JSECRET00000000000000001\n---\nplain leftover\n", o));
        QVERIFY(!allStored().contains("leftover"));
        // …and not kept at all without the key.
        NoteHistory::Options locked = o;
        locked.key.reset();
        QVERIFY(!NoteHistory::snapshot(note, "---\nid: 01JSECRET00000000000000001\n---\nplain while locked\n", locked));

        const auto versions = NoteHistory::list(note, key);
        QCOMPARE(versions.size(), 3);
        QCOMPARE(*NoteHistory::read(versions.at(0), key), u"---\nid: 01JSECRET00000000000000001\n---\nplain leftover\n"_s);
        QCOMPARE(*NoteHistory::read(versions.at(1), key), u"---\nid: 01JSECRET00000000000000001\n---\nthird, secret\n"_s);
        QVERIFY(!NoteHistory::read(versions.at(1), std::nullopt)); // locked: unreadable

        // The model decrypts while unlocked and says so while locked.
        NoteHistoryModel model;
        model.setNotePath(note);
        QCOMPARE(model.rowCount(), 3);
        QVERIFY(model.text(1).contains(u"third, secret"_s));
        Vaults::instance()->lock(m_notebook);
        model.reload();
        QCOMPARE(model.rowCount(), 0);
        QVERIFY(!model.error().isEmpty());
    }

    void testModelRestoreAndCopy()
    {
        const QString note = m_notebook + u"/Trip.md"_s;
        const QString fm = u"---\nid: 01JTRIP000000000000000001\ntags: [travel]\n---\n\n"_s;
        QVERIFY(NoteIO::write(note, fm + u"# Trip\n\nDay one\n"_s));
        NoteHistory::Options o;
        o.notebook = m_notebook;
        o.reason = QString::fromLatin1(NoteHistory::Reason::Sync);
        QVERIFY(NoteHistory::snapshotFile(note, o));
        QVERIFY(NoteIO::write(note, fm + u"# Trip\n\nDay one\nDay two\n"_s));

        NoteHistoryModel model;
        model.setNotePath(note);
        QCOMPARE(model.rowCount(), 1);
        const QModelIndex first = model.index(0);
        QCOMPARE(model.data(first, NoteHistoryModel::SourceRole).toString(), u"local"_s);
        QCOMPARE(model.data(first, NoteHistoryModel::SourceTextRole).toString(), u"This computer"_s);
        QCOMPARE(model.body(0), u"# Trip\n\nDay one\n"_s);
        // Restoring takes "Day two" out.
        const QVariantList diff = model.diff(0);
        QVariantList removed;
        for (const QVariant &v : diff) {
            if (v.toMap().value(u"kind"_s) == u"-"_s) {
                removed << v.toMap().value(u"text"_s);
            }
        }
        QCOMPARE(removed, QVariantList{u"Day two"_s});
        QCOMPARE(model.diffStats(0).value(u"removed"_s).toInt(), 1);

        // Save as Copy: a new note with its own id.
        const QString copy = model.saveAsCopy(0);
        QVERIFY(copy.startsWith(m_notebook + u"/Trip (version "_s));
        const QString copied = NoteIO::readText(copy);
        QVERIFY(copied.contains(u"Day one"_s) && !copied.contains(u"Day two"_s));
        QVERIFY(!copied.contains(u"01JTRIP000000000000000001"_s));

        // Restore: the version's text, the note's current front matter, and
        // the replaced text kept (so the restore can be undone).
        QSignalSpy rewritten(&model, &NoteHistoryModel::noteRewritten);
        QVERIFY(model.restore(0));
        QCOMPARE(rewritten.size(), 1);
        QCOMPARE(NoteIO::readText(note), fm + u"# Trip\n\nDay one\n"_s);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.data(model.index(0), NoteHistoryModel::ReasonRole).toString(), u"restore"_s);
        QCOMPARE(model.body(0), u"# Trip\n\nDay one\nDay two\n"_s);
    }
};

QTEST_GUILESS_MAIN(NoteHistoryTest)
#include "notehistorytest.moc"
