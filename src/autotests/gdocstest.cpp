// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../gdocs/gdocsdiff.h"
#include "../gdocs/gdocsfake.h"
#include "../gdocs/gdocspicturefiles.h"
#include "../gdocs/gdocsproject.h"
#include "../gdocs/gdocssync.h"
#include "../mdinlineparser/mdinlineparser.h"
#include "../reviewblock.h"

#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QCryptographicHash>
#include <QBuffer>
#include <QPainter>
#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
using namespace GDocs;

namespace
{
/// A fake Docs API that runs a function after the first batchUpdate with a text insertion
/// (someone else typing in the Doc just as our edit goes in).
class HookedApi : public FakeApi
{
public:
    std::function<void()> afterInsert;
    std::optional<QJsonObject> batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &wc, ApiError *error) override
    {
        auto out = FakeApi::batchUpdate(docId, requests, wc, error);
        const bool inserts = std::any_of(requests.begin(), requests.end(), [](const QJsonValue &q) {
            return q.toObject().contains(u"insertText"_s);
        });
        if (inserts && afterInsert) {
            auto f = std::move(afterInsert);
            afterInsert = nullptr;
            f();
        }
        return out;
    }
};
}

/// Pictures for a sync on the fake API, as fakePictures() in web/test/gdocs-cases.js makes them:
/// every "*.png" is a file, with its name for a checksum unless `files` has another.
class FakePictures : public PictureSource
{
public:
    explicit FakePictures(FakeApi &api)
        : api(api)
    {
    }
    FakeApi &api;
    QHash<QString, QString> files;
    QStringList uploads;
    QStringList stale; ///< the Docs API refuses their address
    QSet<QString> bad;
    QStringList received;
    QSet<QString> closed; ///< pictures of the Doc that cannot be fetched
    bool offline = false;
    int over = 0;

    std::optional<QString> info(const QString &src) override
    {
        return bad.contains(src) ? std::nullopt : std::optional(files.value(src, src));
    }
    bool canReceive() const override
    {
        return true;
    }
    bool unreadable(const QString &docId, const QString &objectId) override
    {
        return closed.contains(api.sourceOf(docId, objectId));
    }
    bool receive(const QString &docId, const QJsonObject &, const QStringList &ids, const QStringList &known, QHash<QString, ReceivedPicture> *got, ApiError *) override
    {
        QHash<QString, QString> seen;
        for (const QString &id : known) {
            seen.insert(api.sourceOf(docId, id), id);
        }
        for (const QString &id : ids) {
            const QString src = api.sourceOf(docId, id);
            if (closed.contains(src)) {
                continue;
            }
            if (seen.contains(src)) {
                got->insert(id, ReceivedPicture{{}, {}, seen.value(src)});
                continue;
            }
            seen.insert(src, id);
            received << src;
            got->insert(id, ReceivedPicture{src, files.value(src, src), {}});
        }
        return true;
    }
    bool compare(const QString &docId, const QJsonObject &, const QString &objectId, const QString &src, std::optional<bool> *same, ApiError *) override
    {
        *same = api.sourceOf(docId, objectId) == src;
        return true;
    }
    bool upload(const QStringList &srcs, QHash<QString, PictureAddress> *uris, ApiError *error) override
    {
        if (offline) {
            *error = ApiError{u"offline"_s, 0, true, false};
            return false;
        }
        for (const QString &src : srcs) {
            if (bad.contains(src)) {
                continue;
            }
            uploads << src;
            const QString uri = u"https://pics.example/%1"_s.arg(uploads.size());
            if (!stale.contains(src)) {
                api.addImage(uri, src, 40 + 20 * src.size(), 60);
            }
            uris->insert(src, PictureAddress{uri, 40.0 + 20 * src.size(), 60});
        }
        return true;
    }
    void refused(const QString &src) override
    {
        bad.insert(src);
    }
    void done() override
    {
        ++over;
    }
};

/// The Google Docs link (docs/gdocs.md): ports of web/test/gdocs-diff.test.js
/// and gdocs-sync.test.js, against the in-memory fake Docs API.
/// Refuses one call, as Google does past its limit of edits a minute.
class LimitedApi : public FakeApi
{
public:
    int refused = 0; ///< which call (from 1; 0: none)
    int calls = 0;
    std::optional<QJsonObject> get(const QString &docId, ApiError *error) override
    {
        return refuse(error) ? std::nullopt : FakeApi::get(docId, error);
    }
    std::optional<QJsonObject> batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error) override
    {
        return refuse(error) ? std::nullopt : FakeApi::batchUpdate(docId, requests, writeControl, error);
    }

private:
    bool refuse(ApiError *error)
    {
        if (++calls != refused) {
            return false;
        }
        *error = ApiError{u"Google Docs: Quota exceeded"_s, 429, false, false};
        return true;
    }
};

class GDocsTest : public QObject
{
    Q_OBJECT

    const QString Note = u"# Launch plan\n\nThe launch is on **Friday** and the budget is 40k.\n\n- Book the room\n- Order lunch\n  - vegan option\n\nSee [the brief](https://example.com/brief).\n"_s;
    int clock = 0;
    SyncOptions opts()
    {
        SyncOptions o;
        o.now = [this] {
            return u"2026-11-30T12:%1:00Z"_s.arg(clock++ % 60, 2, 10, QChar(u'0'));
        };
        return o;
    }
    /// With pictures, and at one time (a picture cut in the Doc is remembered for ten minutes).
    static SyncOptions with(PictureSource *pictures)
    {
        SyncOptions o;
        o.now = [] {
            return u"2026-11-30T12:00:00Z"_s;
        };
        o.pictures = pictures;
        return o;
    }

    struct Setup {
        std::unique_ptr<FakeApi> api;
        QString docId;
        QString text;
        SyncResult r;
    };
    Setup setup(const QString &note)
    {
        Setup s{std::make_unique<FakeApi>(), {}, {}, {}};
        s.r = publish(note, u"Launch plan"_s, *s.api, opts());
        s.text = s.r.text;
        s.docId = linkOf(s.text).value(u"docId"_s).toString();
        return s;
    }
    static QString bodyOf(const QString &t)
    {
        return Review::split(t).body;
    }
    static QString committedOf(const QString &t)
    {
        return committed(project(bodyOf(t))).text;
    }
    static QJsonObject req(const QString &k, const QJsonObject &v)
    {
        return QJsonObject{{k, v}};
    }
    static QJsonObject rng(int a, int b)
    {
        return QJsonObject{{u"startIndex"_s, a}, {u"endIndex"_s, b}};
    }
    static QJsonObject ins(int at, const QString &t)
    {
        return req(u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, at}}}, {u"text"_s, t}});
    }
    static QJsonObject del(int a, int b)
    {
        return req(u"deleteContentRange"_s, QJsonObject{{u"range"_s, rng(a, b)}});
    }
    static QJsonObject json(FakeApi &api, const QString &docId)
    {
        ApiError e;
        return *api.get(docId, &e);
    }
    static QList<QJsonObject> paragraphs(const QJsonObject &j)
    {
        QList<QJsonObject> out;
        for (const QJsonValue &v : j.value(u"tabs"_s).toArray().at(0).toObject().value(u"documentTab"_s).toObject().value(u"body"_s).toObject().value(u"content"_s).toArray()) {
            if (v.toObject().contains(u"paragraph"_s)) {
                out << v.toObject().value(u"paragraph"_s).toObject();
            }
        }
        return out;
    }
    static QJsonObject run(const QJsonObject &para, const QString &content)
    {
        for (const QJsonValue &e : para.value(u"elements"_s).toArray()) {
            if (e.toObject().value(u"textRun"_s).toObject().value(u"content"_s).toString() == content) {
                return e.toObject().value(u"textRun"_s).toObject();
            }
        }
        return {};
    }
    static QString apply(const QString &t, const QJsonObject &op)
    {
        const auto r = Review::apply(t, op);
        return r ? *r : QString();
    }
    /// Like JavaScript's replace: the first occurrence only (not the copy in the link's base).
    static QString first(QString t, const QString &a, const QString &b)
    {
        const int i = t.indexOf(a);
        return i < 0 ? t : t.replace(i, a.size(), b);
    }
    static QJsonArray overviewOf(const QString &t, const QString &k)
    {
        return Review::overview(t).value(k).toArray();
    }

private Q_SLOTS:
    // Very different long texts: in seconds, with little memory, and still by parts.
    // (The trace of all steps took gigabytes: a few pages deleted from a linked note.)
    void diffOfVeryDifferentTexts()
    {
        const auto para = [](int n, const QString &what) {
            return u"Paragraph %1 %2 "_s.arg(n).arg(what).repeated(6) + u'\n';
        };
        QStringList was;
        QStringList is;
        for (int n = 0; n < 300; ++n) {
            was << para(n, u"as it was"_s);
            is << (n % 50 == 0 ? para(n, u"as it was"_s) : para(n * 7, u"written anew, in other words"_s));
        }
        const QString old = was.join(u'\n');
        const QString now = is.join(u'\n');
        QString reversed = old;
        std::reverse(reversed.begin(), reversed.end());
        QElapsedTimer timer;
        timer.start();
        for (const auto &[a, b] : {std::pair(old, now), std::pair(old, u"hello\n"_s), std::pair(u"hello\n"_s, old), std::pair(old, reversed)}) {
            for (const bool words : {false, true}) {
                const QList<Hunk> h = diff(a, b, words);
                QCOMPARE(patch(a, h), b);
                for (int i = 1; i < h.size(); ++i) {
                    QVERIFY(h.at(i - 1).to < h.at(i).from);
                }
            }
        }
        QVERIFY2(timer.elapsed() < 30000, qPrintable(QString::number(timer.elapsed())));
        const int at = int(old.indexOf(para(100, u"as it was"_s)));
        for (const Hunk &h : diff(old, now)) {
            QVERIFY(h.to <= at + 5 || h.from >= at + 40);
        }
    }

    void diffRoundTrips()
    {
        const QList<QPair<QString, QString>> pairs{{u""_s, u""_s},
                                                   {u""_s, u"abc"_s},
                                                   {u"abc"_s, u""_s},
                                                   {u"the cat sat"_s, u"the bat sat down"_s},
                                                   {u"abcdef"_s, u"azcdxf"_s},
                                                   {u"hello world"_s, u"world hello"_s},
                                                   {u"aaa"_s, u"aaaa"_s},
                                                   {u"línea\nñ"_s, u"linea\nñü"_s}};
        for (const auto &[a, b] : pairs) {
            for (const bool words : {false, true}) {
                const QList<Hunk> h = diff(a, b, words);
                QCOMPARE(patch(a, h), b);
                for (int i = 1; i < h.size(); ++i) {
                    QVERIFY(h.at(i - 1).to < h.at(i).from);
                }
            }
        }
        QCOMPARE(diff(u"the cat sat"_s, u"the bat sat"_s), (QList<Hunk>{{4, 5, u"b"_s}}));
        QCOMPARE(diff(u"the cat sat"_s, u"the bat sat"_s, true), (QList<Hunk>{{4, 7, u"bat"_s}}));
        quint32 seed = 7;
        const auto rnd = [&](int n) {
            seed = (seed * 1103515245u + 12345u) % 2147483648u;
            return int(seed % quint32(n));
        };
        for (int t = 0; t < 300; ++t) {
            const auto mk = [&] {
                QString s;
                const int n = rnd(30);
                for (int i = 0; i < n; ++i) {
                    s += u"ab c\n"_s.at(rnd(5));
                }
                return s;
            };
            const QString a = mk();
            const QString b = mk();
            QCOMPARE(patch(a, diff(a, b)), b);
        }
    }

    void threeWay()
    {
        QCOMPARE(patch(u"one TWO three four"_s, theirsOnto(u"one two three four"_s, u"one TWO three four"_s, u"one two three FOUR!"_s)), u"one TWO three FOUR!"_s);
        QVERIFY(theirsOnto(u"a b c"_s, u"a X c"_s, u"a Y c"_s).isEmpty());
        QVERIFY(theirsOnto(u"a b c"_s, u"a X c"_s, u"a X c"_s).isEmpty());
        QCOMPARE(patch(u"abc!"_s, theirsOnto(u"abc"_s, u"abc!"_s, u"abc?"_s)), u"abc?!"_s);
        QCOMPARE(patch(u"X a b c"_s, theirsOnto(u"a b c"_s, u"X a b c"_s, u"a c"_s)), u"X a c"_s);
        QCOMPARE(patch(u"a b 48k"_s, theirsOnto(u"a b 45k"_s, u"a b 48k"_s, u"a b 50k"_s)), u"a b 48k"_s);
    }

    void projection()
    {
        const QString body = u"# Launch **plan**\n\nThe launch is {--Friday--}{#s1}{++Monday++}{#s1} and the [budget](http://x) is {==£40k==}{#c1}.\nSecond `line` here.\n\n- one\n  - two *it*\n- [ ] task\n\n> quoted\n> more\n\n```js\nlet a = 1;\n```\n| a | b |\n|---|---|\n<!-- marknote-todo -->\n---\nend_with_under_score and a_b\n\n<!-- marknote-review {\"x\":1} -->\n"_s;
        const Projection p = project(body);
        QCOMPARE(p.text,
                 u"Launch plan\nThe launch is FridayMonday and the budget is £40k.\u000bSecond line here.\none\ntwo it\ntask\nquoted\u000bmore\nlet a = 1;\n| a | b |\n|---|---|\nend_with_under_score and a_b\n"_s);
        QCOMPARE(committed(p).text,
                 u"Launch plan\nThe launch is Friday and the budget is £40k.\u000bSecond line here.\none\ntwo it\ntask\nquoted\u000bmore\nlet a = 1;\n| a | b |\n|---|---|\nend_with_under_score and a_b\n"_s);
        QStringList kinds;
        for (const Para &x : p.paras) {
            kinds << u"%1:%2:%3"_s.arg(x.kind).arg(x.level).arg(x.list);
        }
        QCOMPARE(kinds.join(u' '), u"heading:1: normal:0: list:0:bullet list:1:bullet list:0:check quote:0: code:0: raw:0: raw:0: normal:0:"_s);
        QCOMPARE(p.spans.size(), 4);
        QVERIFY(p.spans.at(0).style.bold && p.spans.at(0).start == 7 && p.spans.at(0).end == 11);
        QCOMPARE(p.spans.at(1).style.link, u"http://x"_s);
        QVERIFY(p.spans.at(2).style.code);
        QVERIFY(p.spans.at(3).style.italic);
        QCOMPARE(p.anchors.size(), 1);
        QCOMPARE(p.anchors.at(0).id, u"c1"_s);
        QCOMPARE(p.anchors.at(0).start, 57);
        for (int i = 0; i < p.text.size(); ++i) {
            const QChar ch = p.text.at(i);
            if (ch != u'\n' && ch != LineBreak) {
                QVERIFY(body.at(p.md0.at(i)) == ch || body.at(p.md0.at(i)) == u'\\');
            }
        }
    }

    // "~struck~" and "~~struck~~": as the note shows it (and as the web app does, whose tests have the same cases).
    void strikethrough()
    {
        QFile f(QFileInfo(QStringLiteral(GDOCS_FIXTURES)).absolutePath() + u"/strikethrough.json"_s);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll()).array();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &one : cases) {
            const QString md = one[u"md"_s].toString();
            const QStringList expected = one[u"struck"_s].toVariant().toStringList();
            const Projection p = project(u"- "_s + md + u'\n');
            QStringList inDoc;
            for (const Span &span : p.spans) {
                if (span.style.strike) {
                    inDoc << p.text.mid(span.start, span.end - span.start);
                }
            }
            QCOMPARE(inDoc, expected);
            QStringList shown;
            const auto spans = MDInlineStyleParser().parse(md);
            for (const MDInlineSpan &span : spans) {
                if (span.type == MDOptions::InlineStyle::Strikethrough) {
                    const int tildes = md.at(span.start + 1) == u'~' ? 2 : 1;
                    shown << md.mid(span.start + tildes, span.end - span.start + 1 - 2 * tildes);
                }
            }
            QCOMPARE(shown, expected);
        }
    }

    void publishFormatted()
    {
        Setup s = setup(Note);
        QCOMPARE(s.r.status, u"synced"_s);
        QCOMPARE(s.api->committedText(s.docId), committedOf(s.text));
        QCOMPARE(s.api->text(s.docId), u"Launch plan\nThe launch is on Friday and the budget is 40k.\nBook the room\nOrder lunch\nvegan option\nSee the brief.\n"_s);
        const QList<QJsonObject> paras = paragraphs(json(*s.api, s.docId));
        QCOMPARE(paras.at(0).value(u"paragraphStyle"_s).toObject().value(u"namedStyleType"_s).toString(), u"HEADING_1"_s);
        QVERIFY(paras.at(2).contains(u"bullet"_s) && paras.at(3).contains(u"bullet"_s) && paras.at(4).contains(u"bullet"_s));
        QCOMPARE(paras.at(2).value(u"bullet"_s).toObject().value(u"listId"_s), paras.at(4).value(u"bullet"_s).toObject().value(u"listId"_s));
        QCOMPARE(paras.at(4).value(u"bullet"_s).toObject().value(u"nestingLevel"_s).toInt(), 1);
        QCOMPARE(run(paras.at(1), u"Friday"_s).value(u"textStyle"_s).toObject().value(u"bold"_s).toBool(), true);
        QCOMPARE(run(paras.at(5), u"the brief"_s).value(u"textStyle"_s).toObject().value(u"link"_s).toObject().value(u"url"_s).toString(), u"https://example.com/brief"_s);
        QCOMPARE(bodyOf(s.text), Note);
        const SyncResult again = syncNote(s.text, *s.api, opts());
        QVERIFY(!again.docChanged);
        QVERIFY(!again.noteChanged);
    }

    // The Doc changes revision without changing its text (typing undone, a
    // format change): the note is not rewritten, so nothing is written to disk
    // or sent by the notebook sync for it.
    void revisionOnlyChangesDoNotRewriteTheNote()
    {
        Setup s = setup(Note);
        FakeApi &api = *s.api;
        ApiError e;
        const int at = api.indexOf(s.docId, u"Friday"_s);
        api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{ins(at, u"next "_s)});
        api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{del(at, at + 5)});
        api.batchUpdateAs(u"Ben"_s, s.docId,
                          QJsonArray{req(u"updateTextStyle"_s,
                                         QJsonObject{{u"range"_s, rng(at, at + 6)}, {u"textStyle"_s, QJsonObject{{u"italic"_s, true}}}, {u"fields"_s, u"italic"_s}})});
        const SyncResult r = syncNote(s.text, api, opts());
        QCOMPARE(r.status, u"synced"_s);
        QVERIFY(!r.noteChanged);
        QVERIFY(!r.docChanged);
        QCOMPARE(bodyOf(r.text), bodyOf(s.text));
    }

    void textBothWays()
    {
        Setup s = setup(Note);
        FakeApi &api = *s.api;
        api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{ins(api.indexOf(s.docId, u"lunch"_s) + 5, u" for 12"_s)});
        QString t = first(s.text, u"budget is 40k"_s, u"budget is 45k"_s);
        SyncResult r = syncNote(t, api, opts());
        QCOMPARE(r.status, u"synced"_s);
        QVERIFY(bodyOf(r.text).contains(u"- Order lunch for 12\n"_s));
        QVERIFY(bodyOf(r.text).contains(u"budget is 45k"_s));
        QVERIFY(api.text(s.docId).contains(u"budget is 45k.\nBook the room\nOrder lunch for 12\n"_s));
        // A clash: both change "45k"; the note wins.
        const int at = api.indexOf(s.docId, u"45k"_s);
        ApiError e;
        api.batchUpdate(s.docId, QJsonArray{del(at, at + 3), ins(at, u"50k"_s)}, {}, &e);
        t = first(r.text, u"45k"_s, u"48k"_s);
        r = syncNote(t, api, opts());
        QVERIFY(bodyOf(r.text).contains(u"budget is 48k"_s));
        QVERIFY(api.text(s.docId).contains(u"budget is 48k"_s));
        // A new paragraph typed in the Doc: a list item stays a list item; escaping.
        const int end = api.indexOf(s.docId, u"Book the room"_s) + 13;
        api.batchUpdate(s.docId, QJsonArray{ins(end, u"\nBring *pens*"_s)}, {}, &e);
        r = syncNote(r.text, api, opts());
        QVERIFY2(bodyOf(r.text).contains(u"- Book the room\n- Bring \\*pens\\*\n- Order lunch"_s), qPrintable(bodyOf(r.text)));
        QCOMPARE(api.committedText(s.docId), committedOf(r.text));
    }

    void deleteFormatted()
    {
        Setup s = setup(Note);
        const int at = s.api->indexOf(s.docId, u"on Friday"_s);
        ApiError e;
        s.api->batchUpdate(s.docId, QJsonArray{del(at, at + 10)}, {}, &e);
        const SyncResult r = syncNote(s.text, *s.api, opts());
        QVERIFY(bodyOf(r.text).contains(u"The launch is and the budget"_s));
        QVERIFY(!bodyOf(r.text).contains(u"**"_s));
    }

    void docSuggestions()
    {
        Setup s = setup(Note);
        FakeApi &api = *s.api;
        const int at = api.indexOf(s.docId, u"Friday"_s);
        const auto res = api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{del(at, at + 6)}, QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}});
        const QString gid = res->value(u"suggestionResponses"_s).toArray().at(0).toObject().value(u"createdSuggestionIds"_s).toArray().at(0).toString();
        api.batchUpdateAs(u"Cat"_s, s.docId, QJsonArray{ins(at, u"Monday"_s)}, QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}});
        SyncResult r = syncNote(s.text, api, opts());
        QVERIFY2(QRegularExpression(u"on \\*\\*\\{\\+\\+Monday\\+\\+\\}\\{#g[\\w-]+\\}\\{--Friday--\\}\\{#g[\\w-]+\\}\\*\\* and"_s).match(bodyOf(r.text)).hasMatch(), qPrintable(bodyOf(r.text)));
        QJsonArray sugg = overviewOf(r.text, u"suggestions"_s);
        QCOMPARE(sugg.size(), 2);
        QStringList authors{sugg.at(0).toObject().value(u"author"_s).toString(), sugg.at(1).toObject().value(u"author"_s).toString()};
        authors.sort();
        QCOMPARE(authors, (QStringList{u"Ben"_s, u"Cat"_s}));
        QString delId;
        for (const QJsonValue &v : sugg) {
            if (v.toObject().value(u"deleted"_s).toString() == u"Friday"_s) {
                delId = v.toObject().value(u"id"_s).toString();
            }
        }
        const QString t = apply(r.text, QJsonObject{{u"type"_s, u"accept"_s}, {u"id"_s, delId}});
        QCOMPARE(Review::readData(t).data.value(u"google"_s).toObject().value(u"outbox"_s).toArray(),
                 (QJsonArray{QJsonObject{{u"google"_s, QJsonArray{gid}}, {u"type"_s, u"accept"_s}}}));
        r = syncNote(t, api, opts());
        QVERIFY(!api.committedText(s.docId).contains(u"Friday"_s));
        QVERIFY(Review::readData(r.text).data.value(u"google"_s).toObject().value(u"outbox"_s).toArray().isEmpty());
        const QString insId = overviewOf(r.text, u"suggestions"_s).at(0).toObject().value(u"id"_s).toString();
        const QString g2 = Review::readData(r.text).data.value(u"suggestions"_s).toObject().value(insId).toObject().value(u"google"_s).toArray().at(0).toString();
        ApiError e;
        api.batchUpdate(s.docId, QJsonArray{req(u"acceptSuggestion"_s, QJsonObject{{u"suggestionId"_s, g2}})}, {}, &e);
        r = syncNote(r.text, api, opts());
        QVERIFY2(bodyOf(r.text).contains(u"The launch is on **Monday** and"_s), qPrintable(bodyOf(r.text)));
        QCOMPARE(overviewOf(r.text, u"suggestions"_s).size(), 0);
        QCOMPARE(api.committedText(s.docId), committedOf(r.text));
    }

    void noteSuggestions()
    {
        Setup s = setup(Note);
        FakeApi &api = *s.api;
        const int from = bodyOf(s.text).indexOf(u"40k"_s);
        const QString t = apply(s.text, QJsonObject{{u"type"_s, u"suggest"_s}, {u"from"_s, from}, {u"to"_s, from + 3}, {u"insert"_s, u"45k"_s}, {u"id"_s, u"s1"_s}, {u"author"_s, u"Ann"_s}, {u"time"_s, u"2026-11-30T12:00:00Z"_s}});
        SyncResult r = syncNote(t, api, opts());
        const QJsonArray g = Review::readData(r.text).data.value(u"suggestions"_s).toObject().value(u"s1"_s).toObject().value(u"google"_s).toArray();
        QCOMPARE(g.size(), 1); // a replacement is one suggestion
        QVERIFY(api.text(s.docId).contains(u"40k45k"_s) || api.text(s.docId).contains(u"45k40k"_s));
        QVERIFY(!api.committedText(s.docId).contains(u"45k"_s));
        ApiError e;
        for (const QJsonValue &id : g) {
            api.batchUpdate(s.docId, QJsonArray{req(u"rejectSuggestion"_s, QJsonObject{{u"suggestionId"_s, id}})}, {}, &e);
        }
        r = syncNote(r.text, api, opts());
        QVERIFY(bodyOf(r.text).contains(u"budget is 40k."_s));
        QCOMPARE(overviewOf(r.text, u"suggestions"_s).size(), 0);
        QVERIFY(!syncNote(r.text, api, opts()).docChanged);
    }

    void commentsBothWays()
    {
        Setup s = setup(Note);
        FakeApi &api = *s.api;
        int at = api.indexOf(s.docId, u"40k"_s);
        api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{req(u"insertComment"_s, QJsonObject{{u"content"_s, u"Is this confirmed?"_s}, {u"range"_s, rng(at, at + 3)}})});
        SyncResult r = syncNote(s.text, api, opts());
        QJsonArray cs = overviewOf(r.text, u"comments"_s);
        QCOMPARE(cs.size(), 1);
        const QJsonObject c = cs.at(0).toObject();
        QCOMPARE(c.value(u"quote"_s).toString(), u"40k"_s);
        QCOMPARE(c.value(u"posts"_s).toArray().at(0).toObject().value(u"author"_s).toString(), u"Ben"_s);
        QVERIFY(bodyOf(r.text).contains(u"{==40k==}{#g"_s));
        QString t = apply(r.text, QJsonObject{{u"type"_s, u"reply"_s}, {u"id"_s, c.value(u"id"_s)}, {u"author"_s, u"Ann"_s}, {u"time"_s, u"2026-11-30T13:00:00Z"_s}, {u"text"_s, u"Yes."_s}});
        const int from = bodyOf(t).indexOf(u"Book the room"_s);
        t = apply(t, QJsonObject{{u"type"_s, u"comment"_s}, {u"from"_s, from}, {u"to"_s, from + 13}, {u"id"_s, u"c1"_s}, {u"author"_s, u"Ann"_s}, {u"time"_s, u"2026-11-30T13:01:00Z"_s}, {u"text"_s, u"Which room?"_s}});
        r = syncNote(t, api, opts());
        QJsonObject j = json(api, s.docId);
        QJsonArray jc = j.value(u"comments"_s).toArray();
        QCOMPARE(jc.size(), 2);
        QCOMPARE(jc.at(0).toObject().value(u"replies"_s).toArray().at(0).toObject().value(u"content"_s).toString(), u"Yes."_s);
        QJsonObject mine;
        for (const QJsonValue &v : jc) {
            if (v.toObject().value(u"headPost"_s).toObject().value(u"content"_s).toString() == u"Which room?"_s) {
                mine = v.toObject();
            }
        }
        QVERIFY(!mine.isEmpty());
        const QJsonObject range = j.value(u"tabs"_s).toArray().at(0).toObject().value(u"documentTab"_s).toObject().value(u"commentAnchors"_s).toObject()
                                      .value(mine.value(u"anchorId"_s).toString()).toObject().value(u"ranges"_s).toArray().at(0).toObject();
        const int rs = range.value(u"startIndex"_s).toInt();
        QCOMPARE(api.text(s.docId).mid(rs - 1, range.value(u"endIndex"_s).toInt() - rs), u"Book the room"_s);
        // Resolved in the Doc → resolved in the note.
        api.batchUpdateAs(u"Ben"_s,
                          s.docId,
                          QJsonArray{req(u"addCommentReply"_s,
                                         QJsonObject{{u"commentId"_s, jc.at(0).toObject().value(u"commentId"_s)},
                                                     {u"post"_s, QJsonObject{{u"content"_s, u"Thanks"_s}, {u"commentAction"_s, u"RESOLVE"_s}}}})});
        r = syncNote(r.text, api, opts());
        QJsonObject ben;
        for (const QJsonValue &v : overviewOf(r.text, u"comments"_s)) {
            if (v.toObject().value(u"posts"_s).toArray().at(0).toObject().value(u"author"_s).toString() == u"Ben"_s) {
                ben = v.toObject();
            }
        }
        QCOMPARE(ben.value(u"status"_s).toString(), u"resolved"_s);
        QStringList texts;
        for (const QJsonValue &pv : ben.value(u"posts"_s).toArray()) {
            texts << pv.toObject().value(u"text"_s).toString();
        }
        QCOMPARE(texts, (QStringList{u"Is this confirmed?"_s, u"Yes."_s, u"Thanks"_s}));
        // Resolved in the note → in the Doc; deleted in the note → in the Doc.
        t = apply(r.text, QJsonObject{{u"type"_s, u"resolve"_s}, {u"id"_s, u"c1"_s}});
        r = syncNote(t, api, opts());
        for (const QJsonValue &v : json(api, s.docId).value(u"comments"_s).toArray()) {
            if (v.toObject().value(u"headPost"_s).toObject().value(u"content"_s).toString() == u"Which room?"_s) {
                QCOMPARE(v.toObject().value(u"status"_s).toString(), u"RESOLVED"_s);
            }
        }
        t = apply(r.text, QJsonObject{{u"type"_s, u"deleteComment"_s}, {u"id"_s, u"c1"_s}});
        r = syncNote(t, api, opts());
        jc = json(api, s.docId).value(u"comments"_s).toArray();
        QCOMPARE(jc.size(), 1);
        // Deleted in the Doc (by Ben) → gone from the note.
        api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{req(u"deleteComment"_s, QJsonObject{{u"commentId"_s, jc.at(0).toObject().value(u"commentId"_s)}})});
        r = syncNote(r.text, api, opts());
        QCOMPARE(overviewOf(r.text, u"comments"_s).size(), 0);
        QVERIFY(!bodyOf(r.text).contains(u"{=="_s));
    }

    void deletingOthersThreadResolves()
    {
        Setup s = setup(Note);
        const int at = s.api->indexOf(s.docId, u"Launch"_s);
        s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{req(u"insertComment"_s, QJsonObject{{u"content"_s, u"Title?"_s}, {u"range"_s, rng(at, at + 6)}})});
        SyncResult r = syncNote(s.text, *s.api, opts());
        const QString id = overviewOf(r.text, u"comments"_s).at(0).toObject().value(u"id"_s).toString();
        r = syncNote(apply(r.text, QJsonObject{{u"type"_s, u"deleteComment"_s}, {u"id"_s, id}}), *s.api, opts());
        QCOMPARE(json(*s.api, s.docId).value(u"comments"_s).toArray().at(0).toObject().value(u"status"_s).toString(), u"RESOLVED"_s);
    }

    void deletedDocIsClear()
    {
        Setup s = setup(Note);
        FakeApi other; // a Docs API that does not have this note's Doc
        const SyncResult r = syncNote(s.text, other, opts());
        QVERIFY(!r.ok);
        QCOMPARE(r.error.status, 404);
        QVERIFY(r.error.message.contains(u"linked Google Doc was not found"_s));
        QCOMPARE(r.text, s.text);
    }

    void unlinkRemovesLink()
    {
        Setup s = setup(Note);
        const QString u = unlink(s.text);
        QVERIFY(linkOf(u).isEmpty());
        QCOMPARE(u, Note);
    }

    void publishTakesReview()
    {
        QString note = Note;
        const int from = note.indexOf(u"budget"_s);
        note = apply(note, QJsonObject{{u"type"_s, u"comment"_s}, {u"from"_s, from}, {u"to"_s, from + 6}, {u"id"_s, u"c1"_s}, {u"author"_s, u"Ann"_s}, {u"time"_s, u"t"_s}, {u"text"_s, u"Check"_s}});
        const int f2 = bodyOf(note).indexOf(u"Book"_s);
        note = apply(note, QJsonObject{{u"type"_s, u"suggest"_s}, {u"from"_s, f2}, {u"to"_s, f2 + 4}, {u"insert"_s, u"Reserve"_s}, {u"id"_s, u"s1"_s}, {u"author"_s, u"Ann"_s}, {u"time"_s, u"t"_s}});
        Setup s = setup(note);
        const QJsonObject j = json(*s.api, s.docId);
        QCOMPARE(j.value(u"comments"_s).toArray().size(), 1);
        QCOMPARE(j.value(u"suggestions"_s).toArray().size(), 1);
        QCOMPARE(s.api->committedText(s.docId), committedOf(s.text));
        QVERIFY(!syncNote(s.text, *s.api, opts()).docChanged);
    }

    void outboxPermissionErrorFailsTheSync()
    {
        // A 403 that is not "not the author" (the Docs API disabled) must not be
        // skipped as "this request failed": the sync fails, the outbox stays.
        Setup s = setup(Note);
        const int at = s.api->indexOf(s.docId, u"40k"_s);
        s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{req(u"deleteContentRange"_s, QJsonObject{{u"range"_s, rng(at, at + 3)}})}, QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}});
        SyncResult r = syncNote(s.text, *s.api, opts());
        const QString id = overviewOf(r.text, u"suggestions"_s).at(0).toObject().value(u"id"_s).toString();
        const QString queued = apply(r.text, QJsonObject{{u"type"_s, u"accept"_s}, {u"id"_s, id}});
        s.api->failNextUpdate(ApiError{u"Google Docs: the Google Docs API is not enabled in your Google Cloud project."_s, 403, false, false});
        r = syncNote(queued, *s.api, opts());
        QVERIFY(!r.ok);
        QCOMPARE(r.error.status, 403);
        QCOMPARE(r.text, queued); // nothing lost: the outbox is still there
        // "Not the author" is still skipped (deleting someone else's thread resolves it instead).
        QVERIFY(syncNote(queued, *s.api, opts()).ok);
    }

    void deleteAny403ResolvesInstead()
    {
        // However Google words the 403 for deleting someone else's thread, the sync resolves it.
        Setup s = setup(Note);
        const int at = s.api->indexOf(s.docId, u"Launch"_s);
        s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{req(u"insertComment"_s, QJsonObject{{u"content"_s, u"Title?"_s}, {u"range"_s, rng(at, at + 6)}})});
        SyncResult r = syncNote(s.text, *s.api, opts());
        const QString id = overviewOf(r.text, u"comments"_s).at(0).toObject().value(u"id"_s).toString();
        s.api->failNextUpdate(ApiError{u"Google Docs: The caller does not have permission"_s, 403, false, false});
        r = syncNote(apply(r.text, QJsonObject{{u"type"_s, u"deleteComment"_s}, {u"id"_s, id}}), *s.api, opts());
        QVERIFY(r.ok);
        QCOMPARE(json(*s.api, s.docId).value(u"comments"_s).toArray().at(0).toObject().value(u"status"_s).toString(), u"RESOLVED"_s);
    }

    void unreachableLeavesNoteAlone()
    {
        Setup s = setup(Note);
        s.api->failNext(ApiError{u"Could not reach Google Docs"_s, 0, true, false});
        const SyncResult r = syncNote(s.text, *s.api, opts());
        QVERIFY(!r.ok);
        QVERIFY(r.error.network);
        QCOMPARE(r.text, s.text);
    }

    // A sync refused at any call loses and doubles nothing (the same test as the web's).
    void refusedCallsLoseNothing()
    {
        static const QRegularExpression idRe(u"\\{#[\\w-]+\\}"_s);
        for (int refused = 1; refused < 40; ++refused) {
            LimitedApi api;
            const QString text = publish(u"# Plan\n\nOne.\n\nTwo.\n"_s, u"Plan"_s, api, opts()).text;
            const QString docId = linkOf(text).value(u"docId"_s).toString();
            const Review::Split sp = Review::split(text);
            QJsonObject data = sp.data;
            data.insert(u"suggestions"_s, QJsonObject{{u"s1"_s, QJsonObject{{u"author"_s, u"Me"_s}, {u"time"_s, u"t"_s}}}});
            QString t = Review::join(first(sp.body, u"One."_s, u"One. **Hello**\n\n## New\n\n{++Mine++}{#s1}"_s), data);
            const int at = t.indexOf(u"Two."_s);
            t = apply(t, QJsonObject{{u"type"_s, u"comment"_s}, {u"from"_s, at}, {u"to"_s, at + 4}, {u"id"_s, u"c1"_s}, {u"author"_s, u"Me"_s}, {u"time"_s, u"t"_s}, {u"text"_s, u"First?"_s}});
            t = apply(t, QJsonObject{{u"type"_s, u"reply"_s}, {u"id"_s, u"c1"_s}, {u"author"_s, u"Me"_s}, {u"time"_s, u"t"_s}, {u"text"_s, u"Second."_s}});
            QVERIFY(!t.isEmpty());
            api.calls = 0;
            api.refused = refused;
            SyncResult r = syncNote(t, api, opts());
            if (api.calls < refused) {
                QVERIFY(refused > 8);
                return;
            }
            QCOMPARE(r.error.status, 429);
            api.refused = 0;
            t = first(r.text, u"**Hello**"_s, u"**Hello** world"_s);
            for (int i = 0; i < 3; ++i) {
                r = syncNote(t, api, opts());
                QVERIFY(r.ok && r.error.message.isEmpty());
                t = r.text;
            }
            QVERIFY(!r.noteChanged && !r.docChanged);
            const QByteArray where = "call " + QByteArray::number(refused);
            const QString body = bodyOf(t).remove(idRe);
            QVERIFY2(body == u"# Plan\n\nOne. **Hello** world\n\n## New\n\n{++Mine++}\n\n{==Two.==}\n"_s, qPrintable(QString::fromUtf8(where) + u": "_s + body));
            QVERIFY2(api.text(docId) == u"Plan\nOne. Hello world\nNew\nMine\nTwo.\n"_s, qPrintable(QString::fromUtf8(where) + u": "_s + api.text(docId)));
            const QJsonObject j = json(api, docId);
            const QJsonArray comments = j.value(u"comments"_s).toArray();
            QVERIFY2(comments.size() == 1 && comments.at(0).toObject().value(u"replies"_s).toArray().size() == 1, where.constData());
            QVERIFY2(paragraphs(j).at(2).value(u"paragraphStyle"_s).toObject().value(u"namedStyleType"_s).toString() == u"HEADING_2"_s, where.constData());
        }
        QFAIL("never got through a whole sync");
    }

    // The cases of web/test/gdocs-cases.js (which records them): the same edits and syncs give the same notes and Docs.
    void sharedCases_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("text") << u"gdocs.json"_s;
        QTest::newRow("pictures") << u"gdocs-pictures.json"_s;
        QTest::newRow("callouts") << u"gdocs-callouts.json"_s;
        QTest::newRow("colors") << u"gdocs-colors.json"_s;
    }
    void sharedCases()
    {
        QFETCH(QString, file);
        QFile f(QFileInfo(QStringLiteral(GDOCS_FIXTURES)).absolutePath() + u'/' + file);
        QVERIFY(f.open(QFile::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll()).array();
        QVERIFY(cases.size() >= 40);
        static const QRegularExpression idRe(u"\\{#([\\w-]+)\\}"_s);
        const auto idsIn = [](const QString &body) {
            QStringList ids;
            for (auto it = idRe.globalMatch(body); it.hasNext();) {
                const QString id = it.next().captured(1);
                if (!ids.contains(id)) {
                    ids << id;
                }
            }
            return ids;
        };
        for (int c = 0; c < cases.size(); ++c) {
            const bool withPictures = cases.at(c).toObject().value(u"pictures"_s).toBool();
            auto api = std::make_shared<FakeApi>();
            FakePictures pictures(*api);
            const SyncOptions o = withPictures ? with(&pictures) : opts();
            QString t = publish(cases.at(c).toObject().value(u"note"_s).toString(), u"Case"_s, *api, o).text;
            struct {
                std::shared_ptr<FakeApi> api;
                QString docId;
            } s{api, linkOf(t).value(u"docId"_s).toString()};
            int mine = 0;
            int syncs = 0;
            for (const QJsonValue &v : cases.at(c).toObject().value(u"steps"_s).toArray()) {
                const QJsonObject step = v.toObject();
                const Review::Split sp = Review::split(t);
                QStringList lines = sp.body.split(u'\n');
                const int line = step.value(u"line"_s).toInt();
                if (step.contains(u"doc"_s)) {
                    const QJsonArray d = step.value(u"doc"_s).toArray();
                    const QJsonObject wc = step.value(u"suggest"_s).toBool() ? QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}} : QJsonObject();
                    QVERIFY(s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{ins(d.at(0).toInt(), d.at(1).toString())}, wc));
                } else if (step.contains(u"picture"_s)) {
                    const QString src = step.value(u"picture"_s).toArray().at(1).toString();
                    const QString uri = u"https://pics.example/ben/"_s + src;
                    s.api->addImage(uri, src, 100, 100);
                    const QJsonObject at{{u"index"_s, step.value(u"picture"_s).toArray().at(0)}};
                    QVERIFY(s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{QJsonObject{{u"insertInlineImage"_s, QJsonObject{{u"location"_s, at}, {u"uri"_s, uri}}}}}));
                } else if (step.contains(u"cut"_s)) {
                    const QJsonObject range{{u"startIndex"_s, step.value(u"cut"_s).toArray().at(0)}, {u"endIndex"_s, step.value(u"cut"_s).toArray().at(1)}};
                    const QJsonObject wc = step.value(u"suggest"_s).toBool() ? QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}} : QJsonObject();
                    QVERIFY(s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{QJsonObject{{u"deleteContentRange"_s, QJsonObject{{u"range"_s, range}}}}}, wc));
                } else if (step.contains(u"move"_s)) {
                    const QJsonArray m = step.value(u"move"_s).toArray();
                    s.api->movePicture(s.docId, s.api->pictures(s.docId).at(m.at(0).toInt()), m.at(1).toString());
                } else if (step.contains(u"copy"_s)) {
                    const QJsonArray m = step.value(u"copy"_s).toArray();
                    s.api->copyPicture(s.docId, s.api->pictures(s.docId).at(m.at(0).toInt()), m.at(1).toInt());
                } else if (step.contains(u"wrap"_s)) {
                    s.api->wrapText(s.docId, s.api->pictures(s.docId).at(step.value(u"wrap"_s).toInt()));
                } else if (step.contains(u"file"_s)) {
                    pictures.files.insert(step.value(u"file"_s).toArray().at(0).toString(), step.value(u"file"_s).toArray().at(1).toString());
                } else if (step.contains(u"drop"_s)) {
                    lines.removeAt(step.value(u"drop"_s).toInt());
                    t = Review::join(lines.join(u'\n'), sp.data);
                } else if (step.contains(u"append"_s)) {
                    lines[line] += step.value(u"append"_s).toString();
                    t = Review::join(lines.join(u'\n'), sp.data);
                } else if (step.contains(u"suggest"_s)) {
                    const QString id = u"mine%1"_s.arg(++mine);
                    lines.insert(line + 1, QString());
                    lines.insert(line + 2, u"{++"_s + step.value(u"suggest"_s).toString() + u"++}{#"_s + id + u'}');
                    lines.insert(line + 3, QString());
                    QJsonObject data = sp.data;
                    QJsonObject all = data.value(u"suggestions"_s).toObject();
                    all.insert(id, QJsonObject{{u"author"_s, u"Me"_s}, {u"time"_s, u"2026-11-30T12:00:00Z"_s}});
                    data.insert(u"suggestions"_s, all);
                    t = Review::join(lines.join(u'\n'), data);
                } else if (step.contains(u"accept"_s) || step.contains(u"reject"_s)) {
                    const QString type = step.contains(u"accept"_s) ? u"accept"_s : u"reject"_s;
                    const QStringList ids = idsIn(sp.body);
                    if (const int n = step.value(type).toInt(); n < ids.size()) {
                        if (const auto r = Review::apply(t, QJsonObject{{u"type"_s, type}, {u"id"_s, ids.at(n)}})) {
                            t = *r;
                        }
                    }
                } else {
                    const SyncResult r = syncNote(t, *s.api, o);
                    QVERIFY2(r.ok, qPrintable(r.error.message));
                    t = r.text;
                    QString body = bodyOf(t);
                    const QStringList ids = idsIn(body);
                    for (int i = 0; i < ids.size(); ++i) {
                        body.replace(u"{#"_s + ids.at(i) + u'}', u"{#"_s + QString::number(i + 1) + u'}');
                    }
                    const QJsonArray want = step.value(u"sync"_s).toArray();
                    const QByteArray where = QStringLiteral("case %1, sync %2").arg(c).arg(++syncs).toUtf8();
                    QVERIFY2(body == want.at(0).toString(), qPrintable(QString::fromUtf8(where) + u"\nnote: "_s + body + u"\nwant: "_s + want.at(0).toString()));
                    const QString doc = withPictures ? s.api->described(s.docId) : s.api->text(s.docId);
                    QVERIFY2(doc == want.at(1).toString(), qPrintable(QString::fromUtf8(where) + u"\ndoc:  "_s + doc + u"\nwant: "_s + want.at(1).toString()));
                    if (withPictures) {
                        QStringList srcs;
                        const QJsonObject images = linkOf(t).value(u"images"_s).toObject();
                        for (const QJsonValue &e : images) {
                            srcs << e.toObject().value(u"src"_s).toString();
                        }
                        QCOMPARE(srcs.join(u' '), want.at(2).toString());
                    }
                }
            }
        }
    }

    void pictures()
    {
        FakeApi api;
        FakePictures pictures(api);
        const SyncOptions o = with(&pictures);
        const QString note = u"# Trip\n\nThe beach:\n\n![](beach.png)\n\nOne ![a map](<my map.png>) two.\n"_s;
        SyncResult r = publish(note, u"Trip"_s, api, o);
        QCOMPARE(r.status, u"synced"_s);
        QCOMPARE(pictures.over, 1);
        const QString docId = linkOf(r.text).value(u"docId"_s).toString();
        QCOMPARE(api.described(docId), u"Trip\nThe beach:\n<beach.png>\nOne <my map.png> two.\n"_s);
        QCOMPARE(bodyOf(r.text), note);
        const auto settled = [&](const QString &text) {
            const SyncResult s = syncNote(text, api, o);
            return s.ok && s.status == u"synced"_s && !s.docChanged && !s.noteChanged;
        };
        QVERIFY(settled(r.text));
        QCOMPARE(pictures.uploads.size(), 2);
        // Deleted in the Doc; someone else's stays there when it cannot be fetched.
        pictures.closed = {u"ben.png"_s};
        api.addImage(u"https://pics.example/ben"_s, u"ben.png"_s, 100, 100);
        const int at = api.indexOf(docId, QString(QChar(0xFFFC)));
        QVERIFY(api.batchUpdateAs(u"Ben"_s,
                                  docId,
                                  QJsonArray{QJsonObject{{u"insertInlineImage"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, at + 4}}}, {u"uri"_s, u"https://pics.example/ben"_s}}}},
                                             QJsonObject{{u"deleteContentRange"_s, QJsonObject{{u"range"_s, QJsonObject{{u"startIndex"_s, at}, {u"endIndex"_s, at + 2}}}}}}}));
        r = syncNote(r.text, api, o);
        QCOMPARE(bodyOf(r.text), u"# Trip\n\nThe beach:\n\nOne ![a map](<my map.png>) two.\n"_s);
        QCOMPARE(api.described(docId), u"Trip\nThe beach:\nOn<ben.png>e <my map.png> two.\n"_s);
        QVERIFY(settled(r.text));
        // Refused by Google, or not sent for want of a connection.
        pictures.stale = {u"lamp.png"_s};
        const QString more = first(r.text, u" two."_s, u" two. ![a lamp](lamp.png) ![x](new.png)"_s);
        pictures.offline = true;
        SyncResult off = syncNote(more, api, o);
        QVERIFY(!off.ok && off.error.network);
        QCOMPARE(off.text, more);
        pictures.offline = false;
        r = syncNote(more, api, o);
        QVERIFY(r.ok);
        QVERIFY2(api.described(docId).contains(u" two. a lamp "_s), qPrintable(api.described(docId)));
        for (int i = 0; i < 2; ++i) {
            r = syncNote(r.text, api, o);
        }
        QVERIFY(settled(r.text));
        // Without the files (another device's notebook is not here yet) nothing changes.
        QVERIFY(!syncNote(r.text, api, with(nullptr)).docChanged);
    }

    // (More cases, the same for both apps, are in gdocs-pictures.json.)
    void picturesAddedInTheDoc()
    {
        FakeApi api;
        FakePictures pictures(api);
        const SyncOptions o = with(&pictures);
        SyncResult r = publish(u"# Trip\n\n| What | Look |\n| --- | --- |\n| Sea | ![](sea.png) |\n\nLast words.\n"_s, u"Trip"_s, api, o);
        const QString docId = linkOf(r.text).value(u"docId"_s).toString();
        QCOMPARE(api.described(docId), u"Trip\n| What | Look |\n| --- | --- |\n| Sea | <sea.png> |\nLast words.\n"_s);
        api.addImage(u"https://pics.example/ben"_s, u"ben.png"_s, 100, 100);
        const auto add = [&](const QString &before) {
            const QJsonObject at{{u"index"_s, api.indexOf(docId, before)}};
            return api.batchUpdateAs(u"Ben"_s, docId, QJsonArray{QJsonObject{{u"insertInlineImage"_s, QJsonObject{{u"location"_s, at}, {u"uri"_s, u"https://pics.example/ben"_s}}}}}).has_value();
        };
        QVERIFY(add(u"words"_s));
        QVERIFY(add(u" |\nLast"_s));
        r = syncNote(r.text, api, o);
        QCOMPARE(bodyOf(r.text), u"# Trip\n\n| What | Look |\n| --- | --- |\n| Sea | ![](sea.png)![](ben.png) |\n\nLast ![](ben.png)words.\n"_s);
        QCOMPARE(pictures.received, QStringList{u"ben.png"_s});
        QVERIFY(!r.docChanged);
        QVERIFY(!linkOf(r.text).contains(u"otherImages"_s));
        const SyncResult again = syncNote(r.text, api, o);
        QVERIFY(!again.docChanged && !again.noteChanged);
    }

    void pictureFiles()
    {
        QTemporaryDir dir;
        PictureFiles::forgetRefused();
        const auto save = [&](const QString &name, int w, int h, const char *format, bool noise = false) {
            QImage image(w, h, QImage::Format_ARGB32);
            image.fill(noise ? Qt::white : Qt::transparent);
            quint32 x = 2463534242;
            for (int i = 0; noise && i < w * h; ++i) {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                image.setPixel(i % w, i / w, 0xFF000000 | x);
            }
            return image.save(dir.filePath(name), format);
        };
        const auto shown = [&](const QString &name) {
            const QByteArray url = PictureFiles::prepared(dir.filePath(name));
            const qsizetype comma = url.indexOf(";base64,");
            const QImage image = QImage::fromData(QByteArray::fromBase64(url.mid(comma + 8)));
            return comma < 0 ? u"none"_s : QStringLiteral("%1 %2x%3").arg(QString::fromLatin1(url.left(comma))).arg(image.width()).arg(image.height());
        };
        const auto write = [&](const QString &name, const QByteArray &data) {
            QFile f(dir.filePath(name));
            return f.open(QFile::WriteOnly) && f.write(data) == data.size();
        };
        QVERIFY(save(u"a b.png"_s, 40, 20, "PNG"));
        QVERIFY(save(u"photo.jpg"_s, 30, 60, "JPEG"));
        QVERIFY(save(u"flat.bmp"_s, 50, 25, "BMP"));
        QVERIFY(save(u"large.png"_s, 2200, 1100, "PNG", true));
        QVERIFY(write(u"drawing.svg"_s, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"50\"><rect width=\"100\" height=\"50\" fill=\"green\"/></svg>"));
        QVERIFY(write(u"broken.png"_s, "not a picture"));
        QCOMPARE(shown(u"a b.png"_s), u"data:image/png 40x20"_s);
        QCOMPARE(shown(u"photo.jpg"_s), u"data:image/jpeg 30x60"_s);
        QCOMPARE(shown(u"flat.bmp"_s), u"data:image/png 50x25"_s);
        QCOMPARE(shown(u"large.png"_s), u"data:image/jpeg 2000x1000"_s);
        QCOMPARE(shown(u"drawing.svg"_s), u"data:image/png 100x50"_s);
        QCOMPARE(shown(u"broken.png"_s), u"none"_s);

        FakeApi api;
        PictureFiles files(api, dir.path());
        QVERIFY(files.info(u"a%20b.png"_s));
        QCOMPARE(files.info(u"a%20b.png"_s)->size(), 32);
        QCOMPARE(files.info(u"https://example.com/a.png"_s), QString());
        for (const QString &none : {u"missing.png"_s, u"data:image/png;base64,AAAA"_s, u"mailto:x"_s, u"../"_s}) {
            QVERIFY2(!files.info(none), qPrintable(none));
        }
        // Others can write in the Doc, also the address of a picture that is not in the notebook.
        QVERIFY(QDir(dir.path()).mkpath(u"Book/Sub"_s));
        QVERIFY(QFile::copy(dir.filePath(u"a b.png"_s), dir.filePath(u"Book/in.png"_s)));
        QVERIFY(QFile::link(dir.filePath(u"photo.jpg"_s), dir.filePath(u"Book/link.jpg"_s)));
        PictureFiles inBook(api, dir.filePath(u"Book/Sub"_s), {}, dir.filePath(u"Book"_s));
        QVERIFY(inBook.info(u"../in.png"_s));
        QVERIFY(inBook.info(dir.filePath(u"Book/in.png"_s)));
        for (const QString &outside : {u"../../photo.jpg"_s, dir.filePath(u"photo.jpg"_s), QString(u"file://"_s + dir.filePath(u"photo.jpg"_s)), u"../link.jpg"_s}) {
            QVERIFY2(!inBook.info(outside), qPrintable(outside));
        }
        QHash<QString, PictureAddress> uris;
        ApiError error;
        const QStringList srcs{u"a%20b.png"_s, u"broken.png"_s, u"https://example.com/a.png?x=1&y=2"_s, u"drawing.svg"_s};
        QVERIFY(files.upload(srcs, &uris, &error));
        QCOMPARE(uris.size(), 3);
        QVERIFY(!uris.contains(u"broken.png"_s));
        QCOMPARE(uris.value(u"a%20b.png"_s).width, 30); // (points)
        QCOMPARE(uris.value(u"a%20b.png"_s).height, 15);
        QVERIFY(!files.info(u"broken.png"_s)); // not tried again
        QCOMPARE(api.docIds().size(), 1);
        files.done();
        QCOMPARE(api.docIds().size(), 0);
        // A changed file has another checksum, and is tried again.
        QVERIFY(save(u"broken.png"_s, 10, 10, "PNG"));
        QVERIFY(files.info(u"broken.png"_s));
        // Google out of reach: nothing is given up on.
        api.failNext(ApiError{u"offline"_s, 0, true, false});
        QVERIFY(!files.upload({u"photo.jpg"_s}, &uris, &error));
        QVERIFY(error.network);
        QVERIFY(files.info(u"photo.jpg"_s));
        // Refused (no room on Drive): given up on, the sync goes on.
        api.failNext(ApiError{u"quota"_s, 403, false, false});
        QVERIFY(files.upload({u"photo.jpg"_s}, &uris, &error));
        QVERIFY(!uris.contains(u"photo.jpg"_s));
        QVERIFY(!files.info(u"photo.jpg"_s));
    }

    void filesOfTheDocsPictures()
    {
        QTemporaryDir dir;
        PictureFiles::forgetRefused();
        const auto draw = [](int w, int h, int x, const char *format, Qt::GlobalColor colour = Qt::red) {
            QImage image(w, h, QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter(&image).fillRect(x, h / 8, w / 3, h / 2, colour);
            QBuffer out;
            out.open(QIODevice::WriteOnly);
            image.save(&out, format, 90);
            return out.data();
        };
        // What a picture shows, whatever it is saved as.
        QCOMPARE(PictureFiles::looksSame(draw(300, 200, 10, "PNG"), draw(300, 200, 10, "JPEG")), std::optional(true));
        QCOMPARE(PictureFiles::looksSame(draw(900, 600, 30, "PNG"), draw(300, 200, 10, "PNG")), std::optional(true));
        QCOMPARE(PictureFiles::looksSame(draw(300, 200, 10, "PNG"), draw(300, 200, 40, "PNG")), std::optional(false));
        QCOMPARE(PictureFiles::looksSame(draw(300, 200, 10, "PNG"), draw(300, 200, 10, "PNG", Qt::blue)), std::optional(false));
        QVERIFY(!PictureFiles::looksSame(draw(30, 20, 1, "PNG"), "no picture"));

        FakeApi api;
        ApiError error;
        const QString id = api.create(u"T"_s, &error)->value(u"documentId"_s).toString();
        const auto add = [&](int index, const QByteArray &type, const QByteArray &data, double w, double h, bool suggest = false) {
            const QString uri = u"https://x/%1"_s.arg(QString::fromLatin1(QCryptographicHash::hash(QByteArray(data + QByteArray::number(index)), QCryptographicHash::Md5).toHex()));
            api.addImage(uri, QString::fromLatin1("data:" + type + ";base64," + data.toBase64()), w, h);
            const QJsonObject request{{u"insertInlineImage"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, index}}}, {u"uri"_s, uri}}}};
            return api.batchUpdate(id, QJsonArray{request}, suggest ? QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}} : QJsonObject(), &error).has_value();
        };
        const QByteArray one = draw(100, 50, 5, "PNG");
        const QByteArray two = draw(100, 50, 50, "JPEG");
        QVERIFY(add(1, "image/png", one, 100, 50));
        QVERIFY(add(2, "image/jpeg", two, 100, 50));
        QVERIFY(add(3, "image/png", one, 33.3, 7));
        QVERIFY(add(4, "image/svg+xml", "<svg/>", 10, 10));
        QVERIFY(add(4, "image/gif", "GIF", 100, 50, true));
        const QJsonObject doc = *api.get(id, &error);
        const QStringList ids = api.pictures(id);
        const QByteArray html = *api.exportDoc(id, &error);
        const auto found = [&](const QByteArray &from) {
            QStringList out;
            const auto pictures = PictureFiles::picturesIn(doc, from);
            for (const QString &x : ids) {
                const QByteArray data = QByteArray::fromBase64(pictures.value(x).data);
                out << (data == one ? u"one"_s : data == two ? u"two"_s : QString::fromLatin1(data));
            }
            return out;
        };
        QCOMPARE(found(html), (QStringList{u"one"_s, u"two"_s, u"one"_s, QString(), u"<svg/>"_s})); // by their size and order; no suggested ones
        // One of the same size too many (in a header, say): only what is certain.
        const QByteArray extra = "<body><img src=\"data:image/png;base64,EEEE\" style=\"width: 133.33px; height: 66.67px;\">";
        QCOMPARE(found(QByteArray(html).replace("<body>", extra)), (QStringList{QString(), QString(), u"one"_s, QString(), u"<svg/>"_s}));

        PictureFiles files(api, dir.path(), u"My (first) note"_s);
        QVERIFY(files.canReceive());
        QVERIFY(!PictureFiles(api, dir.path()).canReceive());
        QHash<QString, ReceivedPicture> got;
        QVERIFY(files.receive(id, doc, {ids.at(1), ids.at(2), ids.at(4)}, {ids.at(0)}, &got, &error));
        QCOMPARE(got.size(), 2);
        QCOMPARE(got.value(ids.at(2)).same, ids.at(0));
        const QString src = got.value(ids.at(1)).src;
        QCOMPARE(src, u"My%20%28first%29%20note_"_s + PictureFiles::nameOf(id, ids.at(1)) + u".jpg"_s);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);
        QCOMPARE(files.info(src), got.value(ids.at(1)).md5);
        QCOMPARE(got.value(ids.at(1)).md5, QString::fromLatin1(QCryptographicHash::hash(two, QCryptographicHash::Md5).toHex()));
        QVERIFY(files.unreadable(id, ids.at(4)));
        QVERIFY(!files.unreadable(id, ids.at(1)));
        // (As the web app calls it: web/test/gdocs-pictures.test.js.)
        QCOMPARE(PictureFiles::nameOf(u"doc1"_s, u"kix.é"_s), u"01ec83bc7b"_s);
        // Whether an object shows a file.
        std::optional<bool> same;
        QVERIFY(files.compare(id, doc, ids.at(1), src, &same, &error));
        QCOMPARE(same, std::optional(true));
        QVERIFY(files.compare(id, doc, ids.at(0), src, &same, &error));
        QCOMPARE(same, std::optional(false));
        same.reset();
        QVERIFY(files.compare(id, doc, ids.at(3), src, &same, &error)); // a suggested one
        QVERIFY(files.compare(id, doc, ids.at(0), u"missing.png"_s, &same, &error));
        QVERIFY(!same);
    }

    void randomEditsConverge()
    {
        quint32 seed = 11;
        const auto rnd = [&](int n) {
            seed = (seed * 1103515245u + 12345u) % 2147483648u;
            return int(seed % quint32(n));
        };
        const QStringList words{u"alpha"_s, u"beta"_s, u"gamma"_s, u"delta"_s, u"**bold**"_s, u"*it*"_s, u"x"_s, u"yes"_s, u"no"_s};
        Setup s = setup(Note);
        FakeApi &api = *s.api;
        QString t = s.text;
        static const QRegularExpression textLine(u"^(The |- |See )"_s);
        for (int round = 0; round < 60; ++round) {
            if (rnd(2)) {
                const Review::Split sp = Review::split(t);
                QStringList lines = sp.body.split(u'\n');
                QList<int> candidates;
                for (int i = 0; i < lines.size(); ++i) {
                    if (textLine.match(lines.at(i)).hasMatch()) {
                        candidates << i;
                    }
                }
                const int li = candidates.at(rnd(candidates.size()));
                QStringList parts = lines.at(li).split(u' ');
                const int k = 1 + rnd(std::max(1, int(parts.size()) - 1));
                if (rnd(3) == 0 && parts.size() > 3) {
                    parts.removeAt(k);
                } else {
                    parts.insert(k, words.at(rnd(words.size())));
                }
                lines[li] = parts.join(u' ');
                t = Review::join(lines.join(u'\n'), sp.data);
            }
            if (rnd(2)) {
                const QString doc = api.text(s.docId);
                QList<int> spaces;
                for (int i = 0; i < doc.size(); ++i) {
                    if (doc.at(i) == u' ') {
                        spaces << i;
                    }
                }
                if (!spaces.isEmpty()) {
                    const int at = spaces.at(rnd(spaces.size()));
                    if (rnd(3) == 0) {
                        const int end = doc.indexOf(u' ', at + 1);
                        if (end > at && !doc.mid(at, end - at).contains(u'\n')) {
                            api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{del(at + 1, end + 1)});
                        }
                    } else {
                        api.batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{ins(at + 1, u" "_s + QStringList{u"red"_s, u"green"_s, u"blue"_s}.at(rnd(3)))});
                    }
                }
            }
            const SyncResult r = syncNote(t, api, opts());
            QVERIFY2(r.ok, qPrintable(r.error.message));
            QCOMPARE(r.status, u"synced"_s);
            t = r.text;
            QCOMPARE(api.committedText(s.docId), committedOf(t));
        }
    }

private:
    // Suggesting mode, syncing between keystrokes (as both apps do while you type).
    struct Typed {
        Setup s;
        QString t;
    };
    Typed typeAndSync(const QString &start, const QString &keys, const std::function<int(const QString &)> &at)
    {
        Typed out{setup(start), {}};
        QString t = out.s.text;
        int cur = at(bodyOf(t));
        for (int i = 0; i < keys.size(); ++i) {
            const QChar k = keys.at(i);
            const bool bs = k == u'\b';
            Review::SuggestOptions so;
            so.author = u"Me"_s;
            so.time = opts().now();
            so.id = Review::newId(u"s"_s);
            const auto r = Review::suggestEdit(t, bs ? cur - 1 : cur, cur, bs ? QString() : QString(k), so);
            if (r) {
                t = r->text;
                cur = r->cursor;
            }
            if (i % 2 == 1) {
                const int fromEnd = bodyOf(t).size() - cur;
                const SyncResult sr = syncNote(t, *out.s.api, opts());
                if (!sr.ok || sr.status == u"error"_s) {
                    qWarning() << sr.error.message;
                }
                t = sr.text;
                cur = bodyOf(t).size() - fromEnd;
            }
        }
        t = syncNote(t, *out.s.api, opts()).text;
        t = syncNote(t, *out.s.api, opts()).text;
        out.t = t;
        return out;
    }

private Q_SLOTS:
    void suggestTypingOnInSyncedInsertion()
    {
        Typed ty = typeAndSync(u"Test\n\nTest\n\nTest\n"_s, u" more words here"_s, [](const QString &b) {
            return int(b.size()) - 1;
        });
        const Review::Split sp = Review::split(ty.t);
        static const QRegularExpression re(u"^Test\n\nTest\n\nTest\\{\\+\\+ more words here\\+\\+\\}\\{#s\\w+\\}\n$"_s);
        QVERIFY2(re.match(sp.body).hasMatch(), qPrintable(sp.body));
        QCOMPARE(ty.s.api->text(ty.s.docId), u"Test\nTest\nTest more words here\n"_s);
        const QJsonObject sugg = sp.data.value(u"suggestions"_s).toObject();
        QCOMPARE(sugg.size(), 1);
        const QJsonObject e = sugg.begin().value().toObject();
        QCOMPARE(e.value(u"google"_s).toArray().size(), 1);
        QVERIFY(!e.value(u"sig"_s).toString().isEmpty());
        QCOMPARE(e.value(u"sig"_s).toString(), u"[[\"more words here\"],0]"_s);
        // Accepting it in the Doc commits all of it.
        ty.s.api->batchUpdateAs(u"Ben"_s, ty.s.docId, QJsonArray{req(u"acceptSuggestion"_s, QJsonObject{{u"suggestionId"_s, e.value(u"google"_s).toArray().at(0)}})});
        const SyncResult r = syncNote(ty.t, *ty.s.api, opts());
        QCOMPARE(bodyOf(r.text), u"Test\n\nTest\n\nTest more words here\n"_s);
    }

    void suggestDeleteThenType()
    {
        Typed ty = typeAndSync(u"Alpha beta gamma\n"_s, u"\b\b\b\bdelta"_s, [](const QString &b) {
            return int(b.indexOf(u" gamma"_s));
        });
        const Review::Split sp = Review::split(ty.t);
        // Deleting then typing: an insertion before a deletion (one each, however often it synced).
        static const QRegularExpression re(u"^Alpha \\{\\+\\+delta\\+\\+\\}\\{#s\\w+\\}\\{--beta--\\}\\{#s\\w+\\} gamma\n$"_s);
        QVERIFY2(re.match(sp.body).hasMatch(), qPrintable(sp.body));
        QCOMPARE(ty.s.api->text(ty.s.docId), u"Alpha deltabeta gamma\n"_s);
        const QJsonObject sugg = sp.data.value(u"suggestions"_s).toObject();
        QCOMPARE(sugg.size(), 1);
        for (const QJsonValue &e : sugg) {
            for (const QJsonValue &g : e.toObject().value(u"google"_s).toArray()) {
                ty.s.api->batchUpdateAs(u"Ben"_s, ty.s.docId, QJsonArray{req(u"acceptSuggestion"_s, QJsonObject{{u"suggestionId"_s, g}})});
            }
        }
        const SyncResult r = syncNote(ty.t, *ty.s.api, opts());
        QCOMPARE(bodyOf(r.text), u"Alpha delta gamma\n"_s);
    }

    void docLastNewlineNeverDeleted()
    {
        Setup s = setup(u"One\n\nTwo\n"_s);
        SyncResult r = syncNote(first(s.text, u"One\n\nTwo\n"_s, u"One\n"_s), *s.api, opts());
        QCOMPARE(r.status, u"synced"_s);
        QCOMPARE(s.api->text(s.docId), u"One\n"_s);
        r = syncNote(first(r.text, u"One\n"_s, u"One\n\nTwo\n\nThree\n"_s), *s.api, opts());
        QCOMPARE(s.api->text(s.docId), u"One\nTwo\nThree\n"_s);
        r = syncNote(first(r.text, u"One\n\nTwo\n\nThree\n"_s, u"Three\n"_s), *s.api, opts());
        QCOMPARE(s.api->text(s.docId), u"Three\n"_s);
    }

    // Typing on while a sync runs does not double the text: the result is rebased, not dropped.
    void typingOnDuringSyncDoesNotDouble()
    {
        Setup s = setup(u"# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n"_s);
        const QString typed1 = first(s.text, u"First paragraph here."_s, u"First paragraph here. Hello"_s);
        const SyncResult r1 = syncNote(typed1, *s.api, opts()); // "Hello" goes to the Doc
        const QString typed2 = first(typed1, u"Hello"_s, u"Hello world"_s); // typed on meanwhile
        const QString merged = rebaseResult(typed1, r1.text, typed2);
        QCOMPARE(bodyOf(merged), u"# Plan\n\nFirst paragraph here. Hello world\n\nSecond paragraph here.\n"_s);
        QCOMPARE(linkOf(merged).value(u"base"_s), linkOf(r1.text).value(u"base"_s)); // the new link state is kept
        QString t = merged;
        for (int i = 0; i < 3; ++i) {
            t = syncNote(t, *s.api, opts()).text;
        }
        QCOMPARE(bodyOf(t), u"# Plan\n\nFirst paragraph here. Hello world\n\nSecond paragraph here.\n"_s);
        QCOMPARE(s.api->text(s.docId), u"Plan\nFirst paragraph here. Hello world\nSecond paragraph here.\n"_s);
    }

    void docEditsArrivingWhileTypingAreKept()
    {
        Setup s = setup(u"# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n"_s);
        s.api->batchUpdateAs(u"Ben"_s, s.docId, QJsonArray{ins(s.api->indexOf(s.docId, u"Second"_s), u"Ben says: "_s)});
        const SyncResult r = syncNote(s.text, *s.api, opts()); // takes Ben's edit into the note
        const QString typed = first(s.text, u"First paragraph here."_s, u"First paragraph here, typed meanwhile."_s);
        const QString merged = rebaseResult(s.text, r.text, typed);
        QVERIFY2(bodyOf(merged).contains(u"First paragraph here, typed meanwhile."_s), qPrintable(bodyOf(merged)));
        QVERIFY2(bodyOf(merged).contains(u"Ben says: Second"_s), qPrintable(bodyOf(merged)));
    }

    // A sync that finds the Doc changed meanwhile keeps the base at what it sent.
    void pendingKeepsTheBaseAtWhatWasSent()
    {
        HookedApi api;
        SyncResult p = publish(u"# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n"_s, u"Plan"_s, api, opts());
        const QString docId = linkOf(p.text).value(u"docId"_s).toString();
        // Ben types in the Doc just as our edit goes in.
        api.afterInsert = [&] {
            api.batchUpdateAs(u"Ben"_s, docId, QJsonArray{ins(api.indexOf(docId, u"Mine"_s) + 4, u" and Ben"_s)});
        };
        const QString typed = first(p.text, u"First paragraph here."_s, u"First paragraph here. Mine"_s);
        const SyncResult r = syncNote(typed, api, opts());
        QCOMPARE(r.status, u"pending"_s);
        QVERIFY(!r.divergence.isEmpty());
        QString t = r.text;
        for (int i = 0; i < 3; ++i) {
            t = syncNote(t, api, opts()).text;
        }
        QCOMPARE(bodyOf(t), u"# Plan\n\nFirst paragraph here. Mine and Ben\n\nSecond paragraph here.\n"_s);
        QCOMPARE(api.text(docId), u"Plan\nFirst paragraph here. Mine and Ben\nSecond paragraph here.\n"_s);
    }
};

QTEST_MAIN(GDocsTest)
#include "gdocstest.moc"
