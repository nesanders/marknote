// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "gdocsapi.h"

#include <QList>
#include <QMap>
#include <QMutex>

/// An in-memory Google Docs API, for tests (and, behind MARKNOTE_FAKE_GDOCS,
/// for trying the UI without a Google account). A port of
/// web/src/gdocs/fakedocs.js. Thread safe.
namespace GDocs
{
class FakeApi : public Api
{
public:
    FakeApi();
    ~FakeApi() override;

    std::optional<QJsonObject> create(const QString &title, ApiError *error) override;
    std::optional<QJsonObject> get(const QString &docId, ApiError *error) override;
    std::optional<QJsonObject> batchUpdate(const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl, ApiError *error) override;

    /// Whose requests these are (suggestions and posts carry the name).
    void setUser(const QString &name);
    QString user() const;
    /// Calls batchUpdate as another user.
    std::optional<QJsonObject> batchUpdateAs(const QString &user, const QString &docId, const QJsonArray &requests, const QJsonObject &writeControl = {});
    /// Document index (+1) of the nth occurrence of find in the body text (suggested insertions included).
    int indexOf(const QString &docId, const QString &find, int nth = 0) const;
    QString text(const QString &docId) const;
    QString committedText(const QString &docId) const;
    QStringList docIds() const;
    /// Fails the next call with this error.
    void failNext(const ApiError &error);
    /// Fails the next batchUpdate (reads still work).
    void failNextUpdate(const ApiError &error);

    struct Document;

private:
    QJsonObject toJson(const Document &d) const;
    std::optional<QJsonObject> apply(Document &d, const QJsonObject &r, bool suggest, QJsonArray &created, QJsonArray &updated, ApiError *error);
    QString now();

    mutable QMutex m_mutex;
    QMap<QString, Document *> m_docs;
    QStringList m_order;
    QString m_user = QStringLiteral("Me");
    QString m_me = QStringLiteral("Me");
    qint64 m_clock;
    int m_uid = 0;
    std::optional<ApiError> m_failNext;
    std::optional<ApiError> m_failNextUpdate;
};
}
