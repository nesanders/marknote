// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "gdocsapi.h"
#include "gdocsproject.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace GDocs
{
/// Where Google can fetch a picture, and how large it is there (points; 0: not known).
struct PictureAddress {
    QString uri;
    double width = 0;
    double height = 0;
};

/// A picture of the Doc as a file of the note, or another copy of one the note has.
struct ReceivedPicture {
    QString src;
    QString md5;
    QString same; ///< the object it is a copy of
};

/// Where a sync gets the note's pictures from (gdocspicturefiles.h, or a test's).
class PictureSource
{
public:
    virtual ~PictureSource() = default;
    /// The checksum of an image's file (empty: not known, as for a web address), or nothing when it cannot be sent.
    virtual std::optional<QString> info(const QString &src) = 0;
    /// Gets the images to where Google can fetch them; those it cannot take are left out of @p uris.
    /// False (and @p error) when Google could not be reached.
    virtual bool upload(const QStringList &srcs, QHash<QString, PictureAddress> *uris, ApiError *error) = 0;
    /// The Docs API did not take this one.
    virtual void refused(const QString &src)
    {
        Q_UNUSED(src)
    }
    /// Whether receive() can make files.
    virtual bool canReceive() const
    {
        return false;
    }
    /// Whether receive() did not get this object of a Doc before.
    virtual bool unreadable(const QString &docId, const QString &objectId)
    {
        Q_UNUSED(docId)
        Q_UNUSED(objectId)
        return false;
    }
    /// Makes files of pictures in the Doc (@p ids), but not of copies of @p known ones; those it cannot
    /// read are left out of @p got. False (and @p error) when Google could not be reached.
    virtual bool receive(const QString &docId, const QJsonObject &doc, const QStringList &ids, const QStringList &known, QHash<QString, ReceivedPicture> *got, ApiError *error)
    {
        Q_UNUSED(docId)
        Q_UNUSED(doc)
        Q_UNUSED(ids)
        Q_UNUSED(known)
        Q_UNUSED(got)
        Q_UNUSED(error)
        return true;
    }
    /// Whether an object of the Doc shows this file (@p same stays empty when it cannot tell).
    /// False (and @p error) when Google could not be reached.
    virtual bool compare(const QString &docId, const QJsonObject &doc, const QString &objectId, const QString &src, std::optional<bool> *same, ApiError *error)
    {
        Q_UNUSED(docId)
        Q_UNUSED(doc)
        Q_UNUSED(objectId)
        Q_UNUSED(src)
        Q_UNUSED(same)
        Q_UNUSED(error)
        return true;
    }
    /// The sync is over.
    virtual void done()
    {
    }
};

/**
 * The pictures of a linked note (docs/gdocs.md, "Pictures"; web/src/gdocs/pictures.js
 * is the same). In the texts a sync compares, each picture is one character of the
 * private use area, the same one in the note and in the Doc, so that it is merged
 * like text. Which one stands for which picture is kept in the link.
 */
class Pictures
{
public:
    Pictures(const QJsonObject &link, PictureSource *source, std::function<QString()> now);

    /// What project() takes.
    const PictureChars &chars() const
    {
        return m_chars;
    }
    /// The character of a Doc's object (null for one the note does not have).
    QChar charOf(const QString &objectId) const;
    /**
     * Finds the pictures in the Doc as it is at the start of a sync. One moved
     * there (cut and pasted, or taken out of the text) is another object that
     * looks the same: it stays the note's picture rather than being deleted.
     * False (and @p error) when Google could not be reached.
     */
    bool find(const QJsonObject &doc, ApiError *error);
    /// Gives the note's pictures their characters. A picture that changed since it was sent gets a new one: it replaces the old.
    void assign(const QString &body, const QStringList &texts);
    /// A text without the pictures the Doc has beside its text.
    QString running(const QString &text) const;
    /// The Markdown of the picture a character stands for (null: none).
    QString markdown(QChar ch) const;
    /// Has the pictures in a text ready to go into the Doc.
    enum class Upload {
        Ready,
        Missing, ///< some cannot be sent: the note's text is to be made anew, with their descriptions
        Failed, ///< Google could not be reached
    };
    Upload upload(const QString &text, ApiError *error);
    /// Makes files of the pictures that came into the note from the Doc, and puts their links in @p body.
    /// Missing: some are none (they stay in the Doc, or are another copy of one the note has), and the
    /// note's text is to be made anew.
    Upload receive(const QJsonObject &doc, QString &body, ApiError *error);
    /// The requests putting a text with pictures at an index of the Doc: the last piece first, as each goes in at the same place.
    void insert(QJsonArray &requests, int index, const QString &text) const;
    /// Notes which objects the requests made.
    void sent(const QJsonArray &requests, const QJsonObject &answer);
    /// Google refused these requests. True when it may be for their pictures: they go as their descriptions then.
    bool refused(const QJsonArray &requests);
    /// Puts what the link keeps in it, given the Doc as it is at the end (nullptr: not known).
    void keep(QJsonObject &link, const QJsonObject *doc) const;

private:
    struct Entry {
        QString src;
        QString alt;
        QString title;
        QStringList md5;
        QStringList objects;
        double ratio = 0;
        QString gone;
        bool fresh = false; ///< added in the Doc, and no file of the note yet
    };
    QChar free(const QStringList &texts) const;
    void fail(const QList<QChar> &chars);
    QChar sentAs(const QJsonObject &request) const;
    QJsonObject sizeOf(QChar ch) const;

    QString m_docId;
    PictureSource *m_source;
    std::function<QString()> m_now;
    QMap<QChar, Entry> m_entries;
    QStringList m_others; ///< pictures only the Doc has
    PictureChars m_chars;
    QSet<QChar> m_around; ///< pictures the Doc has beside its text
    QStringList m_fresh; ///< ids of pictures added in the Doc that can come into the note
    QMap<QChar, PictureAddress> m_uris;
    QSet<QString> m_rows; ///< sources of pictures that are only in rows of tables
    QSet<QString> m_failed; ///< sources that could not be sent
};
}
