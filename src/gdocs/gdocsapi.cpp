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

std::optional<QJsonObject> NetworkApi::send(const QByteArray &verb, const QString &path, const QList<QPair<QString, QString>> &query, const QJsonObject *body, ApiError *error)
{
    if (!m_nam) {
        m_nam = std::make_unique<QNetworkAccessManager>();
    }
    QUrl url(m_base + path);
    if (!query.isEmpty()) {
        QUrlQuery q;
        q.setQueryItems(query);
        url.setQuery(q);
    }
    const QByteArray payload = body ? QJsonDocument(*body).toJson(QJsonDocument::Compact) : QByteArray();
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
        if (body) {
            request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
        }
        request.setTransferTimeout(60000);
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
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        if (status == 401) {
            *error = ApiError{u"Google sign-in expired"_s, status, false, true};
            return std::nullopt;
        }
        if (status < 200 || status >= 300) {
            QString message = doc.object().value(u"error"_s).toObject().value(u"message"_s).toString();
            if (message.isEmpty()) {
                message = QString::number(status);
            }
            *error = ApiError{friendlyError(status, message), status, false, false};
            return std::nullopt;
        }
        return doc.object();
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
}
