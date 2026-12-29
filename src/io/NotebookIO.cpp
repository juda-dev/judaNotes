#include "io/NotebookIO.h"
#include "model/Beautifier.h"
#include "model/MathLayout.h"
#include "model/PlaneRenderer.h"
#include "model/TableRenderer.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTemporaryFile>
#include <poppler/qt6/poppler-qt6.h>
#include <zip.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace judanotes {

namespace {

QString backgroundToString(BackgroundKind bg) {
    switch (bg) {
        case BackgroundKind::Blank:
            return QStringLiteral("blank");
        case BackgroundKind::Grid:
            return QStringLiteral("grid");
        case BackgroundKind::Ruled:
            return QStringLiteral("ruled");
        case BackgroundKind::Isometric:
            return QStringLiteral("isometric");
    }
    return QStringLiteral("blank");
}

BackgroundKind stringToBackground(const QString& s) {
    if (s == QStringLiteral("grid")) {
        return BackgroundKind::Grid;
    }
    if (s == QStringLiteral("ruled")) {
        return BackgroundKind::Ruled;
    }
    if (s == QStringLiteral("isometric")) {
        return BackgroundKind::Isometric;
    }
    return BackgroundKind::Blank;
}

bool imageHasMeaningfulAlpha(const QImage& img) {
    if (!img.hasAlphaChannel()) {
        return false;
    }
    const QImage rgba = (img.format() == QImage::Format_RGBA8888 || img.format() == QImage::Format_ARGB32)
                            ? img
                            : img.convertToFormat(QImage::Format_ARGB32);
    const int w = rgba.width();
    const int h = rgba.height();
    for (int y = 0; y < h; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(rgba.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(line[x]) < 250) {
                return true;
            }
        }
    }
    return false;
}

QByteArray encodeImageFormat(const QImage& img, const char* fmt, int quality) {
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    QImageWriter writer(&buf, fmt);
    if (quality >= 0) {
        writer.setQuality(quality);
    }
    if (!writer.write(img)) {
        return {};
    }
    return bytes;
}

QByteArray readZipEntry(zip_t* za, const char* name) {
    zip_stat_t st;
    if (zip_stat(za, name, 0, &st) != 0 || (st.valid & ZIP_STAT_SIZE) == 0) {
        return {};
    }
    if (st.size > 256ULL * 1024ULL * 1024ULL) {
        return {};
    }
    zip_file_t* zf = zip_fopen(za, name, 0);
    if (!zf) {
        return {};
    }
    QByteArray out(static_cast<qsizetype>(st.size), Qt::Uninitialized);
    zip_uint64_t total = 0;
    while (total < st.size) {
        const zip_int64_t n = zip_fread(zf, out.data() + total, st.size - total);
        if (n <= 0) {
            break;
        }
        total += static_cast<zip_uint64_t>(n);
    }
    zip_fclose(zf);
    out.resize(static_cast<qsizetype>(total));
    return out;
}

bool addZipEntry(zip_t* za, const QByteArray& entryName, const QByteArray& payload,
                 zip_int32_t compMethod, zip_uint32_t compFlags, QString* errorOut) {
    // Allocate a persistent copy managed by libzip (freep=1).
    void* buf = std::malloc(static_cast<size_t>(std::max<qsizetype>(1, payload.size())));
    if (!buf) {
        if (errorOut) *errorOut = QStringLiteral("Memoria insuficiente al empaquetar .jdnote.");
        return false;
    }
    if (!payload.isEmpty()) {
        std::memcpy(buf, payload.constData(), static_cast<size_t>(payload.size()));
    }
    zip_source_t* src = zip_source_buffer(za, buf, static_cast<zip_uint64_t>(payload.size()), 1);
    if (!src) {
        std::free(buf);
        if (errorOut) *errorOut = QString::fromUtf8(zip_strerror(za));
        return false;
    }
    const zip_int64_t idx = zip_file_add(za, entryName.constData(), src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8);
    if (idx < 0) {
        zip_source_free(src);
        if (errorOut) *errorOut = QString::fromUtf8(zip_strerror(za));
        return false;
    }
    zip_set_file_compression(za, static_cast<zip_uint64_t>(idx), compMethod, compFlags);
    return true;
}

QImage decodeImageBase64(const QString& b64) {
    if (b64.isEmpty()) {
        return {};
    }
    QImage img;
    img.loadFromData(QByteArray::fromBase64(b64.toLatin1()));
    return img;
}

QImage decodeImageFromObj(const QJsonObject& obj,
                          const QString& assetKey,
                          const QString& legacyB64Key,
                          zip_t* za,
                          QHash<QString, QImage>& assetCache) {
    if (za && obj.contains(assetKey)) {
        const QString assetName = obj.value(assetKey).toString();
        if (!assetName.isEmpty()) {
            auto it = assetCache.constFind(assetName);
            if (it != assetCache.constEnd()) {
                return it.value();
            }
            const QByteArray bytes = readZipEntry(za, assetName.toUtf8().constData());
            QImage img;
            if (!bytes.isEmpty() && img.loadFromData(bytes)) {
                assetCache.insert(assetName, img);
                return img;
            }
        }
    }
    const QString b64 = obj.value(legacyB64Key).toString();
    if (!b64.isEmpty()) {
        return decodeImageBase64(b64);
    }
    return {};
}

bool isEffectivelyBlankPdfImage(const QImage& img) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) {
        return true;
    }
    const int stepX = std::max(1, img.width() / 32);
    const int stepY = std::max(1, img.height() / 32);
    const bool direct32 = (img.format() == QImage::Format_RGB32 ||
                           img.format() == QImage::Format_ARGB32 ||
                           img.format() == QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); y += stepY) {
        if (direct32) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); x += stepX) {
                const QRgb px = row[x];
                if (qAlpha(px) >= 16 && (qRed(px) < 245 || qGreen(px) < 245 || qBlue(px) < 245)) {
                    return false;
                }
            }
        } else {
            for (int x = 0; x < img.width(); x += stepX) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() >= 16 && (c.red() < 245 || c.green() < 245 || c.blue() < 245)) {
                    return false;
                }
            }
        }
    }
    return true;
}

QImage flattenPdfImageOpaque(const QImage& src) {
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        return {};
    }
    if (src.format() == QImage::Format_RGB32) {
        return src.copy();
    }
    QImage out(src.size(), QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter p(&out);
    p.drawImage(QPoint(0, 0), src);
    p.end();
    return out;
}

void drawPageBackgroundForPdf(QPainter& p, const Page& page) {
    const QRectF rect(0, 0, page.width, page.height);
    p.fillRect(rect, Qt::white);

    const bool fallbackValid = !page.pdfFallbackImage.isNull() && !isEffectivelyBlankPdfImage(page.pdfFallbackImage);
    if (!page.pdfSourcePath.isEmpty() && page.pdfPageIndex >= 0) {
        auto doc = Poppler::Document::load(page.pdfSourcePath);
        if (doc && !doc->isLocked() && page.pdfPageIndex < doc->numPages()) {
            doc->setRenderHint(Poppler::Document::Antialiasing);
            doc->setRenderHint(Poppler::Document::TextAntialiasing);
            auto pdfPage = doc->page(page.pdfPageIndex);
            if (pdfPage) {
                const QImage img = flattenPdfImageOpaque(pdfPage->renderToImage(150.0, 150.0));
                if (!img.isNull() && (!fallbackValid || !isEffectivelyBlankPdfImage(img))) {
                    p.drawImage(rect, img);
                    return;
                }
            }
        }
    }
    if (!page.pdfFallbackImage.isNull()) {
        p.drawImage(rect, flattenPdfImageOpaque(page.pdfFallbackImage));
        return;
    }

    const double step = std::max(8.0, page.gridSize);
    if (page.background == BackgroundKind::Grid) {
        p.setPen(QPen(QColor(214, 228, 245), 0.55));
        for (double x = step; x < page.width; x += step) {
            p.drawLine(QPointF(x, 0), QPointF(x, page.height));
        }
        for (double y = step; y < page.height; y += step) {
            p.drawLine(QPointF(0, y), QPointF(page.width, y));
        }
        p.setPen(QPen(QColor(242, 168, 178), 0.75));
        p.drawLine(QPointF(54.0, 0), QPointF(54.0, page.height));
    } else if (page.background == BackgroundKind::Ruled) {
        p.setPen(QPen(QColor(208, 224, 244), 0.65));
        for (double y = step * 2.0; y < page.height; y += step) {
            p.drawLine(QPointF(0, y), QPointF(page.width, y));
        }
        p.setPen(QPen(QColor(242, 168, 178), 0.75));
        p.drawLine(QPointF(54.0, 0), QPointF(54.0, page.height));
    } else if (page.background == BackgroundKind::Isometric) {
        p.setPen(QPen(QColor(214, 226, 240), 0.55));
        const double dx = step * std::cos(3.14159265358979323846 / 6.0);
        const double dy = step * std::sin(3.14159265358979323846 / 6.0);
        const double spanY = page.width * (dy / dx);
        for (double x = dx; x < page.width; x += dx) {
            p.drawLine(QPointF(x, 0), QPointF(x, page.height));
        }
        for (double y = -spanY; y <= page.height + spanY; y += step) {
            p.drawLine(QPointF(0, y), QPointF(page.width, y + spanY));
            p.drawLine(QPointF(0, y), QPointF(page.width, y - spanY));
        }
    }
}

void drawStrokeForPdf(QPainter& p, const Stroke& s) {
    if (s.points.isEmpty()) {
        return;
    }
    if (s.isHighlightRect && s.points.size() >= 4) {
        QColor hc = s.color;
        hc.setAlpha(115);
        QPainterPath fillPath;
        fillPath.moveTo(s.points[0].x, s.points[0].y);
        for (int i = 1; i < s.points.size(); ++i) {
            fillPath.lineTo(s.points[i].x, s.points[i].y);
        }
        fillPath.closeSubpath();
        p.fillPath(fillPath, hc);
        return;
    }
    if (s.isFillWhite && s.points.size() >= 4) {
        QPainterPath fillPath;
        fillPath.moveTo(s.points[0].x, s.points[0].y);
        for (int i = 1; i < s.points.size(); ++i) {
            fillPath.lineTo(s.points[i].x, s.points[i].y);
        }
        p.fillPath(fillPath, Qt::white);
    }

    QColor c = s.color;
    if (s.isHighlighter) {
        c.setAlpha(95);
    }
    QPen pen(c, s.baseWidth, s.isDashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);

    if (s.points.size() == 1) {
        p.save();
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        const double r = std::max(0.6, s.baseWidth * 0.55);
        p.drawEllipse(QPointF(s.points[0].x, s.points[0].y), r, r);
        p.restore();
        return;
    }

    for (int i = 0; i + 1 < s.points.size(); ++i) {
        const auto& a = s.points[i];
        const auto& b = s.points[i + 1];
        if (!s.isShape && !s.isHighlighter) {
            const float avgP = 0.5f * (a.pressure + b.pressure);
            pen.setWidthF(std::max(0.45, s.baseWidth * (0.45 + 0.95 * avgP)));
            p.setPen(pen);
        }
        p.drawLine(QPointF(a.x, a.y), QPointF(b.x, b.y));
    }
}

}  // namespace

bool NotebookIO::isZipContainer(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray hdr = f.read(4);
    return hdr.size() == 4 && hdr[0] == 'P' && hdr[1] == 'K' && hdr[2] == 0x03 && hdr[3] == 0x04;
}

QImage NotebookIO::optimizeImage(const QImage& img, int maxLongEdgePx) {
    if (img.isNull()) {
        return {};
    }
    const int cap = std::max(256, maxLongEdgePx);
    const int longEdge = std::max(img.width(), img.height());
    if (longEdge <= cap) {
        return img;
    }
    return img.scaled(cap, cap, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

bool NotebookIO::encodeOptimizedMedia(const QImage& img, QString& extOut, QByteArray& bytesOut, int maxLongEdgePx) {
    if (img.isNull()) {
        return false;
    }
    const QImage scaled = optimizeImage(img, maxLongEdgePx);
    const bool hasAlpha = imageHasMeaningfulAlpha(scaled);

    // WebP gives dramatically smaller files with visually indistinguishable quality on photos & notes.
    QByteArray webpBytes = encodeImageFormat(scaled, "WEBP", hasAlpha ? 88 : 82);
    // Keep PNG when WebP isn't available or for tiny flat diagrams where lossless PNG wins in size.
    QByteArray pngBytes;
    if (webpBytes.isEmpty() || (scaled.width() * scaled.height() <= 900 * 900)) {
        pngBytes = encodeImageFormat(scaled, "PNG", -1);
    }

    if (!webpBytes.isEmpty() && (pngBytes.isEmpty() || webpBytes.size() <= pngBytes.size())) {
        extOut = QStringLiteral("webp");
        bytesOut = std::move(webpBytes);
        return true;
    }
    if (!pngBytes.isEmpty()) {
        extOut = QStringLiteral("png");
        bytesOut = std::move(pngBytes);
        return true;
    }
    return false;
}

bool NotebookIO::saveNotebook(const QString& filePath, const Notebook& nb, QString* errorOut) {
    QJsonObject root;
    root[QStringLiteral("format")] = QStringLiteral("jdnote");
    root[QStringLiteral("version")] = 3;
    root[QStringLiteral("title")] = nb.title;

    QHash<QString, QByteArray> mediaEntries;  // "media/<hash>.<ext>" -> encoded bytes
    auto registerMedia = [&](const QImage& img, int maxEdge) -> QString {
        QString ext;
        QByteArray bytes;
        if (!encodeOptimizedMedia(img, ext, bytes, maxEdge)) {
            return {};
        }
        const QByteArray digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().left(24);
        const QString assetPath = QStringLiteral("media/%1.%2").arg(QString::fromLatin1(digest), ext);
        if (!mediaEntries.contains(assetPath)) {
            mediaEntries.insert(assetPath, std::move(bytes));
        }
        return assetPath;
    };

    QJsonArray pagesArr;
    for (const auto& pg : nb.pages) {
        QJsonObject pObj;
        pObj[QStringLiteral("background")] = backgroundToString(pg.background);
        pObj[QStringLiteral("width")] = pg.width;
        pObj[QStringLiteral("height")] = pg.height;
        pObj[QStringLiteral("gridSize")] = pg.gridSize;
        pObj[QStringLiteral("bookmarked")] = pg.bookmarked;
        pObj[QStringLiteral("bookmarkTitle")] = pg.bookmarkTitle;
        pObj[QStringLiteral("tags")] = QJsonArray::fromStringList(pg.tags);
        if (!pg.pdfSourcePath.isEmpty()) {
            pObj[QStringLiteral("pdfSourcePath")] = pg.pdfSourcePath;
            pObj[QStringLiteral("pdfPageIndex")] = pg.pdfPageIndex;
        }
        if (!pg.pdfFallbackImage.isNull()) {
            const QString asset = registerMedia(pg.pdfFallbackImage, 1650);
            if (!asset.isEmpty()) {
                pObj[QStringLiteral("pdfFallbackAsset")] = asset;
            }
        }

        QJsonArray imagesArr;
        for (const auto& im : pg.images) {
            if (im.image.isNull()) {
                continue;
            }
            const QString asset = registerMedia(im.image, 1600);
            if (asset.isEmpty()) {
                continue;
            }
            QJsonObject iObj;
            iObj[QStringLiteral("x")] = im.rect.x();
            iObj[QStringLiteral("y")] = im.rect.y();
            iObj[QStringLiteral("w")] = im.rect.width();
            iObj[QStringLiteral("h")] = im.rect.height();
            iObj[QStringLiteral("opacity")] = im.opacity;
            iObj[QStringLiteral("asset")] = asset;
            imagesArr.append(iObj);
        }
        pObj[QStringLiteral("images")] = imagesArr;

        QJsonArray strokesArr;
        for (const auto& s : pg.strokes) {
            QJsonObject sObj;
            sObj[QStringLiteral("color")] = s.color.name(QColor::HexArgb);
            sObj[QStringLiteral("baseWidth")] = s.baseWidth;
            sObj[QStringLiteral("isHighlighter")] = s.isHighlighter;
            sObj[QStringLiteral("isHighlightRect")] = s.isHighlightRect;
            sObj[QStringLiteral("isFillWhite")] = s.isFillWhite;
            sObj[QStringLiteral("isDashed")] = s.isDashed;
            sObj[QStringLiteral("isShape")] = s.isShape;
            sObj[QStringLiteral("layer")] = s.layer;

            QJsonArray ptsArr;
            for (const auto& pt : s.points) {
                QJsonArray tuple;
                tuple.append(std::round(pt.x * 100.0) / 100.0);
                tuple.append(std::round(pt.y * 100.0) / 100.0);
                tuple.append(std::round(pt.pressure * 1000.0) / 1000.0);
                ptsArr.append(tuple);
            }
            sObj[QStringLiteral("points")] = ptsArr;
            strokesArr.append(sObj);
        }
        pObj[QStringLiteral("strokes")] = strokesArr;

        QJsonArray whArr;
        for (const auto& wh : pg.wordHighlights) {
            QJsonObject wObj;
            wObj[QStringLiteral("x")] = wh.pos.x();
            wObj[QStringLiteral("y")] = wh.pos.y();
            wObj[QStringLiteral("text")] = wh.text;
            wObj[QStringLiteral("fontFamily")] = wh.fontFamily;
            wObj[QStringLiteral("fontSize")] = wh.fontSize;
            wObj[QStringLiteral("color")] = wh.color.name(QColor::HexArgb);
            wObj[QStringLiteral("thickness")] = wh.thickness;
            whArr.append(wObj);
        }
        pObj[QStringLiteral("wordHighlights")] = whArr;

        QJsonArray textsArr;
        for (const auto& t : pg.texts) {
            QJsonObject tObj;
            tObj[QStringLiteral("x")] = t.pos.x();
            tObj[QStringLiteral("y")] = t.pos.y();
            tObj[QStringLiteral("text")] = t.text;
            tObj[QStringLiteral("color")] = t.color.name(QColor::HexArgb);
            tObj[QStringLiteral("fontSize")] = t.fontSize;
            tObj[QStringLiteral("fontFamily")] = t.fontFamily;
            if (!t.colorSpans.isEmpty()) {
                QJsonArray spArr;
                for (const auto& sp : t.colorSpans) {
                    if (!sp.color.isValid() || sp.length <= 0) {
                        continue;
                    }
                    QJsonObject sObj;
                    sObj[QStringLiteral("s")] = sp.start;
                    sObj[QStringLiteral("l")] = sp.length;
                    sObj[QStringLiteral("c")] = sp.color.name(QColor::HexArgb);
                    spArr.append(sObj);
                }
                if (!spArr.isEmpty()) {
                    tObj[QStringLiteral("spans")] = spArr;
                }
            }
            if (!t.boldSpans.isEmpty()) {
                QJsonArray bArr;
                for (const auto& br : t.boldSpans) {
                    if (br.length <= 0) {
                        continue;
                    }
                    QJsonObject bObj;
                    bObj[QStringLiteral("s")] = br.start;
                    bObj[QStringLiteral("l")] = br.length;
                    bArr.append(bObj);
                }
                if (!bArr.isEmpty()) {
                    tObj[QStringLiteral("boldSpans")] = bArr;
                }
            }
            textsArr.append(tObj);
        }
        pObj[QStringLiteral("texts")] = textsArr;

        QJsonArray mathsArr;
        for (const auto& m : pg.maths) {
            QJsonObject mObj;
            mObj[QStringLiteral("x")] = m.pos.x();
            mObj[QStringLiteral("y")] = m.pos.y();
            mObj[QStringLiteral("latex")] = m.latex;
            mObj[QStringLiteral("color")] = m.color.name(QColor::HexArgb);
            mObj[QStringLiteral("fontSize")] = m.fontSize;
            mObj[QStringLiteral("fontFamily")] = m.fontFamily;
            mathsArr.append(mObj);
        }
        pObj[QStringLiteral("maths")] = mathsArr;

        auto ticksToJson = [](const QVector<PlaneTick>& ticks) {
            QJsonArray arr;
            for (const auto& tk : ticks) {
                QJsonObject to;
                to[QStringLiteral("v")] = tk.value;
                if (!tk.label.isEmpty()) {
                    to[QStringLiteral("l")] = tk.label;
                }
                arr.append(to);
            }
            return arr;
        };

        QJsonArray planesArr;
        for (const auto& pl : pg.planes) {
            QJsonObject plObj;
            plObj[QStringLiteral("ox")] = pl.originPage.x();
            plObj[QStringLiteral("oy")] = pl.originPage.y();
            plObj[QStringLiteral("ppu")] = pl.pixelsPerUnit;
            plObj[QStringLiteral("is3D")] = pl.is3D;
            plObj[QStringLiteral("showPosX")] = pl.showPosX;
            plObj[QStringLiteral("showNegX")] = pl.showNegX;
            plObj[QStringLiteral("showPosY")] = pl.showPosY;
            plObj[QStringLiteral("showNegY")] = pl.showNegY;
            plObj[QStringLiteral("showPosZ")] = pl.showPosZ;
            plObj[QStringLiteral("showNegZ")] = pl.showNegZ;
            plObj[QStringLiteral("minX")] = pl.minX;
            plObj[QStringLiteral("maxX")] = pl.maxX;
            plObj[QStringLiteral("minY")] = pl.minY;
            plObj[QStringLiteral("maxY")] = pl.maxY;
            plObj[QStringLiteral("minZ")] = pl.minZ;
            plObj[QStringLiteral("maxZ")] = pl.maxZ;
            plObj[QStringLiteral("ticksX")] = ticksToJson(pl.ticksX);
            plObj[QStringLiteral("ticksY")] = ticksToJson(pl.ticksY);
            plObj[QStringLiteral("ticksZ")] = ticksToJson(pl.ticksZ);
            plObj[QStringLiteral("showGridLines")] = pl.showGridLines;
            plObj[QStringLiteral("showOriginZero")] = pl.showOriginZero;
            plObj[QStringLiteral("axisLabelX")] = pl.axisLabelX;
            plObj[QStringLiteral("axisLabelY")] = pl.axisLabelY;
            plObj[QStringLiteral("axisLabelZ")] = pl.axisLabelZ;
            plObj[QStringLiteral("unitX")] = pl.unitX;
            plObj[QStringLiteral("unitY")] = pl.unitY;
            plObj[QStringLiteral("unitZ")] = pl.unitZ;
            plObj[QStringLiteral("appendUnitToTicks")] = pl.appendUnitToTicks;
            plObj[QStringLiteral("color")] = pl.color.name(QColor::HexArgb);
            plObj[QStringLiteral("strokeWidth")] = pl.strokeWidth;
            plObj[QStringLiteral("fontFamily")] = pl.fontFamily;
            plObj[QStringLiteral("fontSize")] = pl.fontSize;

            QJsonArray ptsArr;
            for (const auto& pt : pl.points) {
                QJsonObject po;
                po[QStringLiteral("x")] = pt.x;
                po[QStringLiteral("y")] = pt.y;
                po[QStringLiteral("z")] = pt.z;
                if (!pt.label.isEmpty()) {
                    po[QStringLiteral("label")] = pt.label;
                }
                po[QStringLiteral("color")] = pt.color.name(QColor::HexArgb);
                po[QStringLiteral("vec")] = pt.drawVectorFromOrigin;
                ptsArr.append(po);
            }
            plObj[QStringLiteral("points")] = ptsArr;
            planesArr.append(plObj);
        }
        pObj[QStringLiteral("planes")] = planesArr;

        QJsonArray tablesArr;
        for (const auto& tbl : pg.tables) {
            QJsonObject tObj;
            tObj[QStringLiteral("x")] = tbl.pos.x();
            tObj[QStringLiteral("y")] = tbl.pos.y();
            tObj[QStringLiteral("rows")] = tbl.rows;
            tObj[QStringLiteral("cols")] = tbl.cols;
            tObj[QStringLiteral("headerRow")] = tbl.headerRow;
            tObj[QStringLiteral("showOuterBorder")] = tbl.showOuterBorder;
            tObj[QStringLiteral("showInnerGrid")] = tbl.showInnerGrid;
            tObj[QStringLiteral("zebraRows")] = tbl.zebraRows;
            tObj[QStringLiteral("borderColor")] = tbl.borderColor.name(QColor::HexArgb);
            tObj[QStringLiteral("headerFillColor")] = tbl.headerFillColor.name(QColor::HexArgb);
            tObj[QStringLiteral("textColor")] = tbl.textColor.name(QColor::HexArgb);
            tObj[QStringLiteral("borderWidth")] = tbl.borderWidth;
            tObj[QStringLiteral("fontSize")] = tbl.fontSize;
            tObj[QStringLiteral("fontFamily")] = tbl.fontFamily;
            tObj[QStringLiteral("maxWidthPt")] = tbl.maxWidthPt;
            tObj[QStringLiteral("cellPadX")] = tbl.cellPadX;
            tObj[QStringLiteral("cellPadY")] = tbl.cellPadY;
            tObj[QStringLiteral("userScale")] = tbl.userScale;

            QJsonArray cellsArr;
            for (const auto& cell : tbl.cells) {
                QJsonObject co;
                co[QStringLiteral("kind")] = static_cast<int>(cell.kind);
                co[QStringLiteral("text")] = cell.text;
                if (cell.color.isValid()) {
                    co[QStringLiteral("color")] = cell.color.name(QColor::HexArgb);
                }
                if (cell.fontSize > 0.0) {
                    co[QStringLiteral("fontSize")] = cell.fontSize;
                }
                if (cell.hAlign != Qt::AlignLeft) {
                    co[QStringLiteral("hAlign")] = cell.hAlign;
                }
                if (!cell.colorSpans.isEmpty()) {
                    QJsonArray spArr;
                    for (const auto& sp : cell.colorSpans) {
                        QJsonObject so;
                        so[QStringLiteral("s")] = sp.start;
                        so[QStringLiteral("l")] = sp.length;
                        so[QStringLiteral("c")] = sp.color.name(QColor::HexArgb);
                        spArr.append(so);
                    }
                    co[QStringLiteral("spans")] = spArr;
                }
                if (!cell.boldSpans.isEmpty()) {
                    QJsonArray bArr;
                    for (const auto& br : cell.boldSpans) {
                        if (br.length <= 0) continue;
                        QJsonObject bo;
                        bo[QStringLiteral("s")] = br.start;
                        bo[QStringLiteral("l")] = br.length;
                        bArr.append(bo);
                    }
                    if (!bArr.isEmpty()) {
                        co[QStringLiteral("boldSpans")] = bArr;
                    }
                }
                if (!cell.highlightSpans.isEmpty()) {
                    QJsonArray hlArr;
                    for (const auto& hp : cell.highlightSpans) {
                        if (hp.length <= 0 || !hp.color.isValid()) continue;
                        QJsonObject ho;
                        ho[QStringLiteral("s")] = hp.start;
                        ho[QStringLiteral("l")] = hp.length;
                        ho[QStringLiteral("c")] = hp.color.name(QColor::HexArgb);
                        hlArr.append(ho);
                    }
                    if (!hlArr.isEmpty()) {
                        co[QStringLiteral("hlSpans")] = hlArr;
                    }
                }
                if (cell.mathHighlightColor.isValid()) {
                    co[QStringLiteral("mathHl")] = cell.mathHighlightColor.name(QColor::HexArgb);
                }
                cellsArr.append(co);
            }
            tObj[QStringLiteral("cells")] = cellsArr;
            tablesArr.append(tObj);
        }
        pObj[QStringLiteral("tables")] = tablesArr;
        pagesArr.append(pObj);
    }
    root[QStringLiteral("pages")] = pagesArr;

    QFileInfo fi(filePath);
    QDir().mkpath(fi.absolutePath());
    const QString tmpPath = fi.absolutePath() + QStringLiteral("/.") + fi.fileName() +
                            QStringLiteral(".tmp-%1").arg(reinterpret_cast<quintptr>(&nb), 0, 16);
    QFile::remove(tmpPath);

    int zipErr = 0;
    zip_t* za = zip_open(tmpPath.toUtf8().constData(), ZIP_CREATE | ZIP_TRUNCATE, &zipErr);
    if (!za) {
        if (errorOut) {
            zip_error_t ze;
            zip_error_init_with_code(&ze, zipErr);
            *errorOut = QString::fromUtf8(zip_error_strerror(&ze));
            zip_error_fini(&ze);
        }
        return false;
    }

    const QByteArray manifestBytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    bool ok = addZipEntry(za, "manifest.json", manifestBytes, ZIP_CM_DEFLATE, 6, errorOut);
    if (ok) {
        for (auto it = mediaEntries.constBegin(); it != mediaEntries.constEnd(); ++it) {
            if (!addZipEntry(za, it.key().toUtf8(), it.value(), ZIP_CM_STORE, 0, errorOut)) {
                ok = false;
                break;
            }
        }
    }

    if (ok) {
        if (zip_close(za) != 0) {
            if (errorOut) *errorOut = QString::fromUtf8(zip_strerror(za));
            zip_discard(za);
            QFile::remove(tmpPath);
            return false;
        }
    } else {
        zip_discard(za);
        QFile::remove(tmpPath);
        return false;
    }

    // Atomic POSIX rename replaces destination safely even if target already exists.
    if (std::rename(tmpPath.toUtf8().constData(), filePath.toUtf8().constData()) != 0) {
        QFile::remove(filePath);
        if (!QFile::rename(tmpPath, filePath)) {
            if (errorOut) *errorOut = QStringLiteral("No se pudo reemplazar el archivo destino: %1").arg(filePath);
            QFile::remove(tmpPath);
            return false;
        }
    }
    return true;
}

static bool parseNotebookJson(const QJsonObject& root,
                              const QString& filePath,
                              zip_t* za,
                              bool loadImages,
                              Notebook& nbOut) {
    Notebook nb;
    nb.title = root.value(QStringLiteral("title")).toString(QFileInfo(filePath).baseName());
    QHash<QString, QImage> assetCache;

    const QJsonArray pagesArr = root.value(QStringLiteral("pages")).toArray();
    for (const auto& pVal : pagesArr) {
        const QJsonObject pObj = pVal.toObject();
        Page pg;
        pg.background = stringToBackground(pObj.value(QStringLiteral("background")).toString());
        pg.width = pObj.value(QStringLiteral("width")).toDouble(kLetterWidthPt);
        pg.height = pObj.value(QStringLiteral("height")).toDouble(kLetterHeightPt);
        pg.gridSize = pObj.value(QStringLiteral("gridSize")).toDouble(kDefaultGridPt);
        pg.bookmarked = pObj.value(QStringLiteral("bookmarked")).toBool(false);
        pg.bookmarkTitle = pObj.value(QStringLiteral("bookmarkTitle")).toString();
        for (const auto& tagVal : pObj.value(QStringLiteral("tags")).toArray()) {
            const QString tag = tagVal.toString().trimmed();
            if (!tag.isEmpty()) {
                pg.tags.append(tag);
            }
        }
        pg.pdfSourcePath = pObj.value(QStringLiteral("pdfSourcePath")).toString();
        pg.pdfPageIndex = pObj.value(QStringLiteral("pdfPageIndex")).toInt(-1);
        if (loadImages) {
            pg.pdfFallbackImage = decodeImageFromObj(
                pObj, QStringLiteral("pdfFallbackAsset"), QStringLiteral("pdfFallbackPng"), za, assetCache);

            for (const auto& iVal : pObj.value(QStringLiteral("images")).toArray()) {
                const QJsonObject iObj = iVal.toObject();
                QImage img = decodeImageFromObj(
                    iObj, QStringLiteral("asset"), QStringLiteral("png"), za, assetCache);
                if (!img.isNull()) {
                    ImageItem im;
                    im.id = nextItemId();
                    im.rect = QRectF(iObj.value(QStringLiteral("x")).toDouble(),
                                     iObj.value(QStringLiteral("y")).toDouble(),
                                     iObj.value(QStringLiteral("w")).toDouble(120.0),
                                     iObj.value(QStringLiteral("h")).toDouble(90.0));
                    im.opacity = iObj.value(QStringLiteral("opacity")).toDouble(1.0);
                    im.image = std::move(img);
                    pg.images.push_back(std::move(im));
                }
            }
        }

        for (const auto& sVal : pObj.value(QStringLiteral("strokes")).toArray()) {
            const QJsonObject sObj = sVal.toObject();
            Stroke s;
            s.id = nextItemId();
            s.color = QColor(sObj.value(QStringLiteral("color")).toString(QStringLiteral("#ff121620")));
            s.baseWidth = sObj.value(QStringLiteral("baseWidth")).toDouble(1.65);
            s.isHighlighter = sObj.value(QStringLiteral("isHighlighter")).toBool(false);
            s.isHighlightRect = sObj.value(QStringLiteral("isHighlightRect")).toBool(false);
            s.isFillWhite = sObj.value(QStringLiteral("isFillWhite")).toBool(false);
            s.isDashed = sObj.value(QStringLiteral("isDashed")).toBool(false);
            s.isShape = sObj.value(QStringLiteral("isShape")).toBool(false);
            s.layer = sObj.value(QStringLiteral("layer")).toInt(1);

            for (const auto& ptVal : sObj.value(QStringLiteral("points")).toArray()) {
                const QJsonArray t = ptVal.toArray();
                if (t.size() >= 2) {
                    StrokePoint pt;
                    pt.x = t[0].toDouble();
                    pt.y = t[1].toDouble();
                    pt.pressure = (t.size() >= 3) ? static_cast<float>(t[2].toDouble(0.5)) : 0.5f;
                    s.points.push_back(pt);
                }
            }
            if (!s.points.isEmpty()) {
                pg.strokes.push_back(std::move(s));
            }
        }

        for (const auto& wVal : pObj.value(QStringLiteral("wordHighlights")).toArray()) {
            const QJsonObject wObj = wVal.toObject();
            WordHighlight wh;
            wh.id = nextItemId();
            wh.pos = QPointF(wObj.value(QStringLiteral("x")).toDouble(), wObj.value(QStringLiteral("y")).toDouble());
            wh.text = wObj.value(QStringLiteral("text")).toString();
            wh.fontFamily = wObj.value(QStringLiteral("fontFamily")).toString(QStringLiteral("Coming Soon"));
            wh.fontSize = wObj.value(QStringLiteral("fontSize")).toDouble(14.0);
            wh.color = QColor(wObj.value(QStringLiteral("color")).toString(QStringLiteral("#fffde047")));
            wh.thickness = wObj.value(QStringLiteral("thickness")).toDouble(9.0);
            if (!wh.text.isEmpty()) {
                pg.wordHighlights.push_back(std::move(wh));
            }
        }

        for (const auto& tVal : pObj.value(QStringLiteral("texts")).toArray()) {
            const QJsonObject tObj = tVal.toObject();
            TextItem ti;
            ti.id = nextItemId();
            ti.pos = QPointF(tObj.value(QStringLiteral("x")).toDouble(), tObj.value(QStringLiteral("y")).toDouble());
            ti.text = tObj.value(QStringLiteral("text")).toString();
            ti.color = QColor(tObj.value(QStringLiteral("color")).toString(QStringLiteral("#ff121620")));
            ti.fontSize = tObj.value(QStringLiteral("fontSize")).toDouble(14.0);
            ti.fontFamily = tObj.value(QStringLiteral("fontFamily")).toString(QStringLiteral("Coming Soon"));
            for (const auto& spVal : tObj.value(QStringLiteral("spans")).toArray()) {
                const QJsonObject spObj = spVal.toObject();
                TextColorSpan sp;
                sp.start = spObj.value(QStringLiteral("s")).toInt();
                sp.length = spObj.value(QStringLiteral("l")).toInt();
                sp.color = QColor(spObj.value(QStringLiteral("c")).toString());
                if (sp.length > 0 && sp.color.isValid()) {
                    ti.colorSpans.push_back(sp);
                }
            }
            for (const auto& bVal : tObj.value(QStringLiteral("boldSpans")).toArray()) {
                const QJsonObject bObj = bVal.toObject();
                TextRange br;
                br.start = bObj.value(QStringLiteral("s")).toInt();
                br.length = bObj.value(QStringLiteral("l")).toInt();
                if (br.length > 0) {
                    ti.boldSpans.push_back(br);
                }
            }
            if (!ti.text.isEmpty()) {
                pg.texts.push_back(std::move(ti));
            }
        }
        for (const auto& mVal : pObj.value(QStringLiteral("maths")).toArray()) {
            const QJsonObject mObj = mVal.toObject();
            MathItem mi;
            mi.id = nextItemId();
            mi.pos = QPointF(mObj.value(QStringLiteral("x")).toDouble(), mObj.value(QStringLiteral("y")).toDouble());
            mi.latex = mObj.value(QStringLiteral("latex")).toString();
            mi.color = QColor(mObj.value(QStringLiteral("color")).toString(QStringLiteral("#ff121620")));
            mi.fontSize = mObj.value(QStringLiteral("fontSize")).toDouble(18.0);
            mi.fontFamily = mObj.value(QStringLiteral("fontFamily")).toString(QStringLiteral("Coming Soon"));
            if (!mi.latex.isEmpty()) {
                pg.maths.push_back(std::move(mi));
            }
        }

        auto ticksFromJson = [](const QJsonArray& arr) {
            QVector<PlaneTick> out;
            for (const auto& tv : arr) {
                const QJsonObject to = tv.toObject();
                PlaneTick tk;
                tk.value = to.value(QStringLiteral("v")).toDouble();
                tk.label = to.value(QStringLiteral("l")).toString();
                out.push_back(std::move(tk));
            }
            return out;
        };

        for (const auto& plVal : pObj.value(QStringLiteral("planes")).toArray()) {
            const QJsonObject plObj = plVal.toObject();
            PlaneItem pl;
            pl.id = nextItemId();
            pl.originPage = QPointF(plObj.value(QStringLiteral("ox")).toDouble(306.0),
                                    plObj.value(QStringLiteral("oy")).toDouble(396.0));
            pl.pixelsPerUnit = std::clamp(plObj.value(QStringLiteral("ppu")).toDouble(13.0), 0.005, 240.0);
            pl.is3D = plObj.value(QStringLiteral("is3D")).toBool(false);
            pl.showPosX = plObj.value(QStringLiteral("showPosX")).toBool(true);
            pl.showNegX = plObj.value(QStringLiteral("showNegX")).toBool(true);
            pl.showPosY = plObj.value(QStringLiteral("showPosY")).toBool(true);
            pl.showNegY = plObj.value(QStringLiteral("showNegY")).toBool(true);
            pl.showPosZ = plObj.value(QStringLiteral("showPosZ")).toBool(true);
            pl.showNegZ = plObj.value(QStringLiteral("showNegZ")).toBool(false);
            pl.minX = plObj.value(QStringLiteral("minX")).toDouble(-5.0);
            pl.maxX = plObj.value(QStringLiteral("maxX")).toDouble(5.0);
            pl.minY = plObj.value(QStringLiteral("minY")).toDouble(-5.0);
            pl.maxY = plObj.value(QStringLiteral("maxY")).toDouble(5.0);
            pl.minZ = plObj.value(QStringLiteral("minZ")).toDouble(-4.0);
            pl.maxZ = plObj.value(QStringLiteral("maxZ")).toDouble(4.0);
            pl.ticksX = ticksFromJson(plObj.value(QStringLiteral("ticksX")).toArray());
            pl.ticksY = ticksFromJson(plObj.value(QStringLiteral("ticksY")).toArray());
            pl.ticksZ = ticksFromJson(plObj.value(QStringLiteral("ticksZ")).toArray());
            pl.showGridLines = plObj.value(QStringLiteral("showGridLines")).toBool(true);
            pl.showOriginZero = plObj.value(QStringLiteral("showOriginZero")).toBool(true);
            pl.axisLabelX = plObj.value(QStringLiteral("axisLabelX")).toString(QStringLiteral("x"));
            pl.axisLabelY = plObj.value(QStringLiteral("axisLabelY")).toString(QStringLiteral("y"));
            pl.axisLabelZ = plObj.value(QStringLiteral("axisLabelZ")).toString(QStringLiteral("z"));
            pl.unitX = plObj.value(QStringLiteral("unitX")).toString();
            pl.unitY = plObj.value(QStringLiteral("unitY")).toString();
            pl.unitZ = plObj.value(QStringLiteral("unitZ")).toString();
            pl.appendUnitToTicks = plObj.value(QStringLiteral("appendUnitToTicks")).toBool(false);
            pl.color = QColor(plObj.value(QStringLiteral("color")).toString(QStringLiteral("#ff121620")));
            pl.strokeWidth = plObj.value(QStringLiteral("strokeWidth")).toDouble(1.45);
            pl.fontFamily = plObj.value(QStringLiteral("fontFamily")).toString(QStringLiteral("Coming Soon"));
            pl.fontSize = plObj.value(QStringLiteral("fontSize")).toDouble(10.0);

            for (const auto& ptVal : plObj.value(QStringLiteral("points")).toArray()) {
                const QJsonObject po = ptVal.toObject();
                PlanePoint pt;
                pt.x = po.value(QStringLiteral("x")).toDouble();
                pt.y = po.value(QStringLiteral("y")).toDouble();
                pt.z = po.value(QStringLiteral("z")).toDouble();
                pt.label = po.value(QStringLiteral("label")).toString();
                pt.color = QColor(po.value(QStringLiteral("color")).toString(QStringLiteral("#ffc85a48")));
                pt.drawVectorFromOrigin = po.value(QStringLiteral("vec")).toBool(false);
                pl.points.push_back(std::move(pt));
            }
            pg.planes.push_back(std::move(pl));
        }

        for (const auto& tblVal : pObj.value(QStringLiteral("tables")).toArray()) {
            const QJsonObject tObj = tblVal.toObject();
            TableItem tbl;
            tbl.id = nextItemId();
            tbl.pos = QPointF(tObj.value(QStringLiteral("x")).toDouble(kLeftBindingMarginPt + 12.0),
                              tObj.value(QStringLiteral("y")).toDouble(96.0));
            tbl.rows = std::clamp(tObj.value(QStringLiteral("rows")).toInt(2), 1, 40);
            tbl.cols = std::clamp(tObj.value(QStringLiteral("cols")).toInt(2), 1, 16);
            tbl.headerRow = tObj.value(QStringLiteral("headerRow")).toBool(true);
            tbl.showOuterBorder = tObj.value(QStringLiteral("showOuterBorder")).toBool(true);
            tbl.showInnerGrid = tObj.value(QStringLiteral("showInnerGrid")).toBool(true);
            tbl.zebraRows = tObj.value(QStringLiteral("zebraRows")).toBool(false);
            tbl.borderColor = QColor(tObj.value(QStringLiteral("borderColor")).toString(QStringLiteral("#ff334155")));
            tbl.headerFillColor = QColor(tObj.value(QStringLiteral("headerFillColor")).toString(QStringLiteral("#ffbcd8c8")));
            tbl.textColor = QColor(tObj.value(QStringLiteral("textColor")).toString(QStringLiteral("#ff121620")));
            tbl.borderWidth = tObj.value(QStringLiteral("borderWidth")).toDouble(0.9);
            tbl.fontSize = tObj.value(QStringLiteral("fontSize")).toDouble(12.0);
            tbl.fontFamily = tObj.value(QStringLiteral("fontFamily")).toString(QStringLiteral("Coming Soon"));
            tbl.maxWidthPt = tObj.value(QStringLiteral("maxWidthPt")).toDouble(0.0);
            tbl.cellPadX = tObj.value(QStringLiteral("cellPadX")).toDouble(6.5);
            tbl.cellPadY = tObj.value(QStringLiteral("cellPadY")).toDouble(4.5);
            tbl.userScale = std::clamp(tObj.value(QStringLiteral("userScale")).toDouble(1.0), 0.45, 2.8);

            for (const auto& cellVal : tObj.value(QStringLiteral("cells")).toArray()) {
                const QJsonObject co = cellVal.toObject();
                TableCell cell;
                cell.kind = (co.value(QStringLiteral("kind")).toInt(0) == 1) ? TableCellKind::Math : TableCellKind::Text;
                cell.text = co.value(QStringLiteral("text")).toString();
                if (co.contains(QStringLiteral("color"))) {
                    cell.color = QColor(co.value(QStringLiteral("color")).toString());
                }
                cell.fontSize = co.value(QStringLiteral("fontSize")).toDouble(0.0);
                cell.hAlign = co.value(QStringLiteral("hAlign")).toInt(Qt::AlignLeft);
                for (const auto& spVal : co.value(QStringLiteral("spans")).toArray()) {
                    const QJsonObject so = spVal.toObject();
                    TextColorSpan sp;
                    sp.start = so.value(QStringLiteral("s")).toInt();
                    sp.length = so.value(QStringLiteral("l")).toInt();
                    sp.color = QColor(so.value(QStringLiteral("c")).toString());
                    if (sp.length > 0 && sp.color.isValid()) {
                        cell.colorSpans.push_back(sp);
                    }
                }
                for (const auto& bVal : co.value(QStringLiteral("boldSpans")).toArray()) {
                    const QJsonObject bo = bVal.toObject();
                    TextRange br;
                    br.start = bo.value(QStringLiteral("s")).toInt();
                    br.length = bo.value(QStringLiteral("l")).toInt();
                    if (br.length > 0) {
                        cell.boldSpans.push_back(br);
                    }
                }
                for (const auto& hVal : co.value(QStringLiteral("hlSpans")).toArray()) {
                    const QJsonObject ho = hVal.toObject();
                    TextColorSpan hp;
                    hp.start = ho.value(QStringLiteral("s")).toInt();
                    hp.length = ho.value(QStringLiteral("l")).toInt();
                    hp.color = QColor(ho.value(QStringLiteral("c")).toString());
                    if (hp.length > 0 && hp.color.isValid()) {
                        cell.highlightSpans.push_back(hp);
                    }
                }
                if (co.contains(QStringLiteral("mathHl"))) {
                    const QColor mc(co.value(QStringLiteral("mathHl")).toString());
                    if (mc.isValid()) {
                        cell.mathHighlightColor = mc;
                    }
                }
                tbl.cells.push_back(std::move(cell));
            }
            TableRenderer::ensureGridShape(tbl);
            pg.tables.push_back(std::move(tbl));
        }
        nb.pages.push_back(std::move(pg));
    }

    if (nb.pages.isEmpty()) {
        nb.pages.push_back(Page{});
    }
    nbOut = std::move(nb);
    return true;
}

static bool loadNotebookImpl(const QString& filePath, bool loadImages, Notebook& nbOut, QString* errorOut) {
    if (NotebookIO::isZipContainer(filePath)) {
        int zipErr = 0;
        zip_t* za = zip_open(filePath.toUtf8().constData(), ZIP_RDONLY, &zipErr);
        if (!za) {
            if (errorOut) {
                zip_error_t ze;
                zip_error_init_with_code(&ze, zipErr);
                *errorOut = QString::fromUtf8(zip_error_strerror(&ze));
                zip_error_fini(&ze);
            }
            return false;
        }
        const QByteArray manifestBytes = readZipEntry(za, "manifest.json");
        if (manifestBytes.isEmpty()) {
            if (errorOut) *errorOut = QStringLiteral("Archivo .jdnote inválido: falta manifest.json.");
            zip_close(za);
            return false;
        }
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(manifestBytes, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            if (errorOut) *errorOut = err.errorString();
            zip_close(za);
            return false;
        }
        const bool ok = parseNotebookJson(doc.object(), filePath, za, loadImages, nbOut);
        zip_close(za);
        return ok;
    }

    // Legacy raw UTF-8 JSON format compatibility.
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) {
            *errorOut = f.errorString();
        }
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) {
            *errorOut = err.errorString();
        }
        return false;
    }
    return parseNotebookJson(doc.object(), filePath, nullptr, loadImages, nbOut);
}

bool NotebookIO::loadNotebook(const QString& filePath, Notebook& nbOut, QString* errorOut) {
    return loadNotebookImpl(filePath, true, nbOut, errorOut);
}

bool NotebookIO::exportPdf(const QString& pdfPath, const Notebook& nb, QString* errorOut) {
    if (nb.pages.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("El cuaderno no tiene páginas.");
        }
        return false;
    }

    QPdfWriter writer(pdfPath);
    writer.setTitle(nb.title);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    writer.setResolution(72);

    QPainter painter(&writer);
    if (!painter.isActive()) {
        if (errorOut) {
            *errorOut = QStringLiteral("No se pudo iniciar la escritura de PDF.");
        }
        return false;
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    for (int i = 0; i < nb.pages.size(); ++i) {
        if (i > 0) {
            writer.newPage();
        }
        const auto& pg = nb.pages[i];
        drawPageBackgroundForPdf(painter, pg);

        for (const auto& im : pg.images) {
            if (!im.image.isNull()) {
                painter.save();
                painter.setOpacity(im.opacity);
                painter.drawImage(im.rect, im.image);
                painter.restore();
            }
        }
        for (const auto& pl : pg.planes) {
            PlaneRenderer::render(painter, pl);
        }
        for (const auto& tbl : pg.tables) {
            TableRenderer::render(painter, tbl, pg.width);
        }
        for (const auto& s : pg.strokes) {
            if (s.layer == 0) {
                drawStrokeForPdf(painter, s);
            }
        }
        for (const auto& s : pg.strokes) {
            if (s.layer != 0 && s.isHighlighter) {
                drawStrokeForPdf(painter, s);
            }
        }
        for (const auto& wh : pg.wordHighlights) {
            Beautifier::renderWordHighlight(painter, wh);
        }
        for (const auto& s : pg.strokes) {
            if (s.layer != 0 && !s.isHighlighter) {
                drawStrokeForPdf(painter, s);
            }
        }
        for (const auto& t : pg.texts) {
            QFont tf(t.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : t.fontFamily);
            tf.setPointSizeF(std::max(6.0, t.fontSize));
            tf.setWeight(QFont::Light);
            Beautifier::renderRichTextItem(painter, t, tf, pg.width - t.pos.x() - 16.0);
        }
        for (const auto& m : pg.maths) {
            MathLayout::render(painter, m, false);
        }
    }
    painter.end();
    return true;
}

int NotebookIO::pdfPageCount(const QString& pdfPath) {
    auto doc = Poppler::Document::load(pdfPath);
    if (!doc) {
        return -1;
    }
    return doc->numPages();
}

QVector<int> NotebookIO::parsePageRange(const QString& spec, int totalPages, bool* okOut) {
    QVector<int> result;
    if (totalPages <= 0) {
        if (okOut) *okOut = false;
        return result;
    }
    const QString trimmed = spec.trimmed();
    if (trimmed.isEmpty()) {
        for (int i = 0; i < totalPages; ++i) {
            result.push_back(i);
        }
        if (okOut) *okOut = true;
        return result;
    }

    std::set<int> uniqueIdx;
    for (const QString& rawPart : trimmed.split(',', Qt::SkipEmptyParts)) {
        const QString part = rawPart.trimmed();
        if (part.contains('-')) {
            const QStringList bounds = part.split('-', Qt::SkipEmptyParts);
            if (bounds.size() != 2) {
                if (okOut) *okOut = false;
                return {};
            }
            bool okA = false, okB = false;
            int a = bounds[0].trimmed().toInt(&okA);
            int b = bounds[1].trimmed().toInt(&okB);
            if (!okA || !okB || a < 1 || b < 1 || a > totalPages || b > totalPages || a > b) {
                if (okOut) *okOut = false;
                return {};
            }
            for (int k = a; k <= b; ++k) {
                uniqueIdx.insert(k - 1);
            }
        } else {
            bool ok = false;
            const int p = part.toInt(&ok);
            if (!ok || p < 1 || p > totalPages) {
                if (okOut) *okOut = false;
                return {};
            }
            uniqueIdx.insert(p - 1);
        }
    }
    for (int idx : uniqueIdx) {
        result.push_back(idx);
    }
    if (okOut) *okOut = !result.isEmpty();
    return result;
}

bool NotebookIO::importPdfPages(const QString& pdfPath, QVector<Page>& pagesOut,
                                const QVector<int>& pageIndices, QString* errorOut) {
    auto doc = Poppler::Document::load(pdfPath);
    if (!doc) {
        if (errorOut) {
            *errorOut = QStringLiteral("No se pudo abrir el PDF.");
        }
        return false;
    }
    doc->setRenderHint(Poppler::Document::Antialiasing);
    doc->setRenderHint(Poppler::Document::TextAntialiasing);

    const int count = doc->numPages();
    QVector<int> targets = pageIndices;
    if (targets.isEmpty()) {
        for (int i = 0; i < count; ++i) {
            targets.push_back(i);
        }
    }

    pagesOut.clear();
    for (int i : targets) {
        if (i < 0 || i >= count) {
            continue;
        }
        Page pg;
        pg.background = BackgroundKind::Blank;
        pg.pdfSourcePath = pdfPath;
        pg.pdfPageIndex = i;
        if (auto p = doc->page(i)) {
            const QSizeF sz = p->pageSizeF();
            if (sz.width() > 50 && sz.height() > 50) {
                pg.width = sz.width();
                pg.height = sz.height();
            }
            // Store crisp portable fallback image so .jdnote works crisply even if source PDF moves or Poppler fails.
            QImage fb = flattenPdfImageOpaque(p->renderToImage(150.0, 150.0));
            if (fb.isNull()) {
                fb = flattenPdfImageOpaque(p->renderToImage(110.0, 110.0));
            }
            pg.pdfFallbackImage = std::move(fb);
        }
        pagesOut.push_back(std::move(pg));
    }
    if (pagesOut.isEmpty() && errorOut) {
        *errorOut = QStringLiteral("No se encontraron páginas válidas en el PDF.");
    }
    return !pagesOut.isEmpty();
}

namespace {

QString foldForSearch(const QString& raw) {
    const QString kd = raw.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(kd.size());
    for (const QChar c : kd) {
        if (c.category() != QChar::Mark_NonSpacing && c.category() != QChar::Mark_SpacingCombining) {
            out.append(c.toLower());
        }
    }
    return out.simplified();
}

QString canonNotebookPath(const QString& path) {
    const QFileInfo fi(path);
    const QString c = fi.canonicalFilePath();
    return c.isEmpty() ? QDir::cleanPath(fi.absoluteFilePath()) : c;
}

}  // namespace

QVector<SearchMatch> NotebookIO::searchNotebooks(
    const QString& rootDir,
    const QString& query,
    const QHash<QString, std::shared_ptr<Notebook>>& openOverrides) {
    QVector<SearchMatch> matches;
    const QString q = foldForSearch(query);

    QHash<QString, std::shared_ptr<Notebook>> normOverrides;
    for (auto it = openOverrides.constBegin(); it != openOverrides.constEnd(); ++it) {
        if (!it.key().isEmpty() && it.value()) {
            normOverrides.insert(canonNotebookPath(it.key()), it.value());
        }
    }

    auto appendNotebookMatches = [&](const QString& path, const Notebook& nb) {
        for (int i = 0; i < nb.pages.size(); ++i) {
            const Page& pg = nb.pages[i];
            if (q.isEmpty()) {
                if (pg.bookmarked || !pg.tags.isEmpty()) {
                    SearchMatch m;
                    m.filePath = path;
                    m.notebookTitle = nb.title;
                    m.pageIndex = i;
                    m.bookmarked = pg.bookmarked;
                    m.bookmarkTitle = pg.bookmarkTitle;
                    m.tags = pg.tags;
                    m.matchKind = QStringLiteral("Marca");
                    matches.push_back(std::move(m));
                }
                continue;
            }

            const bool titleMatch = foldForSearch(nb.title).contains(q);
            const bool bmMatch = foldForSearch(pg.bookmarkTitle).contains(q);
            bool tagMatch = false;
            for (const auto& t : pg.tags) {
                if (foldForSearch(t).contains(q)) {
                    tagMatch = true;
                    break;
                }
            }

            bool addedPageItem = false;
            for (const auto& txt : pg.texts) {
                if (foldForSearch(txt.text).contains(q)) {
                    SearchMatch m;
                    m.filePath = path;
                    m.notebookTitle = nb.title;
                    m.pageIndex = i;
                    m.bookmarked = pg.bookmarked;
                    m.bookmarkTitle = pg.bookmarkTitle;
                    m.tags = pg.tags;
                    m.snippet = txt.text.simplified().left(85);
                    m.matchPos = txt.pos;
                    m.hasMatchPos = true;
                    m.matchKind = QStringLiteral("Texto");
                    matches.push_back(std::move(m));
                    addedPageItem = true;
                }
            }
            for (const auto& math : pg.maths) {
                const QString plain = MathLayout::toSearchableText(math.latex);
                if (foldForSearch(plain).contains(q) || foldForSearch(math.latex).contains(q)) {
                    SearchMatch m;
                    m.filePath = path;
                    m.notebookTitle = nb.title;
                    m.pageIndex = i;
                    m.bookmarked = pg.bookmarked;
                    m.bookmarkTitle = pg.bookmarkTitle;
                    m.tags = pg.tags;
                    m.snippet = plain.simplified().left(85);
                    m.matchPos = math.pos;
                    m.hasMatchPos = true;
                    m.matchKind = QStringLiteral("Fórmula");
                    matches.push_back(std::move(m));
                    addedPageItem = true;
                }
            }
            for (const auto& pl : pg.planes) {
                const QString plain = PlaneRenderer::searchableText(pl);
                if (foldForSearch(plain).contains(q)) {
                    SearchMatch m;
                    m.filePath = path;
                    m.notebookTitle = nb.title;
                    m.pageIndex = i;
                    m.bookmarked = pg.bookmarked;
                    m.bookmarkTitle = pg.bookmarkTitle;
                    m.tags = pg.tags;
                    m.snippet = plain.simplified().left(85);
                    m.matchPos = pl.originPage;
                    m.hasMatchPos = true;
                    m.matchKind = QStringLiteral("Plano");
                    matches.push_back(std::move(m));
                    addedPageItem = true;
                }
            }
            for (const auto& tbl : pg.tables) {
                const QString plain = TableRenderer::searchableText(tbl);
                if (!plain.isEmpty() && foldForSearch(plain).contains(q)) {
                    SearchMatch m;
                    m.filePath = path;
                    m.notebookTitle = nb.title;
                    m.pageIndex = i;
                    m.bookmarked = pg.bookmarked;
                    m.bookmarkTitle = pg.bookmarkTitle;
                    m.tags = pg.tags;
                    m.snippet = plain.simplified().left(85);
                    m.matchPos = tbl.pos;
                    m.hasMatchPos = true;
                    m.matchKind = QStringLiteral("Tabla");
                    matches.push_back(std::move(m));
                    addedPageItem = true;
                }
            }
            if (!addedPageItem && (titleMatch || bmMatch || tagMatch)) {
                SearchMatch m;
                m.filePath = path;
                m.notebookTitle = nb.title;
                m.pageIndex = i;
                m.bookmarked = pg.bookmarked;
                m.bookmarkTitle = pg.bookmarkTitle;
                m.tags = pg.tags;
                m.matchKind = bmMatch || tagMatch ? QStringLiteral("Marca") : QStringLiteral("Cuaderno");
                matches.push_back(std::move(m));
            }
        }
    };

    QSet<QString> seenCanon;
    QDirIterator it(rootDir, {QStringLiteral("*.jdnote"), QStringLiteral("*.tnota")},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString canon = canonNotebookPath(path);
        if (seenCanon.contains(canon)) {
            continue;
        }
        seenCanon.insert(canon);
        if (const auto ovIt = normOverrides.constFind(canon); ovIt != normOverrides.constEnd()) {
            appendNotebookMatches(path, *ovIt.value());
            continue;
        }
        Notebook nb;
        if (!loadNotebookImpl(path, false, nb, nullptr)) {
            continue;
        }
        appendNotebookMatches(path, nb);
    }
    for (auto it = openOverrides.constBegin(); it != openOverrides.constEnd(); ++it) {
        if (it.key().isEmpty() || !it.value()) {
            continue;
        }
        const QString canon = canonNotebookPath(it.key());
        if (!seenCanon.contains(canon)) {
            seenCanon.insert(canon);
            appendNotebookMatches(it.key(), *it.value());
        }
    }
    return matches;
}

}  // namespace judanotes
