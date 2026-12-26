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
#include <QSaveFile>
#include <QUrl>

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
constexpr double Px = 4.0 / 3; // pixels of HTML in a point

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

PictureFiles::PictureFiles(Api &api, const QString &noteFolder, const QString &noteName, const QString &notebook, Prepare prepare)
    : m_api(api)
    , m_folder(noteFolder)
    , m_noteName(noteName)
    , m_notebook(QFileInfo(notebook.isEmpty() ? noteFolder : notebook).canonicalFilePath())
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
    if (!info.isFile() || !suffixes.contains(info.suffix().toLower()) || !ImageLinks::isInside(info.canonicalFilePath(), m_notebook)) {
        return {};
    }
    return info.absoluteFilePath();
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

bool PictureFiles::canReceive() const
{
    return !m_noteName.isEmpty();
}

bool PictureFiles::unreadable(const QString &docId, const QString &objectId)
{
    QMutexLocker lock(&s_mutex);
    return s_bad.contains(docId + u' ' + objectId);
}

/// Gets the Doc's pictures, once for each revision. False when Google could not be reached.
bool PictureFiles::read(const QString &docId, const QJsonObject &doc, ApiError *error)
{
    const QString at = docId + u' ' + doc.value(u"revisionId"_s).toString();
    if (m_read == at) {
        return true;
    }
    ApiError e;
    const auto html = m_api.exportDoc(docId, &e);
    // Too large, or not allowed: they stay in the Doc. Anything else: try the sync again later.
    if (!html && e.status != 400 && e.status != 403 && e.status != 404 && e.status != 413) {
        *error = e;
        return false;
    }
    m_pictures = html ? picturesIn(doc, *html) : QHash<QString, Picture>();
    m_read = at;
    return true;
}

QString PictureFiles::nameOf(const QString &docId, const QString &objectId)
{
    return QString::fromLatin1(QCryptographicHash::hash((docId + u' ' + objectId).toUtf8(), QCryptographicHash::Sha256).toHex().left(10));
}

bool PictureFiles::receive(const QString &docId,
                           const QJsonObject &doc,
                           const QStringList &ids,
                           const QStringList &known,
                           QHash<QString, ReceivedPicture> *got,
                           ApiError *error)
{
    static const QHash<QByteArray, QString> extensions{{"image/png", u"png"_s}, {"image/jpeg", u"jpg"_s}, {"image/jpg", u"jpg"_s}, {"image/gif", u"gif"_s}, {"image/webp", u"webp"_s}};
    if (!read(docId, doc, error)) {
        return false;
    }
    QHash<QByteArray, QString> seen;
    for (const QString &id : known) {
        if (m_pictures.contains(id)) {
            seen.insert(m_pictures.value(id).data, id);
        }
    }
    for (const QString &id : ids) {
        const Picture picture = m_pictures.value(id);
        const QString suffix = extensions.value(picture.type);
        const auto bad = [&]() {
            QMutexLocker lock(&s_mutex);
            s_bad.insert(docId + u' ' + id);
        };
        if (suffix.isEmpty()) {
            bad();
            continue;
        }
        if (const auto copy = seen.constFind(picture.data); copy != seen.cend()) {
            got->insert(id, ReceivedPicture{{}, {}, *copy});
            continue;
        }
        const QString name = m_noteName + u'_' + nameOf(docId, id) + u'.' + suffix;
        const QString path = m_folder + u'/' + name;
        // (It is there already when another device made it, or an earlier sync that failed.)
        if (!QFile::exists(path)) {
            QSaveFile f(path);
            if (!f.open(QIODevice::WriteOnly) || f.write(QByteArray::fromBase64(picture.data)) < 0 || !f.commit()) {
                bad();
                continue;
            }
        }
        seen.insert(picture.data, id);
        got->insert(id, ReceivedPicture{QString::fromLatin1(QUrl::toPercentEncoding(name)), md5Of(path), {}});
    }
    return true;
}

bool PictureFiles::compare(const QString &docId, const QJsonObject &doc, const QString &objectId, const QString &src, std::optional<bool> *same, ApiError *error)
{
    QFile f(file(src));
    if (f.fileName().isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return true;
    }
    if (!read(docId, doc, error)) {
        return false;
    }
    if (const auto picture = m_pictures.constFind(objectId); picture != m_pictures.cend()) {
        *same = looksSame(f.readAll(), QByteArray::fromBase64(picture->data));
    }
    return true;
}

std::optional<bool> PictureFiles::looksSame(const QByteArray &a, const QByteArray &b)
{
    constexpr int N = 32;
    const auto small = [](QByteArray data) -> QImage {
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        reader.setDecideFormatFromContent(true);
        reader.setAutoTransform(true);
        const QImage image = reader.read();
        if (image.isNull()) {
            return {};
        }
        QImage out(N, N, QImage::Format_RGB32);
        out.fill(Qt::white);
        QPainter(&out).drawImage(0, 0, image.scaled(N, N, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        return out;
    };
    const QImage x = small(a);
    const QImage y = small(b);
    if (x.isNull() || y.isNull()) {
        return std::nullopt;
    }
    for (int row = 0; row < N; ++row) {
        for (int column = 0; column < N; ++column) {
            const QRgb p = x.pixel(column, row);
            const QRgb q = y.pixel(column, row);
            if (std::max({std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q))}) >= 24) {
                return false;
            }
        }
    }
    return true;
}

QHash<QString, PictureFiles::Picture> PictureFiles::picturesIn(const QJsonObject &doc, const QByteArray &html)
{
    struct Object {
        QString id;
        double w, h;
    };
    const QJsonObject first = doc.value(u"tabs"_s).toArray().at(0).toObject();
    const QJsonObject tab = first.contains(u"documentTab"_s) ? first.value(u"documentTab"_s).toObject() : doc;
    const QJsonObject inText = tab.value(u"inlineObjects"_s).toObject();
    const QJsonObject positioned = tab.value(u"positionedObjects"_s).toObject();
    QList<Object> objects;
    const auto add = [&objects](const QString &id, const QJsonObject &properties) {
        const QJsonObject size = properties.value(u"embeddedObject"_s).toObject().value(u"size"_s).toObject();
        const double w = size.value(u"width"_s).toObject().value(u"magnitude"_s).toDouble();
        const double h = size.value(u"height"_s).toObject().value(u"magnitude"_s).toDouble();
        if (w > 0 && h > 0) {
            objects << Object{id, w * Px, h * Px};
        }
    };
    const std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &content) {
        for (const QJsonValue &sev : content) {
            const QJsonObject se = sev.toObject();
            const QJsonObject p = se.value(u"paragraph"_s).toObject();
            for (const QJsonValue &id : p.value(u"positionedObjectIds"_s).toArray()) {
                add(id.toString(), positioned.value(id.toString()).toObject().value(u"positionedObjectProperties"_s).toObject());
            }
            for (const QJsonValue &ev : p.value(u"elements"_s).toArray()) {
                const QJsonObject e = ev.toObject().value(u"inlineObjectElement"_s).toObject();
                const QString id = e.value(u"inlineObjectId"_s).toString();
                if (!id.isEmpty() && e.value(u"suggestedInsertionIds"_s).toArray().isEmpty()) {
                    add(id, inText.value(id).toObject().value(u"inlineObjectProperties"_s).toObject());
                }
            }
            for (const QJsonValue &row : se.value(u"table"_s).toObject().value(u"tableRows"_s).toArray()) {
                for (const QJsonValue &cell : row.toObject().value(u"tableCells"_s).toArray()) {
                    walk(cell.toObject().value(u"content"_s).toArray());
                }
            }
        }
    };
    for (const QJsonValue &h : tab.value(u"headers"_s).toObject()) {
        walk(h.toObject().value(u"content"_s).toArray());
    }
    walk(tab.value(u"body"_s).toObject().value(u"content"_s).toArray());
    for (const QJsonValue &f : tab.value(u"footers"_s).toObject()) {
        walk(f.toObject().value(u"content"_s).toArray());
    }

    struct Shown {
        Picture picture;
        double w, h;
    };
    QList<Shown> images;
    const auto side = [](const QByteArray &style, const QString &name) {
        const QRegularExpression re(u"(?:^|[;\\s])%1:\\s*([\\d.]+)px"_s.arg(name));
        return re.match(QString::fromUtf8(style)).captured(1).toDouble();
    };
    const auto attribute = [](const QByteArray &tag, const QByteArray &name) {
        const QByteArray start = ' ' + name + "=\"";
        const qsizetype at = tag.indexOf(start);
        const qsizetype from = at + start.size();
        return at < 0 ? QByteArray() : tag.mid(from, tag.indexOf('"', from) - from);
    };
    for (qsizetype at = html.indexOf("<img "); at >= 0; at = html.indexOf("<img ", at + 1)) {
        // (No ">" in base64, and "&gt;" in the attributes.)
        const QByteArray tag = html.mid(at, html.indexOf('>', at) - at);
        const QByteArray src = attribute(tag, "src");
        const qsizetype data = src.indexOf(";base64,");
        if (!src.startsWith("data:") || data < 0) {
            continue;
        }
        // (Around a cropped picture is a box of the size it has in the Doc.)
        const qsizetype before = at > 0 && html.at(at - 1) == '>' ? html.lastIndexOf('<', at) : -1;
        const QByteArray box = before >= 0 && html.sliced(before).startsWith("<span ") ? attribute(html.mid(before, at - before), "style") : QByteArray();
        const QByteArray style = QByteArray(box).replace(" ", "").contains("overflow:hidden") ? box : attribute(tag, "style");
        images << Shown{{src.mid(5, data - 5), src.mid(data + 8)}, side(style, u"width"_s), side(style, u"height"_s)};
    }
    QHash<QString, Picture> out;
    for (const Object &o : std::as_const(objects)) {
        const auto near = [&o](double w, double h) {
            return std::abs(w - o.w) < 0.6 && std::abs(h - o.h) < 0.6;
        };
        QStringList mine;
        for (const Object &x : std::as_const(objects)) {
            if (near(x.w, x.h)) {
                mine << x.id;
            }
        }
        QList<Picture> there;
        for (const Shown &x : std::as_const(images)) {
            if (near(x.w, x.h)) {
                there << x.picture;
            }
        }
        if (mine.size() == there.size()) {
            out.insert(o.id, there.at(mine.indexOf(o.id)));
        } else if (!there.isEmpty() && std::all_of(there.begin(), there.end(), [&](const Picture &x) {
                       return x.data == there.first().data;
                   })) {
            out.insert(o.id, there.first());
        }
    }
    return out;
}

bool PictureFiles::upload(const QStringList &srcs, QHash<QString, PictureAddress> *uris, ApiError *error)
{
    QByteArray html;
    QList<int> batch;
    const auto send = [&]() {
        if (batch.isEmpty()) {
            return true;
        }
        QHash<int, PictureAddress> at;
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

QHash<int, PictureAddress> PictureFiles::addressesIn(const QJsonObject &doc)
{
    static const QRegularExpression label(u"^picture (\\d+)$"_s);
    const QJsonObject first = doc.value(u"tabs"_s).toArray().at(0).toObject();
    const QJsonObject tab = first.contains(u"documentTab"_s) ? first.value(u"documentTab"_s).toObject() : doc;
    const QJsonObject objects = tab.value(u"inlineObjects"_s).toObject();
    QHash<int, PictureAddress> out;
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
            const auto side = [&o](const QString &name) {
                return o.value(u"size"_s).toObject().value(name).toObject().value(u"magnitude"_s).toDouble();
            };
            // A picture Google could not read has no size.
            if (!uri.isEmpty() && side(u"width"_s) > 0) {
                out.insert(n, PictureAddress{uri, side(u"width"_s), side(u"height"_s)});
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
