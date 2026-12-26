// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "gdocspictures.h"

namespace GDocs
{
/**
 * Gets a note's pictures to where Google Docs can fetch them, and those added in
 * a Doc into the notebook (docs/gdocs.md, "Pictures"). The Docs API only takes an address, and the notebook's files are
 * private. So they go to Drive in a temporary Doc, from which Google gives each
 * an address of its own that works for half an hour; the Doc is deleted at the
 * end of the sync. Nothing is ever shared. The other way, Drive gives the Doc as
 * an HTML file with its pictures in it.
 *
 * Blocking, for one sync on its worker thread.
 */
class PictureFiles : public PictureSource
{
public:
    /// Makes a file into what goes to Google, a data: URL (empty: it cannot be shown).
    using Prepare = std::function<QByteArray(const QString &path)>;
    struct Picture {
        QByteArray type; ///< "image/png"
        QByteArray data; ///< base64
    };

    /// @p noteName: pictures from the Doc are called after it (empty: they stay there).
    /// @p notebook: only pictures in this folder go to Google (empty: the note's folder). Others can write in
    /// the Doc, also "![](/home/…)": that must not bring them a picture from elsewhere on this computer.
    PictureFiles(Api &api, const QString &noteFolder, const QString &noteName = {}, const QString &notebook = {}, Prepare prepare = &PictureFiles::prepared);
    ~PictureFiles() override;

    std::optional<QString> info(const QString &src) override;
    bool upload(const QStringList &srcs, QHash<QString, PictureAddress> *uris, ApiError *error) override;
    void refused(const QString &src) override;
    bool canReceive() const override;
    bool unreadable(const QString &docId, const QString &objectId) override;
    bool receive(const QString &docId, const QJsonObject &doc, const QStringList &ids, const QStringList &known, QHash<QString, ReceivedPicture> *got, ApiError *error) override;
    bool compare(const QString &docId, const QJsonObject &doc, const QString &objectId, const QString &src, std::optional<bool> *same, ApiError *error) override;
    void done() override;

    /// PNG, JPEG and GIF as they are; others as PNG, and large ones smaller.
    static QByteArray prepared(const QString &path);
    /// The addresses in a temporary Doc, by the number in the paragraph before each picture.
    static QHash<int, PictureAddress> addressesIn(const QJsonObject &doc);
    /// The pictures of a Doc, by object id, in the HTML that Drive makes of it. The HTML names no objects,
    /// but has them in the Doc's order and size. Suggested ones are not in it. One that could be either of
    /// two is left out, as when a header has another one of its size.
    static QHash<QString, Picture> picturesIn(const QJsonObject &doc, const QByteArray &html);
    /// Whether two pictures show the same: Google saves them anew, so their files differ. Empty when one cannot be read.
    static std::optional<bool> looksSame(const QByteArray &a, const QByteArray &b);
    /// The name for the file of a Doc's picture, the same on every device.
    static QString nameOf(const QString &docId, const QString &objectId);
    /// Tests: forgets which pictures Google did not take.
    static void forgetRefused();

private:
    QString file(const QString &src) const;
    QString key(const QString &src) const;
    bool read(const QString &docId, const QJsonObject &doc, ApiError *error);

    Api &m_api;
    QString m_folder;
    QString m_noteName;
    QString m_notebook; ///< without symbolic links
    QString m_read; ///< the Doc and revision m_pictures are of
    QHash<QString, Picture> m_pictures;
    Prepare m_prepare;
    QStringList m_temporary; ///< ids of the temporary Docs
    bool m_used = false;
};
}
