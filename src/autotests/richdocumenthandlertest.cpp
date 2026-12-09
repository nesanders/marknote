// SPDX-FileCopyrightText: 2026 Partha Pratim Gogoi <yes.par781@gmail.com>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../mdtreemodel/mdtreemodel.h"
#include "../commands/commandmanager.h"
#include "../notehistory.h"
#include "../rich_documenthandler.h"
#include <QDir>
#include <QSignalSpy>
#include <QFile>
#include <QObject>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

class RichDocumentHandlerTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testSaveBeforeLoadFinishedKeepsFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"note.md"_s);
        writeFile(path, "# Title\n\nSome content\n");

        RichDocumentHandler handler;
        const QUrl url = QUrl::fromLocalFile(path);

        handler.load(url);
        // The parse result is not delivered yet. The model is still the empty placeholder.
        handler.saveAs(url);
        QCOMPARE(readFile(path), QByteArray("# Title\n\nSome content\n"));

        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"Some content"_s));
        handler.saveAs(url);
        QVERIFY(readFile(path).contains("Some content"));
    }

    void testSwitchingNotesQuicklyKeepsBothFiles()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pathA = dir.filePath(u"a.md"_s);
        const QString pathB = dir.filePath(u"b.md"_s);
        writeFile(pathA, "Note A\n");
        writeFile(pathB, "Note B\n");

        RichDocumentHandler handler;
        const QUrl urlA = QUrl::fromLocalFile(pathA);
        const QUrl urlB = QUrl::fromLocalFile(pathB);

        handler.load(urlA);
        handler.load(urlB);
        handler.saveAs(urlA);
        handler.saveAs(urlB);
        QCOMPARE(readFile(pathA), QByteArray("Note A\n"));
        QCOMPARE(readFile(pathB), QByteArray("Note B\n"));
    }

    void testEmptiedNoteStillSaves()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"note.md"_s);
        writeFile(path, "Some content\n");

        RichDocumentHandler handler;
        const QUrl url = QUrl::fromLocalFile(path);

        handler.load(url);
        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"Some content"_s));

        handler.treeModel()->setDocument(nullptr);
        handler.saveAs(url);
        QVERIFY(!readFile(path).contains("Some content"));
    }

    // A sync rewrote the open note while it had unsaved edits: merged, not dropped.
    void testUnsavedEditsMergeWithChangesOnDisk()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        NoteHistory::setStoreRoot(dir.filePath(u"history"_s));
        const QString path = dir.filePath(u"note.md"_s);
        writeFile(path, "# Title\n\nPara one\n\nPara two\n");
        RichDocumentHandler handler;
        CommandManager commands;
        const QUrl url = QUrl::fromLocalFile(path);
        handler.load(url);
        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"Para two"_s));
        commands.setModel(handler.treeModel());
        handler.setCommandManager(&commands);

        const QString before = handler.treeModel()->toMarkdown();
        QString edited = before;
        edited.replace(u"Para one"_s, u"Para one, typed here"_s);
        QCOMPARE(commands.replaceNote(before, edited, u"typing"_s), CommandManager::ReplaceResult::Applied);

        writeFile(path, "# Title\n\nPara one\n\nPara two, from another device\n");
        QSignalSpy merged(&handler, &DocumentHandler::externalChangesMerged);
        handler.reloadFiles({url});
        QCOMPARE(merged.size(), 1);
        QCOMPARE(merged.first().first().toString(), QString());
        const QString now = handler.treeModel()->toMarkdown();
        QVERIFY2(now.contains(u"Para one, typed here"_s) && now.contains(u"Para two, from another device"_s), qPrintable(now));
        handler.saveAs(url);
        QVERIFY(readFile(path).contains("Para one, typed here"));
        QVERIFY(readFile(path).contains("Para two, from another device"));
        // One undo step takes the merge back out.
        commands.undo();
        QVERIFY(!handler.treeModel()->toMarkdown().contains(u"another device"_s));
    }

    void testOverlappingUnsavedEditsStayAndDiskVersionIsKept()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        NoteHistory::setStoreRoot(dir.filePath(u"history"_s));
        const QString path = dir.filePath(u"note.md"_s);
        writeFile(path, "# Title\n\nPara one\n");
        RichDocumentHandler handler;
        CommandManager commands;
        const QUrl url = QUrl::fromLocalFile(path);
        handler.load(url);
        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"Para one"_s));
        commands.setModel(handler.treeModel());
        handler.setCommandManager(&commands);
        const QString before = handler.treeModel()->toMarkdown();
        QString edited = before;
        edited.replace(u"Para one"_s, u"Para one, mine"_s);
        QCOMPARE(commands.replaceNote(before, edited, u"typing"_s), CommandManager::ReplaceResult::Applied);

        writeFile(path, "# Title\n\nPara one, theirs\n");
        QSignalSpy merged(&handler, &DocumentHandler::externalChangesMerged);
        handler.reloadFiles({url});
        QCOMPARE(merged.size(), 1);
        const QString copy = merged.first().first().toString();
        QVERIFY(!copy.isEmpty());
        QVERIFY(handler.treeModel()->toMarkdown().contains(u"Para one, mine"_s));
        QVERIFY(readFile(path).contains("Para one, mine"));
        QVERIFY(readFile(copy).contains("Para one, theirs"));
    }

    void testReloadWithoutEditsShowsDisk()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"note.md"_s);
        writeFile(path, "# Title\n\nOld\n");
        RichDocumentHandler handler;
        const QUrl url = QUrl::fromLocalFile(path);
        handler.load(url);
        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"Old"_s));
        writeFile(path, "# Title\n\nNew\n");
        QSignalSpy merged(&handler, &DocumentHandler::externalChangesMerged);
        handler.reloadFiles({url});
        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"New"_s));
        QCOMPARE(merged.size(), 0);
    }

    void testSaveToUnloadedUrlKeepsOtherNote()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pathA = dir.filePath(u"a.md"_s);
        const QString pathB = dir.filePath(u"b.md"_s);
        writeFile(pathA, "Note A\n");
        writeFile(pathB, "Note B\n");

        RichDocumentHandler handler;
        handler.load(QUrl::fromLocalFile(pathA));
        QTRY_VERIFY(handler.treeModel()->toMarkdown().contains(u"Note A"_s));

        // This handler never loaded note B. Its model holds note A.
        handler.saveAs(QUrl::fromLocalFile(pathB));
        QCOMPARE(readFile(pathB), QByteArray("Note B\n"));
    }

    void testUnchangedNoteIsNotRewritten_data()
    {
        QTest::addColumn<QByteArray>("markdown");

        QTest::newRow("dash list") << QByteArray("- one\n- two\n");
        QTest::newRow("star list") << QByteArray("* one\n* two\n");
        QTest::newRow("ordered list") << QByteArray("1. one\n2. two\n");
        QTest::newRow("task list") << QByteArray("- [ ] todo\n- [x] done\n");
        QTest::newRow("headings") << QByteArray("# One\n\n## Two\n\nText\n");
        QTest::newRow("emphasis") << QByteArray("**bold** and *italic* and `code`\n");
        QTest::newRow("link") << QByteArray("[KDE](https://kde.org)\n");
        QTest::newRow("code block") << QByteArray("```cpp\nint main() {}\n```\n");
        QTest::newRow("blockquote") << QByteArray("> quoted\n> text\n");
        QTest::newRow("table") << QByteArray("| a | b |\n|---|---|\n| 1 | 2 |\n");
        QTest::newRow("rule") << QByteArray("one\n\n---\n\ntwo\n");
        QTest::newRow("no trailing newline") << QByteArray("plain text");
    }

    void testUnchangedNoteIsNotRewritten()
    {
        QFETCH(QByteArray, markdown);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"note.md"_s);
        writeFile(path, markdown);

        RichDocumentHandler handler;
        const QUrl url = QUrl::fromLocalFile(path);

        handler.load(url);
        QSignalSpy parsed(handler.treeModel(), &QAbstractItemModel::modelReset);
        QVERIFY(parsed.wait(5000));

        // The serializer would reformat some of these notes. Nothing changed, so the file must stay as it is.
        handler.saveAs(url);
        QCOMPARE(readFile(path), markdown);
    }

private:
    static void writeFile(const QString &path, const QByteArray &content)
    {
        QFile file(path);
        QVERIFY(file.open(QFile::WriteOnly));
        file.write(content);
    }

    static QByteArray readFile(const QString &path)
    {
        QFile file(path);
        return file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
    }
};

QTEST_MAIN(RichDocumentHandlerTest)
#include "richdocumenthandlertest.moc"
