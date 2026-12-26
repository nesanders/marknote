// SPDX-FileCopyrightText: 2026 Partha Pratim Gogoi <yes.par781@gmail.com>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../mdtreemodel/mdtreemodel.h"
#include "../commands/commandmanager.h"
#include "../notehistory.h"
#include "../raw_documenthandler.h"
#include "../rich_documenthandler.h"
#include "../tocmodel.h"
#include <QDir>
#include <QSignalSpy>
#include <QFile>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickTextDocument>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <algorithm>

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

    // The file was changed (by a sync still running, by another program) and
    // nothing said so: a save merges that in, it does not write over it.
    void testSaveNeverOverwritesAChangedFile()
    {
        Open note("# Title\n\nPara one\n\nPara two\n");
        note.edit(u"Para one"_s, u"Para one, typed here"_s);
        writeFile(note.path, "# Title\n\nPara one\n\nPara two, from outside\n");
        QSignalSpy merged(&note.handler, &DocumentHandler::externalChangesMerged);
        QVERIFY(note.handler.saveAs(note.url));
        QCOMPARE(merged.size(), 1);
        QVERIFY2(readFile(note.path).endsWith("# Title\n\nPara one, typed here\n\nPara two, from outside\n"), readFile(note.path).constData());
        // …once: the next save has nothing to do with it.
        note.edit(u"typed here"_s, u"typed here, more"_s);
        QVERIFY(note.handler.saveAs(note.url));
        QCOMPARE(merged.size(), 1);
        QVERIFY(readFile(note.path).endsWith("# Title\n\nPara one, typed here, more\n\nPara two, from outside\n"));
    }

    void testSaveKeepsBothWhenTheyOverlap()
    {
        Open note("# Title\n\nPara one\n");
        note.edit(u"Para one"_s, u"Para one, mine"_s);
        writeFile(note.path, "# Title\n\nPara one, theirs\n");
        QSignalSpy merged(&note.handler, &DocumentHandler::externalChangesMerged);
        QVERIFY(note.handler.saveAs(note.url));
        QCOMPARE(merged.size(), 1);
        QVERIFY(readFile(note.path).contains("Para one, mine"));
        QVERIFY(readFile(merged.first().first().toString()).contains("Para one, theirs"));
    }

    // How a program formats Markdown is not a change: no conflict.
    void testSaveIgnoresOtherFormatting()
    {
        Open note("# Title\n\n* one\n* two\n\nPara\n");
        note.edit(u"Para"_s, u"Para, typed"_s);
        writeFile(note.path, "# Title\n\n* one\n* two\n\n\nPara\n");
        QSignalSpy merged(&note.handler, &DocumentHandler::externalChangesMerged);
        QVERIFY(note.handler.saveAs(note.url));
        QCOMPARE(merged.size(), 0);
        QVERIFY(readFile(note.path).contains("Para, typed"));
        QCOMPARE(QDir(note.dir.path()).entryList({u"*.md"_s}).size(), 1);
    }

    // A note opened before is kept in memory: if its file changed since, that is what shows.
    void testOpeningAgainShowsTheFile()
    {
        Open note("# Title\n\nOld\n");
        const QString other = note.dir.filePath(u"other.md"_s);
        writeFile(other, "Other\n");
        note.handler.load(QUrl::fromLocalFile(other));
        QTRY_VERIFY(note.handler.treeModel()->toMarkdown().contains(u"Other"_s));
        writeFile(note.path, "# Title\n\nNew\n");
        note.handler.load(note.url);
        QTRY_VERIFY(note.handler.treeModel()->toMarkdown().contains(u"New"_s));
        QVERIFY(!note.handler.treeModel()->toMarkdown().contains(u"Old"_s));
    }

    // After a rename, what the file holds is still known.
    void testRenamedNoteIsNotRewritten()
    {
        const QByteArray text = "* one\n* two\n";
        Open note(text);
        const QString to = note.dir.filePath(u"renamed.md"_s);
        QVERIFY(QFile::rename(note.path, to));
        note.handler.updateFileUrl(QUrl::fromLocalFile(to));
        QVERIFY(note.handler.saveAs(QUrl::fromLocalFile(to)));
        QCOMPARE(readFile(to), text);
    }

    // A save that fails says so, and the text can still be saved later.
    void testFailedSaveIsReported()
    {
        Open note("# Title\n\nPara\n");
        note.edit(u"Para"_s, u"Para, typed"_s);
        // (A folder in the place of the file: not writable for anyone, root included.)
        QVERIFY(QFile::remove(note.path));
        QVERIFY(QDir().mkdir(note.path));
        QSignalSpy errors(&note.handler, &DocumentHandler::error);
        QVERIFY(!note.handler.saveAs(note.url));
        QCOMPARE(errors.size(), 1);
        QVERIFY(QDir().rmdir(note.path));
        QVERIFY(note.handler.saveAs(note.url));
        QVERIFY(readFile(note.path).contains("Para, typed"));
    }

    // The Markdown source editor saves by the same rules.
    void testSourceEditorSavesByTheSameRules()
    {
        QTemporaryDir dir;
        NoteHistory::setStoreRoot(dir.filePath(u"history"_s));
        const QString path = dir.filePath(u"note.md"_s);
        const QUrl url = QUrl::fromLocalFile(path);
        writeFile(path, "# Title\n\nPara one\n\nPara two\n");
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { textFormat: TextEdit.PlainText }", QUrl());
        const std::unique_ptr<QObject> edit(component.create());
        QVERIFY2(edit, qPrintable(component.errorString()));
        RawDocumentHandler handler;
        handler.setDocument(edit->property("textDocument").value<QQuickTextDocument *>());
        connect(&handler, &DocumentHandler::loaded, edit.get(), [&edit](const QString &text) {
            edit->setProperty("text", text);
        });
        handler.load(url);
        QCOMPARE(edit->property("text").toString(), u"# Title\n\nPara one\n\nPara two\n"_s);

        // Nothing typed: a file changed meanwhile is left alone.
        writeFile(path, "# Title\n\nPara one\n\nPara two, outside\n");
        QVERIFY(handler.saveAs(url));
        QCOMPARE(readFile(path), "# Title\n\nPara one\n\nPara two, outside\n");

        edit->setProperty("text", u"# Title\n\nPara one, typed\n\nPara two\n"_s);
        QVERIFY(handler.saveAs(url));
        QCOMPARE(readFile(path), "# Title\n\nPara one, typed\n\nPara two, outside\n");
        QCOMPARE(edit->property("text").toString(), u"# Title\n\nPara one, typed\n\nPara two, outside\n"_s);
    }

    // The table of contents is worked out once for an edit, not for each block it adds or removes.
    void testTableOfContentsFollowsOnce()
    {
        QByteArray text = "# Title\n\n";
        for (int i = 0; i < 100; ++i) {
            text += "## Section " + QByteArray::number(i) + "\n\nText.\n\n";
        }
        Open note(text);
        TocModel toc;
        toc.setTreeModel(note.handler.treeModel());
        QCOMPARE(toc.rowCount(), 101);
        QSignalSpy resets(&toc, &QAbstractItemModel::modelReset);
        QSignalSpy changes(&toc, &QAbstractItemModel::dataChanged);
        // A paragraph more at the top: every heading is a block further down, the rows stay.
        note.edit(u"# Title\n\n"_s, u"# Title\n\nNew.\n\n"_s);
        QTRY_COMPARE(changes.size(), 1);
        QCOMPARE(resets.size(), 0);
        note.handler.treeModel()->selectAll();
        QElapsedTimer timer;
        timer.start();
        note.commands.removeBlocks(note.handler.treeModel()->selectedBlocks());
        QTRY_COMPARE(toc.rowCount(), 1);
        QCOMPARE(resets.size(), 1);
        QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
    }

    // Notes opened long ago go from memory, but never one with an edit that is not in its file.
    void testOldNotesGoFromMemory()
    {
        Open note("First\n");
        note.edit(u"First"_s, u"First, typed"_s);
        // (A folder in the place of the file: the edit cannot be saved.)
        QVERIFY(QFile::remove(note.path));
        QVERIFY(QDir().mkpath(note.path));
        QVERIFY(!note.handler.saveAs(note.url));
        const QPointer<MDTreeModel> unsaved = note.handler.treeModel();

        QList<QPointer<MDTreeModel>> models;
        for (int i = 0; i < 25; ++i) {
            const QString path = note.dir.filePath(u"%1.md"_s.arg(i));
            writeFile(path, "Note " + QByteArray::number(i) + "\n");
            note.handler.load(QUrl::fromLocalFile(path));
            QTRY_VERIFY(note.handler.treeModel()->isLoaded());
            models << note.handler.treeModel();
            note.commands.setModel(note.handler.treeModel());
        }
        const auto left = [&models] {
            return std::ranges::count_if(models, [](const QPointer<MDTreeModel> &model) { return !model.isNull(); });
        };
        QCOMPARE(left(), 25);
        QVERIFY(QMetaObject::invokeMethod(&note.handler, "dropOldNotes"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(left(), 20);
        QVERIFY(unsaved);
        QVERIFY(!models.at(4));
        QVERIFY(models.at(5));
        QVERIFY(models.last());
        // One that went is read again.
        note.handler.load(QUrl::fromLocalFile(note.dir.filePath(u"0.md"_s)));
        QTRY_VERIFY(note.handler.treeModel()->toMarkdown().contains(u"Note 0"_s));
    }

    // All the blocks made while a note is edited go with it: nothing holds on to what was parsed for them.
    void testAClosedNoteIsFreed()
    {
        QWeakPointer<MD::Document> document;
        {
            MDTreeModel model;
            CommandManager commands;
            commands.setModel(&model);
            document = model.rootItem()->doc();
            const auto last = [&model] {
                return MDTreeModel::edgeTextOf(model.rootItem()->child(model.rootItem()->childCount() - 1), true);
            };
            commands.parseBlock(last(), u"One **two** three"_s); // stays a paragraph: only its text is taken
            commands.splitBlock(last(), u"One **two** three"_s, 4);
            commands.insertParagraphBelow(last(), u"Four"_s);
            commands.transformToList(last(), false, 1, u"Four"_s);
            commands.splitListItem(last(), u"Four"_s, 2);
            commands.indentListItem(last(), 0);
            commands.deIndentListItem(last(), 0);
            commands.convertToParagraph(last(), 0);
            commands.transformToBlockquote(last(), 2, u"ur"_s);
            commands.insertBlockBelow(model.rootItem()->child(0), u"| a | b |\n|---|---|\n| c | d |"_s);
            TreeItem *table = model.rootItem()->child(1);
            QCOMPARE(table->type(), MDOptions::ElementType::Table);
            table->setTableCellMarkdown(1, 1, u"**new**"_s);
            const QString before = model.toMarkdown();
            QCOMPARE(commands.replaceNote(before, u"Other text\n\n* item\n\n"_s + before, u"sync"_s), CommandManager::ReplaceResult::Applied);
            while (commands.canUndo()) {
                commands.undo();
            }
            commands.insertParagraphBelow(last(), u"After"_s); // the steps to redo go
            QVERIFY(document);
        }
        QVERIFY(!document);
    }

    // Typing in a note while its find bar is open: what is found and replaced is the text as it is now.
    void testReplaceAfterAnEdit()
    {
        Open note("one word here\n\nword two word\n");
        QSignalSpy replace(&note.handler, &RichDocumentHandler::replaceRequested);
        QCOMPARE(note.handler.findText(u"word"_s), 3);
        TreeItem *first = note.handler.treeModel()->rootItem()->child(1); // (0: the note's anchor)
        note.commands.parseBlock(first, u"some more text, one word here"_s);
        note.handler.replaceCurrent(u"X"_s);
        QCOMPARE(replace.size(), 1);
        QCOMPARE(replace.last().at(1).toString(), u"some more text, one word here"_s);
        const auto range = replace.last().at(2).value<QList<int>>();
        QCOMPARE(replace.last().at(1).toString().mid(range.at(0), range.at(1) - range.at(0)), u"word"_s);

        // The block of the current match is gone: the next one is shown, and not replaced.
        note.commands.removeBlocks({note.handler.treeModel()->rootItem()->child(1)});
        note.handler.replaceCurrent(u"X"_s);
        QCOMPARE(replace.size(), 1);
        QCOMPARE(note.handler.searchMatchCount(), 2);
        note.handler.findNext();
        QCOMPARE(note.handler.searchCurrentMatch(), 1);
        note.handler.treeModel()->setDocument(nullptr);
        note.handler.findNext();
        QCOMPARE(note.handler.searchMatchCount(), 0);
        QVERIFY(!note.handler.searchMatchedBlock());
    }

private:
    /// A note open in the block editor.
    struct Open {
        QTemporaryDir dir;
        QString path = dir.filePath(u"note.md"_s);
        QUrl url = QUrl::fromLocalFile(path);
        RichDocumentHandler handler;
        CommandManager commands;

        explicit Open(const QByteArray &text)
        {
            NoteHistory::setStoreRoot(dir.filePath(u"history"_s));
            writeFile(path, text);
            handler.load(url);
            QTRY_VERIFY(handler.treeModel()->isLoaded());
            commands.setModel(handler.treeModel());
            handler.setCommandManager(&commands);
        }

        void edit(const QString &from, const QString &to)
        {
            const QString before = handler.treeModel()->toMarkdown();
            QString after = before;
            after.replace(after.indexOf(from), from.size(), to);
            QCOMPARE(commands.replaceNote(before, after, u"typing"_s), CommandManager::ReplaceResult::Applied);
        }
    };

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
