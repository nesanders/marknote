// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocsfake.h"

#include <QDateTime>
#include <QTimeZone>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
struct ParaAttrs {
    QString named = u"NORMAL_TEXT"_s;
    QJsonObject bullet;
    QJsonObject indentStart;
    QStringList positioned; ///< pictures with the text around them
};

struct FChar {
    QChar ch;
    int uid = 0;
    QJsonObject style;
    QStringList ins;
    QStringList del;
    ParaAttrs para; ///< for "\n" only
    QString object; ///< a picture's id
};

struct FComment {
    QString commentId;
    QList<int> anchor; ///< character uids
    QString status;
    QString quote;
    struct Post {
        QString postId, content, createTime, author, commentAction;
    };
    QList<Post> posts;
};

struct FSuggestion {
    QString status, author, time;
};

struct FakeApi::Document {
    QString id;
    QString title;
    QList<FChar> chars;
    int revision = 1;
    QList<FComment> comments;
    QList<QPair<QString, FSuggestion>> suggestions;
    QJsonObject lists;
    QMap<QString, QString> objects; ///< pictures: id → address
    QMap<QString, QSizeF> sizes; ///< of pictures put in with another size than their own

    FSuggestion *suggestion(const QString &id)
    {
        for (auto &p : suggestions) {
            if (p.first == id) {
                return &p.second;
            }
        }
        return nullptr;
    }
    int paraEnd(int i) const
    {
        int k = i;
        while (chars.at(k).ch != u'\n') {
            ++k;
        }
        return k;
    }
};

namespace
{
ApiError bad(const QString &m)
{
    return ApiError{u"Google Docs: Invalid requests: "_s + m, 400, false, false};
}

QString key(const FChar &c)
{
    return QString::fromUtf8(QJsonDocument(c.style).toJson(QJsonDocument::Compact)) + u'|' + c.ins.join(u',') + u'|' + c.del.join(u',');
}
}

FakeApi::FakeApi()
    : m_clock(QDateTime(QDate(2026, 11, 30), QTime(12, 0), QTimeZone::UTC).toMSecsSinceEpoch())
{
}

FakeApi::~FakeApi()
{
    qDeleteAll(m_docs);
}

QString FakeApi::now()
{
    m_clock += 1000;
    return QDateTime::fromMSecsSinceEpoch(m_clock, QTimeZone::UTC).toString(u"yyyy-MM-ddTHH:mm:ss'Z'"_s);
}

void FakeApi::setUser(const QString &name)
{
    QMutexLocker lock(&m_mutex);
    m_user = name;
}

QString FakeApi::user() const
{
    QMutexLocker lock(&m_mutex);
    return m_user;
}

void FakeApi::failNext(const ApiError &error)
{
    QMutexLocker lock(&m_mutex);
    m_failNext = error;
}

void FakeApi::failNextUpdate(const ApiError &error)
{
    QMutexLocker lock(&m_mutex);
    m_failNextUpdate = error;
}

QStringList FakeApi::docIds() const
{
    QMutexLocker lock(&m_mutex);
    return m_order;
}

std::optional<QJsonObject> FakeApi::create(const QString &title, ApiError *error)
{
    QMutexLocker lock(&m_mutex);
    if (m_failNext) {
        *error = *m_failNext;
        m_failNext.reset();
        return std::nullopt;
    }
    const QString id = u"doc%1x%2"_s.arg(m_docs.size() + 1).arg(++m_uid);
    auto *d = new Document{id, title, {}, 1, {}, {}, {}, {}};
    FChar nl;
    nl.ch = u'\n';
    nl.uid = ++m_uid;
    d->chars << nl;
    m_docs.insert(id, d);
    m_order << id;
    return QJsonObject{{u"documentId"_s, id}, {u"title"_s, title}};
}

std::optional<QJsonObject> FakeApi::get(const QString &docId, ApiError *error)
{
    QMutexLocker lock(&m_mutex);
    if (m_failNext) {
        *error = *m_failNext;
        m_failNext.reset();
        return std::nullopt;
    }
    if (!m_docs.contains(docId)) {
        *error = ApiError{u"Google Docs: Requested entity was not found."_s, 404, false, false};
        return std::nullopt;
    }
    return toJson(*m_docs.value(docId));
}

QJsonObject FakeApi::toJson(const Document &d) const
{
    QJsonArray content{QJsonObject{{u"startIndex"_s, 0}, {u"endIndex"_s, 1}, {u"sectionBreak"_s, QJsonObject()}}};
    int start = 0;
    for (int i = 0; i < d.chars.size(); ++i) {
        if (d.chars.at(i).ch != u'\n') {
            continue;
        }
        QJsonArray elements;
        QString runKey;
        QJsonObject run;
        QString runText;
        int runStart = 0;
        const auto flush = [&](int end) {
            if (runKey.isNull()) {
                return;
            }
            QJsonObject tr = run;
            tr.insert(u"content"_s, runText);
            elements.append(QJsonObject{{u"startIndex"_s, runStart}, {u"endIndex"_s, end}, {u"textRun"_s, tr}});
        };
        for (int k = start; k <= i; ++k) {
            const FChar &c = d.chars.at(k);
            if (!c.object.isEmpty()) {
                flush(k + 1);
                runKey = QString();
                QJsonObject o{{u"inlineObjectId"_s, c.object}, {u"textStyle"_s, c.style}};
                if (!c.ins.isEmpty()) {
                    o.insert(u"suggestedInsertionIds"_s, QJsonArray::fromStringList(c.ins));
                }
                if (!c.del.isEmpty()) {
                    o.insert(u"suggestedDeletionIds"_s, QJsonArray::fromStringList(c.del));
                }
                elements.append(QJsonObject{{u"startIndex"_s, k + 1}, {u"endIndex"_s, k + 2}, {u"inlineObjectElement"_s, o}});
                continue;
            }
            const QString kk = key(c);
            if (!runKey.isNull() && kk == runKey) {
                runText += c.ch;
                continue;
            }
            flush(k + 1);
            runKey = kk;
            runText = QString(c.ch);
            runStart = k + 1;
            run = QJsonObject{{u"textStyle"_s, c.style}};
            if (!c.ins.isEmpty()) {
                run.insert(u"suggestedInsertionIds"_s, QJsonArray::fromStringList(c.ins));
            }
            if (!c.del.isEmpty()) {
                run.insert(u"suggestedDeletionIds"_s, QJsonArray::fromStringList(c.del));
            }
        }
        flush(i + 2);
        const ParaAttrs &p = d.chars.at(i).para;
        QJsonObject style{{u"namedStyleType"_s, p.named}};
        if (!p.indentStart.isEmpty()) {
            style.insert(u"indentStart"_s, p.indentStart);
        }
        QJsonObject paragraph{{u"elements"_s, elements}, {u"paragraphStyle"_s, style}};
        if (!p.bullet.isEmpty()) {
            paragraph.insert(u"bullet"_s, p.bullet);
        }
        if (!p.positioned.isEmpty()) {
            paragraph.insert(u"positionedObjectIds"_s, QJsonArray::fromStringList(p.positioned));
        }
        content.append(QJsonObject{{u"startIndex"_s, start + 1}, {u"endIndex"_s, i + 2}, {u"paragraph"_s, paragraph}});
        start = i + 1;
    }
    QHash<int, int> pos;
    for (int i = 0; i < d.chars.size(); ++i) {
        pos.insert(d.chars.at(i).uid, i);
    }
    QJsonObject anchors;
    QJsonArray comments;
    for (const FComment &t : d.comments) {
        QList<int> at;
        for (const int u : t.anchor) {
            if (pos.contains(u)) {
                at << pos.value(u);
            }
        }
        std::sort(at.begin(), at.end());
        QJsonArray ranges;
        int rs = -1;
        int re = -1;
        for (const int i : at) {
            if (rs >= 0 && re == i + 1) {
                re = i + 2;
                continue;
            }
            if (rs >= 0) {
                ranges.append(QJsonObject{{u"startIndex"_s, rs}, {u"endIndex"_s, re}});
            }
            rs = i + 1;
            re = i + 2;
        }
        if (rs >= 0) {
            ranges.append(QJsonObject{{u"startIndex"_s, rs}, {u"endIndex"_s, re}});
        }
        const QString anchorId = u"a"_s + t.commentId;
        anchors.insert(anchorId, QJsonObject{{u"anchorId"_s, anchorId}, {u"ranges"_s, ranges}});
        const auto post = [&](const FComment::Post &p) {
            QJsonObject o{{u"postId"_s, p.postId},
                          {u"content"_s, p.content},
                          {u"createTime"_s, p.createTime},
                          {u"author"_s, QJsonObject{{u"displayName"_s, p.author}, {u"me"_s, p.author == m_me}}}};
            if (!p.commentAction.isEmpty()) {
                o.insert(u"commentAction"_s, p.commentAction);
            }
            return o;
        };
        QJsonArray replies;
        for (int k = 1; k < t.posts.size(); ++k) {
            replies.append(post(t.posts.at(k)));
        }
        comments.append(QJsonObject{{u"commentId"_s, t.commentId},
                                    {u"anchorId"_s, anchorId},
                                    {u"status"_s, t.status},
                                    {u"plainTextQuote"_s, t.quote},
                                    {u"headPost"_s, post(t.posts.first())},
                                    {u"replies"_s, replies}});
    }
    QJsonArray suggestions;
    for (const auto &[id, s] : d.suggestions) {
        suggestions.append(QJsonObject{
            {u"suggestionId"_s, id},
            {u"status"_s, s.status},
            {u"headPost"_s, QJsonObject{{u"postId"_s, QString(u"p"_s + id)}, {u"createTime"_s, s.time}, {u"author"_s, QJsonObject{{u"displayName"_s, s.author}, {u"me"_s, s.author == m_me}}}}},
            {u"replies"_s, QJsonArray()}});
    }
    QSet<QString> inText;
    for (const FChar &c : d.chars) {
        inText.insert(c.object);
    }
    QJsonObject inlineObjects;
    QJsonObject positionedObjects;
    for (auto it = d.objects.begin(); it != d.objects.end(); ++it) {
        const QSizeF size = sizeOf(d, it.key());
        const auto pt = [](double magnitude) {
            return QJsonObject{{u"magnitude"_s, magnitude}, {u"unit"_s, u"PT"_s}};
        };
        const QJsonObject properties{{u"embeddedObject"_s,
                                      QJsonObject{{u"imageProperties"_s, QJsonObject{{u"contentUri"_s, it.value()}, {u"sourceUri"_s, it.value()}}},
                                                  {u"size"_s, QJsonObject{{u"width"_s, pt(size.width())}, {u"height"_s, pt(size.height())}}}}}};
        if (inText.contains(it.key())) {
            inlineObjects.insert(it.key(), QJsonObject{{u"objectId"_s, it.key()}, {u"inlineObjectProperties"_s, properties}});
        } else {
            positionedObjects.insert(it.key(), QJsonObject{{u"objectId"_s, it.key()}, {u"positionedObjectProperties"_s, properties}});
        }
    }
    QJsonObject tab{{u"body"_s, QJsonObject{{u"content"_s, content}}}, {u"commentAnchors"_s, anchors}, {u"lists"_s, d.lists}, {u"inlineObjects"_s, inlineObjects}, {u"positionedObjects"_s, positionedObjects}};
    return QJsonObject{{u"documentId"_s, d.id},
                       {u"title"_s, d.title},
                       {u"revisionId"_s, u"r%1"_s.arg(d.revision)},
                       {u"tabs"_s, QJsonArray{QJsonObject{{u"tabProperties"_s, QJsonObject{{u"tabId"_s, u"t.0"_s}}}, {u"documentTab"_s, tab}}}},
                       {u"comments"_s, comments},
                       {u"suggestions"_s, suggestions}};
}

std::optional<QJsonObject> FakeApi::batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error)
{
    QMutexLocker lock(&m_mutex);
    if (m_failNext || m_failNextUpdate) {
        *error = m_failNext ? *m_failNext : *m_failNextUpdate;
        m_failNext.reset();
        m_failNextUpdate.reset();
        return std::nullopt;
    }
    if (!m_docs.contains(docId)) {
        *error = ApiError{u"Google Docs: Requested entity was not found."_s, 404, false, false};
        return std::nullopt;
    }
    Document &d = *m_docs.value(docId);
    const bool suggest = writeControl.value(u"writeMode"_s).toString() == u"SUGGEST"_s;
    const Document snapshot = d;
    QJsonArray replies;
    QJsonArray suggestionResponses;
    for (const QJsonValue &r : requests) {
        QJsonArray created;
        QJsonArray updated;
        const auto reply = apply(d, r.toObject(), suggest, created, updated, error);
        if (!reply) {
            d = snapshot;
            return std::nullopt;
        }
        replies.append(*reply);
        suggestionResponses.append(QJsonObject{{u"createdSuggestionIds"_s, created}, {u"updatedSummarySuggestionIds"_s, updated}});
    }
    d.revision += 1;
    return QJsonObject{{u"documentId"_s, d.id},
                       {u"replies"_s, replies},
                       {u"suggestionResponses"_s, suggestionResponses},
                       {u"writeControl"_s, QJsonObject{{u"requiredRevisionId"_s, u"r%1"_s.arg(d.revision)}}}};
}

std::optional<QJsonObject> FakeApi::apply(Document &d, const QJsonObject &r, bool suggest, QJsonArray &created, QJsonArray &updated, ApiError *error)
{
    const auto fail = [&](const ApiError &e) -> std::optional<QJsonObject> {
        *error = e;
        return std::nullopt;
    };
    const auto range = [&](const QJsonObject &rg, int *a, int *b) {
        *a = rg.value(u"startIndex"_s).toInt() - 1;
        *b = rg.value(u"endIndex"_s).toInt() - 1;
        return *a >= 0 && *b > *a && *b <= d.chars.size();
    };
    // Google makes one suggestion of touching ones by the same person: [a, b) joins the one before or after it.
    const auto suggestionFor = [&](int a, int b) {
        for (const int k : {a - 1, b}) {
            if (k < 0 || k >= d.chars.size()) {
                continue;
            }
            for (const QString &x : d.chars.at(k).ins + d.chars.at(k).del) {
                for (const auto &[id, s] : std::as_const(d.suggestions)) {
                    if (id == x && s.status == u"OPEN"_s && s.author == m_user) {
                        updated.append(id);
                        return id;
                    }
                }
            }
        }
        const QString id = u"suggest.%1"_s.arg(++m_uid);
        d.suggestions.append({id, FSuggestion{u"OPEN"_s, m_user, now()}});
        created.append(id);
        return id;
    };
    const auto fields = [](const QJsonObject &o) {
        QStringList out;
        for (const QString &f : o.value(u"fields"_s).toString().split(u',')) {
            if (!f.trimmed().isEmpty()) {
                out << f.trimmed();
            }
        }
        return out;
    };
    const auto parasIn = [&](int a, int b) {
        QList<int> out;
        for (int k = a; k < d.chars.size(); ++k) {
            if (d.chars.at(k).ch == u'\n') {
                out << k;
                if (k >= b - 1) {
                    break;
                }
            }
        }
        return out;
    };
    int a = 0;
    int b = 0;
    if (r.contains(u"insertText"_s)) {
        const QJsonObject it = r.value(u"insertText"_s).toObject();
        const int i = it.value(u"location"_s).toObject().value(u"index"_s).toInt() - 1;
        if (!(i >= 0 && i < d.chars.size())) {
            return fail(bad(u"insert index %1 out of bounds"_s.arg(i + 1)));
        }
        // The style of the character before, or (at a paragraph's start) of its first one.
        QJsonObject style;
        if (i > 0 && d.chars.at(i - 1).ch != u'\n') {
            style = d.chars.at(i - 1).style;
        } else if (i > 0 && d.chars.at(i).ch != u'\n') {
            style = d.chars.at(i).style;
        }
        const QString sid = suggest ? suggestionFor(i, i) : QString();
        const ParaAttrs para = d.chars.at(d.paraEnd(i)).para;
        QList<FChar> add;
        for (const QChar ch : it.value(u"text"_s).toString()) {
            FChar c;
            c.ch = ch;
            c.uid = ++m_uid;
            c.style = style;
            if (!sid.isEmpty()) {
                c.ins = {sid};
            }
            if (ch == u'\n') {
                c.para = para;
            }
            add << c;
        }
        for (int k = 0; k < add.size(); ++k) {
            d.chars.insert(i + k, add.at(k));
        }
        return QJsonObject();
    }
    if (r.contains(u"insertInlineImage"_s)) {
        const QJsonObject it = r.value(u"insertInlineImage"_s).toObject();
        const int i = it.value(u"location"_s).toObject().value(u"index"_s).toInt() - 1;
        const QString uri = it.value(u"uri"_s).toString();
        if (!(i >= 0 && i < d.chars.size())) {
            return fail(bad(u"insert index %1 out of bounds"_s.arg(i + 1)));
        }
        if (!m_images.contains(uri)) {
            return fail(bad(u"There was a problem retrieving the image. The provided image should be publicly accessible."_s));
        }
        FChar c;
        c.ch = QChar(0xFFFC);
        c.uid = ++m_uid;
        c.object = u"kix.i%1"_s.arg(++m_uid);
        if (suggest) {
            c.ins = {suggestionFor(i, i)};
        }
        d.objects.insert(c.object, uri);
        if (const QJsonObject size = it.value(u"objectSize"_s).toObject(); !size.isEmpty()) {
            const Picture own = m_images.value(uri);
            d.sizes.insert(c.object,
                           QSizeF(size.value(u"width"_s).toObject().value(u"magnitude"_s).toDouble(own.width),
                                  size.value(u"height"_s).toObject().value(u"magnitude"_s).toDouble(own.height)));
        }
        d.chars.insert(i, c);
        return QJsonObject{{u"insertInlineImage"_s, QJsonObject{{u"objectId"_s, c.object}}}};
    }
    if (r.contains(u"deleteContentRange"_s)) {
        if (!range(r.value(u"deleteContentRange"_s).toObject().value(u"range"_s).toObject(), &a, &b)) {
            return fail(bad(u"bad range"_s));
        }
        if (b >= d.chars.size()) {
            return fail(bad(u"cannot delete the last newline"_s));
        }
        if (suggest) {
            const QString sid = suggestionFor(a, b);
            for (int k = a; k < b; ++k) {
                d.chars[k].del.removeAll(sid);
                d.chars[k].del << sid;
            }
            return QJsonObject();
        }
        d.chars.remove(a, b - a);
        return QJsonObject();
    }
    if (r.contains(u"updateTextStyle"_s)) {
        const QJsonObject u = r.value(u"updateTextStyle"_s).toObject();
        if (!range(u.value(u"range"_s).toObject(), &a, &b)) {
            return fail(bad(u"bad range"_s));
        }
        const QJsonObject ts = u.value(u"textStyle"_s).toObject();
        for (int k = a; k < b; ++k) {
            for (const QString &f : fields(u)) {
                const QJsonValue v = ts.value(f);
                if (v.isUndefined() || v.isNull() || (v.isBool() && !v.toBool())) {
                    d.chars[k].style.remove(f);
                } else {
                    d.chars[k].style.insert(f, v);
                }
            }
        }
        return QJsonObject();
    }
    if (r.contains(u"updateParagraphStyle"_s)) {
        const QJsonObject u = r.value(u"updateParagraphStyle"_s).toObject();
        if (!range(u.value(u"range"_s).toObject(), &a, &b)) {
            return fail(bad(u"bad range"_s));
        }
        const QStringList fs = fields(u);
        const QJsonObject st = u.value(u"paragraphStyle"_s).toObject();
        for (const int k : parasIn(a, b)) {
            if (fs.contains(u"namedStyleType"_s)) {
                d.chars[k].para.named = st.value(u"namedStyleType"_s).toString(u"NORMAL_TEXT"_s);
            }
            if (fs.contains(u"indentStart"_s)) {
                d.chars[k].para.indentStart = st.value(u"indentStart"_s).toObject();
            }
        }
        return QJsonObject();
    }
    if (r.contains(u"createParagraphBullets"_s)) {
        const QJsonObject u = r.value(u"createParagraphBullets"_s).toObject();
        if (!range(u.value(u"range"_s).toObject(), &a, &b)) {
            return fail(bad(u"bad range"_s));
        }
        const QString listId = u"kix.list%1"_s.arg(++m_uid);
        d.lists.insert(listId, QJsonObject{{u"listProperties"_s, QJsonObject{{u"preset"_s, u.value(u"bulletPreset"_s)}}}});
        int k = a;
        int end = b;
        while (k < end && k < d.chars.size()) {
            const int ps = k;
            int tabs = 0;
            while (ps + tabs < d.chars.size() && d.chars.at(ps + tabs).ch == u'\t') {
                ++tabs;
            }
            if (tabs) {
                d.chars.remove(ps, tabs);
                end -= tabs;
            }
            int e = ps;
            while (d.chars.at(e).ch != u'\n') {
                ++e;
            }
            d.chars[e].para.bullet = QJsonObject{{u"listId"_s, listId}, {u"nestingLevel"_s, tabs}};
            k = e + 1;
        }
        return QJsonObject();
    }
    if (r.contains(u"deleteParagraphBullets"_s)) {
        if (!range(r.value(u"deleteParagraphBullets"_s).toObject().value(u"range"_s).toObject(), &a, &b)) {
            return fail(bad(u"bad range"_s));
        }
        for (const int k : parasIn(a, b)) {
            d.chars[k].para.bullet = QJsonObject();
        }
        return QJsonObject();
    }
    if (r.contains(u"insertComment"_s)) {
        const QJsonObject u = r.value(u"insertComment"_s).toObject();
        if (!range(u.value(u"range"_s).toObject(), &a, &b)) {
            return fail(bad(u"bad range"_s));
        }
        FComment t;
        t.commentId = u"AAAB%1"_s.arg(++m_uid);
        t.status = u"OPEN"_s;
        for (int k = a; k < b; ++k) {
            t.anchor << d.chars.at(k).uid;
            t.quote += d.chars.at(k).ch;
        }
        t.posts << FComment::Post{u"kix.p%1"_s.arg(++m_uid), u.value(u"content"_s).toString(), now(), m_user, {}};
        if (t.posts.first().content.isEmpty()) {
            return fail(bad(u"empty comment"_s));
        }
        d.comments << t;
        return QJsonObject{{u"insertComment"_s, QJsonObject{{u"commentThread"_s, QJsonObject{{u"commentId"_s, t.commentId}, {u"headPost"_s, QJsonObject{{u"postId"_s, t.posts.first().postId}}}}}}}};
    }
    if (r.contains(u"addCommentReply"_s)) {
        const QJsonObject u = r.value(u"addCommentReply"_s).toObject();
        FComment *t = nullptr;
        for (FComment &c : d.comments) {
            if (c.commentId == u.value(u"commentId"_s).toString()) {
                t = &c;
            }
        }
        if (!t) {
            return fail(bad(u"no such comment"_s));
        }
        const QJsonObject p = u.value(u"post"_s).toObject();
        const QString action = p.value(u"commentAction"_s).toString();
        FComment::Post post{u"kix.p%1"_s.arg(++m_uid), p.value(u"content"_s).toString(), now(), m_user, action};
        if (action == u"RESOLVE"_s) {
            t->status = u"RESOLVED"_s;
        }
        if (action == u"REOPEN"_s) {
            t->status = u"OPEN"_s;
        }
        t->posts << post;
        return QJsonObject{{u"addCommentReply"_s, QJsonObject{{u"post"_s, QJsonObject{{u"postId"_s, post.postId}}}}}};
    }
    if (r.contains(u"deleteComment"_s)) {
        const QString id = r.value(u"deleteComment"_s).toObject().value(u"commentId"_s).toString();
        for (int i = 0; i < d.comments.size(); ++i) {
            if (d.comments.at(i).commentId != id) {
                continue;
            }
            if (d.comments.at(i).posts.first().author != m_user) {
                return fail(ApiError{u"Google Docs: The caller is not the author of the comment."_s, 400, false, false});
            }
            d.comments.removeAt(i);
            return QJsonObject();
        }
        return fail(bad(u"no such comment"_s));
    }
    if (r.contains(u"acceptSuggestion"_s) || r.contains(u"rejectSuggestion"_s)) {
        const bool accept = r.contains(u"acceptSuggestion"_s);
        const QString id = r.value(accept ? u"acceptSuggestion"_s : u"rejectSuggestion"_s).toObject().value(u"suggestionId"_s).toString();
        FSuggestion *s = d.suggestion(id);
        if (!s || s->status != u"OPEN"_s) {
            return fail(bad(u"no open suggestion "_s + id));
        }
        QList<FChar> kept;
        for (FChar c : std::as_const(d.chars)) {
            if (c.ins.contains(id)) {
                c.ins.removeAll(id);
                if (accept) {
                    kept << c;
                }
                continue;
            }
            if (c.del.contains(id)) {
                c.del.removeAll(id);
                if (!accept) {
                    kept << c;
                }
                continue;
            }
            kept << c;
        }
        d.chars = kept;
        s->status = accept ? u"ACCEPTED"_s : u"REJECTED"_s;
        return QJsonObject();
    }
    return fail(bad(u"unsupported request "_s + r.keys().value(0)));
}

std::optional<QJsonObject> FakeApi::batchUpdateAs(const QString &user, const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl)
{
    const QString was = this->user();
    setUser(user);
    ApiError e;
    auto r = batchUpdate(docId, requests, writeControl, &e);
    setUser(was);
    return r;
}

int FakeApi::indexOf(const QString &docId, const QString &find, int nth) const
{
    const QString t = text(docId);
    int i = -1;
    for (int k = 0; k <= nth; ++k) {
        i = t.indexOf(find, i + 1);
        if (i < 0) {
            return -1;
        }
    }
    return i + 1;
}

QString FakeApi::text(const QString &docId) const
{
    QMutexLocker lock(&m_mutex);
    QString out;
    if (const Document *d = m_docs.value(docId)) {
        for (const FChar &c : d->chars) {
            out += c.ch;
        }
    }
    return out;
}

QString FakeApi::committedText(const QString &docId) const
{
    QMutexLocker lock(&m_mutex);
    QString out;
    if (const Document *d = m_docs.value(docId)) {
        for (const FChar &c : d->chars) {
            if (c.ins.isEmpty()) {
                out += c.ch;
            }
        }
    }
    return out;
}

void FakeApi::addImage(const QString &uri, const QString &src, double width, double height)
{
    QMutexLocker lock(&m_mutex);
    m_images.insert(uri, Picture{src, width, height});
}

std::optional<QString> FakeApi::importDoc(const QString &name, const QByteArray &html, const QJsonObject &marks, ApiError *error)
{
    Q_UNUSED(marks)
    static const QRegularExpression paragraphs(u"<p>(.*?)</p>"_s, QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression image(u"<img src=\"([^\"]*)\""_s);
    static const QRegularExpression taken(u"^(https?:|data:image/(png|jpeg|gif);)"_s);
    const auto created = create(name, error);
    if (!created) {
        return std::nullopt;
    }
    const QString id = created->value(u"documentId"_s).toString();
    QMutexLocker lock(&m_mutex);
    Document &d = *m_docs.value(id);
    FChar last = d.chars.takeLast();
    auto it = paragraphs.globalMatch(QString::fromUtf8(html));
    while (it.hasNext()) {
        const QString content = it.next().captured(1);
        const auto img = image.match(content);
        if (!img.hasMatch()) {
            for (const QChar ch : content) {
                FChar c;
                c.ch = ch;
                c.uid = ++m_uid;
                d.chars << c;
            }
        } else if (taken.match(img.captured(1)).hasMatch()) {
            const QString uri = u"https://images.example/%1"_s.arg(++m_uid);
            // (A PNG file says how large it is.)
            const QByteArray data = QByteArray::fromBase64(img.captured(1).section(u"base64,"_s, 1).left(32).toLatin1());
            const bool png = data.startsWith("\x89PNG") && data.size() == 24;
            const auto side = [&](int at) {
                return qFromBigEndian<quint32>(data.constData() + at) * 0.75;
            };
            m_images.insert(uri, Picture{img.captured(1), png ? side(16) : 90, png ? side(20) : 60});
            FChar c;
            c.ch = QChar(0xFFFC);
            c.uid = ++m_uid;
            c.object = u"i.%1"_s.arg(m_uid);
            d.objects.insert(c.object, uri);
            d.chars << c;
        }
        FChar end = last;
        end.uid = ++m_uid;
        d.chars << end;
    }
    d.chars << last;
    return id;
}

QSizeF FakeApi::sizeOf(const Document &d, const QString &objectId) const
{
    const Picture picture = m_images.value(d.objects.value(objectId));
    return d.sizes.value(objectId, QSizeF(picture.width, picture.height));
}

std::optional<QByteArray> FakeApi::exportDoc(const QString &docId, ApiError *error)
{
    QMutexLocker lock(&m_mutex);
    const Document *d = m_docs.value(docId);
    if (!d) {
        *error = ApiError{u"Google Drive: File not found"_s, 404, false, false};
        return std::nullopt;
    }
    const auto image = [&](const QString &id) {
        const QString src = m_images.value(d->objects.value(id)).src;
        const QString data = src.startsWith(u"data:"_s) ? src : u"data:image/png;base64,"_s + QString::fromLatin1(src.toUtf8().toBase64());
        const QSizeF size = sizeOf(*d, id) * 4 / 3;
        const QString style = u"width: %1px; height: %2px;"_s.arg(size.width(), 0, 'f', 2).arg(size.height(), 0, 'f', 2);
        return u"<span style=\"overflow: hidden; display: inline-block; border: 0.00px solid #000000; %1\"><img alt=\"\" src=\"%2\" style=\"%1\" title=\"\"></span>"_s.arg(style, data);
    };
    QString html;
    QString line;
    for (const FChar &c : d->chars) {
        if (c.ch == u'\n') {
            html += u"<p>"_s;
            for (const QString &id : c.para.positioned) {
                html += image(id);
            }
            html += line + u"</p>"_s;
            line.clear();
        } else if (c.ins.isEmpty()) {
            line += c.object.isEmpty() ? QString(c.ch).toHtmlEscaped() : image(c.object);
        }
    }
    return QString(u"<html><body>"_s + html + u"</body></html>"_s).toUtf8();
}

void FakeApi::copyPicture(const QString &docId, const QString &objectId, int index)
{
    QMutexLocker lock(&m_mutex);
    Document &d = *m_docs.value(docId);
    FChar c;
    c.ch = QChar(0xFFFC);
    c.uid = ++m_uid;
    c.object = u"kix.i%1"_s.arg(++m_uid);
    d.objects.insert(c.object, d.objects.value(objectId));
    if (d.sizes.contains(objectId)) {
        d.sizes.insert(c.object, d.sizes.value(objectId));
    }
    d.chars.insert(index - 1, c);
    d.revision += 1;
}

QString FakeApi::sourceOf(const QString &docId, const QString &objectId) const
{
    QMutexLocker lock(&m_mutex);
    const Document *d = m_docs.value(docId);
    return d ? m_images.value(d->objects.value(objectId)).src : QString();
}

bool FakeApi::deleteForever(const QString &id)
{
    QMutexLocker lock(&m_mutex);
    delete m_docs.take(id);
    m_order.removeAll(id);
    return true;
}

QStringList FakeApi::pictures(const QString &docId) const
{
    QMutexLocker lock(&m_mutex);
    QStringList out;
    if (const Document *d = m_docs.value(docId)) {
        for (const FChar &c : d->chars) {
            if (!c.object.isEmpty()) {
                out << c.object;
            }
        }
    }
    return out;
}

QString FakeApi::described(const QString &docId) const
{
    QMutexLocker lock(&m_mutex);
    QString out;
    if (const Document *d = m_docs.value(docId)) {
        for (const FChar &c : d->chars) {
            out += c.object.isEmpty() ? QString(c.ch) : u'<' + m_images.value(d->objects.value(c.object)).src + u'>';
        }
    }
    return out;
}

void FakeApi::wrapText(const QString &docId, const QString &objectId)
{
    QMutexLocker lock(&m_mutex);
    Document &d = *m_docs.value(docId);
    for (int i = 0; i < d.chars.size(); ++i) {
        if (d.chars.at(i).object == objectId) {
            d.chars[d.paraEnd(i)].para.positioned << objectId;
            d.chars.removeAt(i);
            break;
        }
    }
    d.revision += 1;
}

void FakeApi::movePicture(const QString &docId, const QString &objectId, const QString &find)
{
    FChar c;
    {
        QMutexLocker lock(&m_mutex);
        Document &d = *m_docs.value(docId);
        for (int i = 0; i < d.chars.size(); ++i) {
            if (d.chars.at(i).object == objectId) {
                c = d.chars.takeAt(i);
                break;
            }
        }
    }
    const int at = indexOf(docId, find);
    QMutexLocker lock(&m_mutex);
    Document &d = *m_docs.value(docId);
    c.object = u"kix.i%1"_s.arg(++m_uid);
    d.objects.insert(c.object, d.objects.take(objectId));
    if (d.sizes.contains(objectId)) {
        d.sizes.insert(c.object, d.sizes.take(objectId));
    }
    d.chars.insert(at - 1, c);
    d.revision += 1;
}
}
