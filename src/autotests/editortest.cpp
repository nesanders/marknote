// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../attachments.h"
#include "../colors.h"
#include "../commands/commandmanager.h"
#include "../databaseblock.h"
#include "../gdocs/gdocsfake.h"
#include "../gdocs/gdocslink.h"
#include "../gdocs/gdocssync.h"
#include "../math/mathhelper.h"
#include "../mdtreemodel/mdtreemodel.h"
#include "../mermaid/mermaidimageprovider.h"
#include "../notemetadata/frontmatter.h"
#include "../reviewblock.h"
#include "../rich_documenthandler.h"
#include "../todoblock.h"
#include "../typeahead.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <marknotesettings.h>
#include <QImage>
#include <QTemporaryDir>
#include <QApplication>
#include <QClipboard>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QtQuickTest/quicktest.h>
#include <QRandomGenerator>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

namespace
{
QStringList s_complaints; ///< what QML said was wrong

void messages(QtMsgType type, const QMessageLogContext &context, const QString &text)
{
    static const QRegularExpression wrong(u"TypeError|ReferenceError|Error:|Unable to assign|Binding loop"_s);
    if (type >= QtWarningMsg && text.contains(wrong) && !text.contains(u"kirigami"_s)) {
        s_complaints << text;
    }
    if (type != QtDebugMsg && qEnvironmentVariableIsSet("SHOW_MESSAGES")) {
        fprintf(stderr, "%s\n", qPrintable(qFormatLogMessage(type, context, text)));
    }
}

constexpr QChar Caret = u'‸'; ///< the caret
constexpr QChar From = u'«'; ///< a selection, with the caret at its end …
constexpr QChar To = u'»';
constexpr QChar BackFrom = u'‹'; ///< … or at its start (made backwards)
constexpr QChar BackTo = u'›';
const QString Marks = QString(Caret) + From + To + BackFrom + BackTo;

QString withoutMarks(QString text)
{
    text = text.section(u"\n(caret in: "_s, 0, 0);
    for (const QChar c : Marks) {
        text.remove(c);
    }
    return text;
}
}

/**
 * The note's editor as it is in the app (BlockView and its blocks), with real
 * keys and clicks. Notes are Markdown with the caret as "‸", or what is
 * selected in "«…»" (the caret at its end) or "‹…›" (at its start).
 */
class EditorTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    CommandManager m_manager;
    QScopedPointer<QQmlApplicationEngine> m_engine;
    QQuickWindow *m_window = nullptr;
    QWindow m_other;
    bool m_fast = false;
    RichDocumentHandler *m_handler = nullptr;

    MDTreeModel *model() const
    {
        return m_handler->treeModel();
    }

    /// The text field with the caret, or null.
    QQuickItem *field() const
    {
        QQuickItem *item = m_window->activeFocusItem();
        return item && (item->inherits("QQuickTextEdit") || item->inherits("QQuickTextInput")) ? item : nullptr;
    }

    static TreeItem *blockOf(const QQuickItem *item)
    {
        for (; item; item = item->parentItem()) {
            if (auto *block = item->property("block").value<TreeItem *>()) {
                return block;
            }
        }
        return nullptr;
    }

    /// Until everything a key started is done: new blocks are made while the window is laid out for its next frame.
    void settle(int ms = 0) const
    {
        if (m_fast) {
            QCoreApplication::processEvents();
            return;
        }
        int frames = 0;
        for (int i = 0; i < 4; ++i) {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            if (m_window && QQuickTest::qIsPolishScheduled(m_window) && ++frames < 20) {
                if (!QQuickTest::qWaitForPolish(m_window, 500)) {
                    fail(u"no frame"_s);
                    return;
                }
                i = 0;
            }
        }
        if (ms) {
            QTest::qWait(ms);
            settle();
        }
    }

    /// The text of a block, as it is edited.
    static QString textOf(TreeItem *block)
    {
        const QVariantMap data = block->data();
        return data.value(data.contains(u"text"_s) ? u"text"_s : u"md"_s).toString();
    }

    static TreeItem *findMark(TreeItem *item)
    {
        for (TreeItem *child : item->children()) {
            const QString text = textOf(child);
            if (std::any_of(Marks.begin(), Marks.end(), [&](QChar c) {
                    return text.contains(c);
                })) {
                return child;
            }
            if (TreeItem *found = findMark(child)) {
                return found;
            }
        }
        return nullptr;
    }

    /// Opens a note, with the caret or selection where the marks are.
    void open(const QString &marked)
    {
        const auto doc = TreeItem::parseMarkdown(marked, QString());
        QScopedPointer<TreeItem> tree(TreeItem::buildTree(doc, doc));
        QList<int> path;
        QString text;
        if (TreeItem *at = findMark(tree.get())) {
            text = textOf(at);
            for (; at->parent(); at = at->parent()) {
                path.prepend(at->row());
            }
        }
        model()->clearSelection();
        model()->clearFocus();
        model()->setDocument(TreeItem::parseMarkdown(withoutMarks(marked), QString()));
        settle();
        if (path.isEmpty()) {
            m_window->contentItem()->forceActiveFocus();
            settle();
            return;
        }
        TreeItem *block = model()->rootItem();
        for (const int row : std::as_const(path)) {
            block = block->child(row);
        }
        const auto place = [&](QChar mark) {
            return int(withoutMarks(text.left(text.indexOf(mark))).size());
        };
        const bool back = text.contains(BackFrom);
        const int from = text.contains(Caret) ? place(Caret) : back ? place(BackTo) : place(From);
        const int to = text.contains(Caret) ? from : back ? place(BackFrom) : place(To);
        model()->requestFocus(block, to);
        settle();
        QTRY_VERIFY2(field() && blockOf(field()) == block, qPrintable(marked));
        if (from != to) {
            QMetaObject::invokeMethod(field(), "select", Q_ARG(int, from), Q_ARG(int, to));
        }
        settle();
        QCOMPARE(state(), marked);
    }

    /// The note as it is now, with the caret or selection.
    QString state()
    {
        settle();
        model()->flushEdits();
        settle();
        QString note = model()->toMarkdown();
        const auto trimmed = [](QString text) {
            while (text.endsWith(u'\n')) {
                text.chop(1);
            }
            static const QRegularExpression spaces(u"(?<=^>|[ >]>) +$"_s, QRegularExpression::MultilineOption);
            return text.remove(spaces);
        };
        QQuickItem *at = field();
        TreeItem *block = at ? blockOf(at) : nullptr;
        if (!block) {
            return trimmed(note);
        }
        const int start = at->property("selectionStart").toInt();
        const int end = at->property("selectionEnd").toInt();
        const int caret = at->property("cursorPosition").toInt();
        if (block->type() == MDOptions::ElementType::Table || block->type() == MDOptions::ElementType::Todo || !model()->setReviewSelection(block, at->property("text").toString(), start, end)) {
            return trimmed(note) + u"\n(caret in: "_s + at->property("text").toString() + u")"_s;
        }
        const QVariantMap sel = model()->reviewSelection();
        int from = sel.value(u"from"_s).toInt();
        int to = sel.value(u"to"_s).toInt();
        if (block->type() == MDOptions::ElementType::Code) {
            const auto fence = note.indexOf(u"```\n"_s + at->property("text").toString());
            if (fence < 0) { // in a quote
                return trimmed(note) + u"\n(caret in: "_s + at->property("text").toString() + u")"_s;
            }
            const int code = int(fence) + 4;
            from = code + start;
            to = code + end;
        }
        if (start == end) {
            note.insert(from, Caret);
        } else {
            note.insert(to, caret == start ? BackTo : To);
            note.insert(from, caret == start ? BackFrom : From);
        }
        return trimmed(note);
    }

    /// One step: a key ("shift+Home"), "type …", "wait ms", "click text" (into its middle), "away" (to another
    /// window) and "back". After "~" the next step comes at once, before the window is laid out again.
    void press(const QString &how)
    {
        m_fast = how.startsWith(u'~');
        const auto done = qScopeGuard([&]() {
            m_fast = false;
        });
        const QString step = m_fast ? how.mid(1) : how;
        if (step.startsWith(u"type "_s)) {
            for (const QChar c : step.mid(5)) {
                QTest::keyClick(m_window, c.toLatin1());
                settle();
            }
            return;
        }
        if (step.startsWith(u"wait "_s)) {
            settle(step.mid(5).toInt());
            return;
        }
        if (step == u"join"_s) { // (Ctrl+J: the shortcut is the menu's)
            QMetaObject::invokeMethod(view(), "joinLines");
            settle();
            return;
        }
        if (step.startsWith(u"make "_s)) { // the "/" menu, for the empty paragraph with the caret
            const QString kind = step.mid(5);
            // (As the page does: a new one below, and the line with the "/" goes.)
            TreeItem *typed = model()->focusedBlock();
            m_manager.beginMacro(u"Insert"_s);
            m_manager.insertParagraphBelow(typed, QString());
            m_manager.makeBlock(model()->focusedBlock(), kind == u"to-do"_s ? TodoHelper().newBlock() : kind == u"database"_s ? DatabaseHelper().newBlock() : QString(kind).replace(u"|n"_s, u"\n"_s));
            m_manager.removeBlocks({typed});
            m_manager.endMacro();
            settle();
            return;
        }
        // (Ctrl+D, Ctrl+K, Ctrl+Shift+Up and Down, Ctrl+U …: they are the page's.)
        if (step.startsWith(u"block "_s)) {
            const QString what = step.mid(6);
            if (what.startsWith(u"case "_s)) {
                QMetaObject::invokeMethod(view(), "changeCase", Q_ARG(int, what.mid(5).toInt()));
            } else if (what.startsWith(u"color"_s)) { // "color color:red", "color back:" (none), "color" (the last one)
                const QStringList look = what.mid(6).split(u':');
                QMetaObject::invokeMethod(view(), "colorText", Q_ARG(QVariant, QVariant(look.size() == 2 ? QVariantMap{{look.at(0), look.at(1)}} : QVariantMap())));
            } else if (what == u"up"_s || what == u"down"_s) {
                QMetaObject::invokeMethod(view(), "moveBlocks", Q_ARG(int, what == u"up"_s ? -1 : 1));
            } else {
                QMetaObject::invokeMethod(view(), what == u"copy"_s ? "duplicateBlocks" : "deleteBlocks");
            }
            settle();
            return;
        }
        if (step.startsWith(u"turn "_s)) { // the menu's Turn Into, for the block with the caret or the selected one
            TreeItem *block = model()->hasSelection() ? model()->selectedBlocks().first() : field() ? blockOf(field()) : nullptr;
            if (block) {
                m_manager.turnInto(block, step.mid(5));
            }
            settle();
            return;
        }
        if (step == u"away"_s) { // to another window (a screenshot, another program) …
            m_other.show();
            m_other.requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(&m_other));
            settle();
            return;
        }
        if (step == u"back"_s) { // … and back
            m_window->requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(m_window));
            settle();
            return;
        }
        if (step.startsWith(u"click "_s)) {
            const QPointF at = placeOf(step.mid(6));
            QVERIFY2(!at.isNull(), qPrintable(step));
            QTest::mouseClick(m_window, Qt::LeftButton, {}, at.toPoint());
            settle();
            return;
        }
        if (step.startsWith(u"drag "_s) || step.startsWith(u"drag-fast "_s)) { // "drag one > two": with the button down, from one text to another
            const QPointF from = placeOf(step.section(u' ', 1).section(u" > "_s, 0, 0));
            const QPointF to = placeOf(step.section(u" > "_s, 1));
            QVERIFY2(!from.isNull() && !to.isNull(), qPrintable(step));
            drag(from, to, step.startsWith(u"drag "_s) ? 12 : 1);
            return;
        }
        if (step.startsWith(u"handle "_s) || step.startsWith(u"shift+handle "_s)) { // the handle of a block (its menu is closed again)
            const bool shift = step.startsWith(u"shift+"_s);
            const QPointF at = placeOf(step.section(u' ', 1));
            QVERIFY2(!at.isNull(), qPrintable(step));
            QTest::mouseMove(m_window, at.toPoint());
            settle(20);
            QQuickItem *handle = nullptr;
            const std::function<void(QQuickItem *)> find = [&](QQuickItem *item) {
                if (!item->isVisible()) {
                    return;
                }
                if (item->objectName() == u"blockHandle"_s && std::abs(item->mapToScene(QPointF(0, item->height() / 2)).y() - at.y()) < 12) {
                    handle = item;
                }
                for (QQuickItem *child : item->childItems()) {
                    find(child);
                }
            };
            find(m_window->contentItem());
            QVERIFY2(handle, qPrintable(step));
            const QPoint on = handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2)).toPoint();
            QTest::mouseMove(m_window, on);
            settle();
            QTest::mouseClick(m_window, Qt::LeftButton, shift ? Qt::ShiftModifier : Qt::NoModifier, on);
            settle();
            if (!shift) {
                auto *menu = view()->property("globalBlockContextMenu").value<QObject *>();
                QTRY_VERIFY(menu->property("opened").toBool());
                QMetaObject::invokeMethod(menu, "close");
                QTRY_VERIFY(!menu->property("visible").toBool());
                settle();
            }
            return;
        }
        Qt::KeyboardModifiers mods;
        QString name = step;
        for (const auto &[prefix, mod] : {std::pair(u"shift+"_s, Qt::ShiftModifier), std::pair(u"ctrl+"_s, Qt::ControlModifier), std::pair(u"alt+"_s, Qt::AltModifier)}) {
            if (name.contains(prefix)) {
                name.remove(prefix);
                mods |= mod;
            }
        }
        const QKeySequence seq(name);
        QVERIFY2(seq.count() == 1, qPrintable(step));
        const bool backtab = seq[0].key() == Qt::Key_Tab && mods.testFlag(Qt::ShiftModifier);
        QTest::keyClick(m_window, backtab ? Qt::Key_Backtab : seq[0].key(), mods);
        settle();
    }

    /// The selected blocks, as they would be copied.
    QString selected()
    {
        QString md = model()->markdownOf(model()->selectedBlocks());
        static const QRegularExpression spaces(u"(?<=>) +$"_s, QRegularExpression::MultilineOption);
        return md.remove(spaces);
    }

    /// Presses the button in one place, moves to another in some steps, and lets go.
    void drag(QPointF from, QPointF to, int steps = 12)
    {
        QTest::mouseMove(m_window, from.toPoint());
        settle();
        QTest::mousePress(m_window, Qt::LeftButton, {}, from.toPoint());
        settle();
        for (int i = 1; i <= steps; ++i) {
            QTest::mouseMove(m_window, (from + (to - from) * i / steps).toPoint());
            settle();
        }
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, to.toPoint());
        settle();
    }

    /// Whether what a step clicks on is shown (it may be gone).
    bool isThere(const QString &step) const
    {
        if (step.startsWith(u"drag "_s)) {
            return !placeOf(step.mid(5).section(u" > "_s, 0, 0)).isNull() && !placeOf(step.section(u" > "_s, 1)).isNull();
        }
        return !step.startsWith(u"click "_s) || !placeOf(step.mid(6)).isNull();
    }

    /// Where a text is shown, in the window: right before its middle letter.
    QPointF placeOf(const QString &text) const
    {
        QPointF out;
        const std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (!out.isNull() || !item->isVisible()) {
                return;
            }
            if (item->inherits("QQuickTextInput") && item->property("text").toString().contains(text)) { // (a to-do item)
                QRectF r;
                QMetaObject::invokeMethod(item, "positionToRectangle", Q_RETURN_ARG(QRectF, r), Q_ARG(int, int(item->property("text").toString().indexOf(text) + text.size() / 2)));
                out = item->mapToScene(r.center() + QPointF(1, 0));
                return;
            }
            if (item->inherits("QQuickTextEdit")) {
                QString shown;
                const int length = item->property("length").toInt();
                QMetaObject::invokeMethod(item, "getText", Q_RETURN_ARG(QString, shown), Q_ARG(int, 0), Q_ARG(int, length));
                const int at = int(shown.indexOf(text));
                if (at >= 0) {
                    QRectF r;
                    QMetaObject::invokeMethod(item, "positionToRectangle", Q_RETURN_ARG(QRectF, r), Q_ARG(int, at + int(text.size()) / 2));
                    out = item->mapToScene(r.center() + QPointF(1, 0));
                    return;
                }
            }
            for (QQuickItem *child : item->childItems()) {
                walk(child);
            }
        };
        walk(m_window->contentItem());
        return out;
    }

    /// The texts on the screen, top to bottom.
    QStringList shown() const
    {
        QList<std::pair<QPointF, QString>> texts;
        const std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (!item->isVisible()) {
                return;
            }
            if (item->inherits("QQuickTextEdit")) {
                QString text;
                QMetaObject::invokeMethod(item, "getText", Q_RETURN_ARG(QString, text), Q_ARG(int, 0), Q_ARG(int, item->property("length").toInt()));
                const QPointF at = item->mapToScene({});
                texts.append({QPointF(at.y(), at.x()), text});
            }
            for (QQuickItem *child : item->childItems()) {
                walk(child);
            }
        };
        walk(m_window->contentItem());
        std::ranges::stable_sort(texts, [](const auto &a, const auto &b) {
            return std::pair(a.first.x(), a.first.y()) < std::pair(b.first.x(), b.first.y());
        });
        QStringList out;
        for (const auto &[at, text] : std::as_const(texts)) {
            out << text;
        }
        return out;
    }

    /// Opens every toggle, to see what is in them.
    void unfold(TreeItem *block)
    {
        if (block->isCallout() && block->folded()) {
            model()->setFolded(block, false);
        }
        const auto children = block->children();
        for (TreeItem *child : children) {
            unfold(child);
        }
    }

    /// The BlockView.
    QQuickItem *view() const
    {
        QQuickItem *item = m_window->findChild<QQuickItem *>(u"noteBlocks"_s);
        while (item && !item->property("kbAnchor").isValid()) {
            item = item->parentItem();
        }
        return item;
    }
    qreal scrolled() const
    {
        return m_window->findChild<QQuickItem *>(u"noteBlocks"_s)->property("contentY").toReal();
    }

    static void notes()
    {
        QTest::addColumn<QString>("note");
        QTest::newRow("text and lists") << u"# Title one\n\nAlpha beta\n\n- one two\n- three\n  - four five\n- six\n\nGamma `code` delta\n\n1. first\n2. second\n\n- [ ] task\n- [x] done\n\n## Head two\n\nLast line\n"_s;
        QTest::newRow("quotes and toggles") << u"Start here\n\n> quote me\n>\n> more words\n\n> [!NOTE]\n> callout text\n> \n> - in it\n\n> [!toggle]+ open one\n> inside\n\n> [!toggle]- folded one\n> hidden\n\nEnd *here* now\n"_s;
        QTest::newRow("objects") << u"Start here\n\n```\ncode one\ncode two\n```\n\nBetween\n\n| aa | bb |\n| :--- | :--- |\n| cc | dd |\n\nUnder it\n\n---\n\nEnd here\n"_s;
        QTest::newRow("formats") << u"Start **bold** and *slanted* words\n\nA [link](https://example.com/a) in it\n\n- `code` first\n- last `code`\n\n- [x] **done** ~~gone~~\n\nA line that is long enough to wrap, more than once at this width of the window, with a few **bold words** in the middle of it and some `code there` too, and then it goes on for a while until it is on the third line of the paragraph.\n\n### Third *one*\n\nEnd here\n"_s;
        QTest::newRow("review") << u"Start here\n\nThe {--old--}{#s1}{++new++}{#s1} plan\n\n- one {==noted==}{#c1} two\n- three\n\n{==All of it==}{#c2}\n\nEnd here\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[{\"author\":\"A\",\"text\":\"x\"}]},\"c2\":{\"posts\":[{\"author\":\"A\",\"text\":\"y\"}]}},\"suggestions\":{\"s1\":{\"author\":\"A\"}}} -->\n"_s;
        QTest::newRow("colors") << u"Start <span style=\"color:red\">here</span>\n\n<span style=\"color:red\">Alpha **bold** in</span> <span style=\"background-color:yellow\">it</span>\n\n- one <span style=\"background-color:yellow\">two</span>\n- <span style=\"color:red\">three</span>\n  - four\n\n## <span style=\"color:red\">Head</span> two\n\n| aa | <span style=\"color:red\">bb</span> |\n| :--- | :--- |\n| cc | dd |\n\n> more <span style=\"color:red\">words</span>\n\nEnd <span style=\"color:red\">he</span>re\n"_s;
        QTest::newRow("cards") << u"Start here\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nBetween\n\n[📎 a.pdf](a.pdf)\n\nUnder it\n\n1. first\n2. second\n\n   more of it\n3. third\n\nEnd here\n"_s;
        QTest::newRow("mixed") << u"# Title one\n\nStart 😀 here now\n\n- [ ] open task\n  - [x] inside done\n- three\n\n  more of it\n\n> - quote one\n> - second\n\n---\n\n<!-- marknote-db {\"columns\":{\"Name\":{\"type\":\"text\"}},\"view\":{}} -->\n| Name |\n| --- |\n| cell |\n\nBetween\n\n### Third\n\nLast line  \nwith four\n"_s;
    }

    /// Without what is written differently for the same text.
    static QString canonical(QString text)
    {
        static const QRegularExpression escapes(u"\\\\(?=\\S)"_s);
        static const QRegularExpression spaces(u"[ \\t]+"_s);
        static const QRegularExpression atEnds(u" *\\n *"_s);
        static const QRegularExpression quoteLines(u"\\n(> ?)+(?=\\n|$)"_s);
        static const QRegularExpression emptyCode(u"(?<=[^\\n`])```$"_s, QRegularExpression::MultilineOption);
        text.replace(emptyCode, u"\n```"_s);
        text.remove(escapes);
        text.replace(spaces, u" "_s);
        text.replace(quoteLines, u"\n"_s);
        text.replace(atEnds, u"\n"_s);
        static const QRegularExpression newlines(u"\\n+"_s);
        text.replace(newlines, u"\n"_s);
        return text.trimmed();
    }

    static QString letters(const QString &text)
    {
        static const QRegularExpression markup(u"\\[!\\w+\\]|\\[[ x]\\]|\\d+\\.(?= |$)|:---|[^\\w]"_s, QRegularExpression::MultilineOption);
        // (Sorted: what an item holds stays with its first half when it is split.)
        QString out = Colors::withoutColors(text).remove(markup);
        std::ranges::sort(out);
        return out;
    }

    /// Plays keys in a note and checks what each does. Returns what is wrong, if anything.
    QString play(const QString &note, const QStringList &steps)
    {
        model()->clearSelection();
        model()->clearFocus();
        QGuiApplication::clipboard()->setText(u"pasted"_s);
        model()->setDocument(TreeItem::parseMarkdown(note, QString()));
        auto *typeAhead = m_window->findChild<TypeAhead *>();
        typeAhead->setWindow(nullptr); // (what an earlier try left there)
        typeAhead->setWindow(m_window);
        settle();
        s_complaints.clear();
        const auto oneLine = [](QString text) {
            return text.replace(u'\n', u"\\n"_s);
        };
        QString before = state();
        const QString original = canonical(note);
        QStringList seen{original};
        static const QRegularExpression span(u"[«‹]([^»›]*)[»›]"_s);
        for (const QString &step : steps) {
            if (!isThere(step)) {
                continue;
            }
            const QString was = withoutMarks(before);
            const bool blocks = model()->hasSelection();
            const QString chosen = m_manager.blocksToMarkdown(model()->selectedBlocks());
            const bool couldUndo = m_manager.canUndo();
            const int blocksBefore = model()->rootItem()->childCount(); // (an empty one more or less is not seen in the text)
            const bool couldRedo = m_manager.canRedo();
            const bool caret = field() && !blocks;
            // What is copied is what the note says there.
            const auto chosenBlocks = model()->selectedBlocks();
            const bool oneLevel = std::ranges::all_of(chosenBlocks, [&](TreeItem *block) {
                bool quoted = false; // (also a list in a quote)
                for (TreeItem *at = block->parent(); at; at = at->parent()) {
                    quoted = quoted || at->type() == MDOptions::ElementType::Blockquote;
                }
                return block->parent() == chosenBlocks.first()->parent() && (chosenBlocks.size() == 1 || !quoted);
            });
            const auto text = [](const QString &md) { // (of blocks of several levels or in a quote: without their indentation and marks)
                return QString(md)
                    .remove(QRegularExpression(u"\\[!\\w+\\]"_s))
                    .remove(QRegularExpression(u"[\\W_]+"_s, QRegularExpression::UseUnicodePropertiesOption));
            };
            if (blocks && !(oneLevel ? canonical(was).contains(canonical(chosen)) : text(was).contains(text(chosen)))) {
                return u"(copying gives other text)\n   note   %1\n   copied %2"_s.arg(oneLine(was), oneLine(chosen));
            }
            const QString chars = field() ? field()->property("selectedText").toString() : QString();
            const QString clip = QGuiApplication::clipboard()->text();
            const QString typed = field() ? field()->property("text").toString() : QString();
            for (const QString &part : step.split(u", "_s)) {
                press(part);
            }
            const QString after = state();
            const QString now = withoutMarks(after);
            const QString told = u"%1\n   before %2\n   after  %3"_s.arg(step, oneLine(before), oneLine(after));
            const auto selection = span.match(before);
            // (With one tag of a color selected and not the other, what is left is more than the note without it.)
            const bool wholeTags = selection.captured().count(u"<span"_s) == selection.captured().count(u"</span"_s);
            const int at = int(before.indexOf(Caret));
            const bool mapped = at >= 0 || selection.hasMatch();
            QString wrong;
            const auto expect = [&](const QString &wanted) {
                // (Where the caret is in text that is not written, blanks at a line's start, cannot be told.)
                const bool untold = after.contains(u"\n(caret in: "_s) || wanted.contains(QRegularExpression(u"^[-> ]*‸ *$"_s, QRegularExpression::MultilineOption));
                if (untold ? letters(now) != letters(withoutMarks(wanted)) : canonical(after) != canonical(wanted)) {
                    wrong = u"wanted "_s + oneLine(wanted);
                }
            };
            const auto same = [&](const QString &a, const QString &b, const QString &why) {
                if (a != b) {
                    wrong = why;
                }
            };
            if (step == u"ctrl+Z"_s || step == u"ctrl+shift+Z"_s) {
                if (!seen.contains(canonical(now))) {
                    wrong = u"(a note that never was)"_s;
                } else if ((step == u"ctrl+Z"_s ? couldUndo : couldRedo) && now == was && blocksBefore == model()->rootItem()->childCount() && (!field() || field()->property("text").toString() == typed)) {
                    wrong = u"(nothing undone)"_s;
                }
            } else if ((note.contains(u"{#"_s) || was.contains(u"<span"_s) || now.contains(u"<span"_s)) && (step.startsWith(u"type "_s) || step.contains(u"Return"_s) || step.contains(u"Delete"_s) || step.contains(u"Backspace"_s))) {
                // (Edits go around the marks of comments, suggestions and colours: reviewtest has what they do.)
            } else if (step.startsWith(u"type "_s) && mapped && !blocks) {
                const QString letter = step.mid(5) + Caret;
                expect(selection.hasMatch() ? QString(before).replace(span, letter) : QString(before).replace(Caret, letter));
            } else if ((step == u"Backspace"_s || step == u"Delete"_s || step == u"ctrl+Backspace"_s) && selection.hasMatch()) {
                expect(QString(before).replace(span, QString(Caret)));
            } else if (step == u"Backspace"_s && at > 0 && before.at(at - 1).isLetter() && !blocks) {
                expect(QString(before).remove(at - 1, 1));
            } else if (step == u"Delete"_s && at >= 0 && at + 1 < before.size() && before.at(at + 1).isLetter() && !blocks) {
                expect(QString(before).remove(at + 1, 1));
            } else if (step == u"Backspace"_s || step == u"Delete"_s || step.startsWith(u"type "_s)) {
                // Next to a block's edge, or over whole blocks.
                if (blocks) {
                    if (letters(now).size() < letters(was).size() - letters(chosen).size()) {
                        wrong = u"(more is gone than was selected)"_s;
                    }
                } else if (mapped && letters(chosen).isEmpty()) {
                    same(letters(now), letters(was), u"(the letters changed)"_s);
                }
            } else if (step == u"ctrl+V"_s) {
                // (In code and in what is no text there is less, or the same letters as markup.)
                if ((mapped || blocks) && wholeTags && !note.contains(u"{#"_s)) {
                    const QString left = blocks ? QString() : letters(QString(before).remove(span));
                    if (!blocks) {
                        same(letters(now), letters(left + clip), u"(other letters than pasted)"_s);
                    }
                }
            } else if (step == u"ctrl+X"_s) {
                if (!blocks && mapped && wholeTags && !note.contains(u"{#"_s)) {
                    same(letters(now), letters(QString(before).remove(span)), u"(other letters than cut)"_s);
                }
            } else if (step == u"join"_s) {
                same(letters(now), letters(was), u"(the letters changed)"_s);
            } else if (step.startsWith(u"block color"_s)) {
                same(letters(now), letters(was), u"(the letters changed)"_s);
            } else if (step.startsWith(u"block case"_s)) {
                same(letters(now.toLower()), letters(was.toLower()), u"(the letters changed)"_s);
            } else if (step == u"block up"_s || step == u"block down"_s) {
                same(letters(now), letters(was), u"(the letters changed)"_s);
            } else if (step.startsWith(u"turn "_s)) {
                static const QRegularExpression marker(uR"(\[!\w+\][+-]?)"_s);
                same(letters(QString(now).remove(marker)), letters(QString(was).remove(marker)), u"(the letters changed)"_s);
            } else if (step == u"block copy"_s || step == u"block del"_s) {
                if (step == u"block copy"_s ? letters(now).size() < letters(was).size() : letters(now).size() > letters(was).size()) {
                    wrong = u"(more or less than that)"_s;
                }
            } else if (step == u"ctrl+Backspace"_s) {
            } else if (step.contains(u"Return"_s) && !mapped && !chars.isEmpty()) {
                // (Over a selection that cannot be told in the note.)
            } else if (step.contains(u"Return"_s)) {
                same(letters(now), letters(selection.hasMatch() ? QString(before).remove(span) : was), u"(the letters changed)"_s);
            } else if (step.contains(u"Tab"_s)) {
                same(letters(now), letters(was), u"(the letters changed)"_s);
            } else {
                same(canonical(now), canonical(was), u"(the note changed)"_s);
            }
            // (Tab in an item of a to-do block goes on to its date.)
            if (caret && !field() && !model()->hasSelection() && !(step.endsWith(u"Tab"_s) && before.contains(u"\n(caret in: "_s))) {
                wrong = u"(the caret is gone)"_s;
            }
            if (m_window->findChild<TypeAhead *>()->held() > 0) {
                settle(50);
                if (const int held = m_window->findChild<TypeAhead *>()->held()) {
                    wrong = u"(%1 keys are kept waiting)"_s.arg(held);
                }
            }
            if (!s_complaints.isEmpty()) {
                wrong = u"QML: "_s + std::exchange(s_complaints, {}).join(u'\n');
            }
            if (!wrong.isEmpty()) {
                return told + u"\n   "_s + wrong;
            }
            seen << canonical(now);
            before = after;
        }
        // What is shown is what the note says.
        model()->clearSelection();
        model()->clearFocus();
        view()->forceActiveFocus();
        settle(20);
        const QString final = model()->toMarkdown();
        unfold(model()->rootItem());
        settle(20);
        const QStringList screen = shown();
        QStringList back{oneLine(canonical(final))};
        while (m_manager.canUndo() && back.size() < 200) {
            m_manager.undo();
            back << oneLine(canonical(model()->toMarkdown()));
        }
        settle();
        if (canonical(model()->toMarkdown()) != original) {
            return u"undone to\n   "_s + back.join(u"\n   "_s);
        }
        for (int i = 1; i < back.size(); ++i) {
            m_manager.redo();
        }
        settle();
        if (canonical(model()->toMarkdown()) != canonical(final)) {
            return u"final    "_s + oneLine(canonical(final)) + u"\n   redone to "_s + oneLine(canonical(model()->toMarkdown()));
        }
        model()->clearFocus();
        model()->setDocument(TreeItem::parseMarkdown(final, QString()));
        settle(100);
        const auto words = [](const QStringList &texts) {
            static const QRegularExpression spaces(u"[\\s\u2028\u2029\u00a0]+"_s);
            // (A field with several paragraphs shows them as one text; what is folded is somewhere below.)
            QStringList out = texts.join(u' ').replace(spaces, u" "_s).split(u' ', Qt::SkipEmptyParts);
            out.sort();
            return out.join(u' ');
        };
        unfold(model()->rootItem());
        settle(20);
        const QString opened = words(shown());
        s_complaints.clear();
        if (words(screen) != opened) {
            return u"final  "_s + oneLine(final) + u"\n   shown  "_s + words(screen) + u"\n   opened "_s + opened;
        }
        return {};
    }

    /// The note after the same keys, each pressed before the window is laid out after the one before (or in time).
    QString pressed(const QString &note, const QStringList &steps, bool fast)
    {
        model()->clearSelection();
        model()->clearFocus();
        model()->setDocument(TreeItem::parseMarkdown(note, QString()));
        settle();
        for (qsizetype i = 0; i < steps.size(); ++i) {
            if (isThere(steps.at(i))) {
                press((fast && i > 0 ? u"~"_s : QString()) + steps.at(i));
            }
        }
        settle(50);
        const QString out = state();
        s_complaints.clear();
        return canonical(out);
    }

    static void fail(const QString &why)
    {
        QTest::qFail(qPrintable(why), __FILE__, __LINE__);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        qInstallMessageHandler(messages);
        qmlRegisterUncreatableType<TreeItem>("org.kde.marknote", 1, 0, "TreeItem", u"made by the model"_s);
        qmlRegisterSingletonInstance<CommandManager>("org.kde.marknote", 1, 0, "CommandManager", &m_manager);
        m_engine.reset(new QQmlApplicationEngine);
        KLocalization::setupLocalizedContext(m_engine.get());
        m_engine->addImageProvider(u"mermaid"_s, new MermaidImageProvider());
        m_engine->addImageProvider(u"math"_s, new MathImageProvider());
        m_engine->rootContext()->setContextProperty(u"appFontList"_s, QStringList());
        m_engine->loadData(R"(
import QtQuick
import QtQuick.Controls
import org.kde.marknote

ApplicationWindow {
    width: 900
    height: 1000
    visible: true
    property alias handler: documentHandler
    function showPassiveNotification(text) {}
    RichDocumentHandler {
        id: documentHandler
        commandManager: CommandManager
        onTreeModelChanged: CommandManager.setModel(documentHandler.treeModel)
    }
    BlockView {
        richDocumentHandler: documentHandler
        tocPinned: false
    }
}
)");
        QVERIFY(!m_engine->rootObjects().isEmpty());
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        m_handler = m_window->property("handler").value<RichDocumentHandler *>();
        QVERIFY(m_handler);
        const QString path = m_dir.filePath(u"Note.md"_s);
        QFile f(path);
        QVERIFY(f.open(QFile::WriteOnly));
        f.write("Start\n");
        f.close();
        m_handler->load(QUrl::fromLocalFile(path));
        QTRY_VERIFY(model() && model()->isLoaded());
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        s_complaints.clear();
    }

    void cleanup()
    {
        const QStringList complaints = std::exchange(s_complaints, {});
        QVERIFY2(complaints.isEmpty(), qPrintable(complaints.join(u'\n')));
    }

    void cleanupTestCase()
    {
        m_engine.reset();
    }

    void keys_data()
    {
        QTest::addColumn<QString>("note");
        QTest::addColumn<QString>("steps"); ///< separated by ", "
        QTest::addColumn<QString>("after");
        const auto row = [](const char *name, const QString &note, const QString &steps, const QString &after) {
            QTest::newRow(name) << note << steps << after;
        };
        // Backspace and Delete over a selection made backwards (the caret is at the start of the text).
        row("backspace", u"- item\n\n‹STOPPED at 3.3.›\n\nEnd"_s, u"Backspace"_s, u"- item\n\n‸\n\nEnd"_s);
        row("backspace: then elsewhere", u"- item\n\n‹STOPPED at 3.3.›\n\nEnd"_s, u"Backspace, click End, wait 600"_s, u"- item\n\n\n\nE‸nd"_s);
        row("backspace: then undo", u"- item\n\n‹STOPPED at 3.3.›\n\nEnd"_s, u"Backspace, wait 600, ctrl+Z"_s, u"- item\n\n‸STOPPED at 3.3.\n\nEnd"_s);
        row("backspace: with Shift+Home", u"One\n\nTwo three‸"_s, u"shift+Home, Backspace"_s, u"One\n\n‸"_s);
        row("backspace: of a line just typed", u"- item‸\n\nEnd"_s, u"Return, Return, type Stop, shift+Home, Backspace, click End"_s, u"- item\n\n\n\nE‸nd"_s);
        row("backspace: with another window in between", u"One\n\nTwo three‸"_s, u"shift+Home, away, back, Backspace"_s, u"One\n\n‸"_s);
        row("backspace: selected forwards", u"- item\n\n«STOPPED at 3.3.»\n\nEnd"_s, u"Backspace"_s, u"- item\n\n‸\n\nEnd"_s);
        row("backspace: part of a line", u"One\n\n‹Two ›three"_s, u"Backspace"_s, u"One\n\n‸three"_s);
        row("backspace: twice", u"One\n\n‹Two›\n\nThree"_s, u"Backspace, Backspace"_s, u"One‸\n\nThree"_s);
        row("delete", u"One\n\n‹Two›\n\nThree"_s, u"Delete"_s, u"One\n\n‸\n\nThree"_s);
        row("delete: up to the end", u"One «two»\n\nThree"_s, u"Delete"_s, u"One ‸\n\nThree"_s);
        row("ctrl+backspace", u"One\n\n‹Two three›\n\nThree"_s, u"ctrl+Backspace"_s, u"One\n\n‸\n\nThree"_s);
        row("shift+backspace", u"One\n\n‹Two three›\n\nThree"_s, u"shift+Backspace"_s, u"One\n\n‸\n\nThree"_s);
        row("backspace: list item", u"- one\n- ‹two›\n- three"_s, u"Backspace"_s, u"- one\n- ‸\n- three"_s);
        row("backspace: checklist item", u"- [ ] one\n- [x] ‹two›"_s, u"Backspace"_s, u"- [ ] one\n- [x] ‸"_s);
        row("backspace: quote", u"> ‹One ›two\n>\n> three"_s, u"Backspace"_s, u"> ‸two\n>\n> three"_s);
        row("backspace: callout", u"> [!NOTE]\n> ‹One ›two"_s, u"Backspace"_s, u"> [!NOTE]\n> ‸two"_s);
        row("backspace: title of a toggle", u"> [!toggle]- ‹One ›two\n> three"_s, u"Backspace"_s, u"> [!toggle]- ‸two\n> three"_s);
        row("backspace: heading, its text", u"One\n\n## Two‸"_s, u"shift+Home, Backspace, type x"_s, u"One\n\n## x‸"_s);
        // A block that Backspace or Delete selected next to the text is for the next one of these, not for one after something else.
        row("divider: selected, and deleted", u"One\n\n---\n\n‸Two"_s, u"Backspace, Backspace"_s, u"One\n\n‸Two"_s);
        row("divider: selected, then typed beside it", u"One\n\n---\n\n‸Two"_s, u"Backspace, type xy, Backspace"_s, u"One\n\n---\n\nx‸Two"_s);
        row("divider: selected, then the caret moved", u"One\n\n---\n\n‸Two"_s, u"Backspace, End, Backspace"_s, u"One\n\n---\n\nTw‸"_s);
        row("divider: selected, then all of the text", u"One\n\n---\n\n‸Two"_s, u"Backspace, ctrl+A, type y, Backspace"_s, u"One\n\n---\n\n‸"_s);
        row("divider: selected, and cut", u"One\n\n---\n\n‸Two"_s, u"Backspace, ctrl+X"_s, u"One\n\n‸Two"_s);
        row("divider: selected, and copied", u"One\n\n---\n\nTwo‸\n\nThree"_s, u"Home, Backspace, ctrl+C, End, Return, ctrl+V"_s, u"One\n\n---\n\nTwo\n\n---\n\n‸Three"_s);
        row("divider: selected, copied in place, then typed beside it", u"One\n\n---\n\n‸Two"_s, u"Backspace, block copy, type xy"_s, u"One\n\n---\n\n---\n\nxy‸Two"_s);
        row("divider: pasted at the end", u"One\n\n---\n\nTwo‸"_s, u"Home, Backspace, ctrl+C, End, Return, ctrl+V, type x"_s, u"One\n\n---\n\nTwo\n\n---\n\nx‸"_s);
        row("divider: pasted at the end, and undone", u"One\n\n---\n\nTwo‸"_s, u"Home, Backspace, ctrl+C, End, Return, ctrl+V, ctrl+Z"_s, u"One\n\n---\n\nTwo\n\n‸"_s);
        row("blocks pasted over others", u"One‸\n\nTwo\n\nThree\n\nFour"_s, u"shift+Down, shift+Down, ctrl+C, click Three, shift+Down, shift+Down, ctrl+V, type x"_s, u"One\n\nTwo\n\nOne\n\nTwo\n\nThreex‸"_s);
        row("table: selected, then typed beside it", u"One‸\n\n| a | b |\n| :--- | :--- |\n| c | d |\n\nTwo"_s, u"Delete, type x, Backspace, type y, Delete"_s, u"Oney‸\n\n| a | b |\n| :--- | :--- |\n| c | d |\n\nTwo"_s);
        // Typing over a selection.
        row("type over: backwards", u"One\n\n‹Two› three"_s, u"type x"_s, u"One\n\nx‸ three"_s);
        row("type over: forwards", u"One\n\n«Two» three"_s, u"type x"_s, u"One\n\nx‸ three"_s);
        row("type over: a space", u"One a‹Two›b"_s, u"type  "_s, u"One a ‸b"_s);
        row("type over: a space where a dash begins the line", u"One\n\n(‹- Two›) three"_s, u"type  "_s, u"One\n\n( ‸) three"_s);
        row("type over: a heading", u"## One‸"_s, u"ctrl+A, type x"_s, u"## x‸"_s);
        // Enter.
        row("enter", u"One‸ two"_s, u"Return"_s, u"One\n\n‸two"_s);
        row("enter: over a selection", u"One« two» three"_s, u"Return"_s, u"One\n\n‸three"_s);
        row("enter: over one made backwards", u"One‹ two› three"_s, u"Return"_s, u"One\n\n‸three"_s);
        row("enter: over all of a paragraph", u"One\n\n«Two»\n\nThree"_s, u"Return"_s, u"One\n\n\n\n‸\n\nThree"_s);
        row("enter: over a selection, undone", u"One «two» three"_s, u"Return, wait 600, ctrl+Z"_s, u"One two‸ three"_s);
        row("enter: list, over a selection", u"- One« two» three"_s, u"Return"_s, u"- One\n- ‸three"_s);
        row("enter: list, over all", u"- One\n- «two»"_s, u"Return"_s, u"- One\n- \n- ‸"_s);
        row("enter: list, an empty item", u"- One\n- two‸"_s, u"Return, Return"_s, u"- One\n- two\n\n‸"_s);
        row("enter: quote, over a selection", u"> One« two» three"_s, u"Return"_s, u"> One\n>\n> ‸three"_s);
        row("enter: title, over a selection", u"> [!toggle]+ One «two» three\n> body"_s, u"Return"_s, u"> [!toggle]+ One\n> ‸three\n>\n> body"_s);
        row("shift+enter: over a selection", u"One «two» three"_s, u"shift+Return"_s, u"One  \n‸ three"_s);
        row("keys at once: each where the caret is by then", u"Title\n\nGam‸ma\n\n1. first"_s, u"~type y, ~Return, ~Down, ~Up, ~Backspace, wait 60"_s, u"Title\n\nGamy‸ma\n\n1. first"_s);
        row("tab: then type at once", u"- one\n- tw‸o"_s, u"~Tab, ~type xy, wait 60"_s, u"- one\n  - twxy‸o"_s);
        row("enter: then type at once", u"One‸"_s, u"~Return, ~type two"_s, u"One\n\ntwo‸"_s);
        // Joining blocks.
        row("backspace: joins", u"One\n\n‸Two"_s, u"Backspace"_s, u"One‸Two"_s);
        row("backspace: joins a list item", u"- one\n- two\n\n‸Three\n\nEnd"_s, u"Backspace"_s, u"- one\n- two‸Three\n\nEnd"_s);
        row("backspace: joins, then elsewhere", u"- one\n- two\n\n‸Three\n\nEnd"_s, u"Backspace, click End, wait 600"_s, u"- one\n- twoThree\n\nE‸nd"_s);
        row("backspace: joins, then types", u"- one\n\n‸Three\n\nEnd"_s, u"Backspace, type xy, click End, wait 600"_s, u"- onexyThree\n\nE‸nd"_s);
        row("backspace: joins, undone", u"- one\n\n‸Three\n\nEnd"_s, u"Backspace, wait 600, ctrl+Z"_s, u"- one\n\n‸Three\n\nEnd"_s);
        row("backspace: joins a line just typed", u"- one\n\nTh‸\n\nEnd"_s, u"type ree, Home, Backspace, click End"_s, u"- oneThree\n\nE‸nd"_s);
        row("backspace: joins a line with code in it", u"- a `b` c\n\n‸Two\n\nEnd"_s, u"Backspace"_s, u"- a `b` c‸Two\n\nEnd"_s);
        row("backspace: joins a line that ends in code", u"a `b`\n\n‸Two\n\nEnd"_s, u"Backspace, click End"_s, u"a `b`Two\n\nE‸nd"_s);
        row("backspace: a list item leaves its list", u"- ‸one\n- two"_s, u"Backspace"_s, u"‸one\n\n- two"_s);
        row("backspace: a nested list item goes out one level", u"- one\n  - ‸two\n  - three"_s, u"Backspace"_s, u"- one\n- ‸two\n  - three"_s);
        row("backspace: a heading becomes text", u"One\n\n## ‸Two"_s, u"Backspace"_s, u"One\n\n‸Two"_s);
        row("backspace: a heading below an empty line", u"One‸\n\n## Two"_s, u"Return, Down, Home, Backspace"_s, u"One\n\n‸## Two"_s);
        row("backspace: below a table", u"| a | b |\n| :--- | :--- |\n| c | d |\n\n‸Two\n\nEnd"_s, u"Backspace"_s, u"| a | b |\n| :--- | :--- |\n| c | d |\n\n‸Two\n\nEnd"_s);
        row("backspace: twice below a table", u"| a | b |\n| :--- | :--- |\n| c | d |\n\n‸Two\n\nEnd"_s, u"Backspace, Backspace"_s, u"‸Two\n\nEnd"_s);
        row("backspace: below code", u"```\ncode\n```\n\n‸Two\n\nEnd"_s, u"Backspace"_s, u"```\ncode\n```\n\n‸Two\n\nEnd"_s);
        row("backspace: an empty line below code", u"```\ncode\n```\n\nT‸\n\nEnd"_s, u"Backspace, Backspace, type x"_s, u"```\ncodex‸\n```\n\nEnd"_s);
        row("backspace: below a line", u"One\n\n---\n\n‸Two"_s, u"Backspace"_s, u"One\n\n---\n\n‸Two"_s);
        row("backspace: twice below a line", u"One\n\n---\n\n‸Two"_s, u"Backspace, Backspace"_s, u"One\n\n‸Two"_s);
        row("backspace: at the start of the note", u"‸One\n\nTwo"_s, u"Backspace"_s, u"‸One\n\nTwo"_s);
        row("delete: joins", u"One‸\n\nTwo\n\nEnd"_s, u"Delete, click End, wait 600"_s, u"OneTwo\n\nE‸nd"_s);
        row("delete: joins, with code in it", u"a `b` c‸\n\nTwo\n\nEnd"_s, u"Delete"_s, u"a `b` c‸Two\n\nEnd"_s);
        row("delete: joins a heading", u"One‸\n\n## Two"_s, u"Delete"_s, u"One‸Two"_s);
        row("delete: above a table", u"One‸\n\n| a | b |\n| :--- | :--- |\n| c | d |"_s, u"Delete"_s, u"One‸\n\n| a | b |\n| :--- | :--- |\n| c | d |"_s);
        row("delete: above a line", u"One‸\n\n---\n\nTwo"_s, u"Delete, Delete"_s, u"One‸\n\nTwo"_s);
        row("backspace: empty code", u"```\nc‸\n```\n\nEnd"_s, u"Backspace, Backspace, type x"_s, u"x‸\n\nEnd"_s);
        // Arrow keys.
        row("left: from a selection", u"One\n\n‹Two› three"_s, u"Left"_s, u"One\n\n‸Two three"_s);
        row("right: from a selection", u"One «two»\n\nThree"_s, u"Right"_s, u"One two‸\n\nThree"_s);
        row("left: at the start", u"One\n\n‸Two"_s, u"Left"_s, u"One‸\n\nTwo"_s);
        row("right: at the end", u"One‸\n\nTwo"_s, u"Right"_s, u"One\n\n‸Two"_s);
        row("right: at the end, with code in it", u"a `b` c‸\n\nTwo"_s, u"Right"_s, u"a `b` c\n\n‸Two"_s);
        row("down: with code in it", u"a `b` c‸\n\nTwo"_s, u"Down, End, type x"_s, u"a `b` c\n\nTwox‸"_s);
        row("up: to a line with code in it", u"a `b` c\n\nTwo‸"_s, u"Up, End, type x"_s, u"a `b` cx‸\n\nTwo"_s);
        row("shift+left: one letter", u"One\n\nT‸wo"_s, u"shift+Left"_s, u"One\n\n‹T›wo"_s);
        row("down: keeps its place past a short line", u"One two three four‸\n\nab\n\nOne two three four five"_s, u"Down, Down"_s, u"One two three four\n\nab\n\nOne two three four‸ five"_s);
        row("up: keeps its place past a short line", u"One two three four five\n\nab\n\nOne two three four‸"_s, u"Up, Up"_s, u"One two three four‸ five\n\nab\n\nOne two three four"_s);
        row("up: into a heading", u"## Two\n\nT‸wo"_s, u"Up, type x"_s, u"## Tx‸wo\n\nTwo"_s);
        row("table: down and up", u"| a | b |\n| :--- | :--- |\n| cc | d |\n\n‸Two"_s, u"Up, type x, Down, Home, type y"_s, u"| a | b |\n| :--- | :--- |\n| cc | dx |\n\ny‸Two"_s);
        row("code: down and up", u"One\n\n```\na\nb\n```\n\nT‸wo"_s, u"Up, Up, Up, End, type x"_s, u"Onex‸\n\n```\na\nb\n```\n\nTwo"_s);
        row("window: the caret stays", u"One two three‸"_s, u"Home, Right, away, back, type x"_s, u"Ox‸ne two three"_s);
        // Undo.
        row("undo typing", u"One‸"_s, u"type  two, wait 600, ctrl+Z"_s, u"One‸"_s);
        row("undo typing elsewhere", u"One two‸"_s, u"type x, wait 600, Home, type y, wait 600, ctrl+Z"_s, u"‸One twox"_s);
        row("undo a split", u"One‸ two"_s, u"Return, wait 600, ctrl+Z"_s, u"One‸ two"_s);
        row("undo deleting a selection", u"One «two» three"_s, u"Backspace, wait 600, ctrl+Z"_s, u"One two‸ three"_s);
        row("undo and redo", u"- one\n\n‹Two›\n\nEnd"_s, u"Backspace, wait 600, ctrl+Z, ctrl+shift+Z"_s, u"- one\n\n‸\n\nEnd"_s);
        row("undo: each step does something", u"One\n\n‸Two"_s, u"Backspace, wait 600, click One, wait 600, ctrl+Z"_s, u"One\n\n‸Two"_s);
        // Tab.
        row("tab: at the start of a line", u"One\n\n‸Two"_s, u"Tab, type x, click One"_s, u"O‸ne\n\nxTwo"_s);
        row("tab: over a selection", u"One «two» three"_s, u"Tab"_s, u"One «two» three"_s);
        row("tab: list item", u"- one\n- t‸wo"_s, u"Tab"_s, u"- one\n  - t‸wo"_s);
        row("shift+tab: list item", u"- one\n  - t‸wo"_s, u"shift+Tab"_s, u"- one\n- t‸wo"_s);
        row("shift+tab: text", u"One\n\nTw‸o"_s, u"shift+Tab, type x"_s, u"One\n\nTwx‸o"_s);
        row("code: a fence in it", u"```\na‸\n```\n\nEnd"_s, u"Return, type ```, Return, type b"_s, u"````\na\n```\nb‸\n````\n\nEnd"_s);
        row("code: a fence in it, and no more", u"```\na‸\n```\n\nEnd"_s, u"Return, type ````, Backspace, Backspace, Backspace, Backspace, type b"_s, u"```\na\nb‸\n```\n\nEnd"_s);
        // From the "/" menu: typing goes on in the new block, or below it.
        row("make: code", u"One‸\n\nEnd"_s, u"Return, make ```|n|n```, type x"_s, u"One\n\n```\nx‸\n```\n\nEnd"_s);
        row("make: a table", u"One‸\n\nEnd"_s, u"Return, make | a | b ||n| --- | --- ||n|  |  |, End, type x"_s, u"One\n\n| ax | b |\n| :--- | :--- |\n|  |  |\n\nEnd\n(caret in: ax)"_s);
        row("make: a line", u"One‸\n\nEnd"_s, u"Return, make ---, type x"_s, u"One\n\n---\n\nx‸\n\nEnd"_s);
        row("make: a line, undone", u"One‸\n\nEnd"_s, u"Return, make ---, ctrl+Z, type x"_s, u"One\n\nx‸\n\nEnd"_s);
        row("make: a to-do block", u"One‸\n\nEnd"_s, u"Return, make to-do, type x, wait 700"_s, u"One\n\n<!-- marknote-todo -->\n- [ ] x\n\nEnd\n(caret in: x)"_s);
        row("make: a database", u"One‸\n\nEnd"_s, u"Return, make database, type x, Tab, wait 100"_s, u"One\n\n"_s + DatabaseHelper().newBlock().replace(u"|  |  |  |"_s, u"| x |  |  |"_s) + u"\n\nEnd"_s);
        row("tab: code lines", u"```\na\nb\nc‸\n```"_s, u"shift+Up, Tab"_s, u"```\na\n«\tb\n\tc»\n```"_s);
        row("shift+tab: code", u"```\na\n\tbc‸\n```"_s, u"shift+Tab"_s, u"```\na\nbc‸\n```"_s);
        row("spaces before a line", u"One‸"_s, u"Return, type      x, click One"_s, u"O‸ne\n\nx"_s);
        // The ids of comments and suggestions in a heading are no labels of it.
        row("review marks in headings", u"# T{++x++}{#s1}itle\n\n## {==One==}{#c1} two\n\n> [!toggle]+ ## A {--b--}{#s2} c\n> d\n\nEnd‸"_s, u"click End, type x"_s, u"# T{++x++}{#s1}itle\n\n## {==One==}{#c1} two\n\n> [!toggle]+ ## A {--b--}{#s2} c\n> d\n\nEx‸nd"_s);
        row("a heading's own label", u"# Title{#own}\n\nEnd‸"_s, u"type x"_s, u"# Title{#own}\n\nEndx‸"_s);
        row("folded toggle: enter, undone", u"> [!toggle]- fol‸ded\n> hidden\n\nEnd"_s, u"Return, wait 600, ctrl+Z"_s, u"> [!toggle]- folded‸\n> hidden\n\nEnd"_s);
        // Several paragraphs in one field, before it is left: all of them are in the note.
        row("shift+enter in a heading", u"## One‸two\n\nEnd"_s, u"shift+Return"_s, u"## One\n\n‸two\n\nEnd"_s);
        row("to-do: back by an undo", u"Start‸\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nEnd"_s, u"shift+Down, type x, ctrl+Z, type y, wait 700"_s,
            u"Start\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nEnd\n(caret in: y)"_s);
        row("to-do: enter over a selection", u"Start‸\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home"_s, u"Down, Home, shift+End, Return, type x, wait 700"_s,
            u"Start\n\n<!-- marknote-todo -->\n- [ ] \n- [ ] x\n- [ ] call home\n(caret in: x)"_s);
        row("to-do: enter within an item", u"Start‸\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home"_s, u"Down, Home, Right, Right, Right, Return, type x, wait 700"_s,
            u"Start\n\n<!-- marknote-todo -->\n- [ ] buy\n- [ ] xmilk\n- [ ] call home\n(caret in: xmilk)"_s);
        // Blanks alone.
        row("spaces over all of a line", u"One\n\n«Two»\n\nThree"_s, u"type  , click Three, wait 600"_s, u"One\n\n\n\nTh‸ree"_s);
        row("shift+enter over all of a line", u"One\n\n«Two»\n\nThree"_s, u"shift+Return, click Three"_s, u"One\n\n\n\nTh‸ree"_s);
        // Copying and pasting blocks. What was typed last is not parsed yet after an undo, say.
        const QString list = u"- one‸\n- three\n\nTarget\n\nEnd"_s;
        const QString twice = u"- one\n- two\n- three\n\nTarget\n\n- one\n- two\n- three‸\n\nEnd"_s;
        row("copy: a list, its item just typed", list, u"Return, type two, handle one, shift+handle three, ctrl+C, click Target, End, Return, ctrl+V"_s, twice);
        row("copy: a list, after an undo", list, u"Return, type two, wait 600, type x, wait 600, ctrl+Z, handle one, shift+handle three, ctrl+C, click Target, End, Return, ctrl+V"_s, twice);
        row("copy: a list, from the bottom up", list, u"Return, type two, handle three, shift+handle one, ctrl+C, click Target, End, Return, ctrl+V"_s, twice);
        row("copy: a list, with the keyboard", u"- one\n- two\n\nTar‸get"_s, u"shift+Up, shift+Up, ctrl+C, click Target, End, Return, ctrl+V"_s, u"- one\n- two\n\nTarget\n\n- one\n- two\n\nTarget‸"_s);
        row("copy: a paragraph just typed", u"One‸\n\nTwo"_s, u"type x, handle One, ctrl+C, click Two, End, Return, ctrl+V"_s, u"Onex\n\nTwo\n\nOnex‸"_s);
        row("copy: all, a line just typed", u"One‸\n\nTwo"_s, u"type x, ctrl+A, ctrl+A, ctrl+C, click Two, End, Return, ctrl+V"_s, u"Onex\n\nTwo\n\nOnex\n\nTwo‸"_s);
        row("select all, a line just typed: backspace", u"One‸\n\nTwo"_s, u"type x, ctrl+A, ctrl+A, Backspace, type y"_s, u"y‸"_s);
        row("paste blocks: at the end of a line", u"- one\n- two\n\nTarget‸"_s, u"handle one, shift+handle two, ctrl+C, click Target, End, ctrl+V"_s, u"- one\n- two\n\nTarget\n\n- one\n- two‸"_s);
        row("paste blocks: within a line", u"One\n\nTwo\n\nTarget‸"_s, u"handle One, shift+handle Two, ctrl+C, click Target, ctrl+V"_s, u"One\n\nTwo\n\nTar\n\nOne\n\nTwo‸\n\nget"_s);
        row("paste items: into an empty item", u"- one\n- two\n\nx\n\n1. three‸\n2. four"_s, u"handle one, shift+handle two, ctrl+C, click three, End, Return, ctrl+V"_s, u"- one\n- two\n\nx\n\n1. three\n2. one\n3. two‸\n4. four"_s);
        row("paste items: within an item", u"- one\n- two\n\nx\n\n- thr‸ee"_s, u"handle one, shift+handle two, ctrl+C, click three, ctrl+V"_s, u"- one\n- two\n\nx\n\n- th\n- one\n- two‸\n- ree"_s);
        row("paste items: undone", u"- one\n- two\n\nx\n\n- three‸"_s, u"handle one, shift+handle two, ctrl+C, click three, End, Return, ctrl+V, ctrl+Z"_s, u"- one\n- two\n\nx\n\n- three\n- ‸"_s);
        row("paste over blocks", u"One\n\nTwo\n\nThree‸"_s, u"handle One, ctrl+C, handle Two, shift+handle Three, ctrl+V"_s, u"One\n\nOne‸"_s);
        row("cut and paste blocks", u"One\n\nTwo\n\nThree‸"_s, u"handle One, ctrl+X, click Three, End, Return, ctrl+V"_s, u"Two\n\nThree\n\nOne‸"_s);
        // Ctrl+J: joining lines.
        row("join: a paragraph", u"One\ntw‸o\nthree\n\nFour\nfive"_s, u"join"_s, u"One tw‸o three\n\nFour\nfive"_s);
        row("join: and type on", u"One\ntwo\nthree‸\n\nFour"_s, u"join, type x"_s, u"One two threex‸\n\nFour"_s);
        row("join: selected lines", u"One\n«two\nthr»ee\nfour"_s, u"join"_s, u"One\n«two thr»ee\nfour"_s);
        row("join: undone", u"One\ntw‸o\nthree"_s, u"join, ctrl+Z"_s, u"One\ntw‸o\nthree"_s);
        row("join: undone, just typed before", u"One\ntw‸o\nthree"_s, u"type x, join, ctrl+Z"_s, u"One\ntwx‸o\nthree"_s);
        row("join: undone and done again", u"One\ntw‸o\nthree"_s, u"join, ctrl+Z, ctrl+shift+Z, type x"_s, u"One twx‸o three"_s);
        row("join: an item", u"- one\n  tw‸o\n- three\n  four"_s, u"join"_s, u"- one tw‸o\n- three\n  four"_s);
        row("join: in a quote and a callout", u"> one\n> tw‸o\n\n> [!NOTE]\n> three\n> four"_s, u"join, click three, join, type x"_s, u"> one two\n\n> [!NOTE]\n> thx‸ree four"_s);
        row("join: with a comment", u"One {==two==}{#c1}\nth‸ree\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[{\"author\":\"A\",\"text\":\"x\"}]}}} -->"_s, u"join"_s, u"One {==two==}{#c1} th‸ree\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[{\"author\":\"A\",\"text\":\"x\"}]}}} -->"_s);
        row("join: code stays", u"```\na\nb‸\n```"_s, u"join"_s, u"```\na\nb‸\n```"_s);
        row("join: one line", u"On‸e\n\nTwo"_s, u"join, type x"_s, u"Onx‸e\n\nTwo"_s);
        const QString several = u"One\ntwo\n\nThree\nfour\n\n- five\n  six\n  - seven\n    eight\n\nE‸nd"_s;
        row("join: selected blocks", several, u"drag One > five, join, click End"_s, u"One two\n\nThree four\n\n- five six\n  - seven eight\n\nE‸nd"_s);
        row("join: selected blocks, undone", several, u"drag One > Three, join, ctrl+Z, click End"_s, several);
        // An object selected from the text next to it goes with either key.
        row("Backspace selects a line, Delete takes it", u"One\n\n---\n\n‸Two"_s, u"Backspace, Delete"_s, u"One\n\n‸Two"_s);
        row("Delete selects a line, Backspace takes it", u"One‸\n\n---\n\nTwo"_s, u"Delete, Backspace"_s, u"One‸\n\nTwo"_s);
        row("Backspace selects code, and takes it", u"```\na\n```\n\n‸Two"_s, u"Backspace, Delete, type x"_s, u"x‸Two"_s);
        // The keys for blocks.
        row("copy: a paragraph", u"One\n\nT‸wo\n\nThree"_s, u"block copy"_s, u"One\n\nTwo\n\nT‸wo\n\nThree"_s);
        row("copy: just typed", u"One‸\n\nTwo"_s, u"type x, block copy, type y"_s, u"Onex\n\nOnexy‸\n\nTwo"_s);
        row("copy: undone", u"One\n\nT‸wo\n\nThree"_s, u"block copy, ctrl+Z, click Two, Home"_s, u"One\n\n‸Two\n\nThree"_s);
        row("copy: just typed, undone", u"One‸\n\nTwo"_s, u"type x, block copy, ctrl+Z, click Two, Home"_s, u"Onex\n\n‸Two"_s);
        row("copy: just typed in an item, undone", u"- one‸\n- two"_s, u"type x, block copy, ctrl+Z, click two, Home"_s, u"- onex\n- ‸two"_s);
        row("copy: just made a heading", u"One‸\n\nTwo"_s, u"Home, type #, type  , block copy"_s, u"# One\n\n# ‸One\n\nTwo"_s);
        row("down: just typed, undone", u"One‸\n\nTwo"_s, u"type x, block down, ctrl+Z, click Two, Home"_s, u"Onex\n\n‸Two"_s);
        row("turn: just typed, undone", u"One‸\n\nTwo"_s, u"type x, turn Quote, ctrl+Z, click Two, Home"_s, u"Onex\n\n‸Two"_s);
        row("copy: a heading", u"## He‸ad\n\nTwo"_s, u"block copy"_s, u"## Head\n\n## He‸ad\n\nTwo"_s);
        row("copy: an item with items in it", u"- one\n- t‸wo\n  - in it\n- three"_s, u"block copy"_s, u"- one\n- two\n  - in it\n- t‸wo\n  - in it\n- three"_s);
        row("copy: an item in an item", u"- one\n  - in i‸t\n- three"_s, u"block copy"_s, u"- one\n  - in it\n  - in i‸t\n- three"_s);
        row("copy: a ticked item", u"- [ ] one\n- [x] tw‸o"_s, u"block copy"_s, u"- [ ] one\n- [x] two\n- [x] tw‸o"_s);
        row("copy: in a callout", u"> [!NOTE]\n> on‸e\n\nEnd"_s, u"block copy"_s, u"> [!NOTE]\n> one\n>\n> on‸e\n\nEnd"_s);
        row("copy: code", u"```\na\nb‸\n```\n\nEnd"_s, u"block copy, type x, click End, Home"_s, u"```\na\nb\n```\n\n```\na\nbx\n```\n\n‸End"_s);
        row("copy: selected blocks, then typing", u"One\n\nTwo\n\nE‸nd"_s, u"handle One, shift+handle Two, block copy, type xy"_s, u"One\n\nTwo\n\nxy‸\n\nEnd"_s);
        row("turn: a line that starts with code", u"- `code` fi‸rst\n- two"_s, u"turn Toggle, type x"_s, u"> [!toggle]- `code` firstx‸\n\n- two"_s);
        row("copy: selected blocks", u"One\n\nTwo\n\nThree\n\nE‸nd"_s, u"handle One, shift+handle Two, block copy, block del"_s, u"One\n\nTwo\n\n‸Three\n\nEnd"_s);
        row("copy: a comment is not there twice", u"A {==wo‸rd==}{#c1} here\n\nEnd\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[{\"author\":\"A\",\"text\":\"x\"}]}}} -->"_s, u"block copy, click End, Home"_s,
            u"A {==word==}{#c1} here\n\nA word here\n\n‸End\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[{\"author\":\"A\",\"text\":\"x\"}]}}} -->"_s);
        row("del: a paragraph", u"One\n\nT‸wo\n\nThree"_s, u"block del"_s, u"One\n\n‸Three"_s);
        row("del: on and on", u"One\n\nT‸wo\n\n## Three\n\nFour"_s, u"block del, block del, type x"_s, u"One\n\nx‸Four"_s);
        row("del: the last", u"One\n\nT‸wo"_s, u"block del"_s, u"One‸"_s);
        row("del: just typed, undone", u"One\n\nTwo‸\n\nThree"_s, u"type x, block del, ctrl+Z, click Twox, End"_s, u"One\n\nTwox‸\n\nThree"_s);
        row("del: an item with items in it", u"- one\n- t‸wo\n  - in it\n- three"_s, u"block del"_s, u"- one\n- ‸three"_s);
        row("del: in a callout", u"> [!NOTE]\n> o‸ne\n>\n> two\n\nEnd"_s, u"block del"_s, u"> [!NOTE]\n> ‸two\n\nEnd"_s);
        row("del: a toggle, from its title", u"> [!toggle]+ Ti‸tle\n> one\n\nEnd"_s, u"block del"_s, u"‸End"_s);
        row("del: selected blocks", u"One\n\nTwo\n\nThree\n\nE‸nd"_s, u"drag One > Two, block del"_s, u"‸Three\n\nEnd"_s);
        row("down: a paragraph", u"O‸ne\n\nTwo\n\nThree"_s, u"block down, block down, block down"_s, u"Two\n\nThree\n\nO‸ne"_s);
        row("down: selected blocks", u"One\n\nTwo\n\nThree\n\nE‸nd"_s, u"handle One, shift+handle Two, block down, block down, click Three, Home"_s, u"‸Three\n\nEnd\n\nOne\n\nTwo"_s);
        row("up: selected items", u"- one\n- two\n- three\n- four\n\nE‸nd"_s, u"handle two, shift+handle three, block up, block up, click End, Home"_s, u"- two\n- three\n- one\n- four\n\n‸End"_s);
        row("up: undone", u"One\n\nTwo\n\nThree\n\nE‸nd"_s, u"handle Two, shift+handle Three, block up, ctrl+Z, click End, Home"_s, u"One\n\nTwo\n\nThree\n\n‸End"_s);
        row("down: numbers", u"3. on‸e\n4. two\n5. three"_s, u"block down"_s, u"3. two\n4. on‸e\n5. three"_s);
        row("up: numbers, undone", u"1. one\n2. tw‸o"_s, u"block up, ctrl+Z, click two, Home"_s, u"1. one\n2. ‸two"_s);
        row("case: a word", u"one t‸wo"_s, u"block case 0, type x"_s, u"one Tx‸WO"_s);
        row("case: selected text", u"One «two Three»"_s, u"block case 0"_s, u"One «TWO THREE»"_s);
        row("case: not of addresses", u"«a [link](Some/Page.md) `b`»"_s, u"block case 0"_s, u"«A [LINK](Some/Page.md) `B`»"_s);
        row("case: undone", u"one «two»"_s, u"block case 2, ctrl+Z"_s, u"one two‸"_s);
        row("case: selected blocks", u"one *two*\n\n- [ ] three\n  - four\n\nE‸nd"_s, u"drag one > four, block case 0, click End, Home"_s, u"ONE *TWO*\n\n- [ ] THREE\n  - FOUR\n\n‸End"_s);
        row("undo from a to-do item", u"One\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home"_s, u"click One, block copy, click milk, ctrl+Z, click One, Home"_s, u"‸One\n\n<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home"_s);
        row("undo of what is typed in a to-do item", u"<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nEnd"_s, u"click call, type xy, wait 700, type z, ctrl+Z, ctrl+Z, click End, Home"_s, u"<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\n‸End"_s);
        row("ctrl+D on an empty line", u"One‸"_s, u"Return, block copy, type x"_s, u"One\n\nx‸"_s);
        row("shift+enter in a cell", u"| aa | bb |\n| :--- | :--- |\n| cc | dd |"_s, u"click bb, shift+Return, type x"_s, u"| aa | bxb |\n| :--- | :--- |\n| cc | dd |\n(caret in: bxb)"_s);
        row("color: selected text", u"One «two» three"_s, u"block color color:red"_s, u"One <span style=\"color:red\">«two»</span> three"_s);
        row("color: the word at the caret, then typing in it", u"One tw‸o three"_s, u"block color color:red, type x"_s, u"One <span style=\"color:red\">twx‸o</span> three"_s);
        row("color: the last one again takes it off", u"One «two» three"_s, u"block color back:yellow, block color, type 2"_s, u"One 2‸ three"_s);
        row("color: undone", u"One «two» three"_s, u"block color color:red, ctrl+Z"_s, u"One two‸ three"_s);
        row("color: typed over, it stays", u"One <span style=\"color:red\">«two»</span> three"_s, u"type 2"_s, u"One <span style=\"color:red\">2‸</span> three"_s);
        row("color: arrows over its tags", u"One <span style=\"color:red\">tw‸o</span> three"_s, u"Right, Right, Right, type x, Left, Left, Left, Left, type y"_s, u"One <span style=\"color:red\">twy‸o</span> txhree"_s);
        row("color: Backspace after it", u"One <span style=\"color:red\">two</span>‸ three"_s, u"Backspace"_s, u"One <span style=\"color:red\">tw‸</span> three"_s);
        row("color: Delete before it", u"One ‸<span style=\"color:red\">two</span> three"_s, u"Delete, Delete, Delete, Delete"_s, u"One ‸three"_s);
        row("color: a selection over its end", u"One <span style=\"color:red\">two</span> t‸hree"_s, u"shift+Left, shift+Left, shift+Left, Delete"_s, u"One <span style=\"color:red\">tw‸</span>hree"_s);
        row("color: Return in it", u"One <span style=\"color:red\">tw‸o</span>"_s, u"Return, type x"_s, u"One <span style=\"color:red\">tw</span>\n\nx‸<span style=\"color:red\">o</span>"_s);
        row("color: a line break in it", u"One <span style=\"color:red\">tw‸o</span>"_s, u"shift+Return, type x"_s, u"One <span style=\"color:red\">tw</span>  \n<span style=\"color:red\">x‸o</span>"_s);
        row("color: Backspace at the start joins", u"One <span style=\"color:red\">two</span>\n\n‸<span style=\"color:red\">three</span>"_s, u"Backspace, type x"_s, u"One <span style=\"color:red\">two</span>x‸<span style=\"color:red\">three</span>"_s);
        row("color: a heading", u"## One «two»"_s, u"block color color:blue"_s, u"## One <span style=\"color:royalblue\">«two»</span>"_s);
        row("color: bold text in it", u"One **two** ‸three"_s, u"shift+Home, block color color:red"_s, u"<span style=\"color:red\">«One **two** »</span>three"_s);
        row("color: selected blocks", u"one *two*\n\n- [ ] three\n  - four\n\nE‸nd"_s, u"drag one > four, block color back:yellow, click End, Home"_s, u"<span style=\"background-color:yellow\">one *two*</span>\n\n- [ ] <span style=\"background-color:yellow\">three</span>\n  - <span style=\"background-color:yellow\">four</span>\n\n‸End"_s);
        row("color: selected blocks, none again", u"<span style=\"background-color:yellow\">one</span>\n\n- <span style=\"color:red\">two</span>\n\nE‸nd"_s, u"drag one > two, block color back:, block color color:, click End, Home"_s, u"one\n\n- two\n\n‸End"_s);
        row("color: a cell of a table", u"| aa | bb |\n| :--- | :--- |\n| cc | dd |"_s, u"click bb, block color color:red, type x"_s, u"| aa | <span style=\"color:red\">bxb</span> |\n| :--- | :--- |\n| cc | dd |\n(caret in: <span style=\"color:red\">bxb</span>)"_s);
        row("color: in a cell, over its tags", u"| aa | <span style=\"color:red\">bb</span> |\n| :--- | :--- |\n| cc | dd |"_s, u"click bb, Right, Backspace, Backspace, type x"_s, u"| aa | x |\n| :--- | :--- |\n| cc | dd |\n(caret in: x)"_s);
        row("color: not of code", u"```\na_b‸\n```"_s, u"shift+Home, block color color:red"_s, u"```\n‹a_b›\n```"_s);
        row("color: written by hand", u"One <span style='color: Red'>tw‸o</span>"_s, u"type x"_s, u"One <span style='color: Red'>twx‸o</span>"_s);
        row("case: code", u"```\na_b *c*‸\n```"_s, u"shift+Home, block case 0"_s, u"```\n«A_B *C*»\n```"_s);
        // Turn into, from the menu.
        row("turn: a paragraph into a heading", u"One\n\nT‸wo"_s, u"turn Heading 2, type x"_s, u"One\n\n## Twox‸"_s);
        row("turn: a paragraph into an item", u"One\n\nT‸wo"_s, u"turn Bulleted list, type x"_s, u"One\n\n- Twox‸"_s);
        row("turn: a paragraph into a toggle", u"One\n\nT‸wo"_s, u"turn Toggle, type x"_s, u"One\n\n> [!toggle]- Twox‸"_s);
        row("turn: a paragraph into a callout", u"One\n\nT‸wo"_s, u"turn Callout, type x"_s, u"One\n\n> [!NOTE]\n> Twox‸"_s);
        row("turn: an item into text", u"- one\n- t‸wo\n- three"_s, u"turn Text, type x"_s, u"- one\n\ntwox‸\n\n- three"_s);
        row("turn: the first item into a heading", u"- on‸e\n- two"_s, u"turn Heading 1, type x"_s, u"# onex‸\n\n- two"_s);
        row("turn: the only item into a quote", u"A\n\n- on‸e\n\nB"_s, u"turn Quote, type x"_s, u"A\n\n> onex‸\n\nB"_s);
        row("turn: an item with items into a toggle", u"- on‸e\n  - in it\n- two"_s, u"turn Toggle"_s, u"> [!toggle]- one‸\n> - in it\n\n- two"_s);
        row("turn: an item into text, undone", u"- one\n- t‸wo\n- three"_s, u"turn Text, ctrl+Z, click two, Home"_s, u"- one\n- ‸two\n- three"_s);
        row("turn: an item into a checklist item", u"- one\n- t‸wo"_s, u"turn Checklist, type x"_s, u"- one\n- [ ] twox‸"_s);
        row("turn: items into numbered ones", u"- on‸e\n- two"_s, u"turn Numbered list"_s, u"1. one‸\n2. two"_s);
        row("turn: a toggle into text", u"> [!toggle]+ Ti‸tle\n> one\n>\n> - two\n\nEnd"_s, u"turn Text"_s, u"Title‸\n\none\n\n- two\n\nEnd"_s);
        row("turn: code into text", u"```\na\nb‸\n```"_s, u"turn Text"_s, u"a\nb‸"_s);
        row("turn: text into code", u"One\nt‸wo"_s, u"turn Code block, type x"_s, u"```\nOne\ntwox‸\n```"_s);
        row("turn: just typed", u"One‸"_s, u"type x, turn Heading 1, ctrl+Z, click Onex, End"_s, u"Onex‸"_s);
        row("turn: a table stays", u"| a |\n| :--- |\n| b |\n\nE‸nd"_s, u"click b, turn Text, click End, Home"_s, u"| a |\n| :--- |\n| b |\n\n‸End"_s);
        // To-do lists: an item each.
        row("to-do: copy and del", u"<!-- marknote-todo -->\n- [ ] buy milk 📅 2026-12-30 ^ab12\n- [ ] call home\n\nE‸nd"_s, u"click buy, block copy, click call, block del, click End, Home"_s,
            u"<!-- marknote-todo -->\n- [ ] buy milk 📅 2026-12-30 ^ab12\n- [ ] buy milk 📅 2026-12-30\n\n‸End"_s);
        row("to-do: del the last one", u"One\n\n<!-- marknote-todo -->\n- [ ] buy milk\n\nE‸nd"_s, u"click buy, block del"_s, u"One\n\n‸End"_s);
        row("to-do: down and case", u"<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nE‸nd"_s, u"click buy, block down, block case 0, click End, Home"_s, u"<!-- marknote-todo -->\n- [ ] call home\n- [ ] BUY milk\n\n‸End"_s);
        // The lines of a paragraph.
        row("click after a line end", u"First line here\nsecond one\n\nE‸nd"_s, u"click second, type x"_s, u"First line here\nsecx‸ond one\n\nEnd"_s);
        row("click after a line break", u"First line here  \nsecond one\n\nE‸nd"_s, u"click second, type x"_s, u"First line here  \nsecx‸ond one\n\nEnd"_s);
        row("click in a further line of an item", u"- First **line** here\n  second *one*\n\nE‸nd"_s, u"click second, type x"_s, u"- First **line** here\n  secx‸ond *one*\n\nEnd"_s);
        // Bullets dragged over: only those.
        const QString bullets = u"Above\n\n- one\n- two\n- three\n- four\n\nBel‸ow"_s;
        row("drag: delete", bullets, u"drag two > three, Backspace"_s, u"Above\n\n- one‸\n- four\n\nBelow"_s);
        row("drag: undone", bullets, u"drag two > three, Backspace, ctrl+Z"_s, u"Above\n\n- one‸\n- two\n- three\n- four\n\nBelow"_s);
        row("drag: type over", bullets, u"drag three > two, type xy"_s, u"Above\n\n- one\n- xy‸\n- four\n\nBelow"_s);
        row("drag: type over, with the line above", bullets, u"drag Above > two, type xy"_s, u"- xy‸\n- three\n- four\n\nBelow"_s);
        row("drag: delete out of the list", bullets, u"drag three > Below, Delete"_s, u"Above\n\n- one\n- two‸"_s);
        row("drag: copy and paste", bullets, u"drag two > three, ctrl+C, click Below, End, Return, ctrl+V"_s, u"Above\n\n- one\n- two\n- three\n- four\n\nBelow\n\n- two\n- three‸"_s);
        row("drag: from the text just typed", bullets, u"click two, End, type x, drag twox > three, ctrl+X, ctrl+V"_s, u"Above\n\n- one\n- twox\n- three‸\n- four\n\nBelow"_s);
        row("drag: down after it", bullets, u"drag Above > two, Down, type x"_s, u"Above\n\n- one\n- twox‸\n- three\n- four\n\nBelow"_s);
        row("drag: up before it", bullets, u"drag two > three, Up, type x"_s, u"Above\n\n- one\n- x‸two\n- three\n- four\n\nBelow"_s);
        row("numbers: enter within a list", u"1. one\n2. tw‸o\n3. three\n4. four"_s, u"Return, type x"_s, u"1. one\n2. tw\n3. x‸o\n4. three\n5. four"_s);
        row("numbers: enter, undone", u"1. one\n2. tw‸o\n3. three\n4. four"_s, u"Return, Return, ctrl+Z, ctrl+Z"_s, u"1. one\n2. tw‸o\n3. three\n4. four"_s);
        row("undo with blocks selected", u"One\n\nTwo‸\n\nThree\n\nFour"_s, u"type x, shift+Down, ctrl+Z, Backspace"_s, u"One\n\nTw‸\n\nThree\n\nFour"_s);
        row("keys at once: enter, select, delete", u"One\n\nTw‸o\n\nThree\n\nFour"_s, u"~Return, ~shift+Down, ~Backspace, wait 60"_s, u"One\n\nTw‸\n\nFour"_s);
        row("drag: right after an undo", bullets, u"click one, type x, ctrl+Z, drag two > three, Backspace"_s, u"Above\n\n- one‸\n- four\n\nBelow"_s);
        row("drag: two levels", u"- one\n  - aaa\n  - bbb\n- two\n  - ccc\n- three\n\nBel‸ow"_s, u"drag bbb > two, ctrl+X, click Below, End, Return, ctrl+V"_s, u"- one\n  - aaa\n- three\n\nBelow\n\n- bbb\n- two\n  - ccc‸"_s);
        row("drag: click after it", bullets, u"drag two > three, click one, type x"_s, u"Above\n\n- ox‸ne\n- two\n- three\n- four\n\nBelow"_s);
        row("items: down, then delete", u"- one\n- tw‸o\n- three\n- four"_s, u"shift+Down, Backspace"_s, u"- one‸\n- four"_s);
        row("items: down, then type", u"- one\n- tw‸o\n- three\n- four"_s, u"shift+Down, type x"_s, u"- one\n- x‸\n- four"_s);
        row("items: type over, undone, done again", u"- one\n- tw‸o\n- three\n- four"_s, u"shift+Down, type x, ctrl+Z, ctrl+shift+Z, type y"_s, u"- one\n- xy‸\n- four"_s);
        row("items: paste over, undone, done again", u"- one\n- tw‸o\n- three\n- four"_s, u"shift+Down, ctrl+C, ctrl+V, ctrl+Z, ctrl+shift+Z, type y"_s, u"- one\n- two\n- threey‸\n- four"_s);
        row("blocks: deleted, others selected, undone", u"One\n\nTw‸o\n\nThree\n\nFour"_s, u"shift+Down, Backspace, shift+Down, ctrl+Z, type x"_s, u"One\n\nx‸Two\n\nThree\n\nFour"_s);
        row("items: and back", u"- one\n- tw‸o\n- three\n- four"_s, u"shift+Down, shift+Down, shift+Up, shift+Up, type x"_s, u"- one\n- twx‸o\n- three\n- four"_s);
        row("items: then an arrow", u"- one\n- tw‸o\n- three\n- four"_s, u"shift+Down, Down, type x"_s, u"- one\n- two\n- threex‸\n- four"_s);
        row("items: then enter", u"- one\n- tw‸o"_s, u"shift+Up, Return, type x"_s, u"- one\n- twox‸"_s);
        row("items: just typed", u"- one\n- two‸"_s, u"Return, type three, shift+Up, ctrl+X, ctrl+V"_s, u"- one\n- two\n- three‸"_s);
        row("handle, then delete", u"One\n\nTwo\n\nThr‸ee"_s, u"handle One, Delete"_s, u"‸Two\n\nThree"_s);
        row("handle of an item, then type", u"- one\n- two\n- three\n\nE‸nd"_s, u"handle two, type xy"_s, u"- one\n- xy‸\n- three\n\nEnd"_s);
        row("handle of an item, then enter", u"- one\n- two\n- three\n\nE‸nd"_s, u"handle two, Return, type x"_s, u"- one\n- twox‸\n- three\n\nEnd"_s);
        row("handle of an item, then an arrow", u"- one\n- two\n- three\n\nE‸nd"_s, u"handle two, Left, type x"_s, u"- one\n- x‸two\n- three\n\nEnd"_s);
        row("paste over items", u"- one\n- two\n- three\n\nE‸nd"_s, u"handle one, ctrl+C, handle two, shift+handle three, ctrl+V"_s, u"- one\n- one‸\n\nEnd"_s);
        // Whole blocks.
        row("blocks: backspace", u"One\n\nT‸wo\n\nThree\n\nFour"_s, u"shift+Down, Backspace"_s, u"One‸\n\nFour"_s);
        row("blocks: backspace, undone", u"One\n\nT‸wo\n\nThree\n\nFour"_s, u"shift+Down, Backspace, ctrl+Z"_s, u"One‸\n\nTwo\n\nThree\n\nFour"_s);
        row("blocks: backspace from the first", u"O‸ne\n\nTwo\n\nThree"_s, u"shift+Down, Backspace, type x"_s, u"x‸Three"_s);
        row("blocks: backspace, all", u"O‸ne\n\nTwo"_s, u"shift+Down, Backspace, type x"_s, u"x‸"_s);
        row("blocks: type over", u"One\n\nT‸wo\n\nThree\n\nFour"_s, u"shift+Down, type x"_s, u"One\n\nx‸\n\nFour"_s);
        row("blocks: type over, undone", u"One\n\nT‸wo\n\nThree\n\nFour"_s, u"shift+Down, type x, ctrl+Z"_s, u"One\n\nTwo\n\nThree‸\n\nFour"_s);
        row("blocks: and back", u"One\n\nT‸wo\n\nThree"_s, u"shift+Down, shift+Up, type x"_s, u"One\n\nTx‸wo\n\nThree"_s);
        row("blocks: right, then type", u"One\n\nT‸wo\n\nThree"_s, u"shift+Down, Right, type x"_s, u"One\n\nTwo\n\nThreex‸"_s);
        row("blocks: enter, then type", u"One\n\nT‸wo\n\nThree"_s, u"shift+Down, Return, type x"_s, u"One\n\nTwo\n\nThreex‸"_s);
        row("blocks: from code", u"One\n\n```\nab‸\n```\n\nTwo\n\nThree"_s, u"shift+Down, Backspace"_s, u"One‸\n\nThree"_s);
    }

    // An image's width, by its handle, and its caption (docs/images.md).
    void pictures()
    {
        QTemporaryDir dir;
        QImage image(400, 200, QImage::Format_RGB32);
        image.fill(Qt::darkGreen);
        const QString file = dir.filePath(u"pic.png"_s);
        QVERIFY(image.save(file));
        const auto item = [&](const QString &name) {
            QQuickItem *found = nullptr;
            const std::function<void(QQuickItem *)> look = [&](QQuickItem *at) {
                if (at->isVisible() && at->objectName() == name) {
                    found = at;
                }
                for (QQuickItem *child : at->childItems()) {
                    look(child);
                }
            };
            look(m_window->contentItem());
            return found;
        };
        const auto line = [&]() {
            return state().split(u'\n').filter(u"!["_s).join(u'|').remove(file);
        };
        const auto size = [&]() {
            return item(u"pictureHandle"_s)->parentItem()->size();
        };
        const auto caption = [&]() {
            QQuickItem *at = item(u"pictureCaption"_s);
            return at ? at->parentItem()->property("text").toString() : QString();
        };
        const auto pull = [&](int by) {
            QQuickItem *handle = item(u"pictureHandle"_s);
            const QPointF at = handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2));
            drag(at, at + QPointF(by, 0));
        };
        open(u"Abo‸ve\n\n![a](%1 \"One\")\n\nBelow"_s.arg(file));
        QTRY_VERIFY(item(u"pictureHandle"_s) && size() == QSizeF(400, 200));
        QCOMPARE(caption(), u"One"_s);
        pull(-150);
        QCOMPARE(line(), u"![a|250]( \"One\")"_s);
        QTRY_COMPARE(size(), QSizeF(250, 125));
        pull(-1000);
        QCOMPARE(line(), u"![a|32]( \"One\")"_s);
        press(u"ctrl+Z"_s);
        press(u"ctrl+Z"_s);
        QCOMPARE(line(), u"![a]( \"One\")"_s);
        QTRY_COMPARE(size(), QSizeF(400, 200));
        // Wide, and back by a double click.
        pull(5000);
        QVERIFY2(line().contains(QRegularExpression(u"\\|[4-9]\\d\\d\\]"_s)), qPrintable(line()));
        QTRY_VERIFY(size().width() > 400 && size().width() <= view()->width());
        QQuickItem *handle = item(u"pictureHandle"_s);
        QTest::mouseDClick(m_window, Qt::LeftButton, {}, handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2)).toPoint());
        QTRY_COMPARE(line(), u"![a]( \"One\")"_s);
        // A click on it shows its Markdown; from elsewhere it is a picture again, with the caption that was written.
        QTRY_COMPARE(size(), QSizeF(400, 200));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, item(u"pictureHandle"_s)->parentItem()->mapToScene(QPointF(50, 50)).toPoint());
        settle();
        QVERIFY(field());
        QCOMPARE(line(), u"![a]( \"One\")‸"_s);
        press(u"Left"_s);
        press(u"Left"_s);
        press(u"type x"_s);
        press(u"click Below"_s);
        QTRY_COMPARE(caption(), u"Onex"_s);
        // Its menu's commands.
        TreeItem *block = model()->rootItem()->child(1);
        while (block && !block->data().value(u"md"_s).toString().startsWith(u"!["_s)) {
            block = block->parent()->child(block->row() + 1);
        }
        QVERIFY(block);
        m_manager.setPicture(block, 300, u"A \"new\" (one)"_s);
        QCOMPARE(line(), u"![a|300]( \"A \\\"new\\\" (one)\")"_s);
        QTRY_COMPARE(caption(), u"A \"new\" (one)"_s);
        // One that is not there says so.
        open(u"![Gone|300](nothing.png)\n\nBe‸low"_s);
        QTRY_VERIFY(item(u"pictureMissing"_s) && item(u"pictureMissing"_s)->property("text").toString().contains(u"Gone"_s));
        QVERIFY2(s_complaints.filter(QRegularExpression(u"^(?!.*(Cannot open|Error decoding))"_s)).isEmpty(), qPrintable(s_complaints.join(u'\n')));
        s_complaints.clear();
    }

    /// Files from a file manager: between two blocks, or in place of a new one with nothing in it (docs/attachments.md).
    void droppedFiles_data()
    {
        QTest::addColumn<QString>("note");
        QTest::addColumn<QString>("onto"); // a text, or "" for the block that is empty
        QTest::addColumn<double>("height"); // in the line: 0 at its top, 1 at its bottom
        QTest::addColumn<QString>("expected");
        const auto row = [](const char *name, const QString &note, const QString &onto, double height, const QString &expected) {
            QTest::newRow(name) << note << onto << height << expected;
        };
        row("lower half", u"# One\n\nTwo\n\nThr‸ee"_s, u"Two"_s, 0.9, u"# One\n\nTwo\n\nFILE\n\nThree"_s);
        row("upper half", u"# One\n\nTwo\n\nThr‸ee"_s, u"Two"_s, 0.1, u"# One\n\nFILE\n\nTwo\n\nThree"_s);
        row("above the title", u"# One\n\nTw‸o"_s, u"One"_s, 0.1, u"# One\n\nFILE\n\nTwo"_s);
        row("the block being edited", u"One\n\nTw‸o"_s, u"Two"_s, 0.9, u"One\n\nTwo\n\nFILE"_s);
        row("a new block at the end", u"One‸"_s, QString(), 0.5, u"One\n\nFILE"_s);
        row("a new block between", u"One‸\n\nTwo"_s, QString(), 0.5, u"One\n\nFILE\n\nTwo"_s);
        row("an empty attachment block", u"One\n\n[📎]()\n\nTw‸o"_s, u"📎"_s, 0.1, u"One\n\nFILE\n\nTwo"_s);
        row("a list", u"One\n\n- a\n- b\n\nTw‸o"_s, u"b"_s, 0.9, u"One\n\n- a\n- b\n\nFILE\n\nTwo"_s);
        row("a table", u"One\n\n| a | b |\n| :--- | :--- |\n| c | d |\n\nTw‸o"_s, u"d"_s, 0.9, u"One\n\n| a | b |\n| :--- | :--- |\n| c | d |\n\nFILE\n\nTwo"_s);
        row("below everything", u"One\n\nTw‸o"_s, u"(below)"_s, 0, u"One\n\nTwo\n\nFILE"_s);
    }
    void droppedFiles()
    {
        QFETCH(QString, note);
        QFETCH(QString, onto);
        QFETCH(double, height);
        QFETCH(QString, expected);
        QTemporaryDir dir;
        QFile file(dir.filePath(u"Trip.pdf"_s));
        QVERIFY(file.open(QFile::WriteOnly) && file.write("%PDF") > 0);
        file.close();
        auto *helper = m_engine->singletonInstance<AttachmentHelper *>("org.kde.marknote", "AttachmentHelper");
        QVERIFY(helper);
        // (RichEditPage does this, after copying the file.)
        const auto page = connect(helper, &AttachmentHelper::filesDropped, this, [this](QObject *block, const QList<QUrl> &urls, int place) {
            m_manager.placeFiles(qobject_cast<TreeItem *>(block), u"[📎 %1](%1)"_s.arg(urls.first().fileName()), CommandManager::FilePlace(place));
        });
        const auto done = qScopeGuard([&] {
            disconnect(page);
        });
        open(note);
        if (onto.isEmpty()) {
            press(u"Return"_s); // the new block
        }
        // The smallest block shown there.
        const QPointF text = onto.isEmpty() ? field()->mapToScene(QPointF(5, field()->height() / 2)) : placeOf(onto);
        QQuickItem *item = nullptr;
        const std::function<void(QQuickItem *)> look = [&](QQuickItem *at) {
            const bool here = onto == u"📎"_s ? at->property("isEmpty").toBool() : at->mapRectToScene(at->boundingRect()).contains(text);
            if (at->isVisible() && at->property("dropBelow").isValid() && here && (!item || at->height() <= item->height())) {
                item = at;
            }
            for (QQuickItem *child : at->childItems()) {
                look(child);
            }
        };
        look(m_window->contentItem());
        QPointF at(m_window->width() / 2.0, m_window->height() - 60);
        if (onto != u"(below)"_s) {
            QVERIFY(item);
            at = item->mapToScene(QPointF(item->width() / 2, item->height() * height));
        }
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(file.fileName())});
        QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, &data, Qt::LeftButton, {});
        QCoreApplication::sendEvent(m_window, &enter);
        const auto over = qScopeGuard([&] {
            QDragLeaveEvent leave;
            QCoreApplication::sendEvent(m_window, &leave);
        });
        QVERIFY(enter.isAccepted());
        QDragMoveEvent move(at.toPoint(), Qt::CopyAction, &data, Qt::LeftButton, {});
        QCoreApplication::sendEvent(m_window, &move);
        settle();
        const auto marks = [&] {
            int n = 0;
            const std::function<void(QQuickItem *)> count = [&](QQuickItem *i) {
                n += i->isVisible() && (i->property("dropAbove").toBool() || i->property("dropBelow").toBool() || i->property("dropInto").toBool());
                for (QQuickItem *child : i->childItems()) {
                    count(child);
                }
            };
            count(m_window->contentItem());
            return n;
        };
        QCOMPARE(marks(), 1);
        QDropEvent drop(at, Qt::CopyAction, &data, Qt::LeftButton, {});
        QCoreApplication::sendEvent(m_window, &drop);
        QVERIFY(drop.isAccepted());
        settle();
        QCOMPARE(marks(), 0);
        const QString file1 = u"[📎 Trip.pdf](Trip.pdf)"_s;
        static const QRegularExpression caret(u"[‸‹›«»]|\\n\\(caret in: .*\\)"_s);
        QCOMPARE(state().remove(caret).trimmed(), QString(expected).replace(u"FILE"_s, file1));
        press(u"ctrl+Z"_s); // one step
        QVERIFY(!state().contains(file1));
        // Typing in another block at once: the keys do not wait for the card, which has no caret.
        press(u"ctrl+shift+Z"_s);
        QVERIFY(state().contains(file1));
        press(u"click One"_s);
        press(u"type x"_s);
        QVERIFY2(state().contains(u'x'), qPrintable(state()));
    }

    /// A file with many rows, as a table or database in place of its card, is shown from its start.
    void longTableInPlace()
    {
        QStringList rows{u"| A | B |"_s, u"| --- | --- |"_s};
        for (int n = 0; n < 120; ++n) {
            rows << u"| row %1 | x |"_s.arg(n);
        }
        const QString table = rows.join(u'\n');
        for (const QString &made : QStringList{table, u"<!-- marknote-db {\"columns\":{\"A\":{\"type\":\"text\"},\"B\":{\"type\":\"text\"}},\"view\":{}} -->\n"_s + table}) {
            open(u"# One\n\nTw‸o\n\n[📎 a.csv](a.csv)\n\nEnd"_s);
            TreeItem *root = model()->rootItem();
            TreeItem *card = nullptr;
            for (int k = 0; k < root->childCount(); ++k) {
                card = root->child(k)->type() == MDOptions::ElementType::Attachment ? root->child(k) : card;
            }
            QVERIFY(card);
            m_manager.replaceBlock(card, made, true);
            settle(300);
            QVERIFY(!placeOf(u"Two"_s).isNull());
            const QPointF at = placeOf(u"Two"_s);
            QVERIFY2(at.y() > 0 && at.y() < 400, qPrintable(QString::number(at.y())));
            press(u"ctrl+Z"_s);
            QVERIFY(state().contains(u"[📎 a.csv](a.csv)"_s));
        }
    }

    /// The edge of a database column is dragged to make it wider or narrower (docs/database.md).
    void databaseColumnWidths()
    {
        const QString note = u"Top\n\n<!-- marknote-db {\"columns\":{\"N\":{\"type\":\"number\"},\"Name\":{\"type\":\"text\"}},\"view\":{}} -->\n| Name | N |\n| --- | ---: |\n| one | 1 |\n| two | 2 |\n\nEnd"_s;
        const auto edges = [&] {
            QList<QQuickItem *> out;
            const std::function<void(QQuickItem *)> look = [&](QQuickItem *at) {
                if (at->isVisible() && at->objectName() == u"columnEdge"_s) {
                    out << at;
                }
                for (QQuickItem *child : at->childItems()) {
                    look(child);
                }
            };
            look(m_window->contentItem());
            return out;
        };
        const auto middle = [&](int n) {
            QQuickItem *edge = edges().at(n);
            return edge->mapToScene(QPointF(edge->width() / 2, edge->height() / 2));
        };
        const auto marker = [&] {
            settle();
            return model()->toMarkdown().split(u'\n').filter(u"marknote-db"_s).value(0);
        };
        const auto widthOf = [&](const QString &column) {
            const QRegularExpression re(u"\"%1\":\\{\"type\":\"[a-z]+\"(?:,\"width\":(\\d+))?\\}"_s.arg(column));
            return re.match(marker()).captured(1).toInt();
        };
        open(note);
        settle(100);
        QCOMPARE(edges().size(), 2);
        // What is typed in a cell and not in the note yet stays, with the caret.
        press(u"click one"_s);
        press(u"End"_s);
        press(u"type x"_s);
        QQuickItem *cell = field();
        const double before = middle(0).x();
        const double next = middle(1).x() - before;
        drag(middle(0), middle(0) + QPointF(60, 5));
        QCOMPARE(field(), cell);
        QCOMPARE(cell->property("text").toString(), u"onex"_s);
        const int wide = widthOf(u"Name"_s);
        QVERIFY2(wide > 100, qPrintable(marker()));
        QCOMPARE(widthOf(u"N"_s), 0); // the others stay as they are
        QVERIFY2(std::abs(middle(0).x() - before - 60) < 3, qPrintable(QString::number(middle(0).x() - before)));
        QVERIFY(std::abs(middle(1).x() - middle(0).x() - next) < 1);
        press(u"type y"_s);
        press(u"Return"_s);
        QVERIFY(model()->toMarkdown().contains(u"| onexy | 1 |"_s));
        QCOMPARE(widthOf(u"Name"_s), wide);
        // As narrow as can be, and no narrower.
        drag(middle(1), middle(1) - QPointF(400, 0));
        QCOMPARE(widthOf(u"N"_s), 40);
        // One step to undo; a double click is the way back, too.
        m_manager.undo();
        QCOMPARE(widthOf(u"N"_s), 0);
        QCOMPARE(widthOf(u"Name"_s), wide);
        QTest::mouseDClick(m_window, Qt::LeftButton, {}, middle(0).toPoint());
        QCOMPARE(widthOf(u"Name"_s), 0);
        QVERIFY(std::abs(middle(0).x() - before) < 1);
        // A click on it does nothing.
        const QString now = marker();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(0).toPoint());
        QCOMPARE(marker(), now);
        // The columns are as wide in larger text as they are to the text: what is stored is for the normal size.
        const int zoom = Config::self()->editorZoom();
        Config::self()->setEditorZoom(200);
        settle(100);
        const double large = middle(0).x();
        drag(middle(0), middle(0) + QPointF(60, 0));
        QVERIFY(std::abs(middle(0).x() - large - 60) < 4);
        const double shown = middle(1).x() - middle(0).x();
        const int stored = widthOf(u"Name"_s);
        Config::self()->setEditorZoom(zoom);
        settle(100);
        QVERIFY(middle(1).x() - middle(0).x() < shown);
        QCOMPARE(widthOf(u"Name"_s), stored);
        QVERIFY2(stored < wide * 1.5, qPrintable(QString::number(stored)));
    }

    /// A text its column is too narrow for shows its beginning, and the caret's place only while it is edited.
    void databaseLongText()
    {
        const QString longText = u"start of a text that is much longer than its column is wide, up to its end"_s;
        open(u"Top\n\n<!-- marknote-db {\"columns\":{\"Name\":{\"type\":\"text\",\"width\":120}},\"view\":{}} -->\n| Name |\n| --- |\n| %1 |\n| two |\n\nEnd"_s
                 .arg(longText));
        settle(100);
        const auto shown = [](QQuickItem *cell, int position) {
            QRectF r;
            QMetaObject::invokeMethod(cell, "positionToRectangle", Q_RETURN_ARG(QRectF, r), Q_ARG(int, position));
            return r.left() >= 0 && r.right() <= cell->width();
        };
        QQuickItem *cell = nullptr;
        const std::function<void(QQuickItem *)> look = [&](QQuickItem *at) {
            if (at->isVisible() && at->property("text").toString() == longText && at->property("cursorPosition").isValid()) {
                cell = at;
            }
            for (QQuickItem *child : at->childItems()) {
                look(child);
            }
        };
        look(m_window->contentItem());
        QVERIFY(cell);
        QVERIFY(shown(cell, 0));
        press(u"click start of"_s);
        QCOMPARE(field()->property("text").toString(), longText);
        cell = field();
        press(u"End"_s);
        QVERIFY(shown(cell, longText.size()));
        QVERIFY(!shown(cell, 0));
        // The menu of the row, which can paste there, leaves the caret alone.
        press(u"Left"_s);
        press(u"Left"_s);
        QTest::mouseClick(m_window, Qt::RightButton, {}, cell->mapToScene(QPointF(cell->width() / 2, cell->height() / 2)).toPoint());
        settle(300);
        QVERIFY(!cell->hasActiveFocus());
        QCOMPARE(cell->property("cursorPosition").toInt(), longText.size() - 2);
        QTest::keyClick(m_window, Qt::Key_Escape);
        settle(300);
        // Elsewhere: the beginning again.
        press(u"click two"_s);
        press(u"click start of"_s);
        press(u"End"_s);
        press(u"click two"_s);
        QVERIFY(!cell->hasActiveFocus());
        QVERIFY(shown(cell, 0));
        QVERIFY(model()->toMarkdown().contains(longText));
    }

    /// To look at one case: EDIT_NOTE="- one\\n\\n‹Two›" EDIT_STEPS="Backspace, click one" editortest tryOut
    void tryOut()
    {
        if (!qEnvironmentVariableIsSet("EDIT_NOTE")) {
            QSKIP("no EDIT_NOTE");
        }
        const auto print = [&](const QString &step) {
            fprintf(stdout, "%-24s %s\n%-24s shown: %s\n", qPrintable(step), qPrintable(state().replace(u'\n', u"\\n"_s)), "", qPrintable(shown().join(u" | "_s)));
            if (model()->hasSelection()) {
                fprintf(stdout, "%-24s selected: %s\n", "", qPrintable(selected()));
            }
        };
        for (const QString &note : qEnvironmentVariable("EDIT_NOTE").split(u";;"_s)) {
            open(QString(note).replace(u"\\n"_s, u"\n"_s));
            print(u"(opened)"_s);
            for (const QString &step : qEnvironmentVariable("EDIT_STEPS").split(u", "_s, Qt::SkipEmptyParts)) {
                press(step);
                if (!step.startsWith(u'~')) {
                    print(step);
                }
            }
            for (const QString &complaint : std::exchange(s_complaints, {})) {
                fprintf(stdout, "    QML: %s\n", qPrintable(complaint));
            }
        }
    }

    void longNotes_data()
    {
        QTest::addColumn<QString>("note");
        QTest::addColumn<QString>("steps");
        const auto items = [](const QString &item, int from, int count) {
            QString out;
            for (int i = from; i < from + count; ++i) {
                out += item.contains(u"%1"_s) ? item.arg(i) : item;
            }
            return out;
        };
        // (LONG=1 prints how long each step takes; also for notes of one's own: LONG_FILES="a.md;b.md" EDIT_STEPS="…".)
        const QStringList files = qEnvironmentVariable("LONG_FILES").split(u';', Qt::SkipEmptyParts);
        for (const QString &path : files) {
            QFile file(path);
            QVERIFY2(file.open(QFile::ReadOnly), qPrintable(path));
            QTest::newRow(qPrintable(QFileInfo(path).completeBaseName())) << FrontMatter::split(QString::fromUtf8(file.readAll())).body << qEnvironmentVariable("EDIT_STEPS");
        }
        if (!files.isEmpty()) {
            return;
        }
        const int n = qEnvironmentVariableIntValue("LONG") > 1 ? qEnvironmentVariableIntValue("LONG") : 1500;
        const QString edits = u"type x, Return, type y, Return, BackSpace, ctrl+Z, ctrl+Z, ctrl+Y, ctrl+Z, ctrl+Z, ctrl+Z, ctrl+Z"_s;
        for (const auto &[name, item] : {std::pair("list", u"- item %1\n"_s), std::pair("checklist", u"- [ ] item %1\n"_s), std::pair("numbered list", u"%1. item %1\n"_s)}) {
            QTest::newRow(name) << items(item, 1, 3) + item.arg(4).chopped(1) + u"‸\n"_s + items(item, 5, n) + u"\nEnd"_s << edits;
            QTest::addRow("%s, moved", name) << items(item, 1, 3) + item.arg(4).chopped(1) + u"‸\n"_s + items(item, 5, n) + u"\nEnd"_s
                                             << u"Tab, shift+Tab, Home, BackSpace, Up, Up, ctrl+Z, ctrl+Z"_s;
        }
        QTest::newRow("quote") << u"> one‸\n"_s + items(u">\n> two %1\n"_s, 1, n) + u"\nEnd"_s << edits;
        QTest::newRow("callout") << u"> [!note] Title\n> one‸\n"_s + items(u">\n> two %1\n"_s, 1, n) + u"\nEnd"_s << edits;
        QTest::newRow("paragraphs") << u"one‸\n\n"_s + items(u"two %1\n\n"_s, 1, n) + u"End"_s << edits;
        QTest::newRow("a list in a long note") << u"- one\n- two\n  - three\n- four‸\n- five\n\n"_s + items(u"two %1\n\n"_s, 1, n) + u"End"_s
                                               << edits + u", BackSpace, BackSpace, BackSpace, BackSpace, BackSpace, BackSpace, BackSpace, ctrl+Z, ctrl+Z, ctrl+Z"_s;
        QTest::newRow("above a list") << u"One‸\n\n"_s + items(u"- item %1\n"_s, 1, n) + u"\nEnd"_s << u"type x, Return, type - , type a, Return, ctrl+Z, ctrl+Z, ctrl+Z, ctrl+Z, ctrl+Z"_s;
    }

    /// Of a long note only what is near the window is made, also after an edit that splits or joins its lists:
    /// a block takes some milliseconds, and the window does nothing else meanwhile.
    void longNotes()
    {
        QFETCH(QString, note);
        QFETCH(QString, steps);
        const auto made = [this]() {
            int count = 0;
            const std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
                count += item->property("handlesShown").isValid() ? 1 : 0;
                for (QQuickItem *child : item->childItems()) {
                    walk(child);
                }
            };
            walk(m_window->contentItem());
            return count;
        };
        QElapsedTimer opening;
        opening.start();
        open(note);
        // (Blocks that are made and go again at once show in the time only: all of them would be far more than this.)
        const qint64 most = opening.elapsed() * 3 + 500;
        const auto check = [&](const QString &step, qint64 ms) {
            const int blocks = made();
            if (qEnvironmentVariableIsSet("LONG")) {
                fprintf(stdout, "%-24s %-12s %5d blocks %6d ms\n", QTest::currentDataTag(), qPrintable(step), blocks, int(ms));
            }
            if (qEnvironmentVariableIsSet("LONG_FILES")) {
                if (qEnvironmentVariableIsSet("LONG_KINDS")) { // what there is most of
                    QHash<QString, int> kinds;
                    const auto objects = m_window->findChildren<QObject *>();
                    for (const QObject *object : objects) {
                        ++kinds[QString::fromLatin1(object->metaObject()->className()).section(u"_QML"_s, 0, 0)];
                    }
                    QList<QPair<int, QString>> most;
                    for (auto it = kinds.cbegin(); it != kinds.cend(); ++it) {
                        most << qMakePair(it.value(), it.key());
                    }
                    std::sort(most.rbegin(), most.rend());
                    for (const auto &[count, kind] : most.mid(0, 14)) {
                        fprintf(stdout, "    %6d %s\n", count, qPrintable(kind));
                    }
                }
                return;
            }
            QVERIFY2(blocks < 300, qPrintable(u"%1: %2 blocks"_s.arg(step).arg(blocks)));
            QVERIFY2(ms < most, qPrintable(u"%1: %2 ms, more than %3"_s.arg(step).arg(ms).arg(most)));
        };
        check(u"(opened)"_s, opening.elapsed());
        for (const QString &step : steps.split(u", "_s, Qt::SkipEmptyParts)) {
            QElapsedTimer timer;
            timer.start();
            press(step);
            check(step, timer.elapsed());
        }
    }

    /// Rows and columns that come and go while a cell is edited: the caret is where the note says it is, and what
    /// is typed goes into the cell it shows.
    void tableCells()
    {
        const QString note = u"Top\n\n| aa | bb |\n| :--- | :--- |\n| cc | dd |\n| ee | ff |\n\nEnd\n"_s;
        const auto table = [this]() {
            const QList<TreeItem *> blocks = model()->rootItem()->children();
            return *std::ranges::find(blocks, MDOptions::ElementType::Table, &TreeItem::type);
        };
        const auto check = [&, this](const QString &what) {
            settle();
            QTRY_VERIFY2(field(), qPrintable(what));
            QQuickItem *cell = field();
            while (cell && !cell->property("columnIndex").isValid()) {
                cell = cell->parentItem();
            }
            QVERIFY2(cell, qPrintable(what));
            const int row = model()->focusedTableRow();
            const int column = model()->focusedTableColumn();
            QCOMPARE(cell->property("rowIndex").toInt(), row);
            QCOMPARE(cell->property("columnIndex").toInt(), column);
            const auto texts = table()->data().value(u"mdData"_s).value<QList<QVariantList>>();
            QCOMPARE(field()->property("text").toString(), texts.at(row).at(column).toString());
            press(u"type x"_s);
            model()->flushEdits();
            settle();
            const auto now = table()->data().value(u"mdData"_s).value<QList<QVariantList>>();
            for (int r = 0; r < now.size(); ++r) {
                for (int c = 0; c < now.at(r).size(); ++c) {
                    QCOMPARE(now.at(r).at(c).toString().contains(u'x'), r == row && c == column);
                }
            }
            m_manager.undo();
            settle();
        };
        const auto start = [&](const QString &cell) {
            open(note);
            press(u"click "_s + cell);
        };
        for (const QString &cell : {u"aa"_s, u"dd"_s, u"ee"_s}) {
            start(cell);
            check(cell);
            m_manager.insertColInTable(table(), 0);
            check(cell + u", a column before"_s);
            m_manager.insertRowInTable(table(), 1);
            check(cell + u", a row above"_s);
            m_manager.deleteColumnInTable(table(), 0);
            check(cell + u", the column gone"_s);
            m_manager.deleteRowInTable(table(), 1);
            check(cell + u", the row gone"_s);
            m_manager.undo();
            m_manager.undo();
            check(cell + u", undone"_s);
        }
    }

    /// The panel with the comments: hidden it makes nothing, shown only the cards in sight, and they stay when the
    /// note changes elsewhere (with a reply that is being typed).
    void commentCards()
    {
        QString note = u"Start here\n\n"_s;
        QString data;
        for (int i = 0; i < 300; ++i) {
            note += u"One {==noted==}{#c%1} two\n\n"_s.arg(i);
            data += u"%1\"c%2\":{\"posts\":[{\"author\":\"A\",\"text\":\"why %2\",\"time\":\"2026-12-01T10:00:00Z\"}],\"quote\":\"noted\",\"status\":\"open\"}"_s.arg(i ? u","_s : QString()).arg(i);
        }
        note += u"<!-- marknote-review {\"comments\":{%1}} -->\n"_s.arg(data);
        const auto cards = [this]() {
            QList<QPointer<QQuickItem>> out;
            const std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
                if (item->property("isComment").isValid()) {
                    out << item;
                }
                for (QQuickItem *child : item->childItems()) {
                    walk(child);
                }
            };
            walk(m_window->contentItem());
            return out;
        };
        const auto hide = qScopeGuard([]() {
            Config::self()->setShowReview(false);
        });
        Config::self()->setShowReview(false);
        open(note);
        QCOMPARE(cards().size(), 0);
        QObject *panel = view()->property("reviewPanel").value<QObject *>();
        QVERIFY(panel);
        QTRY_COMPARE(panel->property("count").toInt(), 300); // (the number on the button)
        Config::self()->setShowReview(true);
        QTRY_VERIFY(!cards().isEmpty());
        settle();
        const auto before = cards();
        QVERIFY2(before.size() < 60, qPrintable(QString::number(before.size())));
        TreeItem *first = model()->rootItem()->child(0);
        first = textOf(first) == u"Start here"_s ? first : model()->rootItem()->child(1);
        m_manager.parseBlock(first, u"Start here, and more"_s);
        settle();
        QVERIFY(model()->toMarkdown().contains(u"and more"_s));
        QCOMPARE(cards(), before);
        QVERIFY(!before.contains(nullptr));
    }

    /// What the "/" menu offers for a text: what goes best with it is first (Enter picks that).
    void slashMenu()
    {
        QQmlComponent component(m_engine.get());
        component.loadFromModule("org.kde.marknote", "SlashMenuPopup");
        QScopedPointer<QObject> menu(component.create());
        QVERIFY2(menu, qPrintable(component.errorString()));
        const auto types = [&](const QString &text) {
            menu->setProperty("filterText", text);
            QStringList out;
            const auto items = menu->property("filteredItems").value<QJSValue>().toVariant().toList();
            for (const QVariant &item : items) {
                out << item.toMap().value(u"type"_s).toString();
            }
            return out;
        };
        const std::pair<QString, QString> first[] = {{u"di"_s, u"divider"_s}, {u"ta"_s, u"table"_s}, {u"tod"_s, u"todo"_s}, {u"To-d"_s, u"todo"_s}, {u"co"_s, u"code"_s},
                                                     {u"da"_s, u"database"_s}, {u"pa"_s, u"paragraph"_s}, {u"page"_s, u"page"_s}, {u"h2"_s, u"heading2"_s}, {u"heading 3"_s, u"heading3"_s},
                                                     {u"2"_s, u"heading2"_s}, {u"list"_s, u"unordered_list"_s}, {u"text"_s, u"paragraph"_s}, {u"bulleted"_s, u"unordered_list"_s}, {u"hr"_s, u"divider"_s}, {u"warn"_s, u"callout_WARNING"_s}, {u""_s, u"heading1"_s}};
        for (const auto &[text, type] : first) {
            const QStringList found = types(text);
            QVERIFY2(!found.isEmpty() && found.first() == type, qPrintable(text + u": "_s + found.join(u", "_s)));
            QCOMPARE(found.last(), u"close"_s);
        }
        // Nothing goes with these: there is no menu, and Enter is the text's.
        QCOMPARE(types(u"usr"_s), QStringList());
        QCOMPARE(types(u" "_s), QStringList());
    }

    /// The cells of a database: Enter and the arrows go from one to the next, also when the rows are sorted, and
    /// what is not near the window is not made.
    void databaseCells()
    {
        const auto note = [](const QString &view, const QStringList &names) {
            QString md = u"Top\n\n<!-- marknote-db {\"columns\":{\"N\":{\"type\":\"number\"},\"Name\":{\"type\":\"text\"}},\"view\":{%1}} -->\n| Name | N |\n| --- | --- |\n"_s.arg(view);
            for (int i = 0; i < names.size(); ++i) {
                md += u"| %1 | %2 |\n"_s.arg(names.at(i)).arg(i + 1);
            }
            return QString(md + u"\nEnd\n"_s);
        };
        const auto text = [this]() {
            settle();
            return field() ? field()->property("text").toString() : u"(no field)"_s;
        };
        open(note({}, {u"one"_s, u"two"_s, u"three"_s}));
        press(u"click one"_s);
        press(u"End"_s);
        press(u"type x"_s);
        press(u"Return"_s);
        QCOMPARE(text(), u"two"_s);
        QVERIFY(model()->toMarkdown().contains(u"| onex | 1 |"_s));
        press(u"Down"_s);
        QCOMPARE(text(), u"three"_s);
        press(u"Return"_s); // the last one: a new row
        QCOMPARE(text(), QString());
        press(u"type new"_s);
        press(u"Up"_s);
        QCOMPARE(text(), u"three"_s);
        QVERIFY(model()->toMarkdown().contains(u"| new |"_s));
        m_manager.undo();
        m_manager.undo();
        settle();
        QVERIFY(!model()->toMarkdown().contains(u"new"_s));
        press(u"click two"_s); // (the rows are the ones from before)
        QCOMPARE(text(), u"two"_s);

        open(note(u"\"sort\":[{\"col\":\"N\",\"dir\":\"desc\"}]"_s, {u"one"_s, u"two"_s, u"three"_s}));
        press(u"click three"_s);
        press(u"Return"_s);
        QCOMPARE(text(), u"two"_s);
        press(u"Tab"_s);
        QCOMPARE(text(), u"2"_s);
        press(u"ctrl+A"_s);
        press(u"type 9"_s); // now the first row
        press(u"Return"_s); // (to the one that was below it, as in the web app)
        QCOMPARE(text(), u"1"_s);
        QVERIFY(model()->toMarkdown().contains(u"| two | 9 |"_s));
        press(u"ctrl+A"_s);
        press(u"type 5"_s); // now over the last one: the caret goes with it
        press(u"shift+Tab"_s);
        QCOMPARE(text(), u"one"_s);
        press(u"Up"_s);
        QCOMPARE(text(), u"two"_s);
        press(u"Down"_s);
        press(u"Tab"_s);
        press(u"ctrl+A"_s);
        press(u"type 99"_s); // the first, while the last one is clicked
        press(u"click three"_s);
        QCOMPARE(text(), u"three"_s);
        // The row with the caret becomes the last one: no new row for Enter.
        press(u"click one"_s);
        press(u"Tab"_s);
        press(u"type 0"_s); // (Tab selects what is there)
        press(u"Return"_s);
        QCOMPARE(text(), u"9"_s);
        QVERIFY(model()->toMarkdown().contains(u"| one | 0 |"_s));
        QCOMPARE(model()->toMarkdown().count(u"\n| "_s), 5);
        // The caret is after the text where Enter and the arrows go.
        press(u"type 1"_s);
        press(u"Down"_s);
        press(u"type 2"_s);
        press(u"Up"_s);
        QVERIFY2(model()->toMarkdown().contains(u"| two | 91 |"_s) && model()->toMarkdown().contains(u"| three | 32 |"_s), qPrintable(model()->toMarkdown()));

        // Enter in the last row makes none that the filter would hide.
        open(note(u"\"filter\":{\"and\":[{\"col\":\"N\",\"op\":\"gt\",\"value\":\"1\"}]}"_s, {u"one"_s, u"two"_s, u"three"_s}));
        press(u"click three"_s);
        press(u"End"_s);
        press(u"type !"_s);
        press(u"Return"_s);
        QCOMPARE(model()->toMarkdown().count(u"\n| "_s), 5);
        QVERIFY(model()->toMarkdown().contains(u"| three! | 3 |"_s));

        QStringList many;
        for (int i = 0; i < 1000; ++i) {
            many << u"row%1"_s.arg(i);
        }
        open(note({}, many));
        const auto cells = [this]() {
            QStringList out;
            const std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
                if (item->property("knownAs").isValid()) {
                    out << item->property("value").toString();
                }
                for (QQuickItem *child : item->childItems()) {
                    walk(child);
                }
            };
            walk(m_window->contentItem());
            return out;
        };
        QTRY_VERIFY(cells().contains(u"row50"_s)); // (a screen further down is made too, when there is time)
        QVERIFY2(cells().size() < 400, qPrintable(QString::number(cells().size())));
        QQuickItem *list = view()->property("listView").value<QQuickItem *>();
        QVERIFY(list);
        QMetaObject::invokeMethod(list, "positionViewAtEnd");
        QTRY_VERIFY(cells().contains(u"row999"_s));
        QTRY_VERIFY(!cells().contains(u"row0"_s));
        press(u"click row999"_s);
        press(u"Return"_s);
        QCOMPARE(text(), QString());
        QCOMPARE(model()->toMarkdown().count(u"\n| "_s), 1003);
    }

    void lines_data()
    {
        QTest::addColumn<QString>("note");
        QTest::addColumn<QString>("steps");
        QTest::addColumn<QStringList>("texts");
        const auto row = [](const char *name, const QString &note, const QString &steps, const QStringList &texts) {
            QTest::newRow(name) << note << steps << texts;
        };
        row("line ends", u"First line\nsecond **line**\nthird\n\nE‸nd"_s, {}, {u"First line\nsecond line\nthird"_s, u"End"_s});
        row("line breaks", u"First line  \nsecond\\\nthird\n\nE‸nd"_s, {}, {u"First line\nsecond\nthird"_s, u"End"_s});
        row("in an item, a quote and a callout", u"- one\n  two\n\n> three\n> four\n\n> [!NOTE]\n> five\n> six\n\nE‸nd"_s, {}, {u"one\ntwo"_s, u"three\nfour"_s, u"five\nsix"_s, u"End"_s});
        row("a heading is one line", u"Two\nlines\n=\n\nE‸nd"_s, {}, {u"Two lines"_s, u"End"_s});
        row("pasted", u"One‸\n\nEnd"_s, u"Return, ctrl+V, click End"_s, {u"One"_s, u"The first line of it\nand the second,\nand the third."_s, u"End"_s});
        row("pasted into an item", u"- one‸\n\nEnd"_s, u"Return, ctrl+V, click End"_s, {u"one"_s, u"The first line of it\nand the second,\nand the third."_s, u"End"_s});
        row("pasted, two paragraphs", u"One ‸\n\nEnd"_s, u"paste2, click End"_s, {u"One The first\nparagraph."_s, u"The second\none."_s, u"End"_s});
    }

    /// A paragraph is shown in the lines it has, as while it is edited: text pasted from a PDF has many.
    void lines()
    {
        QFETCH(QString, note);
        QFETCH(QString, steps);
        QFETCH(QStringList, texts);
        open(note);
        QGuiApplication::clipboard()->setText(u"The first line of it\nand the second,\nand the third."_s);
        for (const QString &step : steps.split(u", "_s, Qt::SkipEmptyParts)) {
            if (step == u"paste2"_s) {
                QGuiApplication::clipboard()->setText(u"The first\nparagraph.\n\nThe second\none."_s);
            }
            press(step == u"paste2"_s ? u"ctrl+V"_s : step);
        }
        const auto linesShown = [&]() {
            QStringList out;
            for (QString text : shown()) {
                out << text.replace(QRegularExpression(u"[\u2028\u2029]"_s), u"\n"_s).trimmed();
            }
            return out;
        };
        QCOMPARE(linesShown(), texts);
        // The same when the note is opened again.
        const QString md = model()->toMarkdown();
        model()->clearFocus();
        model()->setDocument(TreeItem::parseMarkdown(md, QString()));
        settle();
        QCOMPARE(linesShown(), texts);
    }

    void drag_data()
    {
        QTest::addColumn<QString>("note");
        QTest::addColumn<QString>("steps");
        QTest::addColumn<QString>("selection");
        const auto row = [](const char *name, const QString &note, const QString &steps, const QString &selection) {
            QTest::newRow(name) << note << steps << selection;
        };
        const QString list = u"Above\n\n- one\n- two\n- three\n- four\n\nBel‸ow"_s;
        row("some bullets", list, u"drag one > three"_s, u"- one\n- two\n- three"_s);
        row("from the bottom up", list, u"drag three > two"_s, u"- two\n- three"_s);
        row("one bullet", u"- one\n- some words in here\n- three\n\nBel‸ow"_s, u"drag some > here"_s, u"- some words in here"_s);
        row("all of them", list, u"drag one > four"_s, u"- one\n- two\n- three\n- four"_s);
        row("in at once", list, u"drag-fast one > three"_s, u"- one\n- two\n- three"_s);
        row("into the list", list, u"drag Above > two"_s, u"Above\n\n- one\n- two"_s);
        row("out of the list", list, u"drag three > Below"_s, u"- three\n- four\n\nBelow"_s);
        row("over the list", list, u"drag Above > Below"_s, u"Above\n\n- one\n- two\n- three\n- four\n\nBelow"_s);
        row("from the text being edited", u"- one\n- tw‸o\n- three\n- four"_s, u"drag two > three"_s, u"- two\n- three"_s);
        row("over the text being edited", u"- one\n- tw‸o\n- three\n- four"_s, u"drag one > three"_s, u"- one\n- two\n- three"_s);
        row("up from the text being edited", u"- one\n- two\n- three\n- fo‸ur"_s, u"drag four > two"_s, u"- two\n- three\n- four"_s);
        row("in the text being edited", u"- one\n- some wo‸rds in here\n- three"_s, u"drag some > here"_s, QString());
        row("fast from the text being edited", u"- one\n- tw‸o\n- three\n- four"_s, u"drag-fast two > four"_s, u"- two\n- three\n- four"_s);
        row("out of a to-do list", u"<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nTw‸o\n\nThree"_s, u"Up, Up, drag call > Two"_s, u"<!-- marknote-todo -->\n- [ ] buy milk\n- [ ] call home\n\nTwo"_s);
        row("in code", u"One\n\n```\naaa\nb‸bb\nccc\n```\n\nTwo"_s, u"drag aaa > ccc"_s, QString());
        row("out of code", u"One\n\n```\naaa\nb‸bb\nccc\n```\n\nTwo"_s, u"drag ccc > Two"_s, u"```\naaa\nbbb\nccc\n```\n\nTwo"_s);
        row("out of a table", u"| a | b |\n| :--- | :--- |\n| ccc | ddd |\n\nTw‸o\n\nThree"_s, u"click ccc, drag ccc > Two"_s, u"| a | b |\n| :--- | :--- |\n| ccc | ddd |\n\nTwo"_s);
        row("just typed", u"- one\n- two‸\n- three"_s, u"Return, type new, drag two > new"_s, u"- two\n- new"_s);
        const QString nested = u"- one\n  - aaa\n  - bbb\n- two\n  - ccc\n  - ddd\n- three\n\nBel‸ow"_s;
        row("nested: some", nested, u"drag aaa > bbb"_s, u"- aaa\n- bbb"_s);
        row("nested: a part", nested, u"drag ddd > ccc"_s, u"- ccc\n- ddd"_s);
        row("nested: with their item", nested, u"drag one > aaa"_s, u"- one\n  - aaa\n  - bbb"_s);
        row("nested: and on", nested, u"drag bbb > two"_s, u"- bbb\n- two\n  - ccc\n  - ddd"_s);
        row("nested: to the next ones", nested, u"drag bbb > three"_s, u"- bbb\n- two\n  - ccc\n  - ddd\n- three"_s);
        row("numbers and boxes", u"1. one\n2. two\n3. three\n\n- [ ] four\n- [x] five\n- [ ] six\n\nBel‸ow"_s, u"drag two > five"_s, u"2. two\n3. three\n\n- [ ] four\n- [x] five"_s);
        // Shift and the arrows go item by item too.
        const QString listed = u"Above\n\n- one\n- tw‸o\n- three\n- four\n\nBelow"_s;
        row("keys: down", listed, u"shift+Down"_s, u"- two\n- three"_s);
        row("keys: down, twice", listed, u"shift+Down, shift+Down"_s, u"- two\n- three\n- four"_s);
        row("keys: down, out of the list", listed, u"shift+Down, shift+Down, shift+Down"_s, u"- two\n- three\n- four\n\nBelow"_s);
        row("keys: up", listed, u"shift+Up"_s, u"- one\n- two"_s);
        row("keys: up, out of the list", listed, u"shift+Up, shift+Up"_s, u"Above\n\n- one\n- two"_s);
        row("keys: down and up", listed, u"shift+Down, shift+Down, shift+Up"_s, u"- two\n- three"_s);
        row("keys: back, and the other way", listed, u"shift+Down, shift+Up, shift+Up"_s, u"- one\n- two"_s);
        row("keys: into a list", u"Abo‸ve\n\n- one\n- two\n- three"_s, u"shift+Down"_s, u"Above\n\n- one"_s);
        row("keys: over a list", u"Abo‸ve\n\n- one\n- two\n\nBelow"_s, u"shift+Down, shift+Down, shift+Down"_s, u"Above\n\n- one\n- two\n\nBelow"_s);
        row("keys: to the end", listed, u"ctrl+shift+End"_s, u"- two\n- three\n- four\n\nBelow"_s);
        row("keys: to the start", listed, u"ctrl+shift+Home"_s, u"Above\n\n- one\n- two"_s);
        row("keys: after a drag", list, u"drag two > three, shift+Down"_s, u"- two\n- three\n- four"_s);
        row("keys: after a drag, up", list, u"drag one > three, shift+Up"_s, u"- one\n- two"_s);
        row("keys: after the handle", list, u"handle two, shift+Down, shift+Down"_s, u"- two\n- three\n- four"_s);
        row("keys: after all", list, u"ctrl+A, ctrl+A, shift+Up"_s, u"Above\n\n- one\n- two\n- three\n- four"_s);
        const QString levels = u"- one\n  - aaa\n  - bbb\n- tw‸o\n  - ccc\n  - ddd\n- three"_s;
        row("keys: an item goes with those under it", levels, u"shift+Down"_s, u"- two\n  - ccc\n  - ddd"_s);
        row("keys: and on", levels, u"shift+Down, shift+Down"_s, u"- two\n  - ccc\n  - ddd\n- three"_s);
        row("keys: up to an inner item", levels, u"shift+Up"_s, u"- bbb\n- two\n  - ccc\n  - ddd"_s);
        row("keys: up to the item it is under", levels, u"shift+Up, shift+Up, shift+Up"_s, u"- one\n  - aaa\n  - bbb\n- two\n  - ccc\n  - ddd"_s);
        row("keys: from an inner item", u"- one\n  - aa‸a\n  - bbb\n- two"_s, u"shift+Down, shift+Down"_s, u"- aaa\n- bbb\n- two"_s);
        row("keys: in a callout", u"> [!NOTE]\n> fi‸rst\n>\n> - one\n> - two\n\nBelow"_s, u"shift+Down"_s, u"first\n\n- one"_s);
        row("keys: a folded toggle", u"On‸e\n\n> [!toggle]- title\n> in it\n\nBelow"_s, u"shift+Down"_s, u"One\n\n> [!toggle]- title\n> in it"_s);
        row("keys: a second paragraph", u"- one\n  \n  mo‸re\n\n- two\n\n- three"_s, u"shift+Down"_s, u"more\n\n- two"_s);
        const QString quotes = u"> quote with words\n>\n> more\n\n> [!NOTE]\n> first\n>\n> - one\n> - two\n>\n> last\n\n> [!toggle]+ title\n> in\n>\n> it\n\nBel‸ow"_s;
        row("in a quote", quotes, u"drag quote > words"_s, u"quote with words"_s);
        row("a quote", quotes, u"drag quote > more"_s, u"> quote with words\n>\n> more"_s);
        row("in a callout", quotes, u"drag first > one"_s, u"first\n\n- one"_s);
        row("a list in a callout", quotes, u"drag one > two"_s, u"- one\n- two"_s);
        row("a callout", quotes, u"drag last > first"_s, u"> [!NOTE]\n> first\n>\n> - one\n> - two\n>\n> last"_s);
        row("out of a callout", quotes, u"drag two > title"_s, u"- two\n\nlast\n\n> [!toggle]+ title\n> in\n>\n> it"_s);
        row("in a toggle", quotes, u"drag in > in"_s, u""_s); // (not moved: a click)
        row("a toggle by its title", quotes, u"drag title > in"_s, u"> [!toggle]+ title\n> in\n>\n> it"_s);
    }

    /// Dragging over blocks selects those: of a list, only the items dragged over.
    void drag()
    {
        QFETCH(QString, note);
        QFETCH(QString, steps);
        QFETCH(QString, selection);
        open(note);
        for (const QString &step : steps.split(u", "_s, Qt::SkipEmptyParts)) {
            press(step);
            if (QTest::currentTestFailed()) {
                return;
            }
        }
        QCOMPARE(selected(), selection);
        QVERIFY2(s_complaints.isEmpty(), qPrintable(s_complaints.join(u'\n')));
    }

    void keys()
    {
        QFETCH(QString, note);
        QFETCH(QString, steps);
        QFETCH(QString, after);
        open(note);
        if (QTest::currentTestFailed()) {
            return;
        }
        for (const QString &step : steps.split(u", "_s, Qt::SkipEmptyParts)) {
            press(step);
        }
        QCOMPARE(state(), after);
    }

    /// The arrow keys reach every line of every block, from the first to the last and back.
    void walk_data()
    {
        notes();
    }
    void walk()
    {
        QFETCH(QString, note);
        for (const QString &key : {u"Down"_s, u"Up"_s, u"Right"_s, u"Left"_s}) {
            const bool forwards = key == u"Down"_s || key == u"Right"_s;
            model()->setDocument(TreeItem::parseMarkdown(note, QString()));
            settle();
            QList<TreeItem *> blocks;
            const std::function<void(TreeItem *)> collect = [&](TreeItem *item) {
                for (TreeItem *child : item->children()) {
                    const QVariantMap data = child->data();
                    if (data.contains(u"md"_s) || data.contains(u"text"_s) || child->type() == MDOptions::ElementType::Table) {
                        blocks << child;
                    } else if (!child->folded()) {
                        collect(child);
                    } else {
                        blocks << child->child(0);
                    }
                }
            };
            collect(model()->rootItem());
            TreeItem *start = forwards ? blocks.first() : blocks.last();
            model()->requestFocus(start, forwards ? 0 : -1);
            settle();
            QList<TreeItem *> met;
            qreal y = forwards ? -1e9 : 1e9;
            QString last;
            for (int i = 0; i < 1500; ++i) {
                QQuickItem *at = field();
                QVERIFY2(at && blockOf(at), qPrintable(key + u" after "_s + (met.isEmpty() ? QString() : textOf(met.last()))));
                if (!met.contains(blockOf(at))) {
                    met << blockOf(at);
                }
                // Never back, and Up and Down never past a line.
                const QRectF caret = at->property("cursorRectangle").toRectF();
                const qreal now = at->mapToItem(m_window->contentItem()->childItems().first(), caret.center()).y() + scrolled();
                const bool table = blockOf(at)->type() == MDOptions::ElementType::Table;
                QVERIFY2(table || (forwards ? now >= y - 1 : now <= y + 1), qPrintable(key + u" in "_s + textOf(blockOf(at))));
                y = table ? y : now;
                const QString where = QString::number(quintptr(at)) + u':' + at->property("cursorPosition").toString();
                if (where == last) {
                    break; // the end
                }
                last = where;
                press(key);
            }
            QStringList missed;
            for (TreeItem *block : std::as_const(blocks)) {
                if (!met.contains(block)) {
                    missed << textOf(block);
                }
            }
            QVERIFY2(missed.isEmpty(), qPrintable(key + u" misses: "_s + missed.join(u" | "_s)));
            QCOMPARE(canonical(model()->toMarkdown()), canonical(note));
        }
    }

    /// Up and Down go line by line in a paragraph that wraps, and leave it only from its first or last line.
    void wrapped()
    {
        QString text;
        for (int i = 0; i < 60; ++i) {
            text += u"word%1 "_s.arg(i);
        }
        text = text.trimmed();
        open(u"Before\n\n‸"_s + text + u"\n\nAfter"_s);
        TreeItem *block = blockOf(field());
        int lines = 1;
        for (; lines < 50; ++lines) {
            press(u"Down"_s);
            if (blockOf(field()) != block) {
                break;
            }
        }
        QVERIFY(lines > 2 && lines < 50);
        QCOMPARE(state(), u"Before\n\n"_s + text + u"\n\n‸After"_s);
        for (int i = 0; i < lines; ++i) {
            press(u"Up"_s);
            QCOMPARE(blockOf(field()), block);
        }
        QCOMPARE(state(), u"Before\n\n‸"_s + text + u"\n\nAfter"_s);
        press(u"shift+Down"_s);
        QVERIFY(!model()->hasSelection());
        const int selected = field()->property("selectedText").toString().size();
        QVERIFY(selected > 10 && selected < text.size());
        press(u"Backspace"_s);
        QCOMPARE(state(), u"Before\n\n‸"_s + text.mid(selected) + u"\n\nAfter"_s);
    }

    /// Any keys in any order: each does what it should, and undoing it all brings the note back.
    void randomKeys_data()
    {
        notes();
    }
    void randomKeys()
    {
        QFETCH(QString, note);
        const int rounds = qEnvironmentVariableIsSet("ROUNDS") ? qEnvironmentVariableIntValue("ROUNDS") : 4;
        const int first = qEnvironmentVariableIntValue("SEED");
        const QStringList any{u"type x"_s, u"type y"_s, u"type z"_s, u"type x"_s, u"Backspace"_s, u"Backspace"_s, u"Backspace"_s, u"Backspace"_s, u"Delete"_s, u"Delete"_s, u"Return"_s, u"Return"_s,
                              u"shift+Return"_s, u"Left"_s, u"Right"_s, u"Up"_s, u"Down"_s, u"Home"_s, u"Home"_s, u"End"_s, u"End"_s, u"shift+Home"_s, u"shift+Home"_s, u"shift+End"_s, u"shift+Left"_s, u"shift+Right"_s,
                              u"shift+Up"_s, u"shift+Down"_s, u"ctrl+A"_s, u"ctrl+Left"_s, u"ctrl+Right"_s, u"ctrl+shift+Left"_s, u"ctrl+Backspace"_s, u"ctrl+Z"_s, u"ctrl+Z"_s, u"ctrl+shift+Z"_s, u"ctrl+C"_s, u"ctrl+V"_s, u"ctrl+V"_s, u"ctrl+X"_s, u"Tab"_s, u"shift+Tab"_s, u"click"_s, u"click"_s,
                              u"drag"_s, u"drag"_s, u"drag"_s, u"join"_s, u"wait 520"_s, u"away, back"_s,
                              u"block copy"_s, u"block del"_s, u"block up"_s, u"block down"_s, u"block case"_s, u"block color"_s, u"turn"_s, u"turn"_s};
        const QStringList words{u"Alpha"_s, u"one two"_s, u"three"_s, u"four"_s, u"Gamma"_s, u"second"_s, u"task"_s, u"Head"_s, u"Last"_s, u"Title"_s, u"Start"_s, u"quote"_s, u"more"_s,
                                u"callout"_s, u"in it"_s, u"open"_s, u"inside"_s, u"folded"_s, u"End"_s, u"code two"_s, u"Between"_s, u"bold"_s, u"link"_s, u"first"_s, u"last"_s, u"done"_s, u"width"_s, u"while"_s, u"Third"_s, u"plan"_s, u"noted"_s, u"All of"_s, u"more of"_s, u"third"_s, u"Under"_s, u"cc"_s};
        for (int seed = first; seed < first + rounds; ++seed) {
            QRandomGenerator r(seed);
            const auto somewhere = [&]() {
                QStringList here;
                for (const QString &word : words) {
                    if (note.contains(word)) {
                        here << word;
                    }
                }
                return here.at(r.bounded(int(here.size())));
            };
            QStringList steps{u"click "_s + somewhere()};
            for (int i = 0; i < 14; ++i) {
                const QString step = any.at(r.bounded(int(any.size())));
                steps << (step == u"block color"_s ? QStringList{u"block color color:red"_s, u"block color back:yellow"_s, u"block color color:"_s, u"block color"_s}.at(r.bounded(4)) : step == u"block case"_s ? u"block case %1"_s.arg(r.bounded(3)) : step == u"turn"_s ? u"turn "_s + m_manager.blockKinds().at(r.bounded(int(m_manager.blockKinds().size()))) : step == u"click"_s ? u"click "_s + somewhere() : step == u"drag"_s ? u"drag %1 > %2"_s.arg(somewhere(), somewhere()) : step);
            }
            QString wrong = play(note, steps);
            if (wrong.isEmpty()) {
                // The same keys, as fast as they come (not those that need the mouse, time or a shortcut).
                QStringList quick = steps.first(1) + steps.mid(1).filter(QRegularExpression(u"^(?!click|drag|wait|away|ctrl|block|turn)"_s));
                const auto differ = [&](const QStringList &keys) {
                    return pressed(note, keys, true) != pressed(note, keys, false);
                };
                if (differ(quick)) {
                    for (int i = int(quick.size()) - 1; i > 0; --i) {
                        QStringList fewer = quick;
                        fewer.removeAt(i);
                        if (differ(fewer)) {
                            quick = fewer;
                        }
                    }
                    fail(u"seed %1, fast: %2\n   fast %3\n   slow %4"_s.arg(QString::number(seed), quick.join(u", "_s), pressed(note, quick, true), pressed(note, quick, false)));
                }
                continue;
            }
            // The fewest of them it takes.
            for (int i = int(steps.size()) - 1; i >= 0; --i) {
                QStringList fewer = steps;
                fewer.removeAt(i);
                if (const QString still = play(note, fewer); !still.isEmpty()) {
                    steps = fewer;
                    wrong = still;
                }
            }
            fail(u"seed %1: %2\n   %3"_s.arg(QString::number(seed), steps.join(u", "_s), wrong));
        }
    }

    /// Viewing changes nothing, whatever the keys. What is suggested leaves the note as it was once it is rejected.
    void modes_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("note");
        for (const char *mode : {"viewing", "suggesting"}) {
            QTest::addRow("%s", mode) << QString::fromLatin1(mode)
                                      << u"# Title one\n\nAlpha *beta* gamma\n\n- one two\n- three\n\nGamma `code` delta\n\n| aa | bb |\n| :--- | :--- |\n| cc | dd |\n\n## Head two\n\nLast line\n"_s;
        }
    }
    void modes()
    {
        QFETCH(QString, mode);
        QFETCH(QString, note);
        auto *actions = m_engine->singletonInstance<QObject *>("org.kde.marknote", "EditorActions");
        QVERIFY(actions);
        const auto restore = qScopeGuard([&]() {
            actions->setProperty("mode", u"editing"_s);
        });
        const bool viewing = mode == u"viewing"_s;
        QStringList any{u"type x"_s, u"type y"_s, u"type z"_s, u"Backspace"_s, u"Backspace"_s, u"Backspace"_s, u"Delete"_s, u"Left"_s, u"Right"_s, u"Up"_s, u"Down"_s, u"Home"_s, u"End"_s, u"shift+Home"_s,
                        u"shift+End"_s, u"shift+Left"_s, u"shift+Right"_s, u"ctrl+Left"_s, u"ctrl+shift+Left"_s, u"ctrl+Backspace"_s, u"ctrl+Z"_s, u"click Alpha"_s, u"click three"_s, u"click Gamma"_s, u"click Last"_s, u"wait 520"_s};
        if (viewing) {
            any << u"Return"_s << u"shift+Return"_s << u"Tab"_s << u"shift+Tab"_s << u"shift+Down"_s << u"shift+Up"_s << u"ctrl+A"_s << u"click cc"_s << u"ctrl+shift+Z"_s;
        }
        const int rounds = qEnvironmentVariableIsSet("ROUNDS") ? qEnvironmentVariableIntValue("ROUNDS") : 4;
        const int first = qEnvironmentVariableIntValue("SEED");
        const auto check = [&](const QStringList &steps) -> QString {
            actions->setProperty("mode", u"editing"_s);
            model()->clearSelection();
            model()->clearFocus();
            model()->setDocument(TreeItem::parseMarkdown(note, QString()));
            actions->setProperty("mode", mode);
            settle();
            if (m_manager.readOnly() != viewing) {
                return u"(viewing is not read-only)"_s;
            }
            s_complaints.clear();
            QString was = canonical(note);
            for (const QString &step : steps) {
                if (step.startsWith(u"click "_s) && placeOf(step.mid(6)).isNull()) {
                    continue;
                }
                press(step);
                model()->flushEdits();
                const QString now = model()->toMarkdown();
                const QString left = viewing ? now : Review::split(Review::apply(now, QJsonObject{{u"type"_s, u"rejectAll"_s}}).value_or(now)).body;
                if (canonical(left) != canonical(note)) {
                    return step + u"\n   before "_s + was + u"\n   after  "_s + canonical(now) + u"\n   left   "_s + canonical(left);
                }
                was = canonical(now);
                if (!s_complaints.isEmpty()) {
                    return step + u"\n   QML: "_s + std::exchange(s_complaints, {}).join(u'\n');
                }
            }
            return {};
        };
        for (int seed = first; seed < first + rounds; ++seed) {
            QRandomGenerator r(seed);
            QStringList steps{u"click Alpha"_s};
            for (int i = 0; i < 20; ++i) {
                steps << any.at(r.bounded(int(any.size())));
            }
            QString wrong = check(steps);
            if (wrong.isEmpty()) {
                continue;
            }
            for (int i = int(steps.size()) - 1; i >= 0; --i) {
                QStringList fewer = steps;
                fewer.removeAt(i);
                if (const QString still = check(fewer); !still.isEmpty()) {
                    steps = fewer;
                    wrong = still;
                }
            }
            fail(u"seed %1: %2\n   %3"_s.arg(QString::number(seed), steps.join(u", "_s), wrong));
        }
    }

    /// Back from viewing (or suggesting), what is typed is in the note again.
    void backToEditing()
    {
        auto *actions = m_engine->singletonInstance<QObject *>("org.kde.marknote", "EditorActions");
        for (const QString &mode : {u"viewing"_s, u"suggesting"_s, u"viewing"_s}) {
            open(u"One‸\n\nTwo"_s);
            actions->setProperty("mode", mode);
            settle();
            press(u"type x"_s);
            press(u"wait 520"_s);
            actions->setProperty("mode", u"editing"_s);
            settle();
            open(u"One‸\n\nTwo"_s);
            press(u"type x"_s);
            press(u"click Two"_s);
            QCOMPARE(state(), u"Onex\n\nT‸wo"_s);
            QVERIFY(shown().contains(u"Onex"_s));
        }
    }

    /// With a linked Google Doc syncing all the while, the same keys give the same note.
    void linkedDoc()
    {
        class SlowApi : public GDocs::FakeApi
        {
        public:
            std::optional<QJsonObject> get(const QString &docId, GDocs::ApiError *error) override
            {
                QThread::msleep(40);
                return FakeApi::get(docId, error);
            }
        };
        const QString note = u"# Title one\n\nAlpha beta\n\n- one two\n- three `code` more\n  - four five\n- six\n\nGamma delta\n\n> quote me\n\n## Head two\n\nLast line\n"_s;
        const QStringList any{u"type x"_s, u"type y"_s, u"type z"_s, u"Backspace"_s, u"Backspace"_s, u"Backspace"_s, u"Backspace"_s, u"Delete"_s, u"Return"_s, u"Return"_s, u"Left"_s, u"Right"_s, u"Up"_s, u"Down"_s, u"Home"_s, u"End"_s,
                              u"shift+Home"_s, u"shift+Home"_s, u"shift+End"_s, u"shift+Down"_s, u"Tab"_s, u"click Alpha"_s, u"click four"_s, u"click Gamma"_s, u"click Last"_s, u"click quote"_s, u"wait 30"_s, u"wait 520"_s};
        const int rounds = qEnvironmentVariableIsSet("ROUNDS") ? qEnvironmentVariableIntValue("ROUNDS") : 4;
        const int first = qEnvironmentVariableIntValue("SEED");
        const auto run = [&](const QStringList &steps, int seed, bool linked, QString *problem) {
            SlowApi api;
            GoogleDocLink::setApiOverride(&api);
            const auto done = qScopeGuard([]() {
                GoogleDocLink::setApiOverride(nullptr);
            });
            QRandomGenerator r(seed);
            const QString text = GDocs::publish(note, u"T"_s, api).text;
            model()->clearSelection();
            model()->clearFocus();
            model()->setDocument(TreeItem::parseMarkdown(text, QString()));
            settle();
            GoogleDocLink link;
            if (linked) {
                link.setCommandManager(&m_manager);
                link.setModel(model());
                link.setActive(true);
            }
            for (const QString &step : steps) {
                if (!step.startsWith(u"click "_s) || !placeOf(step.mid(6)).isNull()) {
                    press(step);
                }
                if (linked && r.bounded(2)) {
                    link.syncNow();
                }
            }
            if (linked) {
                // What is in the way of the last results is left; then nothing is left to do.
                model()->clearSelection();
                model()->clearFocus();
                view()->forceActiveFocus();
                for (int i = 0; i < 40 && (i < 3 || link.status() != u"synced"_s); ++i) {
                    link.syncNow();
                    for (int n = 0; n < 100 && link.busy(); ++n) {
                        QTest::qWait(10);
                    }
                }
                const GDocs::SyncResult again = GDocs::syncNote(model()->toMarkdown(), api);
                if (again.docChanged || again.noteChanged) {
                    *problem = u"(it does not settle: %1)"_s.arg(link.status());
                }
            }
            settle(20);
            model()->flushEdits();
            s_complaints.clear();
            return canonical(Review::split(model()->toMarkdown()).body);
        };
        for (int seed = first; seed < first + rounds; ++seed) {
            QRandomGenerator r(seed);
            QStringList steps{u"click three"_s};
            for (int i = 0; i < 16; ++i) {
                steps << any.at(r.bounded(int(any.size())));
            }
            QString problem;
            const QString alone = run(steps, seed, false, &problem);
            const QString linked = run(steps, seed, true, &problem);
            if (alone != linked || !problem.isEmpty()) {
                fail(u"seed %1: %2\n   alone  %3\n   linked %4\n   %5"_s.arg(QString::number(seed), steps.join(u", "_s), QString(alone).replace(u'\n', u"\\n"_s), QString(linked).replace(u'\n', u"\\n"_s), problem));
            }
        }
    }
};

int main(int argc, char *argv[])
{
    qputenv("QT_QUICK_BACKEND", "software");
    QQuickStyle::setStyle(u"Basic"_s);
    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain("marknote");
    EditorTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "editortest.moc"
