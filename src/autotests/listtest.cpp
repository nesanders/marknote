// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../joinlines.h"
#include "../noteimage.h"
#include "../quickopen.h"
#include "../styles.h"
#include "../turninto.h"
#include "../words.h"
#include "../colors.h"
#include "../commands/commandmanager.h"
#include "../mdtreemodel/mdtreemodel.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>
#include <md4qt/parser.h>

using namespace Qt::Literals::StringLiterals;

/// List and checklist editing: indent/outdent, moves, merges, item types.
class ListTest : public QObject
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

    /// The text block (paragraph/heading) whose markdown is @p text.
    static TreeItem *find(TreeItem *root, const QString &text)
    {
        for (TreeItem *c : root->children()) {
            if (c->data().value(u"md"_s).toString() == text) {
                return c;
            }
            if (TreeItem *f = find(c, text)) {
                return f;
            }
        }
        return nullptr;
    }

    struct Doc {
        MDTreeModel model;
        CommandManager manager;
        explicit Doc(const QString &md)
        {
            load(model, md);
            manager.setModel(&model);
        }
        TreeItem *at(const QString &text)
        {
            TreeItem *t = find(model.rootItem(), text);
            if (!t) {
                qWarning() << "no block" << text << "in" << model.toMarkdown();
            }
            return t;
        }
        QString md()
        {
            return model.toMarkdown();
        }
    };

private Q_SLOTS:
    // A heading written with a line of "===" or "---" under it is one, and stays one when edited.
    void underlinedHeadings_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::addColumn<QString>("edited"); // as the editor gets it
        QTest::addColumn<QString>("after");
        QTest::newRow("===") << u"Title\n=====\n\nText\n"_s << u"# Title"_s << u"# Title!\n\nText\n"_s;
        QTest::newRow("---") << u"Part\n---\n\nText\n"_s << u"## Part"_s << u"## Part!\n\nText\n"_s;
        QTest::newRow("over two lines") << u"One\ntwo\n---\n\nText\n"_s << u"## One two"_s << u"## One two!\n\nText\n"_s;
        QTest::newRow("the usual") << u"### Part\n\nText\n"_s << u"### Part"_s << u"### Part!\n\nText\n"_s;
        QTest::newRow("a line under one") << u"## Part\n\n---\n\nText\n"_s << u"## Part"_s << u"## Part!\n\n---\n\nText\n"_s;
    }

    void underlinedHeadings()
    {
        QFETCH(QString, markdown);
        QFETCH(QString, edited);
        QFETCH(QString, after);
        Doc d(markdown);
        QCOMPARE(d.md().section(u"\n\nText"_s, 0, 0).remove(QRegularExpression(u"[=-]+$"_s)), markdown.section(u"\n\nText"_s, 0, 0).remove(QRegularExpression(u"[=-]+$"_s)));
        TreeItem *heading = d.at(edited);
        QVERIFY(heading);
        d.manager.editText(heading, edited, edited + u'!', edited.size(), edited.size() + 1);
        QCOMPARE(d.md(), after);
        d.manager.undo();
        QCOMPARE(d.md().section(u'\n', 0, 0), edited);
    }

    // The lines of a formula stay where they are, whatever it is in.
    void formulaLines()
    {
        const QString md = u"$$\na\n\\\\\nb\n$$\n\n> $$\n> x\n> $$\n\n- one\n\n  $$\n  y\n  $$\n\n- two\n\nText $a$ and $$b$$.\n"_s;
        Doc d(md);
        const auto written = [&d]() {
            return d.md().replace(u"\n  \n"_s, u"\n\n"_s);
        };
        QCOMPARE(written(), md);
        d.manager.editText(d.at(u"two"_s), u"two"_s, u"three"_s, 3, 5);
        QCOMPARE(written(), QString(md).replace(u"two"_s, u"three"_s));
    }

    // Tab/Shift+Tab keep each item's checkbox (and its tick) and text; only
    // ordered/unordered follows the list it joins (so it stays one list).
    void indentKeepsItsCheckbox()
    {
        Doc d(u"- [ ] Totoro\n  - Note\n- [x] Asmodee\n- [ ] New kit\n"_s);
        d.manager.indentListItem(d.at(u"Asmodee"_s), 0);
        QCOMPARE(d.md(), u"- [ ] Totoro\n  - Note\n  - [x] Asmodee\n- [ ] New kit\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- [ ] Totoro\n  - Note\n- [x] Asmodee\n- [ ] New kit\n"_s);
    }

    void outdentKeepsItsCheckbox()
    {
        Doc d(u"- Totoro\n  - [ ] Asmodee\n  - [x] Other\n- [ ] New kit\n"_s);
        QVERIFY(d.manager.deIndentListItem(d.at(u"Asmodee"_s), 0));
        QCOMPARE(d.md(), u"- Totoro\n- [ ] Asmodee\n  - [x] Other\n- [ ] New kit\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- Totoro\n  - [ ] Asmodee\n  - [x] Other\n- [ ] New kit\n"_s);
        // A plain bullet under a checklist item stays a bullet.
        Doc e(u"- [ ] Totoro\n  - Asmodee\n"_s);
        QVERIFY(e.manager.deIndentListItem(e.at(u"Asmodee"_s), 0));
        QCOMPARE(e.md(), u"- [ ] Totoro\n- Asmodee\n"_s);
    }

    void indentAndOutdentCarryChildren()
    {
        Doc d(u"- [ ] A\n- [ ] B\n  - [ ] B1\n"_s);
        d.manager.indentListItem(d.at(u"B"_s), 0);
        QCOMPARE(d.md(), u"- [ ] A\n  - [ ] B\n    - [ ] B1\n"_s);
        QVERIFY(d.manager.deIndentListItem(d.at(u"B"_s), 0));
        QCOMPARE(d.md(), u"- [ ] A\n- [ ] B\n  - [ ] B1\n"_s);
        // The first item cannot be indented, the top level cannot be outdented: nothing changes.
        d.manager.indentListItem(d.at(u"A"_s), 0);
        QVERIFY(!d.manager.deIndentListItem(d.at(u"A"_s), 0));
        QCOMPARE(d.md(), u"- [ ] A\n- [ ] B\n  - [ ] B1\n"_s);
    }

    // Dragging an item's text moves the whole item: its checkbox and
    // sub-items go along, and nothing is left behind (the empty bullet).
    void movingTheTextMovesTheItem()
    {
        Doc d(u"- [ ] Totoro\n  - [ ] Asmodee\n- [ ] New kit\n"_s);
        TreeItem *asmodee = d.at(u"Asmodee"_s);
        TreeItem *newKit = d.at(u"New kit"_s);
        // Dropped on the lower half of "New kit": after it.
        d.manager.moveBlock(asmodee, newKit->parent(), 1);
        QVERIFY(!d.md().contains(u"- \n"_s));
        QVERIFY(d.md().contains(u"- [ ] Asmodee"_s));
        QCOMPARE(d.md(), u"- [ ] Totoro\n- [ ] New kit\n- [ ] Asmodee\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- [ ] Totoro\n  - [ ] Asmodee\n- [ ] New kit\n"_s);
    }

    // Dragging sideways changes the level, in the same undo step.
    void movingSidewaysChangesTheLevel()
    {
        Doc d(u"- [ ] A\n- [ ] B\n- [ ] C\n"_s);
        TreeItem *c = d.at(u"C"_s);
        d.manager.moveListItem(c, c->parent()->parent(), c->parent()->row(), 1);
        QCOMPARE(d.md(), u"- [ ] A\n- [ ] B\n  - [ ] C\n"_s);
        c = d.at(u"C"_s);
        d.manager.moveListItem(c, c->parent()->parent(), c->parent()->row(), -1);
        QCOMPARE(d.md(), u"- [ ] A\n- [ ] B\n- [ ] C\n"_s);
        // Moved up and indented under A, one step to undo.
        c = d.at(u"C"_s);
        TreeItem *b = d.at(u"B"_s);
        d.manager.moveListItem(c, b->parent()->parent(), b->parent()->row(), 1);
        QCOMPARE(d.md(), u"- [ ] A\n  - [ ] C\n- [ ] B\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- [ ] A\n- [ ] B\n- [ ] C\n"_s);
    }

    // Delete at the end of an item pulls the next item's text up.
    void deleteAtEndMergesTheNextItem()
    {
        Doc d(u"- [ ] Totoro\n- [ ] Next\n- [ ] New kit\n"_s);
        QVERIFY(d.manager.mergeWithNextBlock(d.at(u"Totoro"_s), u"Totoro"_s));
        QCOMPARE(d.md(), u"- [ ] TotoroNext\n- [ ] New kit\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- [ ] Totoro\n- [ ] Next\n- [ ] New kit\n"_s);
        // Its sub-items are kept, under the item it merged into.
        Doc e(u"- [ ] A\n- [ ] B\n  - [ ] B1\n- [ ] C\n"_s);
        QVERIFY(e.manager.mergeWithNextBlock(e.at(u"A"_s), u"A"_s));
        QCOMPARE(e.md(), u"- [ ] AB\n  - [ ] B1\n- [ ] C\n"_s);
        e.manager.undo();
        QCOMPARE(e.md(), u"- [ ] A\n- [ ] B\n  - [ ] B1\n- [ ] C\n"_s);
        // Paragraphs merge too; the last block has nothing to merge.
        Doc f(u"One\n\nTwo\n"_s);
        QVERIFY(f.manager.mergeWithNextBlock(f.at(u"One"_s), u"One"_s));
        QCOMPARE(f.md(), u"OneTwo\n"_s);
        QVERIFY(!f.manager.mergeWithNextBlock(f.at(u"OneTwo"_s), u"OneTwo"_s));
    }

    // The checklist button turns one item into a checkbox item and back.
    void checklistToggleIsPerItem()
    {
        Doc d(u"- [ ] Totoro\n  - Asmodee\n- [ ] New kit\n"_s);
        d.manager.toggleTaskItem(d.at(u"Asmodee"_s));
        QCOMPARE(d.md(), u"- [ ] Totoro\n  - [ ] Asmodee\n- [ ] New kit\n"_s);
        d.manager.toggleTaskItem(d.at(u"Asmodee"_s));
        QCOMPARE(d.md(), u"- [ ] Totoro\n  - Asmodee\n- [ ] New kit\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- [ ] Totoro\n  - [ ] Asmodee\n- [ ] New kit\n"_s);
        // Typing "[ ] " at the start of a bullet item makes it a checkbox item.
        Doc e(u"- Asmodee\n"_s);
        QVERIFY(e.manager.autoTransform(e.at(u"Asmodee"_s), u"[ ]Asmodee"_s, 3, 0));
        QCOMPARE(e.md(), u"- [ ] Asmodee\n"_s);
    }

    // Shift+click on handles selects whole items, from the first to this one.
    void shiftClickSelectsARange()
    {
        Doc d(u"- [ ] a\n- [ ] b\n- [ ] c\n- [ ] d\n"_s);
        d.model.extendSelection(d.at(u"b"_s));
        QCOMPARE(d.model.selectedBlocks(), (QList<TreeItem *>{d.at(u"b"_s)->parent()}));
        d.model.extendSelection(d.at(u"d"_s));
        QCOMPARE(d.model.selectedBlocks().size(), 3);
        QVERIFY(d.model.isInSelection(d.at(u"c"_s)));
        QVERIFY(!d.model.isInSelection(d.at(u"a"_s)));
        d.model.toggleSelection(d.at(u"c"_s));
        QVERIFY(!d.model.isInSelection(d.at(u"c"_s)));
    }

    // Several items dragged together keep their order, levels and boxes.
    void groupMove()
    {
        Doc d(u"- [ ] a\n- [x] b\n  - [ ] b1\n- [ ] c\n- [ ] d\n"_s);
        TreeItem *d4 = d.at(u"d"_s);
        d.manager.moveBlocks({d.at(u"a"_s), d.at(u"b"_s)}, d4->parent()->parent(), d4->parent()->row() + 1);
        QCOMPARE(d.md(), u"- [ ] c\n- [ ] d\n- [ ] a\n- [x] b\n  - [ ] b1\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"- [ ] a\n- [x] b\n  - [ ] b1\n- [ ] c\n- [ ] d\n"_s);
        // Upwards, and items given as their list items work the same.
        TreeItem *top = d.at(u"a"_s);
        d.manager.moveBlocks({d.at(u"c"_s)->parent(), d.at(u"d"_s)->parent()}, top->parent()->parent(), 0);
        QCOMPARE(d.md(), u"- [ ] c\n- [ ] d\n- [ ] a\n- [x] b\n  - [ ] b1\n"_s);
    }

    // Items dragged over together with the text around the list move as they are.
    void groupMoveOfItemsAndText()
    {
        const QString note = u"Above\n\n- one\n- two\n- three\n\nBelow\n\nEnd\n"_s;
        Doc d(note);
        d.model.selectBetween(d.at(u"Above"_s), d.at(u"two"_s));
        QCOMPARE(d.model.selectedBlocks().size(), 3);
        TreeItem *root = d.model.rootItem();
        d.manager.moveBlocks(d.model.selectedBlocks(), root, root->childCount());
        QCOMPARE(d.md(), u"- three\n\nBelow\n\nEnd\n\nAbove\n\n- one\n- two\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), note);
        d.model.selectBetween(d.at(u"Below"_s), d.at(u"two"_s));
        d.manager.moveBlocks(d.model.selectedBlocks(), root, d.at(u"Above"_s)->row());
        QCOMPARE(d.md(), u"- two\n- three\n\nBelow\n\nAbove\n\n- one\n\nEnd\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), note);
        d.manager.redo();
        QCOMPARE(d.md(), u"- two\n- three\n\nBelow\n\nAbove\n\n- one\n\nEnd\n"_s);
    }

    // Ctrl+J: the web app's tests have the same cases.
    void joinedLines()
    {
        QFile f(QStringLiteral(JOINLINES_FIXTURES));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll()).array();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &one : cases) {
            QString text = one[u"text"_s].toString();
            const int from = int(text.indexOf(u'«'));
            text.remove(u'«');
            const int to = int(text.indexOf(u'»'));
            text.remove(u'»');
            JoinedLines joined = joinLines(text, std::max(from, 0), std::max(to, 0));
            if (from >= 0) {
                joined.text.insert(joined.to, u'»');
                joined.text.insert(joined.from, u'«');
            }
            QVERIFY2(joined.text == one[u"joined"_s].toString(), qPrintable(one[u"name"_s].toString() + u": "_s + joined.text));
        }
    }

    // Counting words, and changing the case of text: the web app's tests have the same cases.
    void words()
    {
        QFile f(QStringLiteral(WORDS_FIXTURES));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(f.readAll()).object();
        const QJsonArray counts = cases[u"count"_s].toArray();
        QVERIFY(!counts.isEmpty());
        for (const QJsonValue &one : counts) {
            const QString text = one[u"text"_s].toString();
            const QString mask = Words::textMask(text);
            QCOMPARE(mask.size(), text.size());
            const int words = Words::count(mask);
            QVERIFY2(words == one[u"words"_s].toInt(), qPrintable(one[u"name"_s].toString() + u": "_s + QString::number(words) + u' ' + QString(mask).replace(QChar(0), u'.')));
        }
        const QJsonArray changes = cases[u"case"_s].toArray();
        QVERIFY(!changes.isEmpty());
        for (const QJsonValue &one : changes) {
            QString text = one[u"text"_s].toString();
            const int from = int(text.indexOf(u'«'));
            text.remove(u'«');
            const int to = int(text.indexOf(u'»'));
            text.remove(u'»');
            for (const auto &[key, how] : {std::pair(u"upper"_s, Words::Case::Upper), std::pair(u"lower"_s, Words::Case::Lower), std::pair(u"capital"_s, Words::Case::Capital)}) {
                Words::Changed changed = Words::changeCase(text, from, to, how, Words::textMask(text));
                changed.text.insert(changed.to, u'»');
                changed.text.insert(changed.from, u'«');
                QVERIFY2(changed.text == one[key].toString(), qPrintable(one[u"name"_s].toString() + u": "_s + changed.text));
            }
        }
    }

    // Coloured text (docs/colors.md): the web app's tests have the same cases.
    void colors()
    {
        QFile f(QStringLiteral(RULES_DIR "/colors.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(f.readAll()).object();
        const auto look = [](const QJsonValue &v) {
            const auto one = [&](const QString &key) {
                return v[key].isString() ? std::optional(v[key].toString()) : std::nullopt;
            };
            return Colors::Look{one(u"color"_s), one(u"back"_s)};
        };
        QVERIFY(!cases[u"marks"_s].toArray().isEmpty());
        for (const QJsonValue &one : cases[u"marks"_s].toArray()) {
            const QString text = one[u"text"_s].toString();
            QJsonArray found;
            for (const Colors::Span &m : Colors::spans(text)) {
                found.append(QJsonArray{text.mid(m.from, m.to - m.from), m.color, m.back});
            }
            QVERIFY2(found == one[u"expected"_s].toArray(), qPrintable(one[u"name"_s].toString() + u": "_s + QString::fromUtf8(QJsonDocument(found).toJson())));
        }
        QVERIFY(!cases[u"paint"_s].toArray().isEmpty());
        for (const QJsonValue &one : cases[u"paint"_s].toArray()) {
            const QString text = one[u"text"_s].toString();
            const QJsonValue want = one[u"expected"_s];
            const Colors::Painted made = Colors::paint(text, one[u"from"_s].toInt(), one[u"to"_s].toInt(), look(one[u"how"_s]));
            QVERIFY2(made.text == want[u"text"_s].toString() && made.from == want[u"from"_s].toInt() && made.to == want[u"to"_s].toInt(),
                     qPrintable(one[u"name"_s].toString() + u": "_s + made.text + u" %1 %2"_s.arg(made.from).arg(made.to)));
            QCOMPARE(Colors::withoutColors(made.text), Colors::withoutColors(text));
        }
        QVERIFY(!cases[u"colors"_s].toArray().isEmpty());
        for (const QJsonValue &one : cases[u"colors"_s].toArray()) {
            const Colors::Look now = Colors::colorsOf(one[u"text"_s].toString(), one[u"from"_s].toInt(), one[u"to"_s].toInt());
            const Colors::Look want = look(one[u"expected"_s]);
            QVERIFY2(now.color == want.color && now.back == want.back, qPrintable(one[u"name"_s].toString()));
        }
        for (const QString &name : Colors::names()) {
            for (const bool highlight : {false, true}) {
                QCOMPARE(Colors::nameOf(Colors::cssOf(name, highlight)), name);
                QVERIFY(Colors::shade(name, highlight, false) != Colors::shade(name, highlight, true));
            }
        }
        QCOMPARE(Colors::renderHtml(u"<p>a <span style=\"color:red\">b</span> <span style=\"color:black\">c</span></p>"_s, false),
                 u"<p>a <span style=\"color:#c9372c\">b</span> <span style=\"color:black\">c</span></p>"_s);
        QCOMPARE(Colors::parts(u"a <span style=\"color:red\">b c</span> d"_s, 0, 28), (QList<std::pair<int, int>>{{0, 1}, {26, 27}}));
    }

    // Bold, italic … on and off: the web app's tests have the same cases.
    void styles_data()
    {
        QTest::addColumn<QJsonObject>("one");
        QFile f(QStringLiteral(RULES_DIR "/styles.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll())[u"cases"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &one : cases) {
            QTest::newRow(qPrintable(one[u"style"_s].toString() + u' ' + one[u"before"_s].toString())) << one.toObject();
        }
    }
    void styles()
    {
        QFETCH(QJsonObject, one);
        const QString before = one[u"before"_s].toString();
        const QString name = one[u"style"_s].toString();
        const Styles::Style style = name == u"bold" ? Styles::Bold : name == u"italic" ? Styles::Italic : name == u"strike" ? Styles::Strike : Styles::Code;
        const auto caret = before.indexOf(u'‸');
        const int from = int(caret >= 0 ? caret : before.indexOf(u'«'));
        const int to = int(caret >= 0 ? caret : before.indexOf(u'»') - 1);
        static const QRegularExpression marks(u"[«»‸]"_s);
        const auto made = Styles::toggle(QString(before).remove(marks), from, to, style, u"text"_s);
        QCOMPARE(made.has_value(), !one[u"after"_s].isNull());
        if (!made) {
            return;
        }
        QString after = made->text;
        if (made->from == made->to) {
            after.insert(made->from, u'‸');
        } else {
            after.insert(made->to, u'»');
            after.insert(made->from, u'«');
            if (caret < 0) {
                QCOMPARE(Styles::has(made->text, made->from, made->to, style), !Styles::has(QString(before).remove(marks), from, to, style));
            }
        }
        QCOMPARE(after, one[u"after"_s].toString());
    }

    // A block as another kind, and links to blocks: the web app's tests have the same cases.
    void turnInto()
    {
        QFile f(QStringLiteral(RULES_DIR "/turninto.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll()).array();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &one : cases) {
            const QString text = one[u"text"_s].toString();
            const QString name = one[u"name"_s].toString();
            QVERIFY2(TurnInto::kindOf(text) == one[u"kind"_s].toString() && TurnInto::kindOf(text).isNull() == one[u"kind"_s].isNull(), qPrintable(name));
            const QJsonObject into = one[u"into"_s].toObject();
            for (auto it = into.begin(); it != into.end(); ++it) {
                const QString made = TurnInto::into(text, it.key());
                QVERIFY2(made == it.value().toString() && made.isNull() == it.value().isNull(), qPrintable(name + u" into "_s + it.key() + u":\n"_s + made));
            }
        }
        QCOMPARE(TurnInto::slug(u"## Shopping for the *week*, and more"_s), u"shopping-for-the-week-and-more"_s);
        QCOMPARE(TurnInto::slug(u"- [ ] [One](x.md) two\n  three"_s), u"one-two"_s);
        QCOMPARE(TurnInto::slug(u"> [!NOTE]\n> Größe & naïve"_s), u"größe-naïve"_s);
        QCOMPARE(TurnInto::slug(u"one two three four five six seven eight nine ten"_s), u"one-two-three-four-five-six-seven-eight"_s);
        QVERIFY(TurnInto::slug(u"---"_s).isEmpty());
    }

    void quickOpen()
    {
        QFile f(QStringLiteral(RULES_DIR "/quickopen.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(f.readAll()).object();
        QList<QuickOpen::Note> notes;
        for (const QJsonValue &one : cases[u"notes"_s].toArray()) {
            notes.append({one[0].toString(), one[1].toString(), one[0].toString(), !one[2].isUndefined()});
        }
        QVERIFY(!notes.isEmpty());
        for (const QJsonValue &one : cases[u"find"_s].toArray()) {
            const QString query = one[u"query"_s].toString();
            QStringList titles;
            QStringList folders;
            for (const QuickOpen::Note &note : QuickOpen::find(notes, query, one[u"recent"_s].toVariant().toStringList())) {
                titles << note.title;
                folders << note.folder;
            }
            QVERIFY2(titles == one[u"found"_s].toVariant().toStringList(), qPrintable(query + u": "_s + titles.join(u", "_s)));
            QVERIFY2(one[u"folders"_s].isUndefined() || folders == one[u"folders"_s].toVariant().toStringList(), qPrintable(query + u": "_s + folders.join(u", "_s)));
        }
    }

    // The width and the caption of images: the web app's tests have the same cases.
    void images()
    {
        QFile f(QStringLiteral(RULES_DIR "/images.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(f.readAll()).object();
        QVERIFY(!cases[u"parse"_s].toArray().isEmpty());
        for (const QJsonValue &one : cases[u"parse"_s].toArray()) {
            const auto image = NoteImage::parse(one[u"text"_s].toString());
            QVERIFY(image);
            QCOMPARE(image->alt, one[u"alt"_s].toString());
            QCOMPARE(image->width, one[u"width"_s].toInt());
            QCOMPARE(image->dest, one[u"dest"_s].toString());
            QCOMPARE(image->caption, one[u"caption"_s].toString());
        }
        for (const QJsonValue &one : cases[u"not"_s].toArray()) {
            QVERIFY2(!NoteImage::parse(one.toString()), qPrintable(one.toString()));
        }
        for (const QJsonValue &one : cases[u"write"_s].toArray()) {
            auto image = NoteImage::parse(one[u"text"_s].toString());
            QVERIFY(image);
            image->width = one[u"width"_s].isUndefined() ? image->width : qRound(one[u"width"_s].toDouble());
            image->caption = one[u"caption"_s].toString(image->caption);
            QCOMPARE(image->markdown(), one[u"made"_s].toString());
        }
    }

    // The hidden review data (comments, the Google Doc link) is not deleted with the text.
    void selectAllLeavesTheReviewDataOut()
    {
        const QString data = u"<!-- marknote-review {\"v\":1} -->"_s;
        Doc d(u"# Title\n\nOne\n\nTwo\n\n"_s + data + u'\n');
        d.model.selectAll();
        for (TreeItem *b : d.model.selectedBlocks()) {
            QVERIFY(b->type() != MDOptions::ElementType::Review);
        }
        QVERIFY(d.model.selectedBlocks().size() >= 2);
        d.model.selectAll(true);
        for (TreeItem *b : d.model.selectedBlocks()) {
            QVERIFY(b->type() != MDOptions::ElementType::Review);
        }
    }

    // Select all leaves the note's title (its first level 1 heading) out; again, it takes the title too.
    void selectAllLeavesTheTitleOut()
    {
        auto titleOf = [](Doc &d) -> TreeItem * {
            for (int i = 0; i < d.model.rootItem()->childCount(); ++i) {
                if (d.model.rootItem()->child(i)->type() == MDOptions::ElementType::Heading) {
                    return d.model.rootItem()->child(i);
                }
            }
            return nullptr;
        };
        Doc d(u"# Title\n\nOne\n\nTwo\n"_s);
        TreeItem *title = titleOf(d);
        QVERIFY(title);
        const int all = d.model.rootItem()->childCount();
        d.model.selectAll();
        QVERIFY(!d.model.selectedBlocks().contains(title));
        QCOMPARE(d.model.selectedBlocks().size(), all - 1);
        d.model.selectAll();
        QVERIFY(d.model.selectedBlocks().contains(title));
        QCOMPARE(d.model.selectedBlocks().size(), all);
        // From the title itself: all of it at once.
        d.model.clearSelection();
        d.model.selectAll(true);
        QVERIFY(d.model.selectedBlocks().contains(title));
        QCOMPARE(d.model.selectedBlocks().size(), all);
        // A note without a title selects everything at once.
        Doc e(u"One\n\nTwo\n"_s);
        e.model.selectAll();
        QCOMPARE(e.model.selectedBlocks().size(), e.model.rootItem()->childCount());
    }

    // Ctrl+Alt+Up/Down: a block moves one place among its siblings, undoable.
    void moveBlockByOnePlace()
    {
        Doc d(u"One\n\nTwo\n\nThree\n"_s);
        QVERIFY(!d.manager.moveBlockBy(d.at(u"One"_s), -1));
        QVERIFY(!d.manager.moveBlockBy(d.at(u"Three"_s), 1));
        QVERIFY(d.manager.moveBlockBy(d.at(u"Two"_s), -1));
        QCOMPARE(d.md(), u"Two\n\nOne\n\nThree\n"_s);
        d.manager.undo();
        QCOMPARE(d.md(), u"One\n\nTwo\n\nThree\n"_s);
        QVERIFY(d.manager.moveBlockBy(d.at(u"One"_s), 1));
        QCOMPARE(d.md(), u"Two\n\nOne\n\nThree\n"_s);
        QVERIFY(d.manager.moveBlockBy(d.at(u"One"_s), 1));
        QCOMPARE(d.md(), u"Two\n\nThree\n\nOne\n"_s);
        d.manager.undo();
        d.manager.undo();
        QCOMPARE(d.md(), u"One\n\nTwo\n\nThree\n"_s);
    }

    // A list item moves whole (checkbox, sub-items), among its list's items.
    void moveListItemByOnePlace()
    {
        Doc d(u"- [ ] a\n  - [ ] a1\n- [x] b\n- [ ] c\n"_s);
        QVERIFY(d.manager.moveBlockBy(d.at(u"a"_s), 1));
        QCOMPARE(d.md(), u"- [x] b\n- [ ] a\n  - [ ] a1\n- [ ] c\n"_s);
        QVERIFY(d.manager.moveBlockBy(d.at(u"c"_s), -1));
        QCOMPARE(d.md(), u"- [x] b\n- [ ] c\n- [ ] a\n  - [ ] a1\n"_s);
        QVERIFY(!d.manager.moveBlockBy(d.at(u"b"_s), -1));
    }

    void listKinds()
    {
        Doc d(u"Para\n\n1. num\n\n- bullet\n\n- [ ] task\n\n1. [x] numtask\n"_s);
        QCOMPARE(d.manager.listKind(d.at(u"Para"_s)), -1);
        QCOMPARE(d.manager.listKind(d.at(u"num"_s)), 0);
        QCOMPARE(d.manager.listKind(d.at(u"bullet"_s)), 1);
        QCOMPARE(d.manager.listKind(d.at(u"task"_s)), 2);
        QCOMPARE(d.manager.listKind(d.at(u"numtask"_s)), 2);
    }
};

QTEST_MAIN(ListTest)
#include "listtest.moc"
