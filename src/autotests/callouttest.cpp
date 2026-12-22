// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../calloutblock.h"
#include "../commands/commandmanager.h"
#include "../mdtreemodel/mdtreemodel.h"

#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

/// Callouts and toggles (docs/callouts.md): reading, writing, editing, folding.
class CalloutTest : public QObject
{
    Q_OBJECT

    /// The text block whose markdown is @p text.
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
        explicit Doc(const QString &md, const QString &path = QString())
        {
            model.setDocument(TreeItem::parseMarkdown(md, path));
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
        /// The callouts and toggles, in order.
        QList<TreeItem *> callouts() const
        {
            QList<TreeItem *> out;
            const std::function<void(TreeItem *)> walk = [&](TreeItem *item) {
                for (TreeItem *c : item->children()) {
                    if (c->isCallout()) {
                        out << c;
                    }
                    walk(c);
                }
            };
            walk(model.rootItem());
            return out;
        }
        QString md() const
        {
            return model.toMarkdown().trimmed();
        }
        /// The block with the caret, and where: "text|".
        QString caret() const
        {
            TreeItem *b = model.focusedBlock();
            QString text = b ? b->data().value(u"md"_s).toString() : u"none"_s;
            return b ? text.insert(model.focusedBlockCursorPos(), u'|') : text;
        }
        void undoAndRedo(const QString &before)
        {
            const QString after = md();
            manager.undo();
            QTest::qWait(1); // (some focus later)
            QCOMPARE(md(), before);
            manager.redo();
            QTest::qWait(1);
            QCOMPARE(md(), after);
        }
    };

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QFile::remove(QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + u'/' + QCoreApplication::applicationName() + u"staterc"_s);
    }

    // The cases of web/test/callouts-cases.mjs (which records them).
    void sharedCases()
    {
        QFile f(QStringLiteral(CALLOUT_FIXTURES));
        QVERIFY(f.open(QFile::ReadOnly));
        const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
        const QJsonArray markers = all.value(u"markers"_s).toArray();
        QVERIFY(markers.size() > 20);
        for (const QJsonValue &v : markers) {
            const QString text = v.toArray().at(0).toString();
            const auto marker = Callouts::parseMarker(text);
            QVERIFY2(marker.has_value() == v.toArray().at(1).isObject(), qPrintable(text));
            if (marker) {
                const QJsonObject got{{u"word"_s, marker->word}, {u"kind"_s, marker->kind}, {u"fold"_s, marker->fold}, {u"title"_s, marker->title}, {u"titleAt"_s, marker->titleAt},
                                      {u"titled"_s, marker->titled()}, {u"foldable"_s, marker->foldable()}, {u"folded"_s, marker->startsFolded()}};
                QCOMPARE(got, v.toArray().at(1).toObject());
            }
        }
        for (const QJsonValue &v : all.value(u"notes"_s).toArray()) {
            QJsonArray got;
            Callouts::Keys keys;
            for (const auto &c : Callouts::find(v[u"body"_s].toString())) {
                got.append(QJsonObject{{u"line"_s, c.line}, {u"end"_s, c.end}, {u"depth"_s, c.depth}, {u"at"_s, c.at}, {u"kind"_s, c.kind},
                                       {u"key"_s, c.foldable() ? QJsonValue(keys.next(c.kind, c.title)) : QJsonValue(QJsonValue::Null)}});
            }
            QVERIFY2(got == v[u"callouts"_s].toArray(), qPrintable(v[u"body"_s].toString()));
        }
    }

    // What is written is what was read (blank lines of a quote without the space md4qt puts there).
    void roundTrip_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::addColumn<int>("callouts");
        QTest::newRow("note") << u"# T\n\n> [!NOTE]\n> Text **b**\n> goes on\n>\n> More\n\nAfter"_s << 1;
        QTest::newRow("title") << u"> [!tip]+ A *title*\n> Text"_s << 1;
        QTest::newRow("toggle") << u"> [!toggle]- What if?\n> Text\n>\n> - a\n> - b"_s << 1;
        QTest::newRow("only a title") << u"> [!toggle]- What if?"_s << 1;
        QTest::newRow("heading") << u"> [!toggle]- ## Head\n> Text"_s << 1;
        QTest::newRow("no title") << u"> [!toggle]-\n> Text"_s << 1;
        QTest::newRow("empty") << u"> [!NOTE]"_s << 1;
        QTest::newRow("a number for a title") << u"> [!toggle]- 1. First\n> Text"_s << 1;
        QTest::newRow("a dash for a title") << u"> [!toggle]- - First\n> Text"_s << 1;
        QTest::newRow("a list") << u"> [!NOTE]\n> - a\n> - b"_s << 1;
        QTest::newRow("a list from 2") << u"> [!NOTE]\n> 2. a\n> 3. b"_s << 1;
        QTest::newRow("code") << u"> [!WARNING]\n> ```sh\n> ls\n>\n> cd\n> ```"_s << 1;
        QTest::newRow("a table") << u"> [!WARNING]\n> | a | b |\n> | :--- | :--- |\n> | 1 | 2 |"_s << 1;
        QTest::newRow("a divider") << u"> [!NOTE]\n>\n> ---\n>\n> x"_s << 1;
        QTest::newRow("in a callout") << u"> [!NOTE]\n> a\n>\n> > [!toggle]- T\n> > b\n>\n> c"_s << 2;
        QTest::newRow("in a list") << u"- a\n\n  > [!TIP]\n  > b\n\n- c"_s << 1;
        QTest::newRow("a formula") << u"> [!NOTE]\n> x\n>\n> $$\n> a\n> $$"_s << 1;
        QTest::newRow("not one") << u"> text\n> [!NOTE]"_s << 0;
        QTest::newRow("a link") << u"> [!NOTE](x.md)\n> a"_s << 0;
    }
    void roundTrip()
    {
        QFETCH(QString, markdown);
        QFETCH(int, callouts);
        Doc d(markdown);
        QCOMPARE(d.callouts().size(), callouts);
        const auto tidy = [](QString s) {
            static const QRegularExpression spaces(u" +$"_s, QRegularExpression::MultilineOption);
            return s.remove(spaces);
        };
        QCOMPARE(tidy(d.md()), markdown);
        QCOMPARE(d.md(), Doc(d.md()).md());
    }

    void blocks()
    {
        Doc d(u"> [!warning]- Mind the gap\n> One\n>\n> Two\n\n> [!NOTE]\n> Three"_s);
        TreeItem *warning = d.callouts().at(0);
        QCOMPARE(warning->type(), MDOptions::ElementType::Blockquote);
        const QVariantMap data = warning->data();
        QCOMPARE(data.value(u"callout"_s).toString(), u"warning"_s);
        QCOMPARE(data.value(u"foldable"_s).toBool(), true);
        QCOMPARE(data.value(u"titled"_s).toBool(), true);
        QCOMPARE(warning->childCount(), 3);
        QVERIFY(warning->child(0)->isCalloutTitle());
        QVERIFY(!warning->child(1)->isCalloutTitle());
        QCOMPARE(warning->child(0)->data().value(u"md"_s).toString(), u"Mind the gap"_s);
        TreeItem *note = d.callouts().at(1);
        QCOMPARE(note->data().value(u"titled"_s).toBool(), false);
        QCOMPARE(note->childCount(), 1);
        QVERIFY(!note->child(0)->isCalloutTitle());
        // Titles are one text, whatever it looks like.
        Doc e(u"> [!toggle]- 1. First\n> x\n\n> [!toggle]-\n> y"_s);
        QCOMPARE(e.callouts().at(0)->child(0)->type(), MDOptions::ElementType::Paragraph);
        QVERIFY(e.callouts().at(0)->child(0)->data().value(u"html"_s).toString().contains(u"1. First"_s));
        QCOMPARE(e.callouts().at(1)->childCount(), 2);
        // Also when it is typed: the text being edited goes in as a title.
        e.model.setItemMD(e.callouts().at(0)->child(0), u"2. Second"_s);
        QVERIFY2(e.md().startsWith(u"> [!toggle]- 2. Second\n"_s), qPrintable(e.md()));
        e.manager.parseBlock(e.callouts().at(0)->child(0), u"- Third"_s);
        QVERIFY(e.callouts().at(0)->child(0)->isCalloutTitle());
        QCOMPARE(e.callouts().at(0)->childCount(), 2);
        QVERIFY2(e.md().startsWith(u"> [!toggle]- - Third\n"_s), qPrintable(e.md()));
    }

    void making()
    {
        Doc d(u"One\n\nTwo"_s);
        d.manager.transformToCallout(d.at(u"One"_s), u"TIP"_s, QString(), u"One"_s);
        QCOMPARE(d.md(), u"> [!TIP]\n> One\n\nTwo"_s);
        d.undoAndRedo(u"One\n\nTwo"_s);
        d.manager.transformToCallout(d.at(u"Two"_s), u"toggle"_s, u"-"_s, u"Two"_s);
        QCOMPARE(d.md(), u"> [!TIP]\n> One\n\n> [!toggle]- Two"_s);
        QCOMPARE(d.callouts().at(1)->folded(), false); // made here
        QCOMPARE(d.caret(), u"|Two"_s);

        // From its menu.
        d.manager.setCalloutType(d.callouts().at(0), u"CAUTION"_s);
        QCOMPARE(d.md(), u"> [!CAUTION]\n> One\n\n> [!toggle]- Two"_s);
        d.manager.setCalloutFoldable(d.callouts().at(0), true);
        QCOMPARE(d.md(), u"> [!CAUTION]-\n> One\n\n> [!toggle]- Two"_s);
        QCOMPARE(d.callouts().at(0)->childCount(), 2);
        d.undoAndRedo(u"> [!CAUTION]\n> One\n\n> [!toggle]- Two"_s);
        d.manager.setCalloutFoldable(d.callouts().at(0), false);
        QCOMPARE(d.md(), u"> [!CAUTION]\n> One\n\n> [!toggle]- Two"_s);
        QCOMPARE(d.callouts().at(0)->childCount(), 1);
        d.manager.removeCallout(d.callouts().at(0));
        QCOMPARE(d.md(), u"One\n\n> [!toggle]- Two"_s);
        d.undoAndRedo(u"> [!CAUTION]\n> One\n\n> [!toggle]- Two"_s);
    }

    void typingAMarker()
    {
        Doc d(u"> [!note]rest"_s);
        QVERIFY(d.manager.autoTransform(d.at(u"[!note]rest"_s), u"[!note]rest"_s, 7, 0));
        QCOMPARE(d.md(), u"> [!note]\n> rest"_s);
        Doc e(u"> x"_s);
        QVERIFY(e.manager.autoTransform(e.at(u"x"_s), u"[!toggle]-"_s, 10, 0));
        QCOMPARE(e.md(), u"> [!toggle]-"_s);
        QVERIFY(e.callouts().at(0)->child(0)->isCalloutTitle());
        // A title stays a line of text.
        QVERIFY(!e.manager.autoTransform(e.callouts().at(0)->child(0), u"-"_s, 1, 0));
    }

    void enter()
    {
        Doc d(u"> [!toggle]- One two\n> body\n\nAfter"_s);
        TreeItem *toggle = d.callouts().at(0);
        d.model.setFolded(toggle, false);
        d.manager.splitCalloutTitle(toggle->child(0), u"One two"_s, 3);
        QCOMPARE(d.md(), u"> [!toggle]- One\n>  two\n>\n> body\n\nAfter"_s.replace(u">  two"_s, u"> two"_s));
        d.undoAndRedo(u"> [!toggle]- One two\n> body\n\nAfter"_s);

        // Folded: a new toggle below.
        Doc e(u"> [!toggle]- ## One\n> body\n\nAfter"_s);
        QVERIFY(e.callouts().at(0)->folded());
        e.manager.splitCalloutTitle(e.callouts().at(0)->child(0), u"## One!"_s, 7); // (just typed)
        QVERIFY(e.callouts().at(0)->child(0)->data().value(u"html"_s).toString().contains(u"One!"_s));
        QCOMPARE(e.callouts().size(), 2);
        QVERIFY(!e.callouts().at(1)->folded());
        QVERIFY(e.callouts().at(0)->folded());
        QCOMPARE(e.caret(), u"## |"_s);
        e.model.setItemMD(e.model.focusedBlock(), u"## Two"_s);
        QCOMPARE(e.md(), u"> [!toggle]- ## One!\n> body\n\n> [!toggle]- ## Two\n\nAfter"_s);

        // An empty title: the toggle goes.
        Doc f(u"> [!toggle]-\n\nAfter"_s);
        f.manager.splitCalloutTitle(f.callouts().at(0)->child(0), QString(), 0);
        QCOMPARE(f.callouts().size(), 0);

        // The empty last line of a callout: below it; the only one: the callout goes.
        Doc g(u"> [!NOTE]\n> a"_s);
        g.manager.splitBlock(g.at(u"a"_s), u"a"_s, 1);
        QVERIFY(g.manager.moveOutsideBlockquote(g.model.focusedBlock(), 0));
        QCOMPARE(g.md(), u"> [!NOTE]\n> a"_s);
        QCOMPARE(g.model.rootItem()->child(g.model.rootItem()->childCount() - 1)->type(), MDOptions::ElementType::Paragraph);
        Doc h(u"> [!NOTE]"_s);
        QVERIFY(h.manager.moveOutsideBlockquote(h.callouts().at(0)->child(0), 0));
        QCOMPARE(h.callouts().size(), 0);
    }

    void backspace()
    {
        // At the title, or at the first text of one without: the box goes, the content stays.
        Doc d(u"> [!toggle]- One\n> body"_s);
        QVERIFY(d.manager.convertToParagraph(d.at(u"One"_s), 0));
        QCOMPARE(d.md(), u"One\n\nbody"_s);
        Doc e(u"> [!NOTE]\n> One\n>\n> - a"_s);
        QVERIFY(e.manager.convertToParagraph(e.at(u"One"_s), 0));
        QCOMPARE(e.md(), u"One\n\n- a"_s);
        // At the first text under a title: up into it.
        Doc f(u"> [!toggle]+ One\n> body"_s);
        QVERIFY(!f.manager.convertToParagraph(f.at(u"body"_s), 0));
        f.manager.mergeWithPreviousBlock(f.at(u"body"_s), u"body"_s);
        QCOMPARE(f.md(), u"> [!toggle]+ Onebody"_s);
        QCOMPARE(f.caret(), u"One|body"_s);
    }

    void arrowsPassWhatIsFolded()
    {
        Doc d(u"Before\n\n> [!toggle]- One\n> body\n>\n> more\n\nAfter"_s);
        d.manager.moveToNextBlock(d.at(u"One"_s), QString(), 0);
        QCOMPARE(d.caret(), u"|After"_s);
        d.manager.moveToPreviousBlock(d.at(u"After"_s), QString(), 1000);
        QCOMPARE(d.model.focusedBlock(), d.at(u"One"_s));
        QVERIFY(d.callouts().at(0)->folded());
        // Delete at the end of a folded title shows what is there.
        QVERIFY(d.manager.mergeWithNextBlock(d.at(u"One"_s), u"One"_s));
        QVERIFY(!d.callouts().at(0)->folded());
        QCOMPARE(d.md(), u"Before\n\n> [!toggle]- One\n> body\n>\n> more\n\nAfter"_s);
        d.manager.moveToPreviousBlock(d.at(u"After"_s), QString(), 1000);
        QCOMPARE(d.model.focusedBlock(), d.at(u"more"_s));
        // Folding with the caret in it: it goes to the title.
        d.model.setFolded(d.callouts().at(0), true);
        QCOMPARE(d.caret(), u"One|"_s);
        // The caret, or a match of Find, in folded text opens it.
        d.model.requestFocus(d.at(u"more"_s), 0);
        QVERIFY(!d.callouts().at(0)->folded());
        d.model.setFolded(d.callouts().at(0), true);
        d.model.setSearchMatch(d.at(u"body"_s), {});
        QVERIFY(!d.callouts().at(0)->folded());
    }

    void moving()
    {
        // A title moves all of it; above a title is above all of it.
        Doc d(u"A\n\n> [!toggle]+ One\n> body\n\nB"_s);
        TreeItem *toggle = d.callouts().at(0);
        d.manager.moveBlock(d.at(u"B"_s), toggle, 0);
        QCOMPARE(d.md(), u"A\n\nB\n\n> [!toggle]+ One\n> body"_s);
        d.manager.moveBlock(d.at(u"One"_s), d.model.rootItem(), d.at(u"A"_s)->row());
        QCOMPARE(d.md(), u"> [!toggle]+ One\n> body\n\nA\n\nB"_s);
        d.manager.moveBlock(d.at(u"A"_s), toggle, 1);
        QCOMPARE(d.md(), u"> [!toggle]+ One\n> A\n>\n> body\n\nB"_s);
        // Below the title of a folded one is below it.
        d.model.setFolded(toggle, true);
        d.manager.moveBlock(d.at(u"B"_s), toggle, 1);
        QCOMPARE(d.md(), u"> [!toggle]+ One\n> A\n>\n> body\n\nB"_s);
    }

    void foldingIsRemembered()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"Note.md"_s);
        QFile f(path);
        QVERIFY(f.open(QFile::WriteOnly));
        f.close();
        const QString text = u"> [!toggle]- One\n> a\n\n> [!toggle]+ Two\n> b\n\n> [!toggle]- One\n> c"_s;
        const auto folded = [](const Doc &d) {
            QList<bool> out;
            for (TreeItem *c : d.callouts()) {
                out << c->folded();
            }
            return out;
        };
        {
            Doc d(text, path);
            QCOMPARE(folded(d), (QList<bool>{true, false, true})); // as the file says
            QSignalSpy edits(&d.manager, &CommandManager::contentChanged);
            d.model.setFolded(d.callouts().at(1), true);
            d.model.setFolded(d.callouts().at(2), false);
            QCOMPARE(edits.count(), 0);
            QCOMPARE(d.md(), text);
        }
        {
            Doc d(text, path);
            QCOMPARE(folded(d), (QList<bool>{true, true, false}));
            // A change from elsewhere in one leaves it, and the others, as they are.
            QCOMPARE(d.manager.replaceNote(d.model.toMarkdown(), u"> [!toggle]- One\n> a2\n\n> [!toggle]+ Two\n> b\n\n> [!toggle]- One\n> c2\n\n> [!toggle]- New\n> d"_s, u"Sync"_s), CommandManager::ReplaceResult::Applied);
            QCOMPARE(folded(d), (QList<bool>{true, true, false, true}));
        }
        // A note without a file, and another one, know nothing of it.
        QCOMPARE(folded(Doc(text)), (QList<bool>{true, false, true}));
        QVERIFY(QFile::copy(path, dir.filePath(u"Other.md"_s)));
        QCOMPARE(folded(Doc(text, dir.filePath(u"Other.md"_s))), (QList<bool>{true, false, true}));
    }

    void syncWhileTypingInOne()
    {
        Doc d(u"> [!toggle]+ One\n> body\n>\n> more"_s);
        TreeItem *body = d.at(u"body"_s);
        d.model.requestFocus(body, 2);
        QCOMPARE(d.manager.replaceNote(d.model.toMarkdown(), u"> [!toggle]+ One\n> body\n>\n> more text"_s, u"Sync"_s), CommandManager::ReplaceResult::Applied);
        QCOMPARE(d.model.focusedBlock(), body);
        QCOMPARE(d.md(), u"> [!toggle]+ One\n> body\n>\n> more text"_s);
    }
};

QTEST_MAIN(CalloutTest)
#include "callouttest.moc"
