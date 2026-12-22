#include "model/PlaneRenderer.h"

#include <QFont>
#include <QFontDatabase>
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

QFont makeSlenderPlaneFont(double ptSize) {
    static const QString slenderFamily = []() {
        const QStringList families = QFontDatabase::families();
        for (const QString& cand : {QStringLiteral("Inter Display"), QStringLiteral("DejaVu Sans Light"),
                                    QStringLiteral("DejaVu Sans"), QStringLiteral("Liberation Sans")}) {
            if (families.contains(cand)) {
                return cand;
            }
        }
        return QStringLiteral("Sans Serif");
    }();
    QFont f(slenderFamily);
    f.setPointSizeF(ptSize);
    f.setWeight(QFont::Light);
    f.setStretch(QFont::SemiCondensed);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

void computePlaneMetrics(const PlaneItem& plane,
                         double& sOut,
                         double& padUnitsOut,
                         double& gridPadUnitsOut,
                         double& lwOut,
                         double& tickHalfOut,
                         double& headLenOut,
                         double& dotROut,
                         double& tickPtOut,
                         double& lblPtOut) {
    sOut = std::clamp(plane.pixelsPerUnit, 0.005, 240.0);
    const double physSpan = std::clamp(PlaneRenderer::maxSpanUnits(plane) * sOut, 48.0, 560.0);
    // Normalize visual weight & typography to physical size on sheet so huge ranges (-1000..1000) keep legible labels & crisp arrows.
    const double effUnitPt = physSpan / 8.0;
    padUnitsOut = std::clamp(effUnitPt * 0.60, 6.5, 11.0) / sOut;
    gridPadUnitsOut = std::clamp(effUnitPt * 0.18, 2.0, 4.0) / sOut;
    lwOut = std::clamp(std::min(plane.strokeWidth, effUnitPt * 0.088), 0.72, 1.45);
    tickHalfOut = std::clamp(effUnitPt * 0.145, 1.8, 3.6);
    headLenOut = std::clamp(effUnitPt * 0.27, 4.4, 8.2);
    dotROut = std::clamp(effUnitPt * 0.15, 2.2, 4.2);
    tickPtOut = std::clamp(std::min(plane.fontSize * 0.72, effUnitPt * 0.43), 4.0, 8.2);
    lblPtOut = std::clamp(std::min(plane.fontSize * 0.88, effUnitPt * 0.56), 4.8, 10.2);
}

QString axisTitleWithUnitText(const QString& rawName, const QString& unit, bool appendUnitToTicks) {
    QString n = rawName.trimmed();
    const QString u = unit.trimmed();
    if (!u.isEmpty() && !appendUnitToTicks) {
        n += QStringLiteral(" (%1)").arg(u);
    }
    return n;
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
    pl.pixelsPerUnit = 13.0;
    pl.is3D = is3D;
    pl.showPosX = true;
    pl.showNegX = true;
    pl.showPosY = true;
    pl.showNegY = true;
    pl.showPosZ = true;
    pl.showNegZ = false;
    pl.minX = is3D ? -3.0 : -4.0;
    pl.maxX = is3D ? 3.0 : 4.0;
    pl.minY = is3D ? -3.0 : -4.0;
    pl.maxY = is3D ? 3.0 : 4.0;
    pl.minZ = -3.0;
    pl.maxZ = 3.0;
    pl.ticksX = generateUniformTicks(pl.minX, pl.maxX, 1.0);
    pl.ticksY = generateUniformTicks(pl.minY, pl.maxY, 1.0);
    pl.ticksZ = generateUniformTicks(pl.minZ, pl.maxZ, 1.0);
    pl.showGridLines = true;
    pl.showOriginZero = true;
    pl.color = color;
    pl.strokeWidth = std::clamp(strokeWidth * 0.72, 0.85, 1.35);
    pl.fontFamily = fontFamily.isEmpty() ? QStringLiteral("DejaVu Sans") : fontFamily;
    pl.fontSize = 7.5;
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

double PlaneRenderer::niceStepForRange(double minVal, double maxVal, int targetIntervals) {
    const double span = std::max(1.0, std::abs(maxVal - minVal));
    const double rawStep = span / std::max(2, targetIntervals);
    const double mag = std::pow(10.0, std::floor(std::log10(rawStep)));
    const double norm = rawStep / mag;
    double stepMul = 1.0;
    if (norm <= 1.35) {
        stepMul = 1.0;
    } else if (norm <= 2.75) {
        stepMul = 2.0;
    } else if (norm <= 6.5) {
        stepMul = 5.0;
    } else {
        stepMul = 10.0;
    }
    return std::max(0.1, stepMul * mag);
}

double PlaneRenderer::maxSpanUnits(const PlaneItem& plane) {
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0, minZ = 0.0, maxZ = 0.0;
    effectiveExtents(plane, minX, maxX, minY, maxY, minZ, maxZ);
    const double spanX = maxX - minX;
    const double spanY = maxY - minY;
    const double spanZ = plane.is3D ? (maxZ - minZ) : 0.0;
    return std::max({2.0, spanX, spanY, spanZ});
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
    const double s = std::clamp(plane.pixelsPerUnit, 0.005, 240.0);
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

    double s = 13.0, padUnits = 0.55, gridPadUnits = 0.15, lw = 1.0, tickHalf = 2.0, headLen = 5.0, dotR = 2.8, tickPt = 5.0, lblPt = 6.0;
    computePlaneMetrics(plane, s, padUnits, gridPadUnits, lw, tickHalf, headLen, dotR, tickPt, lblPt);
    const QFontMetricsF fm(makeSlenderPlaneFont(lblPt));
    const QFontMetricsF tfm(makeSlenderPlaneFont(tickPt));

    double minPx = plane.originPage.x();
    double maxPx = plane.originPage.x();
    double minPy = plane.originPage.y();
    double maxPy = plane.originPage.y();
    auto expand = [&](QPointF pt) {
        minPx = std::min(minPx, pt.x());
        maxPx = std::max(maxPx, pt.x());
        minPy = std::min(minPy, pt.y());
        maxPy = std::max(maxPy, pt.y());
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

    QRectF box(QPointF(minPx, minPy), QPointF(maxPx, maxPy));

    const double physSpan = std::clamp(maxSpanUnits(plane) * s, 48.0, 560.0);
    const double effUnitPt = physSpan / 8.0;
    const double leftLblW = plane.showNegX ? (fm.horizontalAdvance(QStringLiteral("−") + plane.axisLabelX.trimmed()) + 6.0) : tfm.horizontalAdvance(QStringLiteral("-99"));
    const double rightLblW = plane.showPosX ? (fm.horizontalAdvance(axisTitleWithUnitText(plane.axisLabelX, plane.unitX, plane.appendUnitToTicks)) + 6.0) : 8.0;
    const double padLeft = std::max(leftLblW, std::clamp(effUnitPt * 0.68, 8.5, 18.0));
    const double padRight = std::max(rightLblW, std::clamp(effUnitPt * 0.68, 8.5, 18.0));
    const double padTop = std::max(fm.height() + 3.5, std::clamp(effUnitPt * 0.58, 7.5, 15.0));
    const double padBot = std::max(tfm.height() + 5.0, std::clamp(effUnitPt * 0.64, 8.5, 16.5));
    box = box.adjusted(-padLeft, -padTop, padRight, padBot);

    for (const auto& pt : plane.points) {
        const QPointF pPt = mapMathToPage(plane, pt.x, pt.y, plane.is3D ? pt.z : 0.0);
        const QString coordText = !pt.label.trimmed().isEmpty()
                                      ? pt.label.trimmed()
                                      : (plane.is3D
                                             ? QStringLiteral("(%1, %2, %3)").arg(formatNumber(pt.x), formatNumber(pt.y), formatNumber(pt.z))
                                             : QStringLiteral("(%1, %2)").arg(formatNumber(pt.x), formatNumber(pt.y)));
        const double w = std::max(16.0, tfm.horizontalAdvance(coordText) + 10.0);
        const double h = std::max(14.0, tfm.height() + 8.0);
        box = box.united(QRectF(pPt.x() - (pt.x < 0.0 ? w : 10.0), pPt.y() - h, w + 12.0, h * 2.0));
    }
    return box;
}

void PlaneRenderer::render(QPainter& p, const PlaneItem& plane) {
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0, minZ = 0.0, maxZ = 0.0;
    effectiveExtents(plane, minX, maxX, minY, maxY, minZ, maxZ);

    double s = 13.0, padUnits = 0.55, gridPadUnits = 0.15, lw = 1.0, tickHalf = 2.0, headLen = 5.0, dotR = 2.8, tickPt = 5.0, lblPt = 6.0;
    computePlaneMetrics(plane, s, padUnits, gridPadUnits, lw, tickHalf, headLen, dotR, tickPt, lblPt);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QFont lblFont = makeSlenderPlaneFont(lblPt);
    const QFontMetricsF fm(lblFont);

    const QFont tickFont = makeSlenderPlaneFont(tickPt);
    const QFontMetricsF tfm(tickFont);

    // 1) Subtle dashed grid lines aligned cleanly with visible ticks (2D rectangular grid).
    QColor gridCol = plane.color;
    gridCol.setAlpha(44);
    QPen gridPen(gridCol, std::max(0.45, lw * 0.45), Qt::DashLine, Qt::FlatCap);

    if (!plane.is3D && plane.showGridLines) {
        const double gridLoY = plane.showNegY ? (minY - gridPadUnits) : 0.0;
        const double gridHiY = plane.showPosY ? (maxY + gridPadUnits) : 0.0;
        const double gridLoX = plane.showNegX ? (minX - gridPadUnits) : 0.0;
        const double gridHiX = plane.showPosX ? (maxX + gridPadUnits) : 0.0;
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

    // 3) Tick marks & collision-free slender labels
    // Dynamically shrink tick font so ALL generated range numbers fit clearly without dropping ticks.
    double effTickPt = tickPt;
    if (!plane.is3D && plane.ticksX.size() >= 2) {
        QVector<double> xs;
        xs.reserve(plane.ticksX.size());
        double maxLenW = 0.0;
        const QFontMetricsF baseTfm(makeSlenderPlaneFont(tickPt));
        for (const auto& t : plane.ticksX) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosX) || (t.value < 0.0 && !plane.showNegX)) continue;
            xs.push_back(t.value);
            const QString txt = formatTickLabel(t, plane.unitX, plane.appendUnitToTicks);
            maxLenW = std::max(maxLenW, baseTfm.horizontalAdvance(txt));
        }
        std::sort(xs.begin(), xs.end());
        double minGapPx = 1e9;
        for (int i = 1; i < xs.size(); ++i) {
            const double gap = (xs[i] - xs[i - 1]) * s;
            if (gap > 0.05) minGapPx = std::min(minGapPx, gap);
        }
        if (maxLenW > 0.5 && minGapPx < 1e8) {
            const double maxAllowedW = std::max(2.0, minGapPx * 0.88);
            if (maxLenW > maxAllowedW) {
                effTickPt = std::min(effTickPt, std::max(2.6, tickPt * (maxAllowedW / maxLenW)));
            }
        }
    }
    if (!plane.is3D && plane.ticksY.size() >= 2) {
        QVector<double> ys;
        ys.reserve(plane.ticksY.size());
        for (const auto& t : plane.ticksY) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosY) || (t.value < 0.0 && !plane.showNegY)) continue;
            ys.push_back(t.value);
        }
        std::sort(ys.begin(), ys.end());
        double minGapPx = 1e9;
        for (int i = 1; i < ys.size(); ++i) {
            const double gap = (ys[i] - ys[i - 1]) * s;
            if (gap > 0.05) minGapPx = std::min(minGapPx, gap);
        }
        if (minGapPx < 1e8) {
            const double baseH = QFontMetricsF(makeSlenderPlaneFont(tickPt)).height();
            const double maxAllowedH = std::max(2.2, minGapPx * 0.90);
            if (baseH > maxAllowedH) {
                effTickPt = std::min(effTickPt, std::max(2.6, tickPt * (maxAllowedH / baseH)));
            }
        }
    }
    const QFont fittedTickFont = makeSlenderPlaneFont(effTickPt);
    const QFontMetricsF ftfm(fittedTickFont);
    p.setFont(fittedTickFont);
    const QPen tickPen(plane.color, std::max(0.65, lw * 0.72), Qt::SolidLine, Qt::RoundCap);

    QVector<QRectF> occupiedLabels;
    auto canPlaceLabel = [&](const QRectF& candidate, double padX = 0.45, double padY = 0.25) -> bool {
        const QRectF checkRect = candidate.adjusted(-padX, -padY, padX, padY);
        for (const auto& occ : occupiedLabels) {
            if (occ.intersects(checkRect)) {
                return false;
            }
        }
        occupiedLabels.push_back(candidate);
        return true;
    };

    auto prioritizeTicks = [](QVector<PlaneTick> list) -> QVector<PlaneTick> {
        std::sort(list.begin(), list.end(), [](const PlaneTick& a, const PlaneTick& b) {
            const bool ca = !a.label.trimmed().isEmpty();
            const bool cb = !b.label.trimmed().isEmpty();
            if (ca != cb) return ca > cb;  // Custom named ticks always placed first
            return std::abs(a.value) < std::abs(b.value);  // Inner-outward priority keeps labels symmetrical
        });
        return list;
    };

    if (!plane.is3D) {
        // Reserve origin zero spot tucked tightly near (0,0) so -1 on X/Y stays fully visible
        if (plane.showOriginZero) {
            const bool onlyFirstQuad = plane.showPosX && plane.showPosY && !plane.showNegX && !plane.showNegY;
            QFont zeroFont = fittedTickFont;
            zeroFont.setPointSizeF(std::max(2.6, effTickPt * (onlyFirstQuad ? 0.95 : 0.84)));
            const QFontMetricsF zfm(zeroFont);
            const double zw = zfm.horizontalAdvance(QStringLiteral("0"));
            const double zh = zfm.height();
            const QRectF zeroRect(onlyFirstQuad ? (O.x() - zw - 2.5) : (O.x() - zw - 2.0),
                                  O.y() + 1.2, zw + 1.0, zh);
            occupiedLabels.push_back(zeroRect);
            p.setFont(zeroFont);
            p.setPen(plane.color);
            p.drawText(zeroRect, Qt::AlignRight | Qt::AlignTop, QStringLiteral("0"));
            p.setFont(fittedTickFont);
        }

        // X axis ticks (draw all notches and fit ALL labels cleanly centered under each tick)
        for (const auto& t : prioritizeTicks(plane.ticksX)) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosX) || (t.value < 0.0 && !plane.showNegX)) continue;
            const QPointF pt = mapMathToPage(plane, t.value, 0.0);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x(), pt.y() - tickHalf), QPointF(pt.x(), pt.y() + tickHalf));
            const QString txt = formatTickLabel(t, plane.unitX, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                const double tw = ftfm.horizontalAdvance(txt);
                const QRectF exactRect(pt.x() - tw * 0.5, pt.y() + tickHalf + 1.0, tw, ftfm.height());
                if (canPlaceLabel(exactRect, 0.35, 0.25)) {
                    p.setPen(plane.color);
                    p.drawText(exactRect.adjusted(-2.5, 0.0, 2.5, 1.0), Qt::AlignHCenter | Qt::AlignTop, txt);
                } else {
                    // Fallback: draw slightly lower staggered row so no generated tick value disappears!
                    const QRectF staggerRect(pt.x() - tw * 0.5, pt.y() + tickHalf + ftfm.height() + 1.0, tw, ftfm.height());
                    if (canPlaceLabel(staggerRect, 0.35, 0.2)) {
                        p.setPen(plane.color);
                        p.drawText(staggerRect.adjusted(-2.5, 0.0, 2.5, 1.0), Qt::AlignHCenter | Qt::AlignTop, txt);
                    }
                }
            }
        }
        // Y axis ticks (guarantee every tick label, especially -1 / -1cm near 0, stays visible!)
        for (const auto& t : prioritizeTicks(plane.ticksY)) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosY) || (t.value < 0.0 && !plane.showNegY)) continue;
            const QPointF pt = mapMathToPage(plane, 0.0, t.value);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x() - tickHalf, pt.y()), QPointF(pt.x() + tickHalf, pt.y()));
            const QString txt = formatTickLabel(t, plane.unitY, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                const double tw = ftfm.horizontalAdvance(txt);
                const QRectF exactRect(pt.x() - tickHalf - tw - 2.0, pt.y() - ftfm.height() * 0.5, tw, ftfm.height());
                if (canPlaceLabel(exactRect, 0.25, 0.15)) {
                    p.setPen(plane.color);
                    p.drawText(exactRect.adjusted(-3.0, -0.8, 1.0, 0.8), Qt::AlignRight | Qt::AlignVCenter, txt);
                } else {
                    // Fallback 1: shift slightly away from origin so -1 clears '0' on the same side
                    const double dyShift = (t.value < 0.0) ? ftfm.height() * 0.38 : -ftfm.height() * 0.38;
                    const QRectF shiftedRect = exactRect.translated(0.0, dyShift);
                    if (canPlaceLabel(shiftedRect, 0.2, 0.1)) {
                        p.setPen(plane.color);
                        p.drawText(shiftedRect.adjusted(-3.0, -0.8, 1.0, 0.8), Qt::AlignRight | Qt::AlignVCenter, txt);
                    } else {
                        // Fallback 2: place cleanly on the right side of the Y-axis tick so no value ever vanishes
                        const QRectF rightRect(pt.x() + tickHalf + 2.0, pt.y() - ftfm.height() * 0.5, tw, ftfm.height());
                        occupiedLabels.push_back(rightRect);
                        p.setPen(plane.color);
                        p.drawText(rightRect.adjusted(-1.0, -0.8, 3.0, 0.8), Qt::AlignLeft | Qt::AlignVCenter, txt);
                    }
                }
            }
        }
    } else {
        for (const auto& t : prioritizeTicks(plane.ticksX)) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosX) || (t.value < 0.0 && !plane.showNegX)) continue;
            const QPointF pt = mapMathToPage(plane, t.value, 0.0, 0.0);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x(), pt.y() - tickHalf), QPointF(pt.x(), pt.y() + tickHalf));
            const QString txt = formatTickLabel(t, plane.unitX, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                const double tw = tfm.horizontalAdvance(txt);
                const QRectF rect(pt.x() - tw - 3.5, pt.y() - tfm.height() * 0.35, tw, tfm.height());
                if (canPlaceLabel(rect, 1.4, 1.0)) {
                    p.setPen(plane.color);
                    p.drawText(QPointF(pt.x() - tw - 3.5, pt.y() + tfm.ascent() * 0.4), txt);
                }
            }
        }
        for (const auto& t : prioritizeTicks(plane.ticksY)) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosY) || (t.value < 0.0 && !plane.showNegY)) continue;
            const QPointF pt = mapMathToPage(plane, 0.0, t.value, 0.0);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x(), pt.y() - tickHalf), QPointF(pt.x(), pt.y() + tickHalf));
            const QString txt = formatTickLabel(t, plane.unitY, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                const double tw = tfm.horizontalAdvance(txt);
                const QRectF rect(pt.x() + 3.5, pt.y() - tfm.height() * 0.35, tw, tfm.height());
                if (canPlaceLabel(rect, 1.4, 1.0)) {
                    p.setPen(plane.color);
                    p.drawText(QPointF(pt.x() + 3.5, pt.y() + tfm.ascent() * 0.4), txt);
                }
            }
        }
        for (const auto& t : prioritizeTicks(plane.ticksZ)) {
            if (std::abs(t.value) < 1e-6) continue;
            if ((t.value > 0.0 && !plane.showPosZ) || (t.value < 0.0 && !plane.showNegZ)) continue;
            const QPointF pt = mapMathToPage(plane, 0.0, 0.0, t.value);
            p.setPen(tickPen);
            p.drawLine(QPointF(pt.x() - tickHalf, pt.y()), QPointF(pt.x() + tickHalf, pt.y()));
            const QString txt = formatTickLabel(t, plane.unitZ, plane.appendUnitToTicks);
            if (!txt.isEmpty()) {
                const double tw = tfm.horizontalAdvance(txt);
                const QRectF rect(pt.x() + tickHalf + 2.5, pt.y() - tfm.height() * 0.4, tw, tfm.height());
                if (canPlaceLabel(rect, 1.2, 1.0)) {
                    p.setPen(plane.color);
                    p.drawText(QPointF(pt.x() + tickHalf + 2.5, pt.y() + tfm.ascent() * 0.35), txt);
                }
            }
        }
    }

    // 4) Axis titles (slender and compact, tucked right next to arrows)
    p.setFont(lblFont);
    p.setPen(plane.color);
    auto axisTitleWithUnit = [&](const QString& rawName, const QString& unit) {
        return axisTitleWithUnitText(rawName, unit, plane.appendUnitToTicks);
    };

    if (!plane.is3D) {
        if (plane.showPosX) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelX, plane.unitX);
            const QPointF tip = mapMathToPage(plane, maxX + padUnits, 0.0);
            p.drawText(QPointF(tip.x() + 3.5, tip.y() + fm.ascent() * 0.35), lbl);
        }
        if (plane.showNegX) {
            const QString lbl = QStringLiteral("−") + plane.axisLabelX.trimmed();
            const QPointF tip = mapMathToPage(plane, minX - padUnits, 0.0);
            p.drawText(QPointF(tip.x() - fm.horizontalAdvance(lbl) - 3.5, tip.y() + fm.ascent() * 0.35), lbl);
        }
        if (plane.showPosY) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelY, plane.unitY);
            const QPointF tip = mapMathToPage(plane, 0.0, maxY + padUnits);
            p.drawText(QPointF(tip.x() + 4.5, tip.y() + fm.ascent() * 0.45), lbl);
        }
        if (plane.showNegY) {
            const QString lbl = QStringLiteral("−") + plane.axisLabelY.trimmed();
            const QPointF tip = mapMathToPage(plane, 0.0, minY - padUnits);
            p.drawText(QPointF(tip.x() + 4.5, tip.y() + fm.ascent() * 0.35), lbl);
        }
    } else {
        if (plane.showPosX) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelX, plane.unitX);
            const QPointF tip = mapMathToPage(plane, maxX + padUnits, 0.0, 0.0);
            p.drawText(QPointF(tip.x() - fm.horizontalAdvance(lbl) - 3.0, tip.y() + fm.ascent() + 1.0), lbl);
        }
        if (plane.showPosY) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelY, plane.unitY);
            const QPointF tip = mapMathToPage(plane, 0.0, maxY + padUnits, 0.0);
            p.drawText(QPointF(tip.x() + 4.0, tip.y() + fm.ascent() + 1.0), lbl);
        }
        if (plane.showPosZ) {
            const QString lbl = axisTitleWithUnit(plane.axisLabelZ, plane.unitZ);
            const QPointF tip = mapMathToPage(plane, 0.0, 0.0, maxZ + padUnits);
            p.drawText(QPointF(tip.x() + 4.5, tip.y() + fm.ascent() * 0.4), lbl);
        }
    }

    // 5) Plotted coordinates / points (compact crisp labels centered tightly above each dot, collision-free)
    const double ptLabelPt = std::clamp(std::min(tickPt * 0.86, 5.2), 3.3, 5.4);
    const QFont ptLabelFont = makeSlenderPlaneFont(ptLabelPt);
    const QFontMetricsF pfm(ptLabelFont);
    p.setFont(ptLabelFont);

    QVector<QRectF> pointOccupied;
    for (const auto& pt : plane.points) {
        const QPointF pPt = mapMathToPage(plane, pt.x, pt.y, plane.is3D ? pt.z : 0.0);
        pointOccupied.push_back(QRectF(pPt.x() - dotR - 0.8, pPt.y() - dotR - 0.8,
                                       (dotR + 0.8) * 2.0, (dotR + 0.8) * 2.0));
    }

    // First draw all vectors & dots so labels always sit cleanly on top with crisp contrast halos.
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
        p.setPen(QPen(Qt::white, 1.25));
        p.setBrush(pCol);
        p.drawEllipse(pPt, dotR, dotR);
    }

    for (const auto& pt : plane.points) {
        const QPointF pPt = mapMathToPage(plane, pt.x, pt.y, plane.is3D ? pt.z : 0.0);
        const QColor pCol = pt.color.isValid() ? pt.color : QColor(200, 90, 72);
        const QString coordText = !pt.label.trimmed().isEmpty()
                                      ? pt.label.trimmed()
                                      : (plane.is3D
                                             ? QStringLiteral("(%1,%2,%3)").arg(formatNumber(pt.x), formatNumber(pt.y), formatNumber(pt.z))
                                             : QStringLiteral("(%1,%2)").arg(formatNumber(pt.x), formatNumber(pt.y)));
        if (coordText.isEmpty()) {
            continue;
        }
        const double tw = pfm.horizontalAdvance(coordText);
        const double th = pfm.height();
        const double gap = dotR + 1.5;

        // Prefer directly CENTERED ABOVE the dot, then below, then tight offsets so it never looks detached or overlaps.
        const QVector<QRectF> candidates = {
            QRectF(pPt.x() - tw * 0.5, pPt.y() - gap - th, tw, th),           // centered directly above
            QRectF(pPt.x() - tw * 0.5, pPt.y() + gap, tw, th),                // centered directly below
            QRectF(pPt.x() - tw * 0.5, pPt.y() - gap - th * 1.9, tw, th),     // higher above
            QRectF(pPt.x() - tw * 0.5, pPt.y() + gap + th * 0.9, tw, th),     // lower below
            QRectF(pPt.x() + gap, pPt.y() - th * 0.5, tw, th),                // tight right
            QRectF(pPt.x() - gap - tw, pPt.y() - th * 0.5, tw, th),           // tight left
        };
        QRectF chosen = candidates.first();
        for (const auto& cand : candidates) {
            bool collides = false;
            const QRectF check = cand.adjusted(-0.8, -0.4, 0.8, 0.4);
            for (const auto& occ : pointOccupied) {
                if (occ.intersects(check)) {
                    collides = true;
                    break;
                }
            }
            if (!collides) {
                chosen = cand;
                break;
            }
        }
        pointOccupied.push_back(chosen);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 212));
        p.drawRoundedRect(chosen.adjusted(-1.2, -0.3, 1.2, 0.3), 1.8, 1.8);
        p.setPen(pCol);
        p.drawText(chosen.adjusted(-1.5, -0.5, 1.5, 0.5), Qt::AlignCenter, coordText);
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
