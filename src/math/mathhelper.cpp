// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "mathhelper.h"
#include "mathrenderer.h"

#include <QFontInfo>
#include <QFontMetricsF>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTextDocumentFragment>

#include <cmath>

using namespace Qt::StringLiterals;

namespace
{
constexpr auto displayMark = "<!--math:display-->"_L1;
constexpr auto inlineMark = "<!--math:inline-->"_L1;
constexpr auto endMark = "<!--/math-->"_L1;

/// How large MathJax's letters are drawn, so that its "x" is as high as the text's (at most a third larger).
qreal scaleFor(const QFontMetricsF &metrics, qreal pixelSize)
{
    return std::clamp(metrics.xHeight() / (0.442 * pixelSize), 1.0, 1.35);
}
}

MathHelper::MathHelper(QObject *parent)
    : QObject(parent)
{
    connect(MathRenderer::instance(), &MathRenderer::ready, this, [this]() {
        ++m_revision;
        Q_EMIT revisionChanged();
    });
}

int MathHelper::revision() const
{
    return m_revision;
}

QString MathHelper::mark(const QString &html, bool display)
{
    return (display ? displayMark : inlineMark) + html + endMark;
}

bool MathHelper::hasMath(const QString &html)
{
    return html.contains(endMark);
}

QString MathHelper::renderHtml(const QString &html, const QString &fontFamily, qreal pointSize, const QColor &color, qreal devicePixelRatio)
{
    if (!hasMath(html)) {
        return html;
    }
    QFont font(fontFamily);
    font.setPointSizeF(pointSize);
    const QFontMetricsF metrics(font);
    const qreal pixelSize = QFontInfo(font).pixelSize();
    const qreal em = pixelSize * scaleFor(metrics, pixelSize);
    // Qt puts the middle of the picture at half the height of an "x" above the line.
    const qreal xHeight = std::floor(metrics.xHeight());
    const qreal dpr = devicePixelRatio > 0 ? devicePixelRatio : 1;

    static const QRegularExpression formulaRe(u"<!--math:(display|inline)-->\\${1,2}(.*?)\\${1,2}<!--/math-->(?!\\d)"_s, QRegularExpression::DotMatchesEverythingOption);
    QString out;
    qsizetype at = 0;
    for (auto it = formulaRe.globalMatch(html); it.hasNext();) {
        const auto match = it.next();
        out += QStringView(html).mid(at, match.capturedStart() - at);
        at = match.capturedEnd();
        const QString tex = QTextDocumentFragment::fromHtml(u"<pre>"_s + match.captured(2) + u"</pre>"_s).toPlainText();
        const bool display = match.captured(1) == u"display"_s;
        const auto formula = MathRenderer::instance()->formula(tex, display);
        if (!formula || formula->svg.isEmpty()) {
            // Not drawn yet, or not valid: as it is written. (Without the marks: Qt drops a space after a comment.)
            out += QStringView(html).mid(match.capturedStart() + match.captured().indexOf(u'$'), match.capturedEnd(2) - match.capturedStart(2) + (display ? 4 : 2));
            continue;
        }
        const qreal width = formula->width * em;
        const qreal below = formula->depth * em;
        const qreal above = formula->height * em - below;
        // As high as it takes for the line to be where the text's is.
        const qreal height = std::ceil(std::max(2 * above - xHeight, 2 * below + xHeight));
        const qreal top = (height + xHeight) / 2 - above;
        const auto n = [dpr](qreal v) {
            return QString::number(v * dpr, 'f', 2);
        };
        out += u"<img src=\"image://math/%1/%2/%3x%4/%5/%6x%7\" width=\"%8\" height=\"%9\" style=\"vertical-align: middle;\">"_s
                   .arg(MathRenderer::keyOf(tex, display), color.name(QColor::HexArgb).mid(1))
                   .arg(int(std::ceil(width * dpr)))
                   .arg(int(std::ceil(height * dpr)))
                   .arg(n(top), n(width), n(formula->height * em))
                   .arg(std::ceil(width))
                   .arg(height);
    }
    out += QStringView(html).mid(at);
    // A formula on its own is centred. (Qt does not centre a paragraph that begins with its picture.)
    static const QRegularExpression aloneRe(u"<p[^>]*>\\s*(<img src=\"image://math/[^>]*>)\\s*</p>"_s);
    if (html.contains(displayMark)) {
        out.replace(aloneRe, u"<div align=\"center\">&nbsp;\\1&nbsp;</div>"_s);
    }
    return out;
}

MathImageProvider::MathImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage MathImageProvider::requestImage(const QString &id, QSize *size, const QSize &)
{
    // key/colour/width x height of the picture/top/width x height of the formula in it, in pixels
    static const QRegularExpression re(u"^([0-9a-f]{40})/([0-9a-f]{8})/(\\d+)x(\\d+)/(-?[\\d.]+)/([\\d.]+)x([\\d.]+)$"_s);
    const auto match = re.match(id);
    const auto formula = match.hasMatch() ? MathRenderer::instance()->drawn(match.captured(1)) : std::nullopt;
    if (!formula) {
        return {};
    }
    QImage image(std::clamp(match.captured(3).toInt(), 1, 8192), std::clamp(match.captured(4).toInt(), 1, 8192), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const QColor color(u'#' + match.captured(2));
    QSvgRenderer renderer(QByteArray(formula->svg).replace("currentColor", color.name(QColor::HexRgb).toLatin1()));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(color.alphaF());
    renderer.render(&painter, QRectF(0, match.captured(5).toDouble(), match.captured(6).toDouble(), match.captured(7).toDouble()));
    painter.end();
    if (size) {
        *size = image.size();
    }
    return image;
}

#include "moc_mathhelper.cpp"
