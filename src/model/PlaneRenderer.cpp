#include "model/PlaneRenderer.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

constexpr double kPi = 3.14159265358979323846;

void drawArrowHead(QPainter& p, QPointF from, QPointF tip, double headLen, const QColor& c) {
    const double dx = tip.x() - from.x();
    const double dy = tip.y() - from.y();
    const double len = std::hypot(dx, dy);
    if (len < 1e-3) {
        return;
    }
    const double ang = std::atan2(dy, dx);
    const double spread = 0.42;
    const QPointF p1(tip.x() - headLen * std::cos(ang - spread),
                     tip.y() - headLen * std::sin(ang - spread));
    const QPointF p2(tip.x() - headLen * std::cos(ang + spread),
                     tip.y() - headLen * std::sin(ang + spread));
    QPolygonF poly;
    poly << tip << p1 << p2;
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(poly);
    p.restore();
}

}  // namespace

PlaneItem PlaneRenderer::makeDefaultPlane(bool is3D,
                                          QPointF originPage,
                                          const QColor& color,
                                          double strokeWidth,
                                          const QString& fontFamily) {
    PlaneItem pl;
    pl.id = nextItemId();
    pl.originPage = originPage;
    pl.pixelsPerUnit = 22.0;
    pl.is3D = is3D;
    pl.showPosX = true;
    pl.showNegX = true;
    pl.showPosY = true;
    pl.showNegY = true;
    pl.showPosZ = true;
    pl.showNegZ = false;
    pl.minX = is3D ? -3.0 : -5.0;
    pl.maxX = is3D ? 4.0 : 5.0;
    pl.minY = is3D ? -3.0 : -5.0;
    pl.maxY = is3D ? 4.0 : 5.0;
    pl.minZ = -3.0;
    pl.maxZ = 4.0;
    pl.ticksX = generateUniformTicks(pl.minX, pl.maxX, 1.0);
    pl.ticksY = generateUniformTicks(pl.minY, pl.maxY, 1.0);
    pl.ticksZ = generateUniformTicks(pl.minZ, pl.maxZ, 1.0);
    pl.showGridLines = true;
    pl.showOriginZero = true;
    pl.color = color;
    pl.strokeWidth = std::max(1.2, strokeWidth);
    pl.fontFamily = fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily;
    pl.fontSize = 10.0;
    return pl;
}

QVector<PlaneTick> PlaneRenderer::generateUniformTicks(double minVal, double maxVal, double step) {
    QVector<PlaneTick> out;
    const double cleanStep = std::max(0.05, std::abs(step));
    const double lo = std::min(minVal, maxVal);
    const double hi = std::max(minVal, maxVal);
    const int maxCount = 60;

    // Generate negative side stepping outward from 0 (-step, -2*step, ...) so 0-aligned grids match cleanly.
    QVector<double> negs;
    for (int k = 1; k <= maxCount; ++k) {
        const double v = -k * cleanStep;
        if (v < lo - 1e-6) break;
        negs.push_back(v);
    }
    for (int i = negs.size() - 1; i >= 0; --i) {
        out.push_back({negs[i], QString()});
    }
    for (int k = 1; k <= maxCount; ++k) {
        const double v = k * cleanStep;
        if (v > hi + 1e-6) break;
        out.push_back({v, QString()});
    }
    return out;
}

QString PlaneRenderer::formatNumber(double v) {
    const double clean = (std::abs(v) < 1e-9) ? 0.0 : v;
    return QString::number(clean, 'g', 4);
}

QString PlaneRenderer::formatTickLabel(const PlaneTick& tick, const QString& unit, bool appendUnit) {
    if (!tick.label.trimmed().isEmpty()) {
        return tick.label.trimmed();
    }
    QString txt = formatNumber(tick.value);
    const QString u = unit.trimmed();
    if (appendUnit && !u.isEmpty()) {
        txt += u;
    }
    return txt;
}

void PlaneRenderer::effectiveExtents(const PlaneItem& plane,
                                     double& minXOut, double& maxXOut,
                                     double& minYOut, double& maxYOut,
                                     double& minZOut, double& maxZOut) {
    minXOut = plane.showNegX ? std::min(-1.0, plane.minX) : 0.0;
    maxXOut = plane.showPosX ? std::max(1.0, plane.maxX) : 0.0;
    minYOut = plane.showNegY ? std::min(-1.0, plane.minY) : 0.0;
    maxYOut = plane.showPosY ? std::max(1.0, plane.maxY) : 0.0;
    minZOut = (plane.is3D && plane.showNegZ) ? std::min(-1.0, plane.minZ) : 0.0;
    maxZOut = (plane.is3D && plane.showPosZ) ? std::max(1.0, plane.maxZ) : 0.0;

    for (const auto& t : plane.ticksX) {
        if (t.value > 0.0 && plane.showPosX) maxXOut = std::max(maxXOut, t.value);
        if (t.value < 0.0 && plane.showNegX) minXOut = std::min(minXOut, t.value);
    }
    for (const auto& t : plane.ticksY) {
        if (t.value > 0.0 && plane.showPosY) maxYOut = std::max(maxYOut, t.value);
        if (t.value < 0.0 && plane.showNegY) minYOut = std::min(minYOut, t.value);
    }
    if (plane.is3D) {
        for (const auto& t : plane.ticksZ) {
            if (t.value > 0.0 && plane.showPosZ) maxZOut = std::max(maxZOut, t.value);
            if (t.value < 0.0 && plane.showNegZ) minZOut = std::min(minZOut, t.value);
        }
    }
    for (const auto& pt : plane.points) {
        if (pt.x > 0.0 && plane.showPosX) maxXOut = std::max(maxXOut, std::ceil(pt.x));
        if (pt.x < 0.0 && plane.showNegX) minXOut = std::min(minXOut, std::floor(pt.x));
        if (pt.y > 0.0 && plane.showPosY) maxYOut = std::max(maxYOut, std::ceil(pt.y));
        if (pt.y < 0.0 && plane.showNegY) minYOut = std::min(minYOut, std::floor(pt.y));
        if (plane.is3D) {
            if (pt.z > 0.0 && plane.showPosZ) maxZOut = std::max(maxZOut, std::ceil(pt.z));
            if (pt.z < 0.0 && plane.showNegZ) minZOut = std::min(minZOut, std::floor(pt.z));
        }
    }
}

QPointF PlaneRenderer::mapMathToOffset(const PlaneItem& plane, double x, double y, double z) {
    const double s = std::clamp(plane.pixelsPerUnit, 4.0, 120.0);
    if (!plane.is3D) {
        return QPointF(x * s, -y * s);
    }
    // 30-degree isometric right-handed 3D: +Z up, +X down-left, +Y down-right.
    const double cos30 = std::cos(kPi / 6.0);
    const double sin30 = std::sin(kPi / 6.0);
    return QPointF((y - x) * cos30 * s, ((x + y) * sin30 - z) * s);
}

QPointF PlaneRenderer::mapMathToPage(const PlaneItem& plane, double x, double y, double z) {
    return plane.originPage + mapMathToOffset(plane, x, y, z);
}

QRectF PlaneRenderer::bounds(const PlaneItem& plane) {
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0, minZ = 0.0, maxZ = 0.0;
    effectiveExtents(plane, minX, maxX, minY, maxY, minZ, maxZ);

    const double padUnits = 0.65;
    QRectF box(plane.originPage, plane.originPage);
    auto expand = [&box](QPointF pt) {
        box = box.united(QRectF(pt, pt));
    };

    if (!plane.is3D) {
        const double xL = plane.showNegX ? (minX - padUnits) : 0.0;
        const double xR = plane.showPosX ? (maxX + padUnits) : 0.0;
        const double yB = plane.showNegY ? (minY - padUnits) : 0.0;
        const double yT = plane.showPosY ? (maxY + padUnits) : 0.0;
        expand(mapMathToPage(plane, xL, yT));
        expand(mapMathToPage(plane, xR, yT));
        expand(mapMathToPage(plane, xL, yB));
        expand(mapMathToPage(plane, xR, yB));
    } else {
        if (plane.showPosX) expand(mapMathToPage(plane, maxX + padUnits, 0.0, 0.0));
        if (plane.showNegX) expand(mapMathToPage(plane, minX - padUnits, 0.0, 0.0));
        if (plane.showPosY) expand(mapMathToPage(plane, 0.0, maxY + padUnits, 0.0));
        if (plane.showNegY) expand(mapMathToPage(plane, 0.0, minY - padUnits, 0.0));
        if (plane.showPosZ) expand(mapMathToPage(plane, 0.0, 0.0, maxZ + padUnits));
        if (plane.showNegZ) expand(mapMathToPage(plane, 0.0, 0.0, minZ - padUnits));
    }

    for (const auto& pt : plane.points) {
        const QPointF pPt = mapMathToPage(plane, pt.x, pt.y, plane.is3D ? pt.z : 0.0);
        box = box.united(QRectF(pPt.x() - 24.0, pPt.y() - 18.0, 56.0, 32.0));
    }

    const double margin = std::max(24.0, plane.fontSize * 2.4);
    return box.adjusted(-margin, -margin * 0.85, margin, margin * 0.85);
}

void PlaneRenderer::render(QPainter& p, const PlaneItem& plane) {
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0, minZ = 0.0, maxZ = 0.0;
    effectiveExtents(plane, minX, maxX, minY, maxY, minZ, maxZ);

    const double padUnits = 0.65;
    const double s = std::clamp(plane.pixelsPerUnit, 4.0, 120.0);
    const double lw = std::max(0.8, plane.strokeWidth);
    const double tickHalf = std::clamp(s * 0.14, 2.5, 4.2);
    const double headLen = std::clamp(s * 0.28, 5.5, 9.0);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    QFont lblFont(plane.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : plane.fontFamily);
    lblFont.setPointSizeF(std::clamp(plane.fontSize, 6.5, 22.0));
    lblFont.setWeight(QFont::Light);
    QFontMetricsF fm(lblFont);

    QFont tickFont = lblFont;
    tickFont.setPointSizeF(std::clamp(plane.fontSize * 0.82, 5.5, 16.0));
    QFontMetricsF tfm(tickFont);

    // 1) Subtle dashed grid lines aligned cleanly with visible ticks (2D rectangular grid or 3D XY base ticks).
    QColor gridCol = plane.color;
    gridCol.setAlpha(46);
    QPen gridPen(gridCol, std::max(0.55, lw * 0.48), Qt::DashLine, Qt::FlatCap);

    if (!plane.is3D && plane.showGridLines) {
        const double gridLoY = plane.showNegY ? (minY - 0.15) : 0.0;
        const double gridHiY = plane.showPosY ? (maxY + 0.15) : 0.0;
        const double gridLoX = plane.showNegX ? (minX - 0.15) : 0.0;
        const double gridHiX = plane.showPosX ? (maxX + 0.15) : 0.0;
        p.setPen(gridPen);
        for (const auto& t : plane.ticksX) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosX) || (t.value < 0.0 && !plane.showNegX)) continue;
            p.drawLine(mapMathToPage(plane, t.value, gridLoY), mapMathToPage(plane, t.value, gridHiY));
        }
        for (const auto& t : plane.ticksY) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosY) || (t.value < 0.0 && !plane.showNegY)) continue;
            p.drawLine(mapMathToPage(plane, gridLoX, t.value), mapMathToPage(plane, gridHiX, t.value));
        }
    }

    // 2) Main axes with arrows
    const QPen axisPen(plane.color, lw, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    const QPen negAxisPen(plane.color, lw * 0.9, plane.is3D ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap);
    const QPointF O = plane.originPage;

    auto drawHalfAxis = [&](double tx, double ty, double tz, bool isPositive) {
        const QPointF tip = mapMathToPage(plane, tx, ty, tz);
        if (std::hypot(tip.x() - O.x(), tip.y() - O.y()) < 2.0) {
            return;
        }
        p.setPen(isPositive ? axisPen : negAxisPen);
        p.drawLine(O, tip);
        drawArrowHead(p, O, tip, headLen, plane.color);
    };

    if (!plane.is3D) {
        if (plane.showPosX) drawHalfAxis(maxX + padUnits, 0.0, 0.0, true);
        if (plane.showNegX) drawHalfAxis(minX - padUnits, 0.0, 0.0, false);
        if (plane.showPosY) drawHalfAxis(0.0, maxY + padUnits, 0.0, true);
        if (plane.showNegY) drawHalfAxis(0.0, minY - padUnits, 0.0, false);
    } else {
        if (plane.showPosX) drawHalfAxis(maxX + padUnits, 0.0, 0.0, true);
        if (plane.showNegX) drawHalfAxis(minX - padUnits, 0.0, 0.0, false);
        if (plane.showPosY) drawHalfAxis(0.0, maxY + padUnits, 0.0, true);
        if (plane.showNegY) drawHalfAxis(0.0, minY - padUnits, 0.0, false);
        if (plane.showPosZ) drawHalfAxis(0.0, 0.0, maxZ + padUnits, true);
        if (plane.showNegZ) drawHalfAxis(0.0, 0.0, minZ - padUnits, false);
    }

    // 3) Tick marks & labels
    p.setFont(tickFont);
    const QPen tickPen(plane.color, std::max(0.75, lw * 0.72), Qt::SolidLine, Qt::RoundCap);
    p.setPen(tickPen);

    if (!plane.is3D) {
        // X axis ticks
        for (const auto& t : plane.ticksX) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosX) || (t.value < 0.0 && !plane.showNegX)) continue;
            const QPointF pt = mapMathToPage(plane, t.value, 0.0);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x(), pt.y() - tickHalf), QPointF(pt.x(), pt.y() + tickHalf));
            const QString txt = formatTickLabel(t, plane.unitX, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                p.setPen(plane.color);
                const QRectF tr(pt.x() - 32.0, pt.y() + tickHalf + 1.5, 64.0, tfm.height() + 2.0);
                p.drawText(tr, Qt::AlignHCenter | Qt::AlignTop, txt);
            }
        }
        // Y axis ticks
        for (const auto& t : plane.ticksY) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosY) || (t.value < 0.0 && !plane.showNegY)) continue;
            const QPointF pt = mapMathToPage(plane, 0.0, t.value);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x() - tickHalf, pt.y()), QPointF(pt.x() + tickHalf, pt.y()));
            const QString txt = formatTickLabel(t, plane.unitY, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                p.setPen(plane.color);
                const QRectF tr(pt.x() - 62.0 - tickHalf, pt.y() - tfm.height() * 0.55, 59.0, tfm.height() + 2.0);
                p.drawText(tr, Qt::AlignRight | Qt::AlignVCenter, txt);
            }
        }
        if (plane.showOriginZero) {
            p.setPen(plane.color);
            const bool onlyFirstQuad = plane.showPosX && plane.showPosY && !plane.showNegX && !plane.showNegY;
            const QRectF zr(O.x() - 18.0, O.y() + tickHalf + 1.5, 16.0, tfm.height() + 2.0);
            if (onlyFirstQuad) {
                p.drawText(QRectF(O.x() - 16.0, O.y() + 2.0, 14.0, tfm.height() + 2.0), Qt::AlignRight | Qt::AlignTop, QStringLiteral("0"));
            } else {
                p.drawText(zr, Qt::AlignRight | Qt::AlignTop, QStringLiteral("0"));
            }
        }
    } else {
        for (const auto& t : plane.ticksX) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosX) || (t.value < 0.0 && !plane.showNegX)) continue;
            const QPointF pt = mapMathToPage(plane, t.value, 0.0, 0.0);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x(), pt.y() - tickHalf), QPointF(pt.x(), pt.y() + tickHalf));
            const QString txt = formatTickLabel(t, plane.unitX, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                p.setPen(plane.color);
                p.drawText(QPointF(pt.x() - tfm.horizontalAdvance(txt) - 4.0, pt.y() + tfm.ascent() * 0.4), txt);
            }
        }
        for (const auto& t : plane.ticksY) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosY) || (t.value < 0.0 && !plane.showNegY)) continue;
            const QPointF pt = mapMathToPage(plane, 0.0, t.value, 0.0);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x(), pt.y() - tickHalf), QPointF(pt.x(), pt.y() + tickHalf));
            const QString txt = formatTickLabel(t, plane.unitY, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                p.setPen(plane.color);
                p.drawText(QPointF(pt.x() + 4.0, pt.y() + tfm.ascent() * 0.4), txt);
            }
        }
        for (const auto& t : plane.ticksZ) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosZ) || (t.value < 0.0 && !plane.showNegZ)) continue;
            const QPointF pt = mapMathToPage(plane, 0.0, 0.0, t.value);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x() - tickHalf, pt.y()), QPointF(pt.x() + tickHalf, pt.y()));
            const QString txt = formatTickLabel(t, plane.unitZ, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                p.setPen(plane.color);
                p.drawText(QPointF(pt.x() + tickHalf + 3.0, pt.y() + tfm.ascent() * 0.35), txt);
            }
        }
    }

    // 4) Axis titles (with unit suffix if units exist and aren't repeated on every tick)
    p.setFont(lblFont);
    p.setPen(plane.color);
    auto axisTitleWithUnit = [&](const QString& rawName, const QString& unit) {
        QString n = rawName.trimmed();
        const QString u = unit.trimmed();
        if (!u.isEmpty() && !plane.appendUnitToTicks) {
            n += QStringLiteral(" (%1)").arg(u);
        }
        return n;
    };

    if (!plane.is3D) {
        if (plane.showPosX) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelX, plane.unitX);
            const QPointF tip = mapMathToPage(plane, maxX + padUnits, 0.0);
            p.drawText(QPointF(tip.x() + 5.0, tip.y() + fm.ascent() * 0.35), lbl);
        }
        if (plane.showNegX) {
            const QString lbl = QStringLiteral("−") + plane.axisLabelX.trimmed();
            const QPointF tip = mapMathToPage(plane, minX - padUnits, 0.0);
            p.drawText(QPointF(tip.x() - fm.horizontalAdvance(lbl) - 5.0, tip.y() + fm.ascent() * 0.35), lbl);
        }
        if (plane.showPosY) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelY, plane.unitY);
            const QPointF tip = mapMathToPage(plane, 0.0, maxY + padUnits);
            p.drawText(QPointF(tip.x() + 6.0, tip.y() + fm.ascent() * 0.5), lbl);
        }
        if (plane.showNegY) {
            const QString lbl = QStringLiteral("−") + plane.axisLabelY.trimmed();
            const QPointF tip = mapMathToPage(plane, 0.0, minY - padUnits);
            p.drawText(QPointF(tip.x() + 6.0, tip.y() + fm.ascent() * 0.35), lbl);
        }
    } else {
        if (plane.showPosX) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelX, plane.unitX);
            const QPointF tip = mapMathToPage(plane, maxX + padUnits, 0.0, 0.0);
            p.drawText(QPointF(tip.x() - fm.horizontalAdvance(lbl) - 4.0, tip.y() + fm.ascent() + 1.0), lbl);
        }
        if (plane.showPosY) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelY, plane.unitY);
            const QPointF tip = mapMathToPage(plane, 0.0, maxY + padUnits, 0.0);
            p.drawText(QPointF(tip.x() + 5.0, tip.y() + fm.ascent() + 1.0), lbl);
        }
        if (plane.showPosZ) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelZ, plane.unitZ);
            const QPointF tip = mapMathToPage(plane, 0.0, 0.0, maxZ + padUnits);
            p.drawText(QPointF(tip.x() + 6.0, tip.y() + fm.ascent() * 0.4), lbl);
        }
    }

    // 5) Plotted coordinates / points (and optional vectors from origin)
    const double dotR = std::clamp(s * 0.145, 2.8, 4.8);
    p.setFont(tickFont);
    for (const auto& pt : plane.points) {
        const QPointF pPt = mapMathToPage(plane, pt.x, pt.y, plane.is3D ? pt.z : 0.0);
        const QColor pCol = pt.color.isValid() ? pt.color : QColor(200, 90, 72);

        if (pt.drawVectorFromOrigin) {
            if (!plane.is3D) {
                QColor guideCol = pCol;
                guideCol.setAlpha(105);
                p.setPen(QPen(guideCol, std::max(0.7, lw * 0.55), Qt::DotLine));
                p.drawLine(pPt, mapMathToPage(plane, pt.x, 0.0));
                p.drawLine(pPt, mapMathToPage(plane, 0.0, pt.y));
            }
            p.setPen(QPen(pCol, std::max(1.1, lw * 0.95), Qt::SolidLine, Qt::RoundCap));
            p.drawLine(O, pPt);
            drawArrowHead(p, O, pPt, std::max(5.5, headLen * 0.88), pCol);
        }

        // White contrast halo + colored dot
        p.setPen(QPen(Qt::white, 1.35));
        p.setBrush(pCol);
        p.drawEllipse(pPt, dotR, dotR);

        const QString coordText = !pt.label.trimmed().isEmpty()
                                      ? pt.label.trimmed()
                                      : (plane.is3D
                                             ? QStringLiteral("(%1, %2, %3)").arg(formatNumber(pt.x), formatNumber(pt.y), formatNumber(pt.z))
                                             : QStringLiteral("(%1, %2)").arg(formatNumber(pt.x), formatNumber(pt.y)));
        if (!coordText.isEmpty()) {
            const double offX = (pt.x < 0.0 && !plane.is3D) ? -(tfm.horizontalAdvance(coordText) + dotR + 4.0) : (dotR + 4.0);
            const double offY = (pt.y < 0.0 && !plane.is3D) ? (tfm.ascent() + dotR + 1.0) : -(dotR + 2.0);
            p.setPen(pCol);
            p.drawText(QPointF(pPt.x() + offX, pPt.y() + offY), coordText);
        }
    }

    p.restore();
}

QString PlaneRenderer::searchableText(const PlaneItem& plane) {
    QStringList parts;
    parts << plane.axisLabelX << plane.axisLabelY;
    if (plane.is3D) parts << plane.axisLabelZ;
    if (!plane.unitX.isEmpty()) parts << plane.unitX;
    if (!plane.unitY.isEmpty()) parts << plane.unitY;
    if (!plane.unitZ.isEmpty()) parts << plane.unitZ;
    for (const auto& t : plane.ticksX) {
        if (!t.label.isEmpty()) parts << t.label;
    }
    for (const auto& t : plane.ticksY) {
        if (!t.label.isEmpty()) parts << t.label;
    }
    for (const auto& pt : plane.points) {
        if (!pt.label.isEmpty()) {
            parts << pt.label;
        } else {
            parts << QStringLiteral("(%1,%2)").arg(formatNumber(pt.x), formatNumber(pt.y));
        }
    }
    return parts.join(QLatin1Char(' ')).simplified();
}

}  // namespace judanotes
