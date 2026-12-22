// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../actionblock.h"
#include "../actionflow.h"
#include "../actionqml.h"
#include "../actionnotes.h"
#include "../commands/commandmanager.h"
#include "../mdtreemodel/mdtreemodel.h"
#include "../mdtreemodel/treeitem.h"
#include "../notesmodel.h"
#include "../notemetadata/frontmatter.h"
#include "../sync/textmerge.h"
#include "../todoblock.h"

#include <KLocalizedString>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
using namespace ActionBlock;

namespace
{
QJsonValue orNull(const QString &s)
{
    return s.isNull() || s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s);
}

QJsonValue orNullText(const std::optional<QString> &s)
{
    return s ? QJsonValue(*s) : QJsonValue(QJsonValue::Null);
}

QJsonArray flat(const QString &body)
{
    QJsonArray out;
    for (const auto &b : TodoBlock::findBlocks(body)) {
        for (const auto &list : {b.open, b.done}) {
            for (const auto &i : list) {
                out << QJsonObject{{u"text"_s, i.text}, {u"checked"_s, i.checked}, {u"due"_s, orNull(i.due)}, {u"done"_s, orNull(i.done)}, {u"id"_s, orNull(i.id)}};
            }
        }
    }
    return out;
}

TodoBlock::Item rowItem(const QJsonObject &row)
{
    TodoBlock::Item item;
    item.text = row[u"text"_s].toString();
    item.due = row[u"due"_s].toString();
    item.id = row[u"id"_s].toString();
    return item;
}

QString writeFile(const QString &path, const QString &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(text.toUtf8());
    }
    return path;
}

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString note(const QString &id, const QString &body)
{
    return u"---\nid: %1\ncreated: 2026-12-01T10:00:00\n---\n\n"_s.arg(id) + body;
}

/// A note open in the editor: its model, and the commands that edit it.
struct Editor {
    MDTreeModel model;
    CommandManager commands;
    QString path;

    explicit Editor(const QString &file)
        : path(file)
    {
        const QString body = FrontMatter::split(readFile(file)).body;
        model.setDocument(TreeItem::parseMarkdown(body, file));
        commands.setModel(&model);
    }
    ActionFlow::Holder holder(const QString &notebook) { return {path, notebook, &model, &commands}; }
    TreeItem *firstOf(MDOptions::ElementType type, int skip = 0)
    {
        for (TreeItem *c : model.rootItem()->children()) {
            if (c->type() == type && skip-- == 0) {
                return c;
            }
        }
        return nullptr;
    }
};
}

class ActionTest : public QObject
{
    Q_OBJECT

    static QString kindRun(const QJsonObject &c, QJsonValue *out)
    {
        const QString kind = c[u"kind"_s].toString();
        const QString today = c[u"today"_s].toString();
        const QString input = c[u"input"_s].toString();
        const QString id = c[u"id"_s].toString();
        if (kind == u"items"_s) {
            *out = flat(input);
        } else if (kind == u"find"_s) {
            const auto idx = buildIndex(input);
            const auto loc = findRow(*idx, id);
            *out = loc ? QJsonValue(QJsonObject{{u"block"_s, loc->block}, {u"list"_s, loc->list}, {u"index"_s, loc->index}, {u"line"_s, loc->line}, {u"text"_s, loc->item.text}})
                       : QJsonValue(QJsonValue::Null);
        } else if (kind == u"edit"_s) {
            const QJsonObject op = c[u"op"_s].toObject();
            Edit e;
            const QString type = op[u"type"_s].toString();
            e.type = type == u"toggle"_s ? Edit::Toggle : type == u"due"_s ? Edit::Due : Edit::Text;
            if (op.contains(u"checked"_s)) {
                e.checked = op[u"checked"_s].toBool();
            }
            e.date = op[u"date"_s].isNull() ? QString() : op[u"date"_s].toString();
            e.text = op[u"text"_s].toString();
            *out = orNullText(editRow(input, id, e, today));
        } else if (kind == u"todo-op"_s) {
            const QJsonObject op = c[u"op"_s].toObject();
            TodoBlock::Op o;
            o.line = op[u"line"_s].toInt();
            const QString type = op[u"type"_s].toString();
            if (type == u"toggle"_s) {
                o.type = TodoBlock::Op::Toggle;
            } else if (type == u"sort"_s) {
                o.type = TodoBlock::Op::Sort;
                o.sort = op[u"sort"_s].toString();
            } else if (type == u"move"_s) {
                o.type = TodoBlock::Op::Move;
                o.to = op[u"to"_s].toInt();
            } else if (type == u"transfer"_s) {
                o.type = TodoBlock::Op::Transfer;
                o.toLine = op[u"toLine"_s].toInt();
                o.to = op.contains(u"to"_s) ? op[u"to"_s].toInt() : -1;
            }
            const auto res = TodoBlock::apply(input, o, today);
            *out = res ? QJsonValue(*res) : QJsonValue(QJsonValue::Null);
        } else if (kind == u"append"_s) {
            const QJsonObject row = c[u"row"_s].toObject();
            const auto put = appendRow(input, c[u"block"_s].toInt(), row[u"text"_s].toString(), row[u"due"_s].toString(), row[u"id"_s].toString(), today);
            if (c[u"expected"_s].toObject().contains(u"fresh"_s)) {
                *out = QJsonObject{{u"fresh"_s,
                                    put && put->id != row[u"id"_s].toString() && isRowId(put->id) && put->text.contains(u'^' + put->id) && put->text.contains(u"^aaaa"_s)}};
            } else {
                *out = put ? QJsonValue(QJsonObject{{u"text"_s, put->text}, {u"id"_s, put->id}}) : QJsonValue(QJsonValue::Null);
            }
        } else if (kind == u"move"_s) {
            const auto taken = takeRow(c[u"src"_s].toString(), id, today);
            const auto put = taken ? putRow(c[u"dst"_s].toString(), c[u"block"_s].toInt(), taken->row, today) : std::nullopt;
            if (c[u"expected"_s].toObject().contains(u"sameId"_s)) {
                *out = QJsonObject{{u"sameId"_s, put && put->id == id}};
            } else {
                *out = put ? QJsonValue(QJsonObject{{u"src"_s, taken->text}, {u"dst"_s, put->text}, {u"id"_s, put->id}}) : QJsonValue(QJsonValue::Null);
            }
        } else if (kind == u"move-within"_s) {
            const auto taken = takeRow(input, id, today);
            const auto put = taken ? putRow(taken->text, c[u"block"_s].toInt(), taken->row, today) : std::nullopt;
            *out = put ? QJsonValue(QJsonObject{{u"text"_s, put->text}, {u"id"_s, put->id}}) : QJsonValue(QJsonValue::Null);
        } else if (kind == u"card-read"_s) {
            const auto card = parseCardLine(c[u"line"_s].toString());
            *out = card ? QJsonValue(QJsonObject{{u"id"_s, card->id}, {u"to"_s, card->to}, {u"meta"_s, card->meta}}) : QJsonValue(QJsonValue::Null);
        } else if (kind == u"card-write"_s) {
            const QJsonObject card = c[u"card"_s].toObject();
            *out = cardLine(card[u"id"_s].toString(), card[u"to"_s].toString(), card[u"meta"_s].toObject());
        } else if (kind == u"cards"_s) {
            QJsonArray list;
            for (const Card &card : findCards(input)) {
                list << QJsonObject{{u"start"_s, card.start}, {u"id"_s, card.id}, {u"to"_s, card.to}};
            }
            *out = list;
        } else if (kind == u"inbox"_s) {
            *out = QJsonObject{{u"inbox"_s, isInboxText(input)}, {u"empty"_s, isEmptyInbox(input)}};
        } else if (kind == u"destinations"_s) {
            QList<NoteRef> notes;
            for (const auto &v : c[u"notes"_s].toArray()) {
                const QJsonObject n = v.toObject();
                NoteRef ref;
                ref.id = n[u"id"_s].toString();
                ref.title = n[u"title"_s].toString();
                ref.path = n[u"path"_s].toString();
                ref.loaded = n.contains(u"text"_s);
                ref.text = n[u"text"_s].toString();
                notes << ref;
            }
            const auto d = destinations(notes, c[u"inboxId"_s].toString());
            QJsonArray labels;
            QJsonArray keys;
            for (const Dest &e : d.entries) {
                labels << e.label;
                keys << e.key;
            }
            *out = QJsonObject{{u"labels"_s, labels}, {u"keys"_s, keys}, {u"skipped"_s, d.skipped}};
        } else if (kind == u"merge"_s) {
            const auto r = TextMerge::mergeNote(c[u"base"_s].toString(), c[u"ours"_s].toString(), c[u"theirs"_s].toString());
            *out = r.clean ? QJsonValue(r.text) : QJsonValue(QJsonValue::Null);
        } else {
            return u"unknown kind %1"_s.arg(kind);
        }
        return {};
    }

    QTemporaryDir m_dir;

    QString notebook(const QString &name)
    {
        const QString path = m_dir.path() + u'/' + name;
        QDir(path).removeRecursively();
        QDir().mkpath(path);
        ActionNotes::instance()->clear();
        return path;
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("marknote");
        QVERIFY(m_dir.isValid());
    }

    void shared_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        QFile file(QStringLiteral(ACTION_FIXTURES));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto cases = QJsonDocument::fromJson(file.readAll()).object()[u"cases"_s].toArray();
        QCOMPARE(cases.size(), 70);
        for (const auto &c : cases) {
            QTest::newRow(qPrintable(c[u"kind"_s].toString() + u": "_s + c[u"name"_s].toString())) << c.toObject();
        }
    }

    void shared()
    {
        QFETCH(QJsonObject, testCase);
        QJsonValue got;
        const QString err = kindRun(testCase, &got);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        const QJsonValue expected = testCase[u"expected"_s];
        QVERIFY2(got == expected, qPrintable(u"got %1\nexpected %2"_s.arg(QString::fromUtf8(QJsonDocument(QJsonArray{got}).toJson(QJsonDocument::Compact)),
                                                                          QString::fromUtf8(QJsonDocument(QJsonArray{expected}).toJson(QJsonDocument::Compact)))));
    }

    void idsSurviveEveryOperation()
    {
        const QString start = u"<!-- marknote-todo -->\n- [ ] A 📅 2026-12-01 ^aaaa\n- [ ] B ^bbbb\n  notes\n- [ ] C ^cccc\n"_s;
        const auto lineOf = [](const QString &b, const QString &id) {
            return findRow(*buildIndex(b), id)->line;
        };
        QString out = start;
        const auto run = [&](const QString &id, TodoBlock::Op op) {
            op.line = lineOf(out, id);
            const auto next = TodoBlock::apply(out, op, u"2026-12-11"_s);
            QVERIFY(next);
            out = *next;
            QStringList ids;
            for (const auto &v : flat(out)) {
                ids << v.toObject()[u"id"_s].toString();
            }
            ids.sort();
            QCOMPARE(ids, (QStringList{u"aaaa"_s, u"bbbb"_s, u"cccc"_s}));
        };
        TodoBlock::Op toggle;
        run(u"aaaa"_s, toggle);
        run(u"aaaa"_s, toggle);
        TodoBlock::Op due;
        due.type = TodoBlock::Op::Due;
        due.date = u"2026-12-03"_s;
        run(u"bbbb"_s, due);
        due.date = QString();
        run(u"bbbb"_s, due);
        TodoBlock::Op move;
        move.type = TodoBlock::Op::Move;
        move.to = 0;
        run(u"cccc"_s, move);
        TodoBlock::Op text;
        text.type = TodoBlock::Op::Text;
        text.text = u"Changed"_s;
        run(u"aaaa"_s, text);
        TodoBlock::Op sort;
        sort.type = TodoBlock::Op::Sort;
        sort.sort = u"due"_s;
        run(u"cccc"_s, sort);
        QVERIFY(TodoBlock::toggleLine(start, 1, true, u"2026-12-11"_s).contains(u"^aaaa"_s));
        // The id is the last token, after the dates.
        TodoBlock::Op t;
        t.line = 1;
        QVERIFY(TodoBlock::apply(start, t, u"2026-12-11"_s)->contains(u"- [x] A 📅 2026-12-01 ✅ 2026-12-11 ^aaaa"_s));
    }

    void rowIdsAreFreshAndUnique()
    {
        QSet<QString> taken;
        for (int i = 0; i < 2000; ++i) {
            const QString id = newRowId(taken);
            QVERIFY(isRowId(id));
            QVERIFY(!taken.contains(id));
            taken.insert(id);
        }
    }

    void indexIsParsedOnceForManyCards()
    {
        const QString nb = notebook(u"cache"_s);
        QString rows;
        for (int i = 0; i < 200; ++i) {
            rows += u"- [ ] Row %1 ^r%2\n"_s.arg(i).arg(i, 3, 10, u'0');
        }
        const QString target = writeFile(nb + u"/Big.md"_s, note(u"BIGNOTE"_s, u"# Big\n\n<!-- marknote-todo -->\n"_s + rows));
        const QString holder = writeFile(nb + u"/Holder.md"_s, note(u"HOLDER"_s, u"# Holder\n"_s));
        const ActionFlow::Holder h{holder, nb, nullptr, nullptr};

        const int before = parseCount();
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 200; ++i) {
            const auto r = ActionFlow::resolve(h, u"r%1"_s.arg(i, 3, 10, u'0'), u"BIGNOTE"_s);
            QCOMPARE(r.status, ActionFlow::Resolved::Ok);
            QCOMPARE(r.loc.item.text, u"Row %1"_s.arg(i));
        }
        qInfo().noquote() << "200 cards resolved on one 200-row note:" << timer.nsecsElapsed() / 1000000.0 << "ms";
        QCOMPARE(parseCount() - before, 1);
        QCOMPARE(ActionFlow::resolve(h, u"zzzz"_s, u"BIGNOTE"_s).status, ActionFlow::Resolved::NoRow);
        QCOMPARE(ActionFlow::resolve(h, u"r001"_s, u"NOPE"_s).status, ActionFlow::Resolved::NoNote);
        QCOMPARE(parseCount() - before, 1);

        // A touched file with the same text is not parsed again; a changed one is, once.
        QFile touch(target);
        QVERIFY(touch.open(QIODevice::Append));
        touch.write("\n");
        touch.close();
        for (int i = 0; i < 50; ++i) {
            ActionFlow::resolve(h, u"r%1"_s.arg(i, 3, 10, u'0'), u"BIGNOTE"_s);
        }
        QCOMPARE(parseCount() - before, 2);
        // A note without to-do blocks is not parsed at all.
        writeFile(nb + u"/Plain.md"_s, note(u"PLAIN"_s, u"# Plain\n\nText\n"_s));
        ActionNotes::instance()->treeChanged();
        ActionFlow::resolve(h, u"abcd"_s, u"PLAIN"_s);
        QCOMPARE(parseCount() - before, 2);
    }

    void inboxIsCreatedOnFirstCaptureAndHiddenWhileEmpty()
    {
        const QString nb = notebook(u"inbox"_s);
        const QString holderFile = writeFile(nb + u"/Scratch.md"_s, note(u"SCRATCH"_s, u"# Scratch\n\nSome text\n"_s));
        Editor ed(holderFile);
        const auto holder = ed.holder(nb);
        ActionNotes *notes = ActionNotes::instance();
        QVERIFY(notes->inboxPath(nb).isEmpty());

        const auto dests = ActionFlow::destinations(holder);
        QCOMPARE(dests.entries.first().label, u"Inbox"_s);
        QVERIFY(dests.entries.first().noteId.isEmpty());

        const auto out = ActionFlow::capture(holder, u"  Call\n  Sam "_s, u"2026-12-20"_s, {QString(), 0, true});
        QVERIFY2(out.ok, qPrintable(out.error));
        const QString inbox = nb + u"/Inbox.md"_s;
        QVERIFY(QFile::exists(inbox));
        const QString text = readFile(inbox);
        QVERIFY2(QRegularExpression(uR"(^---\nid: [0-9A-Z]{26}\ncreated: [^\n]+\ninbox: true\n---\n\n# Inbox\n\n<!-- marknote-todo -->\n- \[ \] Call Sam 📅 2026-12-20 \^[a-z0-9]{4}\n$)"_s).match(text).hasMatch(), qPrintable(text));
        QCOMPARE(out.to, FrontMatter::parse(FrontMatter::split(text).raw).id);
        QCOMPARE(notes->inboxPath(nb), inbox);
        QVERIFY(!notes->isHiddenInbox(inbox)); // it has a row

        const auto r = ActionFlow::resolve(holder, out.id, out.to);
        QCOMPARE(r.status, ActionFlow::Resolved::Ok);
        QCOMPARE(r.place, u"Inbox"_s);

        // A done row still counts; with nothing left it is hidden again.
        ActionBlock::Edit tick;
        tick.checked = true;
        QVERIFY(ActionFlow::edit(holder, out.id, out.to, tick).ok);
        QVERIFY(readFile(inbox).contains(u"Done (1)"_s));
        QVERIFY(!notes->isHiddenInbox(inbox));
        writeFile(inbox, newInboxText(QDateTime::currentDateTime()).replace(QRegularExpression(u"id: \\w+"_s), u"id: "_s + out.to));
        QVERIFY(notes->isHiddenInbox(inbox));
        QVERIFY(!notes->isHiddenInbox(holderFile));

        // The next capture reuses it (no second Inbox).
        const auto again = ActionFlow::capture(holder, u"Again"_s, QString(), {QString(), 0, true});
        QVERIFY(again.ok);
        QVERIFY(!QFile::exists(nb + u"/Inbox 2.md"_s));
        QVERIFY(!notes->isHiddenInbox(inbox));
        QCOMPARE(again.to, out.to);
    }

    void theNoteListShowsTheInboxOnlyWhileItHasContent()
    {
        const QString nb = notebook(u"list"_s);
        const QString plan = writeFile(nb + u"/Plan.md"_s, note(u"PLAN"_s, u"# Plan\n\nText\n"_s));
        const QString inbox = writeFile(nb + u"/Inbox.md"_s, newInboxText(QDateTime(QDate(2026, 12, 11), QTime(9, 0))));
        NotesModel model;
        model.setPath(nb);
        QCOMPARE(model.rowCount(), 1); // the empty Inbox is not a row…
        QCOMPARE(model.totalNotesCount(), 1); // …and is not counted
        QCOMPARE(model.data(model.index(0, 0), NotesModel::Name).toString(), u"Plan"_s);

        Editor ed(plan);
        const auto out = ActionFlow::capture(ed.holder(nb), u"Call Sam"_s, QString(), {QString(), 0, true});
        QVERIFY2(out.ok, qPrintable(out.error));
        QTRY_COMPARE(model.rowCount(), 2);
        QCOMPARE(model.totalNotesCount(), 2);

        // Empty again (replaced by a new file, as sync does): hidden again.
        writeFile(inbox + u".new"_s, newInboxText(QDateTime(QDate(2026, 12, 11), QTime(9, 0))));
        QVERIFY(QFile::remove(inbox));
        QVERIFY(QFile::rename(inbox + u".new"_s, inbox));
        model.refresh();
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.totalNotesCount(), 1);
    }

    void firstInboxByPathWins()
    {
        const QString nb = notebook(u"inboxes"_s);
        writeFile(nb + u"/Zed.md"_s, u"---\nid: Z\ninbox: true\n---\n\n# Zed\n"_s);
        writeFile(nb + u"/alpha.md"_s, u"---\nid: A\ninbox: yes\n---\n\n# Alpha\n"_s);
        writeFile(nb + u"/Mid (conflict 2026-12-01 1000).md"_s, u"---\nid: M\ninbox: true\n---\n"_s);
        QCOMPARE(ActionNotes::instance()->inboxPath(nb), nb + u"/alpha.md"_s);
        QCOMPARE(ActionNotes::instance()->pathForId(nb, u"M"_s), QString()); // a conflict copy is never a target
    }

    void captureAppendsAtTheBottomAndFollowsTheRow()
    {
        const QString nb = notebook(u"capture"_s);
        const QString list = writeFile(nb + u"/Long checklist.md"_s, note(u"LONG"_s, u"# Long checklist\n\n## Chores\n\n<!-- marknote-todo -->\n- [ ] One ^one1\n"_s));
        const QString holderFile = writeFile(nb + u"/Source.md"_s, note(u"SRC"_s, u"# Source\n"_s));
        Editor ed(holderFile);
        const auto holder = ed.holder(nb);
        const auto dests = ActionFlow::destinations(holder);
        const Dest *mine = nullptr;
        for (const Dest &d : dests.entries) {
            if (d.noteId == u"LONG"_s) {
                mine = &d;
            }
        }
        QVERIFY(mine);
        QCOMPARE(mine->label, u"Long checklist › Chores (1 open)"_s);
        const auto out = ActionFlow::capture(holder, u"Two"_s, QString(), {mine->file, mine->block, false});
        QVERIFY(out.ok);
        QVERIFY(readFile(list).contains(u"- [ ] One ^one1\n- [ ] Two ^%1\n"_s.arg(out.id)));
        QCOMPARE(out.to, u"LONG"_s);

        // The card edits the row in its list.
        Edit text;
        text.type = Edit::Text;
        text.text = u"Renamed"_s;
        QVERIFY(ActionFlow::edit(holder, out.id, out.to, text).ok);
        Edit due;
        due.type = Edit::Due;
        due.date = u"2026-12-24"_s;
        QVERIFY(ActionFlow::edit(holder, out.id, out.to, due).ok);
        QVERIFY(readFile(list).contains(u"- [ ] Renamed 📅 2026-12-24 ^%1\n"_s.arg(out.id)));
        Edit tick;
        tick.checked = true;
        QVERIFY(ActionFlow::edit(holder, out.id, out.to, tick).ok);
        QCOMPARE(ActionFlow::resolve(holder, out.id, out.to).loc.list, u"done"_s);
        QVERIFY(!ActionFlow::edit(holder, u"zzzz"_s, out.to, tick).ok);
        // Deleting the row in the list leaves the card "not found".
        writeFile(list, note(u"LONG"_s, u"# Long checklist\n"_s));
        QCOMPARE(ActionFlow::resolve(holder, out.id, out.to).status, ActionFlow::Resolved::NoRow);
    }

    void aCardInTheSameNoteFollowsWhatIsTyped()
    {
        const QString nb = notebook(u"same"_s);
        const QString file = writeFile(nb + u"/Plan.md"_s, note(u"PLAN"_s, u"# Plan\n\n## Today\n\n<!-- marknote-todo -->\n- [ ] One ^one1\n\n<!-- marknote-action {\"id\":\"one1\",\"to\":\"PLAN\"} -->\n"_s));
        Editor ed(file);
        const auto holder = ed.holder(nb);
        auto r = ActionFlow::resolve(holder, u"one1"_s, u"PLAN"_s);
        QVERIFY(r.live);
        QCOMPARE(r.status, ActionFlow::Resolved::Ok);
        QCOMPARE(r.place, u"Plan › Today"_s);
        ActionBlock::Edit tick;
        tick.checked = true;
        QVERIFY(ActionFlow::edit(holder, u"one1"_s, u"PLAN"_s, tick).ok);
        TreeItem *todo = ed.firstOf(MDOptions::ElementType::Todo);
        QVERIFY(todo->todoMarkdown().contains(u"Done (1)"_s));
        QVERIFY(ActionFlow::resolve(holder, u"one1"_s, u"PLAN"_s).loc.item.checked);
        QCOMPARE(readFile(file), note(u"PLAN"_s, u"# Plan\n\n## Today\n\n<!-- marknote-todo -->\n- [ ] One ^one1\n\n<!-- marknote-action {\"id\":\"one1\",\"to\":\"PLAN\"} -->\n"_s)); // the file is the editor's to write
        // One undo step.
        ed.commands.undo();
        QVERIFY(!todo->todoMarkdown().contains(u"Done"_s));
        // A capture into this note is one change of this note.
        const auto out = ActionFlow::capture(holder, u"Two"_s, QString(), {file, 0, false});
        QVERIFY2(out.ok, qPrintable(out.error));
        QVERIFY(todo->todoMarkdown().contains(u"- [ ] Two ^%1"_s.arg(out.id)));
        QCOMPARE(out.to, u"PLAN"_s);
    }

    void moveWritesTheNewPlaceThenTheCardThenTheOldPlace()
    {
        const QString nb = notebook(u"move"_s);
        const QString a = writeFile(nb + u"/List A.md"_s, note(u"AAAA0"_s, u"# List A\n\n<!-- marknote-todo -->\n- [ ] Task ^t001\n    a note\n- [ ] Other ^o002\n"_s));
        const QString b = writeFile(nb + u"/List B.md"_s, note(u"BBBB0"_s, u"# List B\n\n<!-- marknote-todo -->\n- [ ] Existing ^e003\n"_s));
        const QString holderFile = writeFile(nb + u"/Holder.md"_s, note(u"HOLD0"_s, u"Cards:\n\n<!-- marknote-action {\"id\":\"t001\",\"to\":\"AAAA0\"} -->\n"_s));
        Editor ed(holderFile);
        const auto holder = ed.holder(nb);
        TreeItem *card = ed.firstOf(MDOptions::ElementType::Action);
        QVERIFY(card);

        QStringList order;
        ActionNotes::instance()->setWriteHook([&](const QString &path, const QString &text) {
            order << QFileInfo(path).completeBaseName();
            QFile f(path);
            return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(text.toUtf8()) >= 0;
        });
        connect(&ed.model, &QAbstractItemModel::dataChanged, this, [&]() {
            if (order.isEmpty() || order.last() != u"Holder"_s) {
                order << u"Holder"_s;
            }
        });
        ActionFlow::Dest dest{b, 0, false};
        const auto out = ActionFlow::move(holder, card, u"t001"_s, u"AAAA0"_s, dest);
        QVERIFY2(out.ok, qPrintable(out.error));
        QCOMPARE(order, (QStringList{u"List B"_s, u"Holder"_s, u"List A"_s}));
        QCOMPARE(out.to, u"BBBB0"_s);
        QVERIFY(readFile(b).contains(u"- [ ] Existing ^e003\n- [ ] Task ^t001\n    a note\n"_s));
        QVERIFY(!readFile(a).contains(u"Task"_s));
        QVERIFY(readFile(a).contains(u"Other ^o002"_s));
        QVERIFY(card->actionMarkdown().contains(u"\"to\":\"BBBB0\""_s));
        const auto place = ActionFlow::resolve(holder, out.id, out.to);
        QCOMPARE(place.place, u"List B › to-do list 1"_s); // the note's title as a heading is no place

        // A done row stays done, at the top of Done, with its date.
        Edit tick;
        tick.checked = true;
        QVERIFY(ActionFlow::edit(holder, out.id, out.to, tick).ok);
        const auto back = ActionFlow::move(holder, card, out.id, out.to, {a, 0, false});
        QVERIFY2(back.ok, qPrintable(back.error));
        const auto r = ActionFlow::resolve(holder, back.id, back.to);
        QCOMPARE(r.loc.list, u"done"_s);
        QVERIFY(r.loc.item.checked);
        QVERIFY(!r.loc.item.done.isEmpty());
        QVERIFY(!readFile(b).contains(u"t001"_s));
        ActionNotes::instance()->setWriteHook({});
    }

    void aFailedWriteNeverLosesTheRow()
    {
        const QString nb = notebook(u"movefail"_s);
        const QString a = writeFile(nb + u"/From.md"_s, note(u"FROM0"_s, u"<!-- marknote-todo -->\n- [ ] Task ^t001\n"_s));
        const QString b = writeFile(nb + u"/To.md"_s, note(u"TO000"_s, u"<!-- marknote-todo -->\n"_s));
        const QString holderFile = writeFile(nb + u"/Holder.md"_s, note(u"HOLD0"_s, u"<!-- marknote-action {\"id\":\"t001\",\"to\":\"FROM0\"} -->\n"_s));
        Editor ed(holderFile);
        const auto holder = ed.holder(nb);
        TreeItem *card = ed.firstOf(MDOptions::ElementType::Action);
        const QString cardBefore = card->actionMarkdown();

        const auto failing = [](const QString &which) {
            return [which](const QString &path, const QString &text) {
                if (QFileInfo(path).completeBaseName() == which) {
                    return false;
                }
                QFile f(path);
                return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(text.toUtf8()) >= 0;
            };
        };
        // The new place cannot be written: nothing changed, the row is where it was.
        ActionNotes::instance()->setWriteHook(failing(u"To"_s));
        const auto one = ActionFlow::move(holder, card, u"t001"_s, u"FROM0"_s, {b, 0, false});
        QVERIFY(!one.ok);
        QVERIFY(readFile(a).contains(u"Task ^t001"_s));
        QCOMPARE(card->actionMarkdown(), cardBefore);
        QVERIFY(!readFile(b).contains(u"Task"_s));

        // The old place cannot be written: the row is in both lists, and the card follows the new one.
        ActionNotes::instance()->setWriteHook(failing(u"From"_s));
        const auto two = ActionFlow::move(holder, card, u"t001"_s, u"FROM0"_s, {b, 0, false});
        QVERIFY(two.ok);
        QVERIFY(!two.warning.isEmpty());
        QVERIFY(readFile(a).contains(u"Task ^t001"_s));
        QVERIFY(readFile(b).contains(u"Task ^t001"_s));
        QVERIFY(card->actionMarkdown().contains(u"\"to\":\"TO000\""_s));
        ActionNotes::instance()->setWriteHook({});
    }

    void appendedRowsMerge()
    {
        const QString base = u"<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n\ntext\n"_s;
        const QString ours = u"<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] ours\n\ntext\n"_s;
        const QString theirs = u"<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] theirs\n\ntext\n"_s;
        QCOMPARE(TextMerge::mergeLines(base, ours, theirs).text, u"<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] ours\n- [ ] theirs\n\ntext\n"_s);
        QCOMPARE(TextMerge::mergeLines(base, QString(base).replace(u"- [ ] a\n"_s, u"- [ ] a\n- [ ] o\n"_s), QString(base).replace(u"- [ ] a\n"_s, u"- [ ] a\n- [ ] t\n"_s)).text,
                 u"<!-- marknote-todo -->\n- [ ] a\n- [ ] o\n- [ ] t\n- [ ] b\n\ntext\n"_s);
        const QString two = QString(base).replace(u"- [ ] b\n"_s, u"- [ ] b\n- [ ] o1\n- [ ] o2\n"_s);
        QCOMPARE(TextMerge::mergeLines(base, two, theirs).text, u"<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] o1\n- [ ] o2\n- [ ] theirs\n\ntext\n"_s);
        // Not a task line, not in a to-do block, a conflict as before.
        QVERIFY(!TextMerge::mergeLines(base, QString(base).replace(u"- [ ] b\n"_s, u"- [ ] b\nplain\n"_s), theirs).clean);
        QVERIFY(!TextMerge::mergeLines(u"- [ ] a\n"_s, u"- [ ] a\n- [ ] o\n"_s, u"- [ ] a\n- [ ] t\n"_s).clean);
        // One side changes the item the other adds after: two items.
        QCOMPARE(TextMerge::mergeLines(base, QString(base).replace(u"- [ ] b\n"_s, u"- [ ] ours\n"_s), theirs).text,
                 u"<!-- marknote-todo -->\n- [ ] a\n- [ ] ours\n- [ ] theirs\n\ntext\n"_s);
        // Far enough apart is an ordinary merge.
        QCOMPARE(TextMerge::mergeLines(base, QString(ours).replace(u"- [ ] a\n"_s, QString()), theirs).text, u"<!-- marknote-todo -->\n- [ ] b\n- [ ] ours\n- [ ] theirs\n\ntext\n"_s);
        // A last line without a line break is not glued to the other side's.
        const QString bare = u"<!-- marknote-todo -->\n- [ ] a\n"_s;
        QCOMPARE(TextMerge::mergeLines(bare, bare + u"- [ ] o"_s, bare + u"- [ ] t\n"_s).text, u"<!-- marknote-todo -->\n- [ ] a\n- [ ] o\n- [ ] t\n"_s);
        // Two devices capturing into the Inbox keep both rows.
        const QString inbox = newInboxText(QDateTime(QDate(2026, 12, 11), QTime(9, 0)));
        const auto withRow = [&](const QString &text, const QString &id) {
            return appendRow(inbox, 0, text, {}, id)->text;
        };
        const QString merged = TextMerge::mergeNote(inbox, withRow(u"Ours"_s, u"our1"_s), withRow(u"Theirs"_s, u"the1"_s)).text;
        QCOMPARE(flat(FrontMatter::split(merged).body).size(), 2);
        QVERIFY(merged.contains(u"^our1\n- [ ] Theirs ^the1"_s));
    }

    void theNotebookIsReadInTheBackgroundBeforeTheListIsShown()
    {
        const QString nb = notebook(u"prepare"_s);
        for (int i = 0; i < 20; ++i) {
            writeFile(nb + u"/N%1.md"_s.arg(i), note(u"P%1"_s.arg(i), u"# N\n\n<!-- marknote-todo -->\n- [ ] a ^a%1\n"_s.arg(i, 3, 10, u'0')));
        }
        ActionHelper helper;
        QSignalSpy ready(&helper, &ActionHelper::ready);
        QVERIFY(!helper.prepare(nb)); // not read yet: ready() follows
        QVERIFY(ready.wait(5000));
        QCOMPARE(ready.first().first().toString(), nb);
        QVERIFY(helper.prepare(nb)); // and now it is
        const auto list = helper.destinations(nullptr, nb + u"/N0.md"_s, nb);
        QCOMPARE(list[u"entries"_s].toList().size(), 21);
        // A write bumps the generation: the next prepare reads again.
        Edit e;
        e.checked = true;
        QVERIFY(ActionFlow::edit({nb + u"/N0.md"_s, nb, nullptr, nullptr}, u"a000"_s, u"P0"_s, e).ok);
        QVERIFY(!helper.prepare(nb));
        QVERIFY(ready.wait(5000));
    }

    void destinationListOf500NotesIsQuickAndCached()
    {
        const QString nb = notebook(u"big"_s);
        for (int i = 0; i < 500; ++i) {
            const QString body = i % 5 ? u"# Note %1\n\nSome text\n"_s.arg(i).repeated(20)
                                       : u"# Note %1\n\n## Part\n\n<!-- marknote-todo -->\n- [ ] a ^a%2\n- [ ] b ^b%2\n"_s.arg(i).arg(i, 3, 10, u'0');
            writeFile(nb + u"/Folder %1/Note %2.md"_s.arg(i / 50).arg(i), note(u"N%1"_s.arg(i), body));
        }
        const QString holderFile = writeFile(nb + u"/Holder.md"_s, note(u"HOLD0"_s, u"# Holder\n"_s));
        Editor ed(holderFile);
        const auto holder = ed.holder(nb);

        QElapsedTimer cold;
        cold.start();
        const auto first = ActionFlow::destinations(holder);
        const double coldMs = cold.nsecsElapsed() / 1000000.0;
        QCOMPARE(first.entries.size(), 101);
        QCOMPARE(first.entries.at(1).label, u"Note 0 › Part (2 open)"_s);

        const int parses = parseCount();
        QElapsedTimer warm;
        warm.start();
        const auto second = ActionFlow::destinations(holder);
        const double warmMs = warm.nsecsElapsed() / 1000000.0;
        QCOMPARE(parseCount() - parses, 0);
        QCOMPARE(second.entries.size(), 101);
        qInfo().noquote() << QStringLiteral("destination list of 500 notes: cold %1 ms, warm %2 ms").arg(coldMs, 0, 'f', 1).arg(warmMs, 0, 'f', 1);

        // One note changed: only it is read and parsed again.
        writeFile(nb + u"/Folder 0/Note 0.md"_s, note(u"N0"_s, u"# Note 0\n\n## Part\n\n<!-- marknote-todo -->\n- [ ] a ^a000\n"_s));
        const auto third = ActionFlow::destinations(holder);
        QCOMPARE(parseCount() - parses, 1);
        QCOMPARE(third.entries.at(1).label, u"Note 0 › Part (1 open)"_s);

        // The time to tick a card (a file target).
        const QString target = nb + u"/Folder 0/Note 0.md"_s;
        QElapsedTimer tick;
        tick.start();
        Edit e;
        e.checked = true;
        QVERIFY(ActionFlow::edit(holder, u"a000"_s, u"N0"_s, e).ok);
        qInfo().noquote() << QStringLiteral("tick a card on a note in a 500-note notebook: %1 ms").arg(tick.nsecsElapsed() / 1000000.0, 0, 'f', 2);
        QVERIFY(readFile(target).contains(u"Done (1)"_s));
    }
};

QTEST_MAIN(ActionTest)

#include "actiontest.moc"
