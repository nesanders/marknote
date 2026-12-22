// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocspicturefiles.h"

#include "notemetadata/imagelinks.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include <QRegularExpression>

using namespace Qt::Literals::StringLiterals;

namespace GDocs
{
namespace
{
const auto Title = u"Marknote pictures (temporary)"_s;
const QJsonObject Temporary{{u"marknote"_s, u"temporary-pictures"_s}};
constexpr qint64 MaxBytes = 2'500'000; // of one picture as it is; larger ones are made smaller
constexpr int MaxSide = 2000; // pixels, then
constexpr qsizetype MaxImport = 4'000'000; // characters in one temporary Doc

QMutex s_mutex;
QSet<QString> s_bad; // pictures Google did not take: not tried again until the app is started anew
QHash<QString, QPair<QString, QString>> s_sums; // path → (when and how large it was, its md5)
bool s_tidied = false; // looked for temporary Docs that an earlier sync left behind

bool isWeb(const QString &src)
{
    return src.startsWith(u"http://"_s, Qt::CaseInsensitive) || src.startsWith(u"https://"_s, Qt::CaseInsensitive);
}

QString md5Of(const QString &path)
{
    const QFileInfo info(path);
    const QString state = QString::number(info.lastModified().toMSecsSinceEpoch()) + u' ' + QString::number(info.size());
    {
        QMutexLocker lock(&s_mutex);
        const auto known = s_sums.constFind(path);
        if (known != s_sums.cend() && known->first == state) {
            return known->second;
        }
    }
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Md5);
    if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f)) {
        return {};
    }
    const QString sum = QString::fromLatin1(hash.result().toHex());
    QMutexLocker lock(&s_mutex);
    s_sums.insert(path, {state, sum});
    return sum;
}

QByteArray dataUrl(const QByteArray &type, const QByteArray &data)
{
    return "data:image/" + type + ";base64," + data.toBase64();
}
}

PictureFiles::PictureFiles(Api &api, const QString &noteFolder, Prepare prepare)
    : m_api(api)
    , m_folder(noteFolder)
    , m_prepare(std::move(prepare))
{
}

PictureFiles::~PictureFiles()
{
    done();
}

void PictureFiles::forgetRefused()
{
    QMutexLocker lock(&s_mutex);
    s_bad.clear();
    s_tidied = false;
}

QString PictureFiles::file(const QString &src) const
{
    static const QStringList suffixes{u"png"_s, u"jpg"_s, u"jpeg"_s, u"gif"_s, u"webp"_s, u"svg"_s, u"avif"_s, u"bmp"_s};
    if (isWeb(src) || src.startsWith(u"data:"_s, Qt::CaseInsensitive)) {
        return {};
    }
    const QFileInfo info(ImageLinks::resolve(src, m_folder));
    return info.isFile() && suffixes.contains(info.suffix().toLower()) ? info.absoluteFilePath() : QString();
}

QString PictureFiles::key(const QString &src) const
{
    const QString path = file(src);
    return path.isEmpty() ? src : md5Of(path) + u' ' + path;
}

std::optional<QString> PictureFiles::info(const QString &src)
{
    {
        const QString k = key(src);
        QMutexLocker lock(&s_mutex);
        if (s_bad.contains(k)) {
            return std::nullopt;
        }
    }
    if (isWeb(src)) {
        return QString(u""_s);
    }
    const QString path = file(src);
    return path.isEmpty() ? std::nullopt : std::optional(md5Of(path));
}

void PictureFiles::refused(const QString &src)
{
    const QString k = key(src);
    QMutexLocker lock(&s_mutex);
    s_bad.insert(k);
}

bool PictureFiles::upload(const QStringList &srcs, QHash<QString, QString> *uris, ApiError *error)
{
    QByteArray html;
    QList<int> batch;
    const auto send = [&]() {
        if (batch.isEmpty()) {
            return true;
        }
        QHash<int, QString> at;
        ApiError e;
        const auto id = m_api.importDoc(Title, "<html><body>" + html + "</body></html>", Temporary, &e);
        if (id) {
            m_temporary << *id;
            m_used = true;
            const auto doc = m_api.get(*id, &e);
            if (!doc) {
                *error = e;
                return false;
            }
            at = addressesIn(*doc);
        } else if (e.status != 400 && e.status != 403 && e.status != 413) {
            *error = e;
            return false; // try the sync again later
        } // else refused (no room on Drive, say): the text goes without them
        for (const int n : std::as_const(batch)) {
            if (at.contains(n)) {
                uris->insert(srcs.at(n), at.value(n));
            } else {
                refused(srcs.at(n));
            }
        }
        html.clear();
        batch.clear();
        return true;
    };
    for (int n = 0; n < srcs.size(); ++n) {
        const QString &src = srcs.at(n);
        if (!info(src)) {
            continue;
        }
        const QByteArray url = isWeb(src) ? src.toHtmlEscaped().toUtf8() : m_prepare(file(src));
        if (url.isEmpty()) {
            refused(src);
            continue;
        }
        if (html.size() + url.size() > MaxImport && !send()) {
            return false;
        }
        html += "<p>picture " + QByteArray::number(n) + "</p><p><img src=\"" + url + "\"></p>";
        batch << n;
    }
    return send();
}

void PictureFiles::done()
{
    // Not worth failing a sync for: one that stays behind goes the next time.
    bool left = false;
    for (const QString &id : std::exchange(m_temporary, {})) {
        left = !m_api.deleteForever(id) || left;
    }
    if (!std::exchange(m_used, false)) {
        return;
    }
    {
        QMutexLocker lock(&s_mutex);
        if (s_tidied || left) {
            s_tidied = !left;
            return;
        }
        s_tidied = true;
    }
    for (const QString &id : m_api.oldFiles(Temporary, 3600)) {
        m_api.deleteForever(id);
    }
}

QHash<int, QString> PictureFiles::addressesIn(const QJsonObject &doc)
{
    static const QRegularExpression label(u"^picture (\\d+)$"_s);
    const QJsonObject first = doc.value(u"tabs"_s).toArray().at(0).toObject();
    const QJsonObject tab = first.contains(u"documentTab"_s) ? first.value(u"documentTab"_s).toObject() : doc;
    const QJsonObject objects = tab.value(u"inlineObjects"_s).toObject();
    QHash<int, QString> out;
    int n = -1;
    for (const QJsonValue &se : tab.value(u"body"_s).toObject().value(u"content"_s).toArray()) {
        for (const QJsonValue &ev : se.toObject().value(u"paragraph"_s).toObject().value(u"elements"_s).toArray()) {
            const QJsonObject el = ev.toObject();
            const auto m = label.match(el.value(u"textRun"_s).toObject().value(u"content"_s).toString().trimmed());
            if (m.hasMatch()) {
                n = m.captured(1).toInt();
            }
            const QString id = el.value(u"inlineObjectElement"_s).toObject().value(u"inlineObjectId"_s).toString();
            const QJsonObject o = objects.value(id).toObject().value(u"inlineObjectProperties"_s).toObject().value(u"embeddedObject"_s).toObject();
            const QString uri = o.value(u"imageProperties"_s).toObject().value(u"contentUri"_s).toString();
            // A picture Google could not read has no size.
            if (!uri.isEmpty() && o.value(u"size"_s).toObject().value(u"width"_s).toObject().value(u"magnitude"_s).toDouble() > 0) {
                out.insert(n, uri);
            }
        }
    }
    return out;
}

QByteArray PictureFiles::prepared(const QString &path)
{
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format(); // (empty: not a picture)
    if (format.isEmpty()) {
        return {};
    }
    if ((format == "png" || format == "jpeg" || format == "gif") && QFileInfo(path).size() <= MaxBytes) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? dataUrl(format, f.readAll()) : QByteArray();
    }
    QImage image = reader.read();
    if (image.isNull()) {
        return {};
    }
    if (std::max(image.width(), image.height()) > MaxSide) {
        image = image.scaled(MaxSide, MaxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    const auto as = [](const QImage &img, const char *type, int quality) {
        QBuffer out;
        out.open(QIODevice::WriteOnly);
        return img.save(&out, type, quality) ? out.data() : QByteArray();
    };
    if (format != "jpeg") {
        const QByteArray png = as(image, "PNG", -1);
        if (!png.isEmpty() && png.size() <= MaxBytes) {
            return dataUrl("png", png);
        }
        // JPEG has no transparency.
        QImage solid(image.size(), QImage::Format_RGB32);
        solid.fill(Qt::white);
        QPainter(&solid).drawImage(0, 0, image);
        image = solid;
    }
    const QByteArray jpeg = as(image, "JPEG", 88);
    return jpeg.isEmpty() ? QByteArray() : dataUrl("jpeg", jpeg);
}
}
