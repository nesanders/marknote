// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "gdocsapi.h"

#include <QList>
#include <QMap>
#include <QMutex>
#include <QSizeF>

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
    /// Only the HTML's pictures, each with the paragraph before it. PNG, JPEG, GIF and web addresses, as Drive takes them.
    std::optional<QString> importDoc(const QString &name, const QByteArray &html, const QJsonObject &marks, ApiError *error) override;
    /// Only the Doc's text and pictures; suggested insertions are not in it, as there.
    std::optional<QByteArray> exportDoc(const QString &docId, ApiError *error) override;
    bool deleteForever(const QString &id) override;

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

    /// A picture that Docs can fetch at this address.
    void addImage(const QString &uri, const QString &src, double width = 90, double height = 60);
    /// Copies a picture and pastes it at an index: another object of the same picture.
    void copyPicture(const QString &docId, const QString &objectId, int index);
    /// What a picture of a Doc was made from (addImage).
    QString sourceOf(const QString &docId, const QString &objectId) const;
    /// The ids of the pictures in the text, in order.
    QStringList pictures(const QString &docId) const;
    /// The text, with its pictures as <file>.
    QString described(const QString &docId) const;
    /// Takes a picture out of the running text, as "Wrap text" does.
    void wrapText(const QString &docId, const QString &objectId);
    /// Cuts a picture and pastes it before @p find, which makes it another object.
    void movePicture(const QString &docId, const QString &objectId, const QString &find);

    /// Fails the next call with this error.
    void failNext(const ApiError &error);
    /// Fails the next batchUpdate (reads still work).
    void failNextUpdate(const ApiError &error);

    struct Document;

private:
    QJsonObject toJson(const Document &d) const;
    std::optional<QJsonObject> apply(Document &d, const QJsonObject &r, bool suggest, QJsonArray &created, QJsonArray &updated, ApiError *error);
    QString now();

    struct Picture {
        QString src;
        double width = 0;
        double height = 0;
    };
    QSizeF sizeOf(const Document &d, const QString &objectId) const;
    mutable QMutex m_mutex;
    QHash<QString, Picture> m_images; ///< address → the pictures Docs can fetch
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
