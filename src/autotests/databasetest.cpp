// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../databaseblock.h"
#include "../mdtreemodel/mdtreemodel.h"

#include <KLocalizedString>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

#include <md4qt/parser.h>

using namespace Qt::Literals::StringLiterals;

/// Database blocks (docs/database.md): the shared fixtures, also run by the
/// web app's tests, plus desktop-only cases.
class DatabaseTest : public QObject
{
    Q_OBJECT

    static QJsonObject fixtures()
    {
        QFile file(QStringLiteral(DATABASE_FIXTURES));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QJsonDocument::fromJson(file.readAll()).object();
    }

    static QString roundTrip(const QString &markdown, MDTreeModel &model)
    {
        QByteArray utf8 = markdown.toUtf8();
        QTextStream stream(&utf8);
        MD::Parser parser;
        auto doc = parser.parse(stream, QString(), QString());
        TreeItem::groupSpecialBlocks(doc, markdown);
        model.setDocument(doc);
        return model.toMarkdown();
    }

    static TreeItem *findDatabase(MDTreeModel &model)
    {
        for (TreeItem *child : model.rootItem()->children()) {
            if (child->type() == MDOptions::ElementType::Database) {
                return child;
            }
        }
        return nullptr;
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("marknote");
    }

    void shared_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const auto cases = fixtures()[u"cases"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const auto &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }

    void shared()
    {
        QFETCH(QJsonObject, testCase);
        const QString input = testCase[u"input"_s].toString();
        QJsonObject op = testCase[u"op"_s].toObject();
        if (op[u"type"_s].toString() == u"rewrite"_s) {
            const auto db = DatabaseBlock::locate(input, op[u"line"_s].toInt());
            op = QJsonObject{{u"type"_s, u"view"_s}, {u"line"_s, op[u"line"_s]}, {u"view"_s, db ? DatabaseBlock::viewToJson(db->view) : QJsonObject()}};
        }
        const QJsonValue expected = testCase[u"expected"_s];
        QCOMPARE(DatabaseBlock::apply(input, op).value_or(u"<null>"_s), expected.isNull() ? u"<null>"_s : expected.toString());
    }

    void queries_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const auto cases = fixtures()[u"queries"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const auto &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }

    void queries()
    {
        QFETCH(QJsonObject, testCase);
        const auto blocks = DatabaseBlock::findBlocks(testCase[u"input"_s].toString());
        QVERIFY(!blocks.isEmpty());
        const QJsonObject got = DatabaseBlock::query(blocks.first(), DatabaseBlock::viewFromJson(testCase[u"view"_s]));
        QCOMPARE(QJsonDocument(got).toJson(QJsonDocument::Compact), QJsonDocument(testCase[u"expected"_s].toObject()).toJson(QJsonDocument::Compact));
    }

    void stringifySortsAndEscapes()
    {
        const QJsonObject o{{u"b"_s, 1}, {u"a"_s, QJsonArray{u"<"_s, u">"_s}}, {u"c"_s, QJsonObject{{u"z"_s, QJsonValue::Null}, {u"y"_s, u"é\n"_s}}}};
        QCOMPARE(DatabaseBlock::stringify(o), u"{\"a\":[\"\\u003c\",\"\\u003e\"],\"b\":1,\"c\":{\"y\":\"é\\n\",\"z\":null}}"_s);
        QCOMPARE(DatabaseBlock::stringify(QJsonValue(1.5)), u"1.5"_s);
        QCOMPARE(DatabaseBlock::stringify(QJsonValue(u"\x01"_s)), u"\"\\u0001\""_s);
    }

    void pasteRangeFillsAndAddsRows()
    {
        const QString md = u"<!-- marknote-db {\"columns\":{\"Done\":{\"type\":\"checkbox\"},\"Due\":{\"type\":\"date\"},\"Name\":{\"type\":\"text\"}},\"view\":{}} -->\n"
                                "| Name | Due | Done |\n| --- | --- | --- |\n| a |  | [ ] |\n| b |  | [ ] |"_s;
        // Shown in the order b, a: the paste follows the display, then adds a row (with the prefill).
        const auto out = DatabaseBlock::pasteRange(md, 0, {1, 0}, 0, u"Due"_s, u"2026/12/01\tx\r\nDec 2, 2026\tno\n2026-12-03\tyes\textra\n"_s,
                                                   QJsonObject{{u"Name"_s, u"new"_s}});
        QVERIFY(out);
        QCOMPARE(out->section(u'\n', 3),
                 u"| a | 2026-12-02 | [ ] |\n| b | 2026-12-01 | [x] |\n| new | 2026-12-03 | [x] |"_s);
        // One value: just that cell.
        DatabaseHelper helper;
        QVERIFY(helper.pasteRange(md, {0, 1}, 1, u"Name"_s, u"B"_s, {}).contains(u"| B |  | [ ] |"_s));
        QVERIFY(helper.isMultiCell(u"a\tb"_s));
        QVERIFY(helper.isMultiCell(u"a\nb\n"_s));
        QVERIFY(!helper.isMultiCell(u"one value\n"_s));
        QVERIFY(!DatabaseBlock::pasteRange(md, 0, {0}, 0, u"Nope"_s, u"x"_s));
    }

    void helperRowEdits()
    {
        DatabaseHelper helper;
        const QString md = u"<!-- marknote-db {\"columns\":{\"Done\":{\"type\":\"checkbox\"},\"Name\":{\"type\":\"text\"}},\"view\":{}} -->\n"
                                "| Name | Done |\n| --- | --- |\n| a | [x] |\n| b | [ ] |"_s;
        const auto names = [&](const QString &m) {
            QStringList out;
            for (const auto &r : helper.parse(m)[u"rows"_s].toList()) {
                out << r.toList().first().toString() + u':' + r.toList().last().toString();
            }
            return out;
        };
        QCOMPARE(names(helper.insertRow(md, 1, false)), (QStringList{u"a:[x]"_s, u":[ ]"_s, u"b:[ ]"_s}));
        QCOMPARE(names(helper.insertRow(md, 1, true)), (QStringList{u"a:[x]"_s, u"b:[ ]"_s, u":[ ]"_s}));
        QCOMPARE(names(helper.insertRow(md, 0, false)), (QStringList{u":[ ]"_s, u"a:[x]"_s, u"b:[ ]"_s}));
        QCOMPARE(names(helper.duplicateRow(md, 0)), (QStringList{u"a:[x]"_s, u"a:[x]"_s, u"b:[ ]"_s}));
        QCOMPARE(names(helper.deleteRow(md, 0)), (QStringList{u"b:[ ]"_s}));
        // Out of range: unchanged.
        QCOMPARE(helper.insertRow(md, 2, false), md);
        QCOMPARE(helper.duplicateRow(md, -1), md);
    }

    void helperEdits()
    {
        DatabaseHelper helper;
        QString md = helper.newBlock();
        QCOMPARE(helper.parse(md)[u"rows"_s].toList().size(), 1);
        md = helper.setCell(md, 0, u"Name"_s, u"First"_s);
        md = helper.addRow(md, {{u"Name"_s, u"Second"_s}, {u"Status"_s, u"Done"_s}});
        md = helper.setView(md, {{u"group"_s, QVariantList{u"Status"_s}}});
        const QVariantList groups = helper.query(md)[u"groups"_s].toList();
        QCOMPARE(groups.size(), 2);
        QCOMPARE(groups[0].toMap()[u"value"_s].toString(), u"Done"_s);
        QCOMPARE(groups[1].toMap()[u"value"_s].toString(), QString());
        // Not applicable: the same markdown back.
        QCOMPARE(helper.deleteRow(md, 7), md);
        QCOMPARE(helper.renameColumn(md, u"Status"_s, u"Name"_s), md);
        QCOMPARE(helper.operators(u"checkbox"_s).size(), 1);
        QCOMPARE(helper.conditionCount(QVariantMap{{u"and"_s, QVariantList{QVariantMap{{u"col"_s, u"A"_s}}, QVariantMap{{u"or"_s, QVariantList{QVariantMap{}, QVariantMap{}}}}}}}), 3);
    }

    void roundTripKeepsBlockVerbatim()
    {
        MDTreeModel model;
        const QString block = DatabaseHelper().setCell(DatabaseHelper().newBlock(), 0, u"Name"_s, u"A | B"_s);
        const QString markdown = u"# Work\n\n"_s + block + u"\n\nAfter\n"_s;
        const QString out = roundTrip(markdown, model);
        TreeItem *db = findDatabase(model);
        QVERIFY(db);
        QCOMPARE(db->data()[u"database"_s].toString(), block);
        QCOMPARE(out.trimmed(), markdown.trimmed());

        model.setTodoMD(db, DatabaseHelper().addRow(db->databaseMarkdown(), {}));
        QVERIFY(model.toMarkdown().contains(u"| A \\| B |  |  |\n|  |  |  |\n\nAfter"_s));
    }

    void pastedBlockIsGrouped()
    {
        auto doc = QSharedPointer<MD::Document>::create();
        const auto items = TreeItem::fromMarkdown(DatabaseHelper().newBlock(), doc);
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.first()->type(), MDOptions::ElementType::Database);
        qDeleteAll(items);
    }

    void plainTableIsNotADatabase()
    {
        MDTreeModel model;
        roundTrip(u"| A |\n| --- |\n| x |\n"_s, model);
        QVERIFY(!findDatabase(model));
    }
};

QTEST_GUILESS_MAIN(DatabaseTest)
#include "databasetest.moc"
