// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;

namespace GDocs
{
struct ApiError {
    QString message;
    int status = 0; ///< HTTP status (0: none)
    bool network = false; ///< Google not reached (offline, timeout)
    bool auth = false; ///< not signed in / sign-in expired
};

/// The Google Docs API calls the sync uses. Blocking: run it on a worker thread.
class Api
{
public:
    virtual ~Api() = default;
    virtual std::optional<QJsonObject> create(const QString &title, ApiError *error) = 0;
    virtual std::optional<QJsonObject> get(const QString &docId, ApiError *error) = 0;
    virtual std::optional<QJsonObject> batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error) = 0;

    /// @name Drive, for the pictures (docs/gdocs.md, "Pictures")
    /// @{
    /// A Google Doc made of an HTML file, in My Drive; returns its id. @p marks: properties only this app sees.
    virtual std::optional<QString> importDoc(const QString &name, const QByteArray &html, const QJsonObject &marks, ApiError *error);
    /// A Google Doc as one HTML file, with its pictures in it (Drive makes up to 10 MB).
    virtual std::optional<QByteArray> exportDoc(const QString &docId, ApiError *error);
    /// Ids of this app's files with these properties, made more than this many seconds ago.
    virtual QStringList oldFiles(const QJsonObject &marks, int seconds);
    /// Not to the trash: only for the app's own temporary files.
    virtual bool deleteForever(const QString &id);
    /// @}
};

/// The Docs API over HTTPS (https://docs.googleapis.com/v1), with the same
/// sign-in as Drive sync: drive.file covers Docs that Marknote created. The
/// Docs API must be enabled in the OAuth client's Cloud project (docs/gdocs.md).
/// Blocking (a local event loop per request): use from one worker thread.
class NetworkApi : public Api
{
public:
    using TokenProvider = std::function<QString(bool forceRefresh, QString *error)>;
    static constexpr auto DefaultBase = "https://docs.googleapis.com/v1";
    static constexpr auto DriveBase = "https://www.googleapis.com";

    explicit NetworkApi(TokenProvider tokens, const QString &base = QString::fromLatin1(DefaultBase));
    ~NetworkApi() override;

    std::optional<QJsonObject> create(const QString &title, ApiError *error) override;
    std::optional<QJsonObject> get(const QString &docId, ApiError *error) override;
    std::optional<QJsonObject> batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error) override;
    std::optional<QString> importDoc(const QString &name, const QByteArray &html, const QJsonObject &marks, ApiError *error) override;
    std::optional<QByteArray> exportDoc(const QString &docId, ApiError *error) override;
    QStringList oldFiles(const QJsonObject &marks, int seconds) override;
    bool deleteForever(const QString &id) override;

private:
    std::optional<QJsonObject> send(const QByteArray &verb, const QString &path, const QList<QPair<QString, QString>> &query, const QJsonObject *body, ApiError *error);
    std::optional<QByteArray> fetch(const QByteArray &verb, QUrl url, const QList<QPair<QString, QString>> &query, const QByteArray &payload, const QByteArray &type, ApiError *error);
    std::optional<QJsonObject> send(const QByteArray &verb, const QUrl &url, const QList<QPair<QString, QString>> &query, const QByteArray &payload, const QByteArray &type, ApiError *error);

    TokenProvider m_tokens;
    QString m_base;
    std::unique_ptr<QNetworkAccessManager> m_nam;
};

/// The friendly text for a Docs API error message (e.g. the API not enabled).
QString friendlyError(int status, const QString &message);
}
