// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../commands/commandmanager.h"
#include "../mdtreemodel/mdtreemodel.h"
#include "../colors.h"
#include "../reviewblock.h"

#include <KLocalizedString>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QtTest/QtTest>

#include <md4qt/parser.h>

using namespace Qt::Literals::StringLiterals;

/// Comments and suggested edits (docs/review.md): the shared fixtures, also
/// run by the web app's tests, plus desktop-only cases.
class ReviewTest : public QObject
{
    Q_OBJECT

    static QJsonObject fixtures()
    {
        QFile file(QStringLiteral(REVIEW_FIXTURES));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QJsonDocument::fromJson(file.readAll()).object();
    }

    static void load(MDTreeModel &model, const QString &markdown)
    {
        QByteArray utf8 = markdown.toUtf8();
        QTextStream stream(&utf8);
        MD::Parser parser;
        auto doc = parser.parse(stream, QString(), QString());
        TreeItem::groupSpecialBlocks(doc, markdown);
        model.setDocument(doc);
    }

    static QString roundTrip(const QString &markdown)
    {
        MDTreeModel model;
        load(model, markdown);
        return model.toMarkdown();
    }

private Q_SLOTS:
    /// Text made to take long: it can come from someone else, also out of a Google Doc.
    void textMadeToTakeLong_data()
    {
        QTest::addColumn<QString>("piece");
        for (const QString &piece : {u"{=="_s, u"{--"_s, u"{++"_s, u"{==a==}{#"_s, u"{>>"_s, u"<span style=\"color:"_s, u"<span>"_s, u"</span>"_s, u"[📎 "_s, u"!["_s, u"![a]("_s, u"[["_s, u"["_s, u"]("_s, u"`"_s, u"$"_s, u"$$"_s,
                                     u"**"_s, u"*a "_s, u"_a"_s, u"~~"_s, u"> "_s, u"- "_s, u"|a"_s, u"\\"_s, u"&"_s, u"<"_s, u"<!--"_s, u"("_s, u"\""_s, u" "_s, u"\n"_s, u"a\n> [!note]\n"_s, u"\n- [ ] "_s, u"**a *b "_s, u"[a][b"_s, u"http://a"_s}) {
            QTest::newRow(piece.toUtf8().toPercentEncoding().constData()) << piece;
        }
    }
    void textMadeToTakeLong()
    {
        QFETCH(QString, piece);
        const QString text = u"a "_s + piece.repeated(12000 / piece.size());
        QElapsedTimer t;
        t.start();
        Review::editMarks(text);
        Review::plain(text);
        const qint64 marks = t.restart();
        const auto doc = TreeItem::parseMarkdown(text, {});
        const qint64 parsed = t.elapsed();
        qInfo() << marks << parsed;
        QVERIFY2(marks < 1500, qPrintable(QString::number(marks)));
    }

    /// A very long paragraph with many colors and marks: looked at for each key, so not once for every tag in it.
    void longParagraph()
    {
        QString text;
        for (int i = 0; i < 2000; ++i) {
            text += u"Some words of it, <span style=\"color:red\">red %1</span> and {==noted==}{#c%1} and {++new++}{#s%1}, and then more words. "_s.arg(i);
        }
        QElapsedTimer timer;
        timer.start();
        const QList<Colors::Span> spans = Colors::spans(text);
        const QList<Review::Mark> marks = Review::editMarks(text);
        QVERIFY2(timer.elapsed() < 1500, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(spans.size(), 2000);
        QCOMPARE(marks.size(), 6000);
        QCOMPARE(text.mid(spans.at(1999).from, 8), u"red 1999"_s);
        QCOMPARE(marks.last().id, u"s1999"_s);
        // The same text again, and another one: each has its own.
        QCOMPARE(Review::editMarks(text).size(), 6000);
        QCOMPARE(Review::editMarks(QString(text).remove(u"{#s7}"_s)).size(), 6000);
        QCOMPARE(Colors::spans(text + u"<span style=\"color:blue\">x</span>"_s).size(), 2001);
        // Tags that are not closed, or no tags at all.
        QCOMPARE(Colors::spans(QString(u'<').repeated(50000) + u"<span style=\"color:red\">a</span>"_s).size(), 1);
        QVERIFY(Colors::spans(u"<span style=\"color:red\" "_s.repeated(5000)).isEmpty());
        QVERIFY2(timer.elapsed() < 4000, qPrintable(QString::number(timer.elapsed())));
    }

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
        const QJsonValue expected = testCase[u"expected"_s];
        QCOMPARE(Review::apply(testCase[u"input"_s].toString(), testCase[u"op"_s].toObject()).value_or(u"<null>"_s),
                 expected.isNull() ? u"<null>"_s : expected.toString());
    }

    void suggesting_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const auto cases = fixtures()[u"edits"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const auto &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }

    void suggesting()
    {
        QFETCH(QJsonObject, testCase);
        const QJsonObject o = testCase[u"opts"_s].toObject();
        Review::SuggestOptions opts;
        opts.author = o[u"author"_s].toString();
        opts.time = o[u"time"_s].toString();
        opts.id = o[u"id"_s].toString();
        opts.forward = o[u"dir"_s].toString() == u"forward"_s;
        const auto r = Review::suggestEdit(testCase[u"input"_s].toString(), testCase[u"from"_s].toInt(), testCase[u"to"_s].toInt(), testCase[u"insert"_s].toString(), opts);
        const QJsonValue expected = testCase[u"expected"_s];
        if (expected.isNull()) {
            QVERIFY(!r);
            return;
        }
        QVERIFY(r);
        QCOMPARE(r->text, expected[u"text"_s].toString());
        QCOMPARE(r->cursor, expected[u"cursor"_s].toInt());
    }

    void lineBreaks_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const auto cases = fixtures()[u"breaks"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const auto &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }

    void lineBreaks()
    {
        QFETCH(QJsonObject, testCase);
        const Review::LineBreak r = Review::lineBreakAt(testCase[u"body"_s].toString(), testCase[u"pos"_s].toInt());
        const QJsonObject expected = testCase[u"expected"_s].toObject();
        QCOMPARE(r.text, expected[u"text"_s].toString());
        QCOMPARE(r.at, expected[u"at"_s].toInt());
    }

    void direct_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const auto cases = fixtures()[u"direct"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const auto &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }

    void direct()
    {
        QFETCH(QJsonObject, testCase);
        const auto r = Review::directEdit(testCase[u"input"_s].toString(), testCase[u"from"_s].toInt(), testCase[u"to"_s].toInt(),
                                          testCase[u"insert"_s].toString(), testCase[u"dir"_s].toString() == u"forward"_s);
        const QJsonValue expected = testCase[u"expected"_s];
        if (expected.isNull()) {
            QVERIFY(!r);
            return;
        }
        QVERIFY(r);
        QCOMPARE(r->text, expected[u"text"_s].toString());
        QCOMPARE(r->cursor, expected[u"cursor"_s].toInt());
    }

    // Every kind of selection around markers replaced, as the web app does it (web/test/review-edits.js).
    void editsAroundMarkers()
    {
        QFile file(QStringLiteral(REVIEW_EDITS));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject rec = QJsonDocument::fromJson(file.readAll()).object();
        const QJsonArray cases = rec[u"cases"_s].toArray();
        QVERIFY(cases.size() > 500);
        for (const auto &v : cases) {
            const QJsonArray c = v.toArray();
            const QString body = rec[u"texts"_s].toArray().at(c.at(1).toInt()).toString();
            const QString input = body + rec[u"data"_s].toString();
            const bool forward = c.at(5).toString() == u"forward"_s;
            QString text;
            int cursor = -1;
            if (c.at(0).toString() == u"suggest"_s) {
                Review::SuggestOptions o;
                o.author = u"Ann"_s;
                o.time = u"t"_s;
                o.id = u"sN"_s;
                o.forward = forward;
                if (const auto r = Review::suggestEdit(input, c.at(2).toInt(), c.at(3).toInt(), c.at(4).toString(), o)) {
                    text = r->text;
                    cursor = r->cursor;
                }
            } else if (const auto r = Review::directEdit(input, c.at(2).toInt(), c.at(3).toInt(), c.at(4).toString(), forward)) {
                text = r->text;
                cursor = r->cursor;
            }
            const QByteArray what = QJsonDocument(c).toJson(QJsonDocument::Compact) + " in " + body.toUtf8() + "\n gave " + text.toUtf8();
            QVERIFY2(text == c.at(6).toString() && cursor == c.at(7).toInt(), what.constData());
        }
    }

    // Find in the block editor: matches in the text people see, replaced without cutting syntax.
    void findReplace_data()
    {
        QTest::addColumn<QString>("md");
        QTest::addColumn<QString>("visible");
        QTest::addColumn<QString>("term");
        QTest::addColumn<QString>("replacement");
        QTest::addColumn<QString>("expected");
        QTest::newRow("in a suggestion") << u"M recommends B{++ Test suggestion++}{#s1} and more"_s << u"M recommends B Test suggestion and more"_s
                                         << u"test suggestion"_s << u"Z"_s << u"M recommends B{++ Z++}{#s1} and more"_s;
        QTest::newRow("across a suggestion") << u"M recommends B{++ Test suggestion++}{#s1} and more"_s << u"M recommends B Test suggestion and more"_s
                                             << u"B Test"_s << u"Q"_s << u"M recommends Q{++ suggestion++}{#s1} and more"_s;
        QTest::newRow("bold half in") << u"Another **Test** suggestion: x"_s << u"Another Test suggestion: x"_s << u"test suggestion"_s << u"REPL"_s
                                      << u"Another REPL: x"_s;
        QTest::newRow("emphasis at the end") << u"test *suggestion* here"_s << u"test suggestion here"_s << u"test suggestion"_s << u"Z"_s << u"Z here"_s;
        QTest::newRow("a lone delimiter stays") << u"a **bold text** b"_s << u"a bold text b"_s << u"text b"_s << u"Y"_s << u"a **bold Y**"_s;
        QTest::newRow("link text") << u"see [the docs](https://example.com) now"_s << u"see the docs now"_s << u"the docs"_s << u"it"_s
                                   << u"see [it](https://example.com) now"_s;
        QTest::newRow("heading") << u"## Title here"_s << u"Title here"_s << u"title"_s << u"Name"_s << u"## Name here"_s;
    }

    void findReplace()
    {
        QFETCH(QString, md);
        QFETCH(QString, visible);
        QFETCH(QString, term);
        QFETCH(QString, replacement);
        QFETCH(QString, expected);
        const Review::Visible v = Review::visibleText(md);
        QCOMPARE(v.text, visible);
        const qsizetype at = v.text.indexOf(term, 0, Qt::CaseInsensitive);
        QVERIFY(at >= 0);
        const int from = v.map.at(at);
        const int to = v.map.at(at + term.size() - 1) + 1;
        QCOMPARE(Review::replaceVisible(md, from, to, replacement).text, expected);
    }

    void marks_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const auto cases = fixtures()[u"marks"_s].toArray();
        QVERIFY(!cases.isEmpty());
        for (const auto &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }

    void marks()
    {
        QFETCH(QJsonObject, testCase);
        QJsonArray got;
        for (const Review::Mark &m : Review::parseMarks(testCase[u"input"_s].toString())) {
            QJsonObject o{{u"type"_s, m.type},
                          {u"id"_s, m.id.isNull() ? QJsonValue() : QJsonValue(m.id)},
                          {u"start"_s, m.start},
                          {u"end"_s, m.end},
                          {u"from"_s, m.from},
                          {u"to"_s, m.to}};
            if (m.parentStart >= 0) {
                o.insert(u"parentStart"_s, m.parentStart);
            }
            got.append(o);
        }
        QCOMPARE(QJsonDocument(got).toJson(QJsonDocument::Compact), QJsonDocument(testCase[u"marks"_s].toArray()).toJson(QJsonDocument::Compact));
    }

    void overviewOrder()
    {
        const QString t = u"a {++x++}{#s1} {==b==}{#c1} {--y--}{#s2}{++z++}{#s2}\n\n<!-- marknote-review "
                          "{\"comments\":{\"c0\":{\"posts\":[{\"author\":\"A\",\"text\":\"gone\",\"time\":\"t\"}],\"quote\":\"old\",\"status\":\"resolved\"},"
                          "\"c1\":{\"posts\":[],\"quote\":\"b\",\"status\":\"open\"}},\"suggestions\":{\"s1\":{\"author\":\"Ann\",\"time\":\"t\"}}} -->\n"_s;
        const QJsonObject o = Review::overview(t);
        const QJsonArray comments = o[u"comments"_s].toArray();
        QCOMPARE(comments.size(), 2);
        QCOMPARE(comments[0][u"ref"_s].toString(), u"c1"_s);
        QVERIFY(comments[0][u"anchored"_s].toBool());
        QCOMPARE(comments[1][u"ref"_s].toString(), u"c0"_s);
        QVERIFY(!comments[1][u"anchored"_s].toBool());
        const QJsonArray suggestions = o[u"suggestions"_s].toArray();
        QCOMPARE(suggestions.size(), 2);
        QCOMPARE(suggestions[0][u"author"_s].toString(), u"Ann"_s);
        QCOMPARE(suggestions[0][u"inserted"_s].toString(), u"x"_s);
        QCOMPARE(suggestions[1][u"deleted"_s].toString(), u"y"_s);
        QCOMPARE(suggestions[1][u"inserted"_s].toString(), u"z"_s);
    }

    void renderHtml()
    {
        Review::Styles st{u"I"_s, u"D"_s, u"A"_s, QString()};
        QCOMPARE(Review::renderHtml(u"<p>a {++b++}{#s1} {==c==}{#c1} <code>{++d++}</code> e ++} {--f</p><p>g--}</p>"_s, {u"c1"_s}, st),
                 u"<p>a <span style=\"I\">b</span> <span style=\"\">c</span> <code>{++d++}</code> e ++} {--f</p><p>g--}</p>"_s);
        QCOMPARE(Review::renderHtml(u"<p>{==x <strong>{--y--}{#s2}</strong>==}</p>"_s, {}, st),
                 u"<p><span style=\"A\">x <strong><span style=\"D\">y</span></strong></span></p>"_s);
        QCOMPARE(Review::renderHtml(u"<p>plain</p>"_s, {}, st), u"<p>plain</p>"_s);
    }

    void splitJoinRoundTrip()
    {
        const QString t = u"Hello\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[],\"quote\":\"x\",\"status\":\"open\"}}} -->\n"_s;
        const Review::Split s = Review::split(t);
        QCOMPARE(s.body, u"Hello\n"_s);
        QCOMPARE(Review::join(s.body, s.data), t);
        QCOMPARE(Review::join(u"Plain\n\n\n"_s, {}), u"Plain\n\n\n"_s);
    }

    void idsAndTimes()
    {
        QVERIFY(QRegularExpression(u"^c[a-z0-9]{8}$"_s).match(Review::newId(u"c"_s)).hasMatch());
        QVERIFY(QRegularExpression(u"^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\dZ$"_s).match(Review::now()).hasMatch());
    }

    // The block editor writes markers back as they were.
    void markersRoundTrip_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::newRow("insert") << u"Say {++a++}{#s1} here."_s;
        QTest::newRow("delete") << u"Say {--b--}{#s1} here."_s;
        QTest::newRow("replace") << u"Say {--b--}{#s1}{++c++}{#s1} here."_s;
        QTest::newRow("anchor") << u"Say {==c==}{#c1} here."_s;
        QTest::newRow("bold inside") << u"Say {==**bold** text==}{#c1} here."_s;
        QTest::newRow("line start") << u"{++New start++}{#s1} of a line."_s;
        QTest::newRow("list item") << u"- {--old--}{#s1}{++new++}{#s1} item\n- two"_s;
        QTest::newRow("heading") << u"# Title {==here==}{#c1}"_s;
        QTest::newRow("nested") << u"x {==big {--red--}{#s1}{++blue++}{#s1} dog==}{#c1} y"_s;
    }

    void markersRoundTrip()
    {
        QFETCH(QString, markdown);
        QCOMPARE(roundTrip(markdown).trimmed(), markdown);
    }

    // Suggesting mode: authors of suggestions typed in a block being edited
    // are part of the note's data at once, without a review block (yet).
    void pendingSuggestionAuthors()
    {
        MDTreeModel model;
        load(model, u"Hello {++there++}{#s1} you\n"_s);
        model.addPendingSuggestion(u"s1"_s, u"Ann"_s, u"t"_s);
        model.addPendingSuggestion(u"s2"_s, u"Ann"_s, u"t"_s); // no markers (undone): dropped
        const QString md = model.toMarkdown();
        QVERIFY(md.contains(u"<!-- marknote-review {\"suggestions\":{\"s1\":{\"author\":\"Ann\",\"time\":\"t\"}}} -->"_s));
        QVERIFY(!md.contains(u"s2"_s));
        QCOMPARE(Review::readData(model.reviewData()).data.value(u"suggestions"_s).toObject().value(u"s1"_s).toObject().value(u"author"_s).toString(), u"Ann"_s);
        // The suggesting rules see them as the author's own: typing goes into the marker.
        Review::SuggestOptions o;
        o.author = u"Ann"_s;
        o.id = u"s9"_s;
        const auto r = Review::suggestEditIn(u"Hello {++there++}{#s1} you"_s, Review::readData(model.reviewData()).data, 22, 22, u"!"_s, o);
        QVERIFY(r);
        QCOMPARE(r->body, u"Hello {++there!++}{#s1} you"_s);
    }

    // The data line is one hidden block, written back as it is.
    void dataLineIsAHiddenBlock()
    {
        const QString md = u"Text {==b==}{#c1}\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[],\"quote\":\"b\",\"status\":\"resolved\"}}} -->\n"_s;
        MDTreeModel model;
        load(model, md);
        int reviews = 0;
        for (TreeItem *child : model.rootItem()->children()) {
            reviews += child->type() == MDOptions::ElementType::Review;
        }
        QCOMPARE(reviews, 1);
        QCOMPARE(model.resolvedComments(), QStringList{u"c1"_s});
        QCOMPARE(model.toMarkdown().trimmed(), md.trimmed());
        QCOMPARE(model.rowOfReviewId(u"c1"_s) >= 0, true);
    }

    // A selection in a block maps to offsets in the whole note; review
    // operations are one undo step each.
    void selectionAndUndo()
    {
        MDTreeModel model;
        load(model, u"First paragraph.\n\nSecond paragraph here.\n"_s);
        CommandManager manager;
        manager.setModel(&model);
        TreeItem *second = nullptr;
        for (TreeItem *child : model.rootItem()->children()) {
            if (child->type() == MDOptions::ElementType::Paragraph) {
                second = child;
            }
        }
        QVERIFY(second);
        const QString text = u"Second paragraph here."_s;
        QVERIFY(model.setReviewSelection(second, text, 7, 16));
        const QVariantMap sel = model.reviewSelection();
        QCOMPARE(sel[u"quote"_s].toString(), u"paragraph"_s);
        QCOMPARE(model.toMarkdown().mid(sel[u"from"_s].toInt(), 9), u"paragraph"_s);

        QVERIFY(manager.applyReview({{u"type"_s, u"comment"_s}, {u"id"_s, u"c1"_s}, {u"author"_s, u"A"_s}, {u"time"_s, u"t"_s}, {u"text"_s, u"Hm"_s}}));
        QVERIFY(model.toMarkdown().contains(u"Second {==paragraph==}{#c1} here."_s));
        QVERIFY(model.toMarkdown().contains(u"marknote-review"_s));
        QVERIFY(model.toMarkdown().startsWith(u"First paragraph."_s));

        QVERIFY(manager.applyReview({{u"type"_s, u"resolve"_s}, {u"id"_s, u"c1"_s}}));
        QCOMPARE(model.resolvedComments(), QStringList{u"c1"_s});
        manager.undo();
        QCOMPARE(model.resolvedComments(), QStringList());
        manager.undo();
        QVERIFY(!model.toMarkdown().contains(u"{=="_s));
        QVERIFY(!model.toMarkdown().contains(u"marknote-review"_s));
        manager.redo();
        QVERIFY(model.toMarkdown().contains(u"{==paragraph==}{#c1}"_s));

        // A stale selection (the note changed since) does nothing.
        QVERIFY(!manager.applyReview({{u"type"_s, u"suggest"_s}, {u"id"_s, u"s1"_s}, {u"insert"_s, u"x"_s}}));
        QVERIFY(model.setReviewSelection(second == nullptr ? nullptr : model.rootItem()->child(model.rootItem()->childCount() - 2), u"Second {==paragraph==}{#c1} here."_s, 0, 6));
        QVERIFY(manager.applyReview({{u"type"_s, u"suggest"_s}, {u"id"_s, u"s1"_s}, {u"insert"_s, u"2nd"_s}, {u"author"_s, u"B"_s}, {u"time"_s, u"t"_s}}));
        QVERIFY(model.toMarkdown().contains(u"{--Second--}{#s1}{++2nd++}{#s1} {==paragraph==}{#c1}"_s));
        QVERIFY(manager.applyReview({{u"type"_s, u"accept"_s}, {u"id"_s, u"s1"_s}}));
        QVERIFY(model.toMarkdown().contains(u"2nd {==paragraph==}{#c1} here."_s));
    }

    // Accept or reject the suggestions in a selection, as one undo step.
    void resolveSuggestionsInSelection()
    {
        const QString data = u"\n\n<!-- marknote-review {\"suggestions\":{\"s1\":{\"author\":\"A\",\"time\":\"t\"},\"s2\":{\"author\":\"A\",\"time\":\"t\"},\"s3\":{\"author\":\"A\",\"time\":\"t\"}}} -->\n"_s;
        MDTreeModel model;
        load(model, u"One {++big++}{#s1} {--old--}{#s2}{++new++}{#s2} dog.\n\nTwo {++more++}{#s3} {++x++}.\n"_s + data);
        CommandManager manager;
        manager.setModel(&model);
        const auto blockStarting = [&](const QString &start) -> TreeItem * {
            for (TreeItem *child : model.rootItem()->children()) {
                if (manager.blocksToMarkdown({child}).startsWith(start)) {
                    return child;
                }
            }
            return nullptr;
        };
        TreeItem *first = blockStarting(u"One"_s);
        TreeItem *second = blockStarting(u"Two"_s);
        const QString t1 = u"One {++big++}{#s1} {--old--}{#s2}{++new++}{#s2} dog."_s;
        // Text selected in a block: the suggestions it overlaps (a replacement is one).
        QVERIFY(model.setReviewSelection(first, t1, 0, t1.indexOf(u"{--"_s) + 3));
        QCOMPARE(manager.suggestionsInSelection(), (QStringList{u"s1"_s, u"s2"_s}));
        QVERIFY(manager.resolveSuggestions(manager.suggestionsInSelection(), true));
        QVERIFY(model.toMarkdown().startsWith(u"One big new dog.\n\nTwo {++more++}{#s3} {++x++}."_s));
        manager.undo();
        QVERIFY(model.toMarkdown().startsWith(u"One {++big++}{#s1} {--old--}{#s2}{++new++}{#s2} dog."_s));
        // Selected blocks: the suggestions with ids in them.
        model.clearReviewSelection();
        second = blockStarting(u"Two"_s);
        model.selectBlock(second);
        QCOMPARE(manager.suggestionsInSelection(), QStringList{u"s3"_s});
        // Text selection with a marker without an id.
        model.clearSelection();
        const QString t2 = u"Two {++more++}{#s3} {++x++}."_s;
        QVERIFY(model.setReviewSelection(second, t2, 0, t2.size()));
        const QStringList refs = manager.suggestionsInSelection();
        QCOMPARE(refs.size(), 2);
        QVERIFY(manager.resolveSuggestions(refs, false));
        QVERIFY(model.toMarkdown().contains(u"\n\nTwo  .\n"_s) || model.toMarkdown().contains(u"\n\nTwo .\n"_s));
        // Viewing mode: refused.
        manager.undo();
        manager.setReadOnly(true);
        QVERIFY(!manager.resolveSuggestions(QStringList{u"s1"_s}, true));
        QVERIFY(model.toMarkdown().contains(u"{++big++}{#s1}"_s));
        Q_UNUSED(first);
    }

    // Blocks added after the data line: saving moves it back to the end.
    void saveKeepsDataLast()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"n.md"_s);
        MDTreeModel model;
        load(model, u"A {==b==}{#c1}\n\n<!-- marknote-review {\"comments\":{\"c1\":{\"posts\":[],\"quote\":\"b\",\"status\":\"open\"}}} -->\n\nAfter.\n"_s);
        QVERIFY(model.saveToFile(path));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString saved = QString::fromUtf8(f.readAll());
        QVERIFY(saved.trimmed().endsWith(u"-->"_s));
        QVERIFY(saved.contains(u"After.\n\n<!-- marknote-review"_s));
    }
};

QTEST_MAIN(ReviewTest)
#include "reviewtest.moc"
