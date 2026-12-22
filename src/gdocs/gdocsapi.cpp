// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocsapi.h"
#include "gdocsdoc.h"

#include <QEventLoop>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QRandomGenerator>
#include <QUrlQuery>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
QString friendlyError(int status, const QString &message)
{
    static const QRegularExpression disabled(u"has not been used|is disabled|SERVICE_DISABLED"_s, QRegularExpression::CaseInsensitiveOption);
    if (status == 403 && disabled.match(message).hasMatch()) {
        return u"Google Docs: the Google Docs API is not enabled in your Google Cloud project. Enable it in the Cloud console (APIs & Services › Library › Google Docs API), then try again."_s;
    }
    return u"Google Docs: "_s + message;
}

NetworkApi::NetworkApi(TokenProvider tokens, const QString &base)
    : m_tokens(std::move(tokens))
    , m_base(base)
{
}

NetworkApi::~NetworkApi() = default;

std::optional<QString> Api::importDoc(const QString &, const QByteArray &, const QJsonObject &, ApiError *error)
{
    *error = ApiError{u"Google Drive: not available"_s, 403, false, false};
    return std::nullopt;
}

std::optional<QByteArray> Api::exportDoc(const QString &, ApiError *error)
{
    *error = ApiError{u"Google Drive: not available"_s, 403, false, false};
    return std::nullopt;
}

QStringList Api::oldFiles(const QJsonObject &, int)
{
    return {};
}

bool Api::deleteForever(const QString &)
{
    return false;
}

std::optional<QJsonObject> NetworkApi::send(const QByteArray &verb, const QString &path, const QList<QPair<QString, QString>> &query, const QJsonObject *body, ApiError *error)
{
    const QByteArray payload = body ? QJsonDocument(*body).toJson(QJsonDocument::Compact) : QByteArray();
    return send(verb, QUrl(m_base + path), query, payload, body ? QByteArray("application/json") : QByteArray(), error);
}

std::optional<QJsonObject>
NetworkApi::send(const QByteArray &verb, const QUrl &url, const QList<QPair<QString, QString>> &query, const QByteArray &payload, const QByteArray &type, ApiError *error)
{
    const auto data = fetch(verb, url, query, payload, type, error);
    return data ? std::optional(QJsonDocument::fromJson(*data).object()) : std::nullopt;
}

std::optional<QByteArray>
NetworkApi::fetch(const QByteArray &verb, QUrl url, const QList<QPair<QString, QString>> &query, const QByteArray &payload, const QByteArray &type, ApiError *error)
{
    if (!m_nam) {
        m_nam = std::make_unique<QNetworkAccessManager>();
    }
    if (!query.isEmpty()) {
        QUrlQuery q;
        q.setQueryItems(query);
        url.setQuery(q);
    }
    bool refreshed = false;
    for (int attempt = 0;; ++attempt) {
        QString tokenError;
        const QString token = m_tokens ? m_tokens(refreshed, &tokenError) : QString();
        if (token.isEmpty()) {
            *error = ApiError{tokenError.isEmpty() ? u"Not signed in to Google"_s : tokenError, 0, false, true};
            return std::nullopt;
        }
        QNetworkRequest request(url);
        request.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        if (!type.isEmpty()) {
            request.setHeader(QNetworkRequest::ContentTypeHeader, type);
        }
        // (Without any progress; and pictures take Google longer.)
        request.setTransferTimeout(payload.size() > 100000 ? 180000 : 60000);
        QNetworkReply *reply = m_nam->sendCustomRequest(request, verb, payload);
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = reply->readAll();
        const QNetworkReply::NetworkError netError = reply->error();
        const QString netText = reply->errorString();
        reply->deleteLater();
        if (status == 0) {
            *error = ApiError{u"Could not reach Google Docs (%1)"_s.arg(netText), 0, true, false};
            (void)netError;
            return std::nullopt;
        }
        if (status == 401 && !refreshed) {
            refreshed = true;
            continue;
        }
        if ((status == 429 || status >= 500) && attempt < 2) {
            QThread::msleep(800 * (attempt + 1));
            continue;
        }
        if (status == 401) {
            *error = ApiError{u"Google sign-in expired"_s, status, false, true};
            return std::nullopt;
        }
        if (status < 200 || status >= 300) {
            QString message = QJsonDocument::fromJson(data).object().value(u"error"_s).toObject().value(u"message"_s).toString();
            if (message.isEmpty()) {
                message = QString::number(status);
            }
            *error = ApiError{friendlyError(status, message), status, false, false};
            return std::nullopt;
        }
        return data;
    }
}

std::optional<QJsonObject> NetworkApi::create(const QString &title, ApiError *error)
{
    const QJsonObject body{{u"title"_s, title}};
    return send("POST", u"/documents"_s, {}, &body, error);
}

std::optional<QJsonObject> NetworkApi::get(const QString &docId, ApiError *error)
{
    return send("GET", u"/documents/"_s + QString::fromLatin1(QUrl::toPercentEncoding(docId)), getParams(), nullptr, error);
}

std::optional<QJsonObject> NetworkApi::batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error)
{
    QJsonObject body{{u"requests"_s, requests}};
    if (!writeControl.isEmpty()) {
        body.insert(u"writeControl"_s, writeControl);
    }
    return send("POST", u"/documents/"_s + QString::fromLatin1(QUrl::toPercentEncoding(docId)) + u":batchUpdate"_s, {}, &body, error);
}

std::optional<QString> NetworkApi::importDoc(const QString &name, const QByteArray &html, const QJsonObject &marks, ApiError *error)
{
    const QByteArray boundary = "marknote" + QByteArray::number(QRandomGenerator::global()->generate64());
    const QJsonObject metadata{{u"name"_s, name}, {u"mimeType"_s, u"application/vnd.google-apps.document"_s}, {u"appProperties"_s, marks}};
    const QByteArray body = "--" + boundary + "\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n" + QJsonDocument(metadata).toJson(QJsonDocument::Compact) + "\r\n--" + boundary
        + "\r\nContent-Type: text/html; charset=UTF-8\r\n\r\n" + html + "\r\n--" + boundary + "--\r\n";
    const auto r = send("POST",
                        QUrl(QString::fromLatin1(DriveBase) + u"/upload/drive/v3/files"_s),
                        {{u"uploadType"_s, u"multipart"_s}, {u"fields"_s, u"id"_s}},
                        body,
                        "multipart/related; boundary=" + boundary,
                        error);
    return r ? std::optional(r->value(u"id"_s).toString()) : std::nullopt;
}

std::optional<QByteArray> NetworkApi::exportDoc(const QString &docId, ApiError *error)
{
    const QUrl url(QString::fromLatin1(DriveBase) + u"/drive/v3/files/"_s + QString::fromLatin1(QUrl::toPercentEncoding(docId)) + u"/export"_s);
    return fetch("GET", url, {{u"mimeType"_s, u"text/html"_s}}, {}, {}, error);
}

QStringList NetworkApi::oldFiles(const QJsonObject &marks, int seconds)
{
    QStringList q; // (the app's own words: nothing to escape)
    for (auto it = marks.begin(); it != marks.end(); ++it) {
        q << u"appProperties has { key='%1' and value='%2' }"_s.arg(it.key(), it.value().toString());
    }
    ApiError error;
    const auto r = send("GET", QUrl(QString::fromLatin1(DriveBase) + u"/drive/v3/files"_s), {{u"q"_s, q.join(u" and "_s)}, {u"fields"_s, u"files(id,createdTime)"_s}, {u"spaces"_s, u"drive"_s}}, {}, {}, &error);
    QStringList out;
    const QDateTime before = QDateTime::currentDateTimeUtc().addSecs(-seconds);
    for (const QJsonValue &f : r.value_or(QJsonObject()).value(u"files"_s).toArray()) {
        if (QDateTime::fromString(f.toObject().value(u"createdTime"_s).toString(), Qt::ISODateWithMs) < before) {
            out << f.toObject().value(u"id"_s).toString();
        }
    }
    return out;
}

bool NetworkApi::deleteForever(const QString &id)
{
    ApiError error;
    return send("DELETE", QUrl(QString::fromLatin1(DriveBase) + u"/drive/v3/files/"_s + QString::fromLatin1(QUrl::toPercentEncoding(id))), {}, {}, {}, &error).has_value();
}
}
