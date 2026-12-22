// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../commands/commandmanager.h"
#include "../gdocs/gdocsfake.h"
#include "../gdocs/gdocslink.h"
#include "../gdocs/gdocssync.h"
#include "../mdtreemodel/mdtreemodel.h"
#include "../notehistory.h"
#include "../reviewblock.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QSignalSpy>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <functional>
#include <QtTest/QtTest>
#include <atomic>
#include <md4qt/parser.h>

using namespace Qt::Literals::StringLiterals;

/// Answers as slowly as Google can, and notes how many syncs ask at once.
class SlowApi : public GDocs::FakeApi
{
public:
    std::atomic<int> gets = 0;
    std::atomic<int> threads = 0;
    std::atomic<bool> overlapped = false;
    int delay = 800; ///< ms
    std::optional<QJsonObject> get(const QString &docId, GDocs::ApiError *error) override
    {
        if (++threads > 1) {
            overlapped = true;
        }
        ++gets;
        QThread::msleep(delay);
        --threads;
        return FakeApi::get(docId, error);
    }
};

/// The open note's Google Doc link (GoogleDocLink) and how a sync's result is
/// applied to the editor's blocks, with long notes: a sync must change only
/// the blocks (and list items) that changed, and opening or syncing a long
/// linked note must not take long (it froze the editor for minutes).
class GDocsLinkTest : public QObject
{
    Q_OBJECT

    static void load(MDTreeModel &model, const QString &markdown)
    {
        QByteArray utf8 = markdown.toUtf8();
        QTextStream stream(&utf8);
        MD::Parser parser;
        auto doc = parser.parse(stream, QString(), QString());
        TreeItem::groupSpecialBlocks(doc, markdown);
        model.setDocument(doc);
    }

    static QString longList(int n, const QString &marker = u"- "_s)
    {
        QString md = u"# Long\n\n"_s;
        for (int i = 1; i <= n; ++i) {
            md += marker + u"Item %1 with **bold** text"_s.arg(i) + u'\n';
        }
        return md;
    }

    static QString longParagraphs(int n)
    {
        QString md = u"# Long\n\n"_s;
        for (int i = 1; i <= n; ++i) {
            md += u"Paragraph %1: the quick brown fox jumps over the lazy dog.\n\n"_s.arg(i);
        }
        return md;
    }

    /// The note published to @p api: its text with the link (the Doc's whole text in google.base).
    static QString published(const QString &md, GDocs::Api &api)
    {
        const GDocs::SyncResult r = GDocs::publish(md, u"Long"_s, api);
        if (!r.ok) {
            qWarning() << "publish failed" << r.error.message;
        }
        return r.text;
    }

    struct Note {
        MDTreeModel model;
        CommandManager manager;
        explicit Note(const QString &md)
        {
            load(model, md);
            manager.setModel(&model);
        }
    };

    static QList<TreeItem *> items(TreeItem *block)
    {
        return block ? block->children() : QList<TreeItem *>();
    }

    static TreeItem *firstList(TreeItem *root)
    {
        for (TreeItem *c : root->children()) {
            if (c->type() == MDOptions::ElementType::List) {
                return c;
            }
        }
        return nullptr;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    // A sync that only moved the Doc's revision (and google.base) on rewrites
    // the review data line, not the note's blocks.
    void dataOnlyChangeKeepsTheBlocks()
    {
        GDocs::FakeApi api;
        const QString md = published(longList(50), api);
        Note n(md);
        const QList<TreeItem *> before = n.model.rootItem()->children();
        const QList<TreeItem *> listBefore = items(firstList(n.model.rootItem()));

        const Review::Split s = Review::split(md);
        QJsonObject g = s.data.value(u"google"_s).toObject();
        g.insert(u"revision"_s, u"r-next"_s);
        QJsonObject data = s.data;
        data.insert(u"google"_s, g);
        const QString next = Review::join(s.body, data);
        QVERIFY(next != md);

        QCOMPARE(n.manager.replaceNote(md, next, u"Sync"_s), CommandManager::ReplaceResult::Applied);
        QCOMPARE(n.model.toMarkdown(), next);
        const QList<TreeItem *> after = n.model.rootItem()->children();
        QCOMPARE(after.size(), before.size());
        for (int i = 0; i + 1 < before.size(); ++i) {
            QCOMPARE(after.at(i), before.at(i)); // only the review data line is new
        }
        QCOMPARE(items(firstList(n.model.rootItem())), listBefore);
        QCOMPARE(GDocs::linkOf(n.model.reviewData()).value(u"revision"_s).toString(), u"r-next"_s);
    }

    // A sync that changed one item of a long list replaces that item, not the
    // list: the other items (and the one being typed in) stay.
    void listEditReplacesTheItem()
    {
        QFETCH(QString, marker);
        Note n(longList(200, marker));
        const QString md = n.model.toMarkdown(); // as the editor writes it
        TreeItem *list = firstList(n.model.rootItem());
        QVERIFY(list);
        const QList<TreeItem *> before = items(list);
        QCOMPARE(before.size(), 200);

        // The Doc changed item 8 and added two items before it.
        QStringList lines = md.split(u'\n');
        const auto lineOf = [&](const QString &text) {
            for (int i = 0; i < lines.size(); ++i) {
                if (lines.at(i).contains(text)) {
                    return i;
                }
            }
            return -1;
        };
        const int edited = lineOf(u"Item 8 with"_s);
        const int seventh = lineOf(u"Item 7 with"_s);
        QVERIFY(edited > 0 && seventh > 0);
        lines[edited].replace(u"Item 8 with"_s, u"Item 8 (edited in the Doc) with"_s);
        const QString prefix = lines.at(seventh).left(lines.at(seventh).indexOf(u"Item"_s));
        lines.insert(seventh + 1, prefix + u"Inserted B"_s);
        lines.insert(seventh + 1, prefix + u"Inserted A"_s);
        // (Numbered items: the editor renumbers them as it writes the note.)
        Note expected(lines.join(u'\n'));
        const QString next = expected.model.toMarkdown();

        // The caret in item 150: the sync may still apply.
        TreeItem *typing = before.at(150)->children().value(0);
        QVERIFY(typing);
        n.model.setFocusedBlock(typing, 0);

        QCOMPARE(n.manager.replaceNote(md, next, u"Sync"_s), CommandManager::ReplaceResult::Applied);
        QCOMPARE(n.model.toMarkdown(), next);
        QCOMPARE(firstList(n.model.rootItem()), list);
        const QList<TreeItem *> after = items(list);
        QCOMPARE(after.size(), 202);
        int kept = 0;
        for (TreeItem *b : before) {
            kept += after.contains(b) ? 1 : 0;
        }
        QVERIFY2(kept >= 199, qPrintable(u"kept %1 of 200 items"_s.arg(kept)));
        QVERIFY(after.contains(before.at(150)));

        // One undo step brings the note back.
        n.manager.undo();
        QCOMPARE(n.model.toMarkdown(), md);
        QCOMPARE(items(firstList(n.model.rootItem())), before);
        n.manager.redo();
        QCOMPARE(n.model.toMarkdown(), next);
    }
    void listEditReplacesTheItem_data()
    {
        QTest::addColumn<QString>("marker");
        QTest::newRow("bullets") << u"- "_s;
        QTest::newRow("tasks") << u"- [ ] "_s;
        QTest::newRow("numbered") << u"1. "_s;
    }

    // The link is read from the review data line (not by serialising the
    // note), and follows undo.
    void linkFollowsTheNote()
    {
        GDocs::FakeApi api;
        GoogleDocLink::setApiOverride(&api);
        const QString plain = longParagraphs(20);
        const QString md = published(plain, api);
        Note n(md);
        GoogleDocLink link;
        link.setCommandManager(&n.manager);
        link.setModel(&n.model);
        QVERIFY(link.linked());
        QVERIFY(link.url().startsWith(u"https://docs.google.com/document/d/"_s));

        link.unlink();
        QVERIFY(!link.linked());
        n.manager.undo();
        QVERIFY(link.linked());
        GoogleDocLink::setApiOverride(nullptr);
    }

    // The link syncs the open note on its own: changes made in the Doc
    // arrive (parsed on the sync's thread), as one undo step.
    void syncAppliesTheDocsChanges()
    {
        GDocs::FakeApi api;
        GoogleDocLink::setApiOverride(&api);
        const QString md = published(longList(300), api);
        Note n(md);
        GoogleDocLink link;
        link.setCommandManager(&n.manager);
        link.setModel(&n.model);
        link.setNotePath(u"/tmp/long.md"_s);
        link.setActive(true);
        link.syncNow();
        QTRY_COMPARE(link.status(), u"synced"_s);
        TreeItem *list = firstList(n.model.rootItem());
        const QList<TreeItem *> before = items(list);

        const QString docId = GDocs::linkOf(md).value(u"docId"_s).toString();
        const int at = api.indexOf(docId, u"Item 150 "_s);
        QVERIFY(at > 0);
        api.batchUpdateAs(u"Ann"_s, docId, QJsonArray{QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, at}}}, {u"text"_s, u"Doc "_s}}}}});
        link.syncNow();
        QTRY_VERIFY(n.model.toMarkdown().contains(u"Doc Item 150 "_s));
        QTRY_COMPARE(link.status(), u"synced"_s);
        QCOMPARE(firstList(n.model.rootItem()), list);
        int kept = 0;
        for (TreeItem *b : before) {
            kept += items(list).contains(b) ? 1 : 0;
        }
        QCOMPARE(kept, 299);
        link.setActive(false);
        GoogleDocLink::setApiOverride(nullptr);
    }

    // Opening a long linked note, and syncing it, take a moment, not minutes
    // (generous bounds: they catch work that grows with the square of the note).
    // The open note's pictures are found next to it, whatever its notebook is called.
    void picturesGoToTheDoc()
    {
        QTemporaryDir dir;
        const QString folder = dir.filePath(u"My notes"_s);
        QVERIFY(QDir().mkpath(folder + u"/Trip"_s));
        QImage image(40, 20, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(folder + u"/Trip_1.png"_s));
        QVERIFY(image.save(folder + u"/Trip/a b.png"_s));
        const QString md = u"# Trip\n\n![](Trip_1.png)\n\nA ![b](Trip/a%20b.png) c ![d](missing.png).\n"_s;
        const QString path = folder + u"/Trip.md"_s;
        QFile f(path);
        QVERIFY(f.open(QFile::WriteOnly) && f.write(md.toUtf8()) > 0);
        f.close();

        GDocs::FakeApi api;
        GoogleDocLink::setApiOverride(&api);
        {
            Note n(md);
            GoogleDocLink link;
            link.setCommandManager(&n.manager);
            link.setModel(&n.model);
            link.setNotePath(QUrl::fromLocalFile(path).toString());
            link.setTitle(u"Trip"_s);
            link.setActive(true);
            link.publish();
            QTRY_VERIFY_WITH_TIMEOUT(!link.busy() && link.linked(), 10000);
            QCOMPARE(link.status(), u"synced"_s);
            QCOMPARE(api.docIds().size(), 1); // the temporary one is gone
            const QString doc = api.described(api.docIds().first());
            QCOMPARE(doc.count(u"<data:image/png;base64,"_s), 2);
            QVERIFY2(doc.contains(u" c d.\n"_s), qPrintable(doc)); // the missing one: its description
            QCOMPARE(Review::split(n.model.toMarkdown()).body.trimmed(), md.trimmed());
        }
        GoogleDocLink::setApiOverride(nullptr);
    }

    void longLinkedNoteIsFast_data()
    {
        QTest::addColumn<QString>("body");
        QTest::newRow("3000 paragraphs") << longParagraphs(3000);
        QTest::newRow("3000 list items") << longList(3000);
    }
    void longLinkedNoteIsFast()
    {
        QFETCH(QString, body);
        GDocs::FakeApi api;
        GoogleDocLink::setApiOverride(&api);
        const QString md = published(body, api);
        QVERIFY(md.size() > body.size() * 3 / 2); // google.base holds the whole text too

        QElapsedTimer t;
        t.start();
        Note n(md);
        GoogleDocLink link;
        link.setCommandManager(&n.manager);
        link.setModel(&n.model);
        link.setNotePath(u"/tmp/long.md"_s);
        QVERIFY(link.linked());
        for (int i = 0; i < 20; ++i) {
            n.model.refreshReview(); // each review change re-reads the link
        }
        const qint64 open = t.elapsed();

        // A sync whose Doc changed one paragraph: applied as a small edit.
        const QString docId = GDocs::linkOf(md).value(u"docId"_s).toString();
        const int at = api.indexOf(docId, u"2500"_s);
        QVERIFY(at > 0);
        api.batchUpdateAs(u"Ann"_s, docId, QJsonArray{QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, at}}}, {u"text"_s, u"X"_s}}}}});
        const GDocs::SyncResult r = GDocs::syncNote(n.model.toMarkdown(), api);
        QVERIFY(r.ok);
        QVERIFY(r.noteChanged);
        // As GoogleDocLink does: parsed on its worker thread, applied here.
        const auto parsed = TreeItem::parseMarkdown(r.text, QString());
        t.restart();
        QCOMPARE(n.manager.replaceNote(n.model.toMarkdown(), r.text, u"Sync"_s, parsed), CommandManager::ReplaceResult::Applied);
        const qint64 apply = t.elapsed();
        QCOMPARE(n.model.toMarkdown(), r.text);
        qInfo() << "open + 20 review refreshes:" << open << "ms; applying a sync:" << apply << "ms";
        QVERIFY2(open < 3000, qPrintable(u"%1 ms"_s.arg(open)));
        QVERIFY2(apply < 1500, qPrintable(u"%1 ms"_s.arg(apply)));
        GoogleDocLink::setApiOverride(nullptr);
    }

    // The note is typed in while a sync runs: the result is rebased onto it (not dropped),
    // so the link's base moves on and the next syncs do not double the typed text.
    // Closing a note while it syncs does not wait for Google; opening it again does not sync it twice at once.
    void closingDoesNotWaitForTheSync()
    {
        SlowApi api;
        GoogleDocLink::setApiOverride(&api);
        const QString md = published(u"# Plan\n\nOne.\n"_s, api);
        const QString docId = GDocs::linkOf(md).value(u"docId"_s).toString();
        Note n(QString(md).replace(md.indexOf(u"One."_s), 4, u"One and more."_s));
        api.gets = 0;
        auto link = std::make_unique<GoogleDocLink>();
        link->setCommandManager(&n.manager);
        link->setModel(&n.model);
        link->syncNow();
        QVERIFY(link->busy());
        QTRY_VERIFY(api.gets == 1);
        QElapsedTimer timer;
        timer.start();
        link.reset();
        QVERIFY2(timer.elapsed() < 200, qPrintable(u"closing took %1 ms"_s.arg(timer.elapsed())));
        // Open again at once.
        link = std::make_unique<GoogleDocLink>();
        link->setCommandManager(&n.manager);
        link->setModel(&n.model);
        link->setNotePath(u"/tmp/plan.md"_s);
        link->setActive(true);
        link->syncNow();
        QVERIFY(!link->busy());
        QTRY_VERIFY_WITH_TIMEOUT(link->status() == u"synced"_s, 15000);
        QVERIFY(!api.overlapped);
        QCOMPARE(api.text(docId), u"Plan\nOne and more.\n"_s);
        QVERIFY(Review::split(n.model.toMarkdown()).body.contains(u"One and more."_s));
        link->setActive(false);
        link.reset();
        GoogleDocLink::setApiOverride(nullptr);
    }

    // Another note opened while the sync runs, or the note closed: the result goes into the note it
    // is for (its file). Never into the one that is open, and never nowhere: the next sync would
    // take what was sent for the Doc's own text, and add it again.
    void resultGoesToItsNote_data()
    {
        QTest::addColumn<bool>("close");
        QTest::addColumn<bool>("publish");
        QTest::newRow("publish, other note opened") << false << true;
        QTest::newRow("publish, closed") << true << true;
        QTest::newRow("sync, other note opened") << false << false;
        QTest::newRow("sync, closed") << true << false;
    }

    void resultGoesToItsNote()
    {
        QFETCH(bool, close);
        QFETCH(bool, publish);
        SlowApi api;
        api.delay = 150;
        GoogleDocLink::setApiOverride(&api);
        QTemporaryDir dir;
        NoteHistory::setStoreRoot(dir.filePath(u"history"_s));
        const QString path = dir.filePath(u"plan.md"_s);
        const QString other = dir.filePath(u"other.md"_s);
        QString md = u"# Plan\n\nOne.\n"_s;
        if (!publish) {
            md = published(md, api);
            md.replace(md.indexOf(u"One."_s), 4, u"One and more."_s);
        }
        const QString before = GDocs::linkOf(md).value(u"revision"_s).toString();
        const auto write = [](const QString &file, const QString &text) {
            QFile f(file);
            QVERIFY(f.open(QFile::WriteOnly));
            f.write(text.toUtf8());
        };
        const auto read = [](const QString &file) {
            QFile f(file);
            return f.open(QFile::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        write(path, u"---\nid: 01A\n---\n\n"_s + md);
        write(other, u"# Other\n"_s);
        Note n(md);
        Note o(u"# Other\n"_s);
        auto link = std::make_unique<GoogleDocLink>();
        link->setCommandManager(&n.manager);
        link->setModel(&n.model);
        link->setNotePath(path);
        link->setTitle(u"Plan"_s);
        if (publish) {
            link->publish();
        } else {
            link->syncNow();
        }
        QVERIFY(link->busy());
        if (close) {
            link.reset();
        } else {
            link->setNotePath(other);
            link->setCommandManager(&o.manager);
            link->setModel(&o.model);
        }
        QTRY_VERIFY_WITH_TIMEOUT(read(path).contains(u"docId"_s) && (publish || GDocs::linkOf(read(path)).value(u"revision"_s).toString() != before), 15000);
        QVERIFY(read(path).startsWith(u"---\nid: 01A\n---\n\n# Plan\n\nOne"_s));
        QCOMPARE(read(other), u"# Other\n"_s);
        QCOMPARE(o.model.toMarkdown(), u"# Other\n"_s);
        // The next sync from the file has nothing to add on either side.
        const QString docId = GDocs::linkOf(read(path)).value(u"docId"_s).toString();
        const QString text = api.text(docId);
        const GDocs::SyncResult again = GDocs::syncNote(read(path).mid(read(path).indexOf(u"# Plan"_s)), api);
        QVERIFY(again.ok);
        QVERIFY(!again.docChanged);
        QCOMPARE(api.text(docId), text);
        link.reset();
        GoogleDocLink::setApiOverride(nullptr);
    }

    // A sync's result that reaches the block being edited: only its text changes
    // (the editor stays, nothing waits), and so do blocks between two changes.
    void resultReachesTheBlockBeingEdited()
    {
        const QString md = u"# Plan\n\nOne {++a++}{#s1}\n\nKept.\n\n- x\n- y {++b++}{#s2}\n- z\n\nAlso kept.\n\nLast.\n"_s;
        Note n(md);
        const auto block = [&](const QString &text) -> TreeItem * {
            std::function<TreeItem *(TreeItem *)> find = [&](TreeItem *b) -> TreeItem * {
                if (b->data().value(u"md"_s).toString().startsWith(text)) {
                    return b;
                }
                for (TreeItem *c : b->children()) {
                    if (TreeItem *f = find(c)) {
                        return f;
                    }
                }
                return nullptr;
            };
            return find(n.model.rootItem());
        };
        const QString start = n.model.toMarkdown();
        QVERIFY(block(u"One"_s) && block(u"y "_s));
        for (const QString &edited : {u"One"_s, u"y "_s, u"Kept"_s}) {
            TreeItem *focused = block(edited);
            TreeItem *kept = block(u"Kept"_s);
            TreeItem *also = block(u"Also"_s);
            TreeItem *x = block(u"x"_s);
            n.model.setFocusedBlock(focused, 2);
            const QString next = QString(start).replace(u"{#s1}"_s, u"{#s9}"_s).replace(u"{#s2}"_s, u"{#s9}"_s).replace(u"Last."_s, u"Last, longer."_s);
            QCOMPARE(n.manager.replaceNote(n.model.toMarkdown(), next, u"Sync"_s), CommandManager::ReplaceResult::Applied);
            QCOMPARE(n.model.toMarkdown(), next);
            QCOMPARE(n.model.focusedBlock(), focused);
            QCOMPARE(block(edited), focused);
            QCOMPARE(block(u"Kept"_s), kept);
            QCOMPARE(block(u"Also"_s), also);
            QCOMPARE(block(u"x"_s), x);
            n.manager.undo();
            QCOMPARE(n.model.toMarkdown(), start);
            n.manager.redo();
            QCOMPARE(n.model.toMarkdown(), next);
            n.manager.undo();
        }
        // A line added before it, its marker renamed.
        n.model.setFocusedBlock(block(u"One"_s), 2);
        TreeItem *focused = n.model.focusedBlock();
        const QString next = QString(start).replace(u"One {++a++}{#s1}"_s, u"New line.\n\nOne {++a++}{#s9}"_s);
        QCOMPARE(n.manager.replaceNote(start, next, u"Sync"_s), CommandManager::ReplaceResult::Applied);
        QCOMPARE(n.model.toMarkdown(), next);
        QCOMPARE(block(u"One"_s), focused);
        // The block is gone in the result: that waits.
        const QString without = QString(next).remove(u"One {++a++}{#s9}\n\n"_s);
        QCOMPARE(n.manager.replaceNote(next, without, u"Sync"_s), CommandManager::ReplaceResult::Busy);
        QCOMPARE(n.model.toMarkdown(), next);
    }

    // Any two notes: applied, undone and redone exactly, whichever block is being edited.
    void anyChangeAppliesExactly()
    {
        QRandomGenerator rng(7);
        const QStringList blocks{u"Alpha one."_s, u"Beta **two**."_s, u"## Head"_s, u"- a\n- b\n- c"_s, u"- a\n- b2\n- c\n- d"_s, u"- a\n  - deep\n- c"_s, u"> quote"_s, u"{++ins++}{#s1}"_s, u"{++ins++}{#s2}"_s, u"---"_s, u"| h |\n| - |\n| c |"_s, u"```\ncode\n```"_s, u"1. n\n2. m"_s};
        const auto note = [&]() {
            QStringList out{u"# T"_s};
            for (int i = rng.bounded(1, 12); i > 0; --i) {
                out << blocks.at(rng.bounded(blocks.size()));
                out << u"P"_s + QString::number(rng.bounded(4)); // no two lists side by side
            }
            return out.join(u"\n\n"_s) + u"\n"_s;
        };
        int busy = 0;
        for (int round = 0; round < 1500; ++round) {
            Note n(note());
            Note other(note());
            const QString from = n.model.toMarkdown();
            const QString to = other.model.toMarkdown();
            QList<TreeItem *> leaves;
            std::function<void(TreeItem *)> collect = [&](TreeItem *b) {
                if (b->data().contains(u"md"_s)) {
                    leaves << b;
                }
                for (TreeItem *c : b->children()) {
                    collect(c);
                }
            };
            collect(n.model.rootItem());
            TreeItem *focused = rng.bounded(3) && !leaves.isEmpty() ? leaves.at(rng.bounded(leaves.size())) : nullptr;
            n.model.setFocusedBlock(focused, 0);
            const auto r = n.manager.replaceNote(from, to, u"Sync"_s);
            if (r == CommandManager::ReplaceResult::Busy) {
                ++busy;
                QVERIFY(focused);
                QCOMPARE(n.model.toMarkdown(), from);
                continue;
            }
            QCOMPARE(r, CommandManager::ReplaceResult::Applied);
            QCOMPARE(n.model.toMarkdown(), to);
            if (from == to) {
                continue;
            }
            n.manager.undo();
            QCOMPARE(n.model.toMarkdown(), from);
            n.manager.redo();
            QCOMPARE(n.model.toMarkdown(), to);
        }
        QVERIFY(busy < 1200);
    }

    void resultIsRebasedOntoTypedText()
    {
        GDocs::FakeApi api;
        GoogleDocLink::setApiOverride(&api);
        const QString md = published(u"# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n"_s, api);
        const QString docId = GDocs::linkOf(md).value(u"docId"_s).toString();
        Note n(md);
        GoogleDocLink link;
        link.setCommandManager(&n.manager);
        link.setModel(&n.model);
        link.setNotePath(u"/tmp/plan.md"_s);
        // Ben typed in the Doc; the sync starts, then the user types elsewhere.
        api.batchUpdateAs(u"Ben"_s, docId, QJsonArray{QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, api.indexOf(docId, u"Second"_s)}}}, {u"text"_s, u"Ben says: "_s}}}}});
        QSignalSpy done(&link, &GoogleDocLink::stateChanged);
        link.syncNow();
        QVERIFY(link.busy());
        const QString started = n.model.toMarkdown();
        const Review::Split sp = Review::split(started);
        const QString typed = Review::join(QString(sp.body).replace(u"First paragraph here."_s, u"First paragraph here, typed meanwhile."_s), sp.data);
        QVERIFY(typed != started);
        QCOMPARE(n.manager.replaceNote(started, typed, u"Typing"_s), CommandManager::ReplaceResult::Applied);
        QTRY_VERIFY(!link.busy());
        const QString now = n.model.toMarkdown();
        QVERIFY2(now.contains(u"First paragraph here, typed meanwhile."_s), qPrintable(now));
        QVERIFY2(now.contains(u"Ben says: Second"_s), qPrintable(now));
        // The link state is the result's: the base holds what is in the Doc.
        QCOMPARE(GDocs::linkOf(now).value(u"base"_s).toString(), api.committedText(docId));
        // Further syncs change neither the note nor the Doc.
        QString t = now;
        for (int i = 0; i < 3; ++i) {
            const GDocs::SyncResult r = GDocs::syncNote(t, api);
            t = r.text;
        }
        QCOMPARE(Review::split(t).body, Review::split(now).body);
        QVERIFY(api.text(docId).contains(u"First paragraph here, typed meanwhile.\nBen says: Second"_s));
        GoogleDocLink::setApiOverride(nullptr);
    }
};

QTEST_MAIN(GDocsLinkTest)
#include "gdocslinktest.moc"
