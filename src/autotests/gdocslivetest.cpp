// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../commands/commandmanager.h"
#include "../gdocs/gdocsapi.h"
#include "../gdocs/gdocslink.h"
#include "../gdocs/gdocspicturefiles.h"
#include "../gdocs/gdocssync.h"
#include "../mdtreemodel/mdtreemodel.h"
#include "../reviewblock.h"

#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest/QtTest>
#include <md4qt/parser.h>

using namespace Qt::Literals::StringLiterals;
using namespace GDocs;

namespace
{
QString s_token;

/// The app's own network client, one for each call (a sync runs on any thread). Waits when Google's limit of edits a minute is reached.
class LiveApi : public Api
{
public:
    std::optional<QJsonObject> create(const QString &title, ApiError *error) override
    {
        return call(error, [&](Api &a) {
            return a.create(title, error);
        });
    }
    std::optional<QJsonObject> get(const QString &docId, ApiError *error) override
    {
        return call(error, [&](Api &a) {
            return a.get(docId, error);
        });
    }
    std::optional<QJsonObject> batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error) override
    {
        return call(error, [&](Api &a) {
            return a.batchUpdate(docId, requests, writeControl, error);
        });
    }
    std::optional<QString> importDoc(const QString &name, const QByteArray &html, const QJsonObject &marks, ApiError *error) override
    {
        const auto id = call(error, [&](Api &a) -> std::optional<QJsonObject> {
            const auto made = a.importDoc(name, html, marks, error);
            return made ? std::optional(QJsonObject{{u"id"_s, *made}}) : std::nullopt;
        });
        return id ? std::optional(id->value(u"id"_s).toString()) : std::nullopt;
    }
    std::optional<QByteArray> exportDoc(const QString &docId, ApiError *error) override
    {
        return NetworkApi(token).exportDoc(docId, error);
    }
    QStringList oldFiles(const QJsonObject &marks, int seconds) override
    {
        return NetworkApi(token).oldFiles(marks, seconds);
    }
    bool deleteForever(const QString &id) override
    {
        return NetworkApi(token).deleteForever(id);
    }

private:
    static QString token(bool, QString *)
    {
        return s_token;
    }
    template<typename F>
    std::optional<QJsonObject> call(ApiError *error, F f)
    {
        for (int tries = 0;; ++tries) {
            NetworkApi api(token);
            const auto r = f(api);
            if (r || error->status != 429 || tries >= 8) {
                return r;
            }
            QThread::sleep(12);
        }
    }
};
}

/// The desktop's sync against the real Google Docs API, with a throwaway account
/// (docs/gdocs.md, "Testing against Google"). Skipped without its credentials.
class GDocsLiveTest : public QObject
{
    Q_OBJECT

    LiveApi m_api;
    QStringList m_docs;

    static QByteArray wait(QNetworkReply *reply, int *status)
    {
        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        *status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (*status == 0) {
            qWarning() << reply->errorString();
        }
        reply->deleteLater();
        return reply->readAll();
    }
    struct Started {
        QString docId;
        QString text;
    };
    Started start(const QString &note)
    {
        const SyncResult r = publish(note, u"Marknote desktop live test (safe to delete)"_s, m_api);
        if (!r.ok || !r.error.message.isEmpty()) {
            qWarning() << "publish:" << r.error.message;
        }
        const QString id = linkOf(r.text).value(u"docId"_s).toString();
        m_docs << id;
        return {id, r.text};
    }
    QStringList paragraphs(const QString &docId)
    {
        ApiError e;
        const QJsonObject j = m_api.get(docId, &e).value_or(QJsonObject());
        QStringList out;
        for (const QJsonValue &c : j.value(u"tabs"_s).toArray().at(0).toObject().value(u"documentTab"_s).toObject().value(u"body"_s).toObject().value(u"content"_s).toArray()) {
            const QJsonObject p = c.toObject().value(u"paragraph"_s).toObject();
            if (p.isEmpty()) {
                continue;
            }
            QString t;
            for (const QJsonValue &el : p.value(u"elements"_s).toArray()) {
                t += el.toObject().value(u"textRun"_s).toObject().value(u"content"_s).toString();
            }
            out << t.chopped(t.endsWith(u'\n') ? 1 : 0);
        }
        return out;
    }
    bool insertAt(const QString &docId, int index, const QString &text, bool suggest)
    {
        ApiError e;
        const QJsonArray req{QJsonObject{{u"insertText"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, index}}}, {u"text"_s, text}}}}};
        return m_api.batchUpdate(docId, req, suggest ? QJsonObject{{u"writeMode"_s, u"SUGGEST"_s}} : QJsonObject(), &e).has_value();
    }
    bool insertAfter(const QString &docId, const QString &where, const QString &text, bool suggest)
    {
        const QString doc = paragraphs(docId).join(u'\n');
        return doc.contains(where) && insertAt(docId, 1 + int(doc.indexOf(where)) + int(where.size()), text, suggest);
    }
    /// Three syncs; the last must change nothing.
    QString settle(QString text)
    {
        SyncResult r;
        for (int i = 0; i < 3; ++i) {
            r = syncNote(text, m_api);
            text = r.text;
        }
        if (!r.ok || !r.error.message.isEmpty() || r.status != u"synced"_s || r.noteChanged || r.docChanged) {
            qWarning() << "not settled:" << r.status << r.noteChanged << r.docChanged << r.error.message;
            return u"not settled"_s;
        }
        return text;
    }
    static QStringList visible(const QString &note)
    {
        static const QRegularExpression id(u"\\{#[\\w-]+\\}"_s);
        return Review::split(note).body.remove(id).split(u'\n', Qt::SkipEmptyParts);
    }
    static QString suggestLine(const QString &note, const QString &line, const QString &id)
    {
        const Review::Split sp = Review::split(note);
        QJsonObject data = sp.data;
        QJsonObject all = data.value(u"suggestions"_s).toObject();
        all.insert(id, QJsonObject{{u"author"_s, u"Me"_s}, {u"time"_s, u"2026-11-30T12:00:00Z"_s}});
        data.insert(u"suggestions"_s, all);
        return Review::join(sp.body + u"\n{++"_s + line + u"++}{#"_s + id + u"}\n"_s, data);
    }

private Q_SLOTS:
    void initTestCase()
    {
        const auto env = [](const char *name) {
            return qEnvironmentVariable(name).trimmed();
        };
        const QString refresh = env("MARKNOTE_TEST_GOOGLE_REFRESH_TOKEN");
        if (refresh.isEmpty()) {
            QSKIP("No Google test account (docs/gdocs.md)");
        }
        QNetworkProxyFactory::setUseSystemConfiguration(true);
        QNetworkAccessManager nam;
        QUrlQuery form;
        form.addQueryItem(u"grant_type"_s, u"refresh_token"_s);
        form.addQueryItem(u"client_id"_s, env("MARKNOTE_TEST_GOOGLE_CLIENT_ID"));
        form.addQueryItem(u"client_secret"_s, env("MARKNOTE_TEST_GOOGLE_CLIENT_SECRET"));
        form.addQueryItem(u"refresh_token"_s, refresh);
        QNetworkRequest request(QUrl(u"https://oauth2.googleapis.com/token"_s));
        request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-www-form-urlencoded"_s);
        int status = 0;
        const QJsonObject j = QJsonDocument::fromJson(wait(nam.post(request, form.toString(QUrl::FullyEncoded).toUtf8()), &status)).object();
        QVERIFY2(status == 200, qPrintable(u"sign-in: %1 %2"_s.arg(status).arg(j.value(u"error"_s).toString())));
        QCOMPARE(j.value(u"scope"_s).toString(), u"https://www.googleapis.com/auth/drive.file"_s);
        s_token = j.value(u"access_token"_s).toString();
    }

    void cleanupTestCase()
    {
        QNetworkAccessManager nam;
        for (const QString &id : std::as_const(m_docs)) {
            QNetworkRequest request(QUrl(u"https://www.googleapis.com/drive/v3/files/"_s + id));
            request.setRawHeader("Authorization", "Bearer " + s_token.toUtf8());
            int status = 0;
            wait(nam.deleteResource(request), &status);
            if (status != 204) {
                qWarning() << "a test Doc was not deleted:" << status;
            }
        }
    }

    void paragraphsTypedAndSuggestedInTheDoc()
    {
        Started s = start(u"One.\n\nTwo.\n"_s);
        QVERIFY(insertAfter(s.docId, u"Two."_s, u"\n\nTyped."_s, false));
        QVERIFY(insertAfter(s.docId, u"One."_s, u" more\nNew one.\nNew two."_s, true));
        const QString t = settle(s.text);
        QCOMPARE(visible(t), (QStringList{u"One.{++ more++}"_s, u"{++New one.++}"_s, u"{++New two.++}"_s, u"Two."_s, u"Typed."_s}));
        QCOMPARE(paragraphs(s.docId), (QStringList{u"One. more"_s, u"New one."_s, u"New two."_s, u"Two."_s, QString(), u"Typed."_s}));
        const QString id = Review::split(t).data.value(u"suggestions"_s).toObject().keys().value(0);
        const auto accepted = Review::apply(t, QJsonObject{{u"type"_s, u"accept"_s}, {u"id"_s, id}});
        QVERIFY(accepted);
        QCOMPARE(visible(settle(*accepted)), (QStringList{u"One. more"_s, u"New one."_s, u"New two."_s, u"Two."_s, u"Typed."_s}));
    }

    void twoSuggestedLinesSettle()
    {
        Started s = start(u"Start.\n"_s);
        QString t = settle(suggestLine(s.text, u"Line 1"_s, u"s1"_s));
        t = settle(suggestLine(t, u"Line 2"_s, u"s2"_s));
        QCOMPARE(visible(t), (QStringList{u"Start."_s, u"{++Line 1++}"_s, u"{++Line 2++}"_s}));
        QCOMPARE(paragraphs(s.docId), (QStringList{u"Start."_s, u"Line 1"_s, u"Line 2"_s}));
    }

    // A note's pictures in its Doc, each known there by its shape.
    void pictures()
    {
        QTemporaryDir dir;
        const auto save = [&](const QString &name, int w, int h, const char *format) {
            QImage image(w, h, QImage::Format_RGB32);
            image.fill(Qt::darkGreen);
            return image.save(dir.filePath(name), format);
        };
        QVERIFY(save(u"wide.png"_s, 1600, 400, "PNG"));
        QVERIFY(save(u"tall.jpg"_s, 100, 200, "JPEG"));
        QFile svg(dir.filePath(u"square.svg"_s));
        QVERIFY(svg.open(QFile::WriteOnly));
        svg.write("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"60\" height=\"60\"><rect width=\"60\" height=\"60\" fill=\"green\"/></svg>");
        svg.close();
        PictureFiles files(m_api, dir.path(), u"Trip (2026)"_s);
        SyncOptions o;
        o.pictures = &files;
        const auto shown = [&](const QString &docId) {
            ApiError e;
            const QJsonObject tab = m_api.get(docId, &e).value_or(QJsonObject()).value(u"tabs"_s).toArray().at(0).toObject().value(u"documentTab"_s).toObject();
            QString out;
            for (const QJsonValue &c : tab.value(u"body"_s).toObject().value(u"content"_s).toArray()) {
                for (const QJsonValue &el : c.toObject().value(u"paragraph"_s).toObject().value(u"elements"_s).toArray()) {
                    const QString id = el.toObject().value(u"inlineObjectElement"_s).toObject().value(u"inlineObjectId"_s).toString();
                    const QJsonObject size = tab.value(u"inlineObjects"_s).toObject().value(id).toObject().value(u"inlineObjectProperties"_s).toObject().value(u"embeddedObject"_s).toObject().value(u"size"_s).toObject();
                    const double ratio = size.value(u"width"_s).toObject().value(u"magnitude"_s).toDouble() / size.value(u"height"_s).toObject().value(u"magnitude"_s).toDouble();
                    out += id.isEmpty() ? el.toObject().value(u"textRun"_s).toObject().value(u"content"_s).toString() : u'<' + QString::number(ratio, 'f', 1) + u'>';
                }
            }
            return out;
        };
        const auto settled = [&](QString text) {
            SyncResult r;
            for (int i = 0; i < 3; ++i) {
                r = syncNote(text, m_api, o);
                text = r.text;
                if (!r.error.message.isEmpty()) {
                    qWarning() << r.error.status << r.error.message;
                }
            }
            return r.ok && r.error.message.isEmpty() && r.status == u"synced"_s && !r.noteChanged && !r.docChanged ? text : u"not settled: "_s + r.error.message;
        };
        const QString note = u"# Trip\n\n![](wide.png)\n\nA ![b](square.svg) c.\n"_s;
        const SyncResult r = publish(note, u"Marknote desktop live test (safe to delete)"_s, m_api, o);
        const QString docId = linkOf(r.text).value(u"docId"_s).toString();
        m_docs << docId;
        QVERIFY2(r.ok && r.error.message.isEmpty(), qPrintable(r.error.message));
        QCOMPARE(shown(docId), u"Trip\n<4.0>\nA <1.0> c.\n"_s);
        QString t = settled(r.text);
        QCOMPARE(Review::split(t).body, note);
        const auto edited = [](const QString &text, const QString &from, const QString &to) {
            const Review::Split sp = Review::split(text);
            return Review::join(QString(sp.body).replace(from, to), sp.data);
        };
        t = settled(edited(edited(t, u"![](wide.png)\n\n"_s, QString()), u" c."_s, u" ![](tall.jpg) c.\n\n![](wide.png)"_s));
        QCOMPARE(shown(docId), u"Trip\nA <1.0> <0.5> c.\n<4.0>\n"_s);
        // Another copy of one the note has, and a new one, which becomes a file next to the note.
        QVERIFY(save(u"other.png"_s, 90, 60, "PNG"));
        QHash<QString, PictureAddress> uris;
        ApiError e;
        QVERIFY(files.upload({u"tall.jpg"_s, u"other.png"_s}, &uris, &e));
        QVERIFY(QFile::remove(dir.filePath(u"other.png"_s)));
        const auto add = [&](int index, const QString &name) {
            const QJsonObject request{{u"insertInlineImage"_s, QJsonObject{{u"location"_s, QJsonObject{{u"index"_s, index}}}, {u"uri"_s, uris.value(name).uri}}}};
            return m_api.batchUpdate(docId, QJsonArray{request}, {}, &e).has_value();
        };
        QVERIFY2(add(3, u"other.png"_s), qPrintable(e.message));
        QVERIFY2(add(2, u"tall.jpg"_s), qPrintable(e.message));
        const QString body = Review::split(t).body;
        t = settled(edited(t, u" c."_s, u" d."_s));
        QCOMPARE(shown(docId), u"T<0.5>r<1.5>ip\nA <1.0> <0.5> d.\n<4.0>\n"_s);
        const QStringList made = QDir(dir.path()).entryList({u"Trip (2026)_*.png"_s});
        QCOMPARE(made.size(), 1);
        const QString src = u"Trip%20%282026%29_"_s + made.first().section(u'_', 1);
        QCOMPARE(Review::split(t).body, QString(body).replace(u" c."_s, u" d."_s).replace(u"# Trip"_s, u"# T![](tall.jpg)r![](%1)ip"_s.arg(src)));
        QCOMPARE(QImage(dir.filePath(made.first())).size(), QSize(90, 60));
        QCOMPARE(QImage(dir.filePath(made.first())).pixelColor(45, 30), QColor(Qt::darkGreen));
        // Replaced in the Doc by another one of its shape: a new file, not the old picture moved.
        QImage newer(90, 60, QImage::Format_RGB32);
        newer.fill(Qt::darkBlue);
        QVERIFY(newer.save(dir.filePath(u"newer.png"_s)));
        QVERIFY(files.upload({u"newer.png"_s}, &uris, &e));
        QVERIFY(QFile::remove(dir.filePath(u"newer.png"_s)));
        QVERIFY(m_api.batchUpdate(docId, QJsonArray{QJsonObject{{u"deleteContentRange"_s, QJsonObject{{u"range"_s, QJsonObject{{u"startIndex"_s, 4}, {u"endIndex"_s, 5}}}}}}}, {}, &e));
        QVERIFY2(add(4, u"newer.png"_s), qPrintable(e.message));
        t = settled(t);
        QCOMPARE(QDir(dir.path()).entryList({u"Trip (2026)_*.png"_s}).size(), 2);
        QVERIFY(!Review::split(t).body.contains(src));
        // Moved (cut, and pasted at the end of the line): the same file.
        const QString now = Review::split(t).body.section(u"]("_s, 2, 2).section(u')', 0, 0);
        QVERIFY(m_api.batchUpdate(docId, QJsonArray{QJsonObject{{u"deleteContentRange"_s, QJsonObject{{u"range"_s, QJsonObject{{u"startIndex"_s, 4}, {u"endIndex"_s, 5}}}}}}}, {}, &e));
        QVERIFY(files.upload({now}, &uris, &e)); // (the addresses go with each sync's temporary Doc)
        QVERIFY2(add(6, now), qPrintable(e.message));
        t = settled(t);
        QCOMPARE(QDir(dir.path()).entryList({u"Trip (2026)_*.png"_s}).size(), 2);
        QVERIFY2(Review::split(t).body.startsWith(u"# T![](tall.jpg)rip![](%1)"_s.arg(now)), qPrintable(Review::split(t).body));
        files.done();
        QCOMPARE(m_api.oldFiles(QJsonObject{{u"marknote"_s, u"temporary-pictures"_s}}, 0), QStringList());
    }

    // The open note's link, over the network: how long the window would stand still.
    void theWindowStaysResponsive()
    {
        QString md = u"# Long\n\n"_s;
        for (int i = 1; i <= 400; ++i) {
            md += u"Paragraph %1: the quick brown fox jumps over the lazy dog.\n\n"_s.arg(i);
        }
        Started s = start(md);
        MDTreeModel model;
        {
            QByteArray utf8 = s.text.toUtf8();
            QTextStream stream(&utf8);
            MD::Parser parser;
            auto doc = parser.parse(stream, QString(), QString());
            TreeItem::groupSpecialBlocks(doc, s.text);
            model.setDocument(doc);
        }
        CommandManager manager;
        manager.setModel(&model);
        GoogleDocLink::setApiOverride(&m_api);
        auto link = std::make_unique<GoogleDocLink>();
        link->setCommandManager(&manager);
        link->setModel(&model);
        link->setNotePath(u"/tmp/long.md"_s);

        qint64 worst = 0;
        QElapsedTimer since;
        QTimer beat;
        connect(&beat, &QTimer::timeout, this, [&] {
            worst = std::max(worst, since.restart());
        });
        since.start();
        beat.start(5);
        const auto edit = [&](const QString &line, const QString &id) {
            const QString now = model.toMarkdown();
            return manager.replaceNote(now, suggestLine(now, line, id), u"Suggest"_s) == CommandManager::ReplaceResult::Applied;
        };
        for (int i = 1; i <= 3; ++i) {
            QVERIFY(edit(u"Suggested line %1"_s.arg(i), u"s%1"_s.arg(i)));
            link->syncNow();
            QVERIFY(link->busy());
            QElapsedTimer sync;
            sync.start();
            QTRY_VERIFY_WITH_TIMEOUT(!link->busy(), 60000);
            QVERIFY2(link->status() == u"synced"_s, qPrintable(link->status() + link->error()));
            qInfo() << "sync" << i << "took" << sync.elapsed() << "ms; the longest stall so far" << worst << "ms";
        }
        // Nothing left to do: the next sync changes nothing.
        const QString settled = Review::split(model.toMarkdown()).body;
        link->syncNow();
        QTRY_VERIFY_WITH_TIMEOUT(!link->busy(), 60000);
        QCOMPARE(Review::split(model.toMarkdown()).body, settled);
        // Closing during a sync.
        QVERIFY(edit(u"Suggested line 4"_s, u"s4"_s));
        link->syncNow();
        QVERIFY(link->busy());
        QTest::qWait(100);
        QElapsedTimer closing;
        closing.start();
        link.reset();
        qInfo() << "closing during a sync took" << closing.elapsed() << "ms";
        QVERIFY(closing.elapsed() < 200);
        beat.stop();
        QVERIFY2(worst < 400, qPrintable(u"the window stood still for %1 ms"_s.arg(worst)));
        GoogleDocLink::setApiOverride(nullptr);
    }

    void recordedCases()
    {
        const auto read = [](const QString &name) {
            QFile f(QFileInfo(QStringLiteral(GDOCS_FIXTURES)).absolutePath() + u'/' + name);
            return f.open(QFile::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).array() : QJsonArray();
        };
        const QJsonArray cases = read(u"gdocs.json"_s);
        const QJsonArray callouts = read(u"gdocs-callouts.json"_s); // "c0"
        // Google makes one suggestion of two touching ones by the same person: compare without the markers' edges.
        static const QRegularExpression edge(u"\\+\\+\\}\\{#[\\w-]+\\}\\{\\+\\+"_s);
        static const QRegularExpression idRe(u"\\{#([\\w-]+)\\}"_s);
        const auto plain = [](QString body) {
            return body.remove(edge).remove(idRe);
        };
        for (const QString &n : qEnvironmentVariable("MARKNOTE_TEST_GOOGLE_CASES", u"0,1,c0,c1"_s).split(u',')) {
            const QJsonObject c = (n.startsWith(u'c') ? callouts.at(n.mid(1).toInt()) : cases.at(n.toInt())).toObject();
            QVERIFY(!c.isEmpty());
            Started s = start(c.value(u"note"_s).toString());
            QString t = s.text;
            int mine = 0;
            for (const QJsonValue &v : c.value(u"steps"_s).toArray()) {
                const QJsonObject step = v.toObject();
                const Review::Split sp = Review::split(t);
                QStringList lines = sp.body.split(u'\n');
                const int line = step.value(u"line"_s).toInt();
                if (step.contains(u"doc"_s)) {
                    QVERIFY(insertAt(s.docId, step.value(u"doc"_s).toArray().at(0).toInt(), step.value(u"doc"_s).toArray().at(1).toString(), step.value(u"suggest"_s).toBool()));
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
                    const QString id = idRe.match(sp.body).captured(1);
                    if (const auto r = Review::apply(t, QJsonObject{{u"type"_s, step.contains(u"accept"_s) ? u"accept"_s : u"reject"_s}, {u"id"_s, id}})) {
                        t = *r;
                    }
                } else {
                    const SyncResult r = syncNote(t, m_api);
                    QVERIFY2(r.ok && r.error.message.isEmpty(), qPrintable(r.error.message));
                    t = r.text;
                    const QJsonArray want = step.value(u"sync"_s).toArray();
                    QCOMPARE(plain(Review::split(t).body), plain(want.at(0).toString()));
                    QCOMPARE(paragraphs(s.docId).join(u'\n') + u'\n', want.at(1).toString());
                }
            }
        }
    }
};

QTEST_GUILESS_MAIN(GDocsLiveTest)
#include "gdocslivetest.moc"
