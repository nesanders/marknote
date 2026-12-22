// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "gdocspictures.h"

namespace GDocs
{
/**
 * Gets a note's pictures to where Google Docs can fetch them (docs/gdocs.md,
 * "Pictures"). The Docs API only takes an address, and the notebook's files are
 * private. So they go to Drive in a temporary Doc, from which Google gives each
 * an address of its own that works for half an hour; the Doc is deleted at the
 * end of the sync. Nothing is ever shared.
 *
 * Blocking, for one sync on its worker thread.
 */
class PictureFiles : public PictureSource
{
public:
    /// Makes a file into what goes to Google, a data: URL (empty: it cannot be shown).
    using Prepare = std::function<QByteArray(const QString &path)>;

    PictureFiles(Api &api, const QString &noteFolder, Prepare prepare = &PictureFiles::prepared);
    ~PictureFiles() override;

    std::optional<QString> info(const QString &src) override;
    bool upload(const QStringList &srcs, QHash<QString, QString> *uris, ApiError *error) override;
    void refused(const QString &src) override;
    void done() override;

    /// PNG, JPEG and GIF as they are; others as PNG, and large ones smaller.
    static QByteArray prepared(const QString &path);
    /// The addresses in a temporary Doc, by the number in the paragraph before each picture.
    static QHash<int, QString> addressesIn(const QJsonObject &doc);
    /// Tests: forgets which pictures Google did not take.
    static void forgetRefused();

private:
    QString file(const QString &src) const;
    QString key(const QString &src) const;

    Api &m_api;
    QString m_folder;
    Prepare m_prepare;
    QStringList m_temporary; ///< ids of the temporary Docs
    bool m_used = false;
};
}
