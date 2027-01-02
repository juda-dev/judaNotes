#include "model/Beautifier.h"

#include <QFont>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QHash>
#include <QImage>
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QRawFont>
#include <QTextCharFormat>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <numeric>

namespace judanotes {

namespace {

constexpr double kPi = 3.14159265358979323846;

double distSq(const StrokePoint& a, const StrokePoint& b) {
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    return dx * dx + dy * dy;
}

double dist(const StrokePoint& a, const StrokePoint& b) {
    return std::sqrt(distSq(a, b));
}

QVector<StrokePoint> deduplicatePoints(const QVector<StrokePoint>& raw, double minDist = 0.65) {
    if (raw.size() <= 2) {
        return raw;
    }
    QVector<StrokePoint> out;
    out.reserve(raw.size());
    out.push_back(raw.first());
    const double minDistSq = minDist * minDist;
    for (int i = 1; i + 1 < raw.size(); ++i) {
        if (distSq(out.last(), raw[i]) >= minDistSq) {
            out.push_back(raw[i]);
        }
    }
    out.push_back(raw.last());
    return out;
}

/// Identifies sharp cusps/corners (e.g. top of 'A', 'M', 'V', '7', 'z') so smoothing never rounds them away.
QVector<bool> detectCorners(const QVector<StrokePoint>& pts, double cosThreshold = 0.50) {
    const int n = pts.size();
    QVector<bool> pinned(n, false);
    if (n <= 2) {
        pinned.fill(true);
        return pinned;
    }
    pinned[0] = true;
    pinned[n - 1] = true;

    for (int i = 1; i + 1 < n; ++i) {
        const double ax = pts[i].x - pts[i - 1].x;
        const double ay = pts[i].y - pts[i - 1].y;
        const double bx = pts[i + 1].x - pts[i].x;
        const double by = pts[i + 1].y - pts[i].y;
        const double la = std::hypot(ax, ay);
        const double lb = std::hypot(bx, by);
        if (la < 1e-4 || lb < 1e-4) {
            continue;
        }
        const double cosAngle = (ax * bx + ay * by) / (la * lb);
        if (cosAngle < cosThreshold) {
            pinned[i] = true;
        }
    }
    return pinned;
}

/// Volume-preserving Taubin smoothing (positive pass + slight negative pass) respecting pinned corners.
void applyTaubinStep(QVector<StrokePoint>& pts, const QVector<bool>& pinned, double factor) {
    const int n = pts.size();
    if (n <= 2) {
        return;
    }
    QVector<StrokePoint> next = pts;
    for (int i = 1; i + 1 < n; ++i) {
        if (pinned[i]) {
            continue;
        }
        const double mx = 0.5 * (pts[i - 1].x + pts[i + 1].x);
        const double my = 0.5 * (pts[i - 1].y + pts[i + 1].y);
        const float mp = 0.5f * (pts[i - 1].pressure + pts[i + 1].pressure);
        next[i].x = pts[i].x + factor * (mx - pts[i].x);
        next[i].y = pts[i].y + factor * (my - pts[i].y);
        next[i].pressure = pts[i].pressure + static_cast<float>(factor) * (mp - pts[i].pressure);
    }
    pts = std::move(next);
}

QVector<StrokePoint> catmullRomRefine(const QVector<StrokePoint>& pts, const QVector<bool>& pinned) {
    if (pts.size() < 4) {
        return pts;
    }
    QVector<StrokePoint> out;
    out.reserve(pts.size() * 2);
    out.push_back(pts.first());

    for (int i = 0; i + 1 < pts.size(); ++i) {
        const StrokePoint& p1 = pts[i];
        const StrokePoint& p2 = pts[i + 1];
        const double segLen = dist(p1, p2);
        if (segLen > 2.2 && !(pinned[i] && pinned[i + 1])) {
            const StrokePoint& p0 = (i > 0 && !pinned[i]) ? pts[i - 1] : p1;
            const StrokePoint& p3 = (i + 2 < pts.size() && !pinned[i + 1]) ? pts[i + 2] : p2;
            const double t = 0.5;
            const double t2 = t * t;
            const double t3 = t2 * t;
            StrokePoint mid;
            mid.x = 0.5 * ((2.0 * p1.x) + (-p0.x + p2.x) * t +
                           (2.0 * p0.x - 5.0 * p1.x + 4.0 * p2.x - p3.x) * t2 +
                           (-p0.x + 3.0 * p1.x - 3.0 * p2.x + p3.x) * t3);
            mid.y = 0.5 * ((2.0 * p1.y) + (-p0.y + p2.y) * t +
                           (2.0 * p0.y - 5.0 * p1.y + 4.0 * p2.y - p3.y) * t2 +
                           (-p0.y + 3.0 * p1.y - 3.0 * p2.y + p3.y) * t3);
            mid.pressure = 0.5f * (p1.pressure + p2.pressure);
            out.push_back(mid);
        }
        out.push_back(p2);
    }
    return out;
}

struct StrokeMetrics {
    int index = 0;
    QRectF box;
    double minX = 0.0;
    double maxX = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    double centerX = 0.0;
    double centerY = 0.0;
    bool isDot = false;
};

StrokeMetrics measureStroke(const Stroke& s, int idx) {
    StrokeMetrics m;
    m.index = idx;
    if (s.points.isEmpty()) {
        return m;
    }
    m.minX = m.maxX = s.points.first().x;
    m.minY = m.maxY = s.points.first().y;
    for (const auto& p : s.points) {
        m.minX = std::min(m.minX, p.x);
        m.maxX = std::max(m.maxX, p.x);
        m.minY = std::min(m.minY, p.y);
        m.maxY = std::max(m.maxY, p.y);
    }
    m.box = QRectF(m.minX, m.minY, m.maxX - m.minX, m.maxY - m.minY);
    m.centerX = 0.5 * (m.minX + m.maxX);
    m.centerY = 0.5 * (m.minY + m.maxY);
    m.isDot = (m.box.width() < 4.5 && m.box.height() < 4.5);
    return m;
}

double medianValue(QVector<double> vals) {
    if (vals.isEmpty()) {
        return 0.0;
    }
    std::sort(vals.begin(), vals.end());
    const int n = vals.size();
    if (n % 2 == 1) {
        return vals[n / 2];
    }
    return 0.5 * (vals[n / 2 - 1] + vals[n / 2]);
}

/// Estimates dominant near-vertical slant angle (in radians) of a line's strokes.
double estimateLineSlant(const QVector<Stroke>& lineStrokes) {
    QVector<double> angles;
    for (const auto& s : lineStrokes) {
        for (int i = 0; i + 1 < s.points.size(); ++i) {
            const double dx = s.points[i + 1].x - s.points[i].x;
            const double dy = s.points[i + 1].y - s.points[i].y;
            const double len = std::hypot(dx, dy);
            if (len < 1.5) {
                continue;
            }
            // Consider segments predominantly vertical (within +-26 deg of vertical).
            if (std::abs(dy) > 2.0 * std::abs(dx)) {
                const double signedDx = (dy > 0) ? dx : -dx;
                const double signedDy = std::abs(dy);
                angles.push_back(std::atan2(signedDx, signedDy));
            }
        }
    }
    if (angles.size() < 4) {
        return 0.0;
    }
    const double med = medianValue(angles);
    return std::clamp(med, -0.32, 0.32);
}

}  // namespace

QVector<StrokePoint> Beautifier::smoothStroke(const QVector<StrokePoint>& raw, int strength) {
    if (raw.size() <= 2 || strength <= 0) {
        return raw;
    }
    QVector<StrokePoint> pts = deduplicatePoints(raw, 0.70);
    if (pts.size() <= 2) {
        return pts;
    }
    const QVector<bool> pinned = detectCorners(pts, 0.52);
    const int passes = std::clamp(strength, 1, 6);
    for (int i = 0; i < passes; ++i) {
        applyTaubinStep(pts, pinned, 0.44);
        applyTaubinStep(pts, pinned, -0.36);
    }
    if (strength >= 2 && pts.size() >= 4 && pts.size() < 600) {
        pts = catmullRomRefine(pts, pinned);
        const QVector<bool> refinedPinned = detectCorners(pts, 0.45);
        applyTaubinStep(pts, refinedPinned, 0.25);
    }
    return pts;
}

QVector<Stroke> Beautifier::beautifyAndAlignStrokes(
    const QVector<Stroke>& strokes,
    double gridSize,
    const BeautifyOptions& opts) {
    if (strokes.isEmpty()) {
        return strokes;
    }

    QVector<Stroke> result = strokes;
    QVector<StrokeMetrics> inkMetrics;
    inkMetrics.reserve(strokes.size());

    for (int i = 0; i < strokes.size(); ++i) {
        const auto& s = strokes[i];
        if (s.isShape || s.isHighlighter || s.layer == 0 || s.points.isEmpty()) {
            continue;
        }
        inkMetrics.push_back(measureStroke(s, i));
    }

    if (inkMetrics.isEmpty()) {
        return result;
    }

    // Sort ink strokes top-to-bottom then left-to-right to form writing lines.
    std::sort(inkMetrics.begin(), inkMetrics.end(), [](const StrokeMetrics& a, const StrokeMetrics& b) {
        if (std::abs(a.centerY - b.centerY) > 6.0) {
            return a.centerY < b.centerY;
        }
        return a.minX < b.minX;
    });

    // Cluster into horizontal writing lines.
    QVector<QVector<StrokeMetrics>> lines;
    const double lineMergeThreshold = std::max(14.0, gridSize * 0.92);

    for (const auto& m : inkMetrics) {
        int bestLine = -1;
        double bestDist = lineMergeThreshold;
        for (int li = 0; li < lines.size(); ++li) {
            QVector<double> bases;
            for (const auto& existing : lines[li]) {
                if (!existing.isDot) {
                    bases.push_back(existing.maxY);
                }
            }
            const double refY = bases.isEmpty() ? lines[li].first().centerY : medianValue(bases);
            const double dy = m.isDot ? std::abs(m.centerY - (refY - gridSize * 0.45)) : std::abs(m.maxY - refY);
            if (dy < bestDist) {
                bestDist = dy;
                bestLine = li;
            }
        }
        if (bestLine >= 0) {
            lines[bestLine].push_back(m);
        } else {
            lines.push_back({m});
        }
    }

    // Process each writing line independently.
    for (const auto& line : lines) {
        QVector<double> baseYs;
        QVector<double> normalHeights;
        double sumX = 0.0;
        int nonDotCount = 0;

        for (const auto& m : line) {
            if (!m.isDot) {
                baseYs.push_back(m.maxY);
                if (m.box.height() > 3.0 && m.box.height() < gridSize * 2.2) {
                    normalHeights.push_back(m.box.height());
                }
                sumX += m.centerX;
                ++nonDotCount;
            }
        }
        if (nonDotCount == 0) {
            continue;
        }

        const double medBaseY = medianValue(baseYs);
        const double medHeight = normalHeights.isEmpty() ? gridSize * 0.72 : medianValue(normalHeights);
        const double meanX = sumX / nonDotCount;

        // Robust linear regression for baseline slope (deskewing tilted lines).
        double slope = 0.0;
        if (opts.levelBaseline && nonDotCount >= 3) {
            double sxx = 0.0;
            double sxy = 0.0;
            double weightSum = 0.0;
            double xAvg = 0.0;
            double yAvg = 0.0;
            QVector<StrokeMetrics> inliers;
            for (const auto& m : line) {
                if (!m.isDot && std::abs(m.maxY - medBaseY) <= gridSize * 0.48) {
                    inliers.push_back(m);
                    xAvg += m.centerX;
                    yAvg += m.maxY;
                }
            }
            if (inliers.size() >= 3) {
                xAvg /= inliers.size();
                yAvg /= inliers.size();
                for (const auto& m : inliers) {
                    const double dx = m.centerX - xAvg;
                    const double dy = m.maxY - yAvg;
                    sxx += dx * dx;
                    sxy += dx * dy;
                    weightSum += std::abs(dx);
                }
                if (sxx > 400.0 && weightSum > 20.0) {
                    slope = std::clamp(sxy / sxx, -0.16, 0.16);
                }
            }
        }

        // Snap baseline onto nearest grid line (resting 1.1 pt cleanly above the blue line).
        double targetBaseY = medBaseY;
        if (opts.alignToGrid && gridSize > 4.0) {
            targetBaseY = std::round(medBaseY / gridSize) * gridSize - 1.1;
        }
        const double lineShiftY = targetBaseY - medBaseY;

        QVector<Stroke> lineStrokes;
        lineStrokes.reserve(line.size());
        for (const auto& m : line) {
            lineStrokes.push_back(result[m.index]);
        }
        const double slantAngle = opts.normalizeSlant ? estimateLineSlant(lineStrokes) : 0.0;
        // Gently correct awkward accidental slant jitter by 35% while keeping natural cursive tilt.
        const double shearFactor = -0.35 * std::tan(slantAngle);

        for (const auto& m : line) {
            Stroke& s = result[m.index];

            // 1) Smooth handwriting curves with corner preservation.
            if (opts.smoothCurves) {
                s.points = smoothStroke(s.points, opts.smoothingPasses);
            }

            // 2) Deskew line slope + shift line onto grid baseline.
            const double slopeShift = -(m.centerX - meanX) * slope;
            double glyphSnapShift = 0.0;

            if (opts.alignToGrid && !m.isDot) {
                const double leveledBottom = m.maxY + slopeShift + lineShiftY;
                const double err = targetBaseY - leveledBottom;
                // Only pull strokes belonging to the baseline (ignore deep descenders like g/p/y or high accents).
                if (std::abs(err) <= gridSize * 0.36) {
                    glyphSnapShift = err * 0.72;
                }
            }

            // 3) Subtle vertical scale regularization if a word is slightly tiny/oversized without breaking capitals.
            double yScale = 1.0;
            if (!m.isDot && medHeight > 4.0 && m.box.height() > 4.0 && m.box.height() < gridSize * 1.45) {
                const double ratio = medHeight / m.box.height();
                if (ratio > 0.78 && ratio < 1.28) {
                    yScale = 1.0 + 0.18 * (ratio - 1.0);
                }
            }

            const double anchorY = m.maxY;
            for (auto& pt : s.points) {
                if (opts.normalizeSlant && !m.isDot) {
                    pt.x += (anchorY - pt.y) * shearFactor;
                }
                pt.y = anchorY + (pt.y - anchorY) * yScale + slopeShift + lineShiftY + glyphSnapShift;
            }
        }
    }

    return result;
}

Stroke Beautifier::makeLine(QPointF a, QPointF b, QColor color, double width, bool dashed) {
    Stroke s;
    s.id = nextItemId();
    s.color = color;
    s.baseWidth = width;
    s.isDashed = dashed;
    s.isShape = true;
    s.points = {
        {a.x(), a.y(), 0.55f},
        {b.x(), b.y(), 0.55f},
    };
    return s;
}

Stroke Beautifier::makeRect(QRectF rect, QColor color, double width, bool fillWhite, int layer) {
    const QRectF r = rect.normalized();
    Stroke s;
    s.id = nextItemId();
    s.color = color;
    s.baseWidth = width;
    s.isFillWhite = fillWhite;
    s.isShape = true;
    s.layer = layer;
    s.points = {
        {r.left(), r.top(), 0.55f},
        {r.right(), r.top(), 0.55f},
        {r.right(), r.bottom(), 0.55f},
        {r.left(), r.bottom(), 0.55f},
        {r.left(), r.top(), 0.55f},
    };
    return s;
}

Stroke Beautifier::makeEllipse(QRectF rect, QColor color, double width) {
    const QRectF r = rect.normalized();
    Stroke s;
    s.id = nextItemId();
    s.color = color;
    s.baseWidth = width;
    s.isShape = true;
    constexpr int kSegments = 64;
    s.points.reserve(kSegments + 1);
    const double cx = r.center().x();
    const double cy = r.center().y();
    const double rx = r.width() * 0.5;
    const double ry = r.height() * 0.5;
    for (int i = 0; i <= kSegments; ++i) {
        const double theta = (2.0 * kPi * i) / kSegments;
        s.points.push_back({cx + rx * std::cos(theta), cy + ry * std::sin(theta), 0.55f});
    }
    return s;
}

QVector<Stroke> Beautifier::makeArrow(QPointF a, QPointF b, bool doubleEnded, QColor color, double width, bool dashed) {
    QVector<Stroke> out;
    out.push_back(makeLine(a, b, color, width, dashed));

    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double len = std::hypot(dx, dy);
    if (len < 4.0) {
        return out;
    }

    const double headLen = std::clamp(len * 0.16, 6.0, 12.0);
    const double angle = std::atan2(dy, dx);
    const double spread = 0.44;  // ~25 deg

    auto addHead = [&](QPointF tip, double dirAngle) {
        QPointF h1(tip.x() - headLen * std::cos(dirAngle - spread), tip.y() - headLen * std::sin(dirAngle - spread));
        QPointF h2(tip.x() - headLen * std::cos(dirAngle + spread), tip.y() - headLen * std::sin(dirAngle + spread));
        Stroke head;
        head.id = nextItemId();
        head.color = color;
        head.baseWidth = width;
        head.isShape = true;
        head.points = {
            {h1.x(), h1.y(), 0.55f},
            {tip.x(), tip.y(), 0.55f},
            {h2.x(), h2.y(), 0.55f},
        };
        out.push_back(head);
    };

    addHead(b, angle);
    if (doubleEnded) {
        addHead(a, angle + kPi);
    }
    return out;
}

GeneratedDiagram Beautifier::makeCartesian2D(QPointF center, double halfSpan, double gridSize, QColor color, double width) {
    GeneratedDiagram diag;
    // Full 4-quadrant axes (-X..+X, -Y..+Y).
    diag.strokes.append(makeArrow({center.x() - halfSpan, center.y()}, {center.x() + halfSpan, center.y()}, true, color, width));
    diag.strokes.append(makeArrow({center.x(), center.y() + halfSpan}, {center.x(), center.y() - halfSpan}, true, color, width));

    // Tick marks spaced along gridSize.
    const double step = std::max(10.0, gridSize);
    for (double d = step; d < halfSpan - 12.0; d += step) {
        diag.strokes.push_back(makeLine({center.x() + d, center.y() - 3.0}, {center.x() + d, center.y() + 3.0}, color, width * 0.75));
        diag.strokes.push_back(makeLine({center.x() - d, center.y() - 3.0}, {center.x() - d, center.y() + 3.0}, color, width * 0.75));
        diag.strokes.push_back(makeLine({center.x() - 3.0, center.y() - d}, {center.x() + 3.0, center.y() - d}, color, width * 0.75));
        diag.strokes.push_back(makeLine({center.x() - 3.0, center.y() + d}, {center.x() + 3.0, center.y() + d}, color, width * 0.75));
    }

    diag.texts.push_back({nextItemId(), {center.x() + halfSpan - 12.0, center.y() + 6.0}, QStringLiteral("X"), color, 11.0});
    diag.texts.push_back({nextItemId(), {center.x() - halfSpan + 2.0, center.y() + 6.0}, QStringLiteral("-X"), color, 10.5});
    diag.texts.push_back({nextItemId(), {center.x() + 7.0, center.y() - halfSpan + 2.0}, QStringLiteral("Y"), color, 11.0});
    diag.texts.push_back({nextItemId(), {center.x() + 7.0, center.y() + halfSpan - 16.0}, QStringLiteral("-Y"), color, 10.5});
    return diag;
}

GeneratedDiagram Beautifier::makeCartesian3D(QPointF origin, double axisLen, double gridSize, QColor color, double width) {
    GeneratedDiagram diag;
    // Standard 30-degree isometric 3D coordinate system (+Z up, +X down-left, +Y down-right, plus dashed negative axes).
    const double cos30 = std::cos(kPi / 6.0);
    const double sin30 = std::sin(kPi / 6.0);
    const double negLen = axisLen * 0.68;

    const QPointF posZ(origin.x(), origin.y() - axisLen);
    const QPointF negZ(origin.x(), origin.y() + negLen);
    const QPointF posX(origin.x() - axisLen * cos30, origin.y() + axisLen * sin30);
    const QPointF negX(origin.x() + negLen * cos30, origin.y() - negLen * sin30);
    const QPointF posY(origin.x() + axisLen * cos30, origin.y() + axisLen * sin30);
    const QPointF negY(origin.x() - negLen * cos30, origin.y() - negLen * sin30);

    // Positive solid axes with arrows.
    diag.strokes.append(makeArrow(origin, posZ, false, color, width));
    diag.strokes.append(makeArrow(origin, posX, false, color, width));
    diag.strokes.append(makeArrow(origin, posY, false, color, width));

    // Negative dashed extensions with subtle arrowheads.
    diag.strokes.append(makeArrow(origin, negZ, false, color, width * 0.85, true));
    diag.strokes.append(makeArrow(origin, negX, false, color, width * 0.85, true));
    diag.strokes.append(makeArrow(origin, negY, false, color, width * 0.85, true));

    // Tick marks along positive axes.
    const double step = std::max(12.0, gridSize);
    for (double d = step; d < axisLen - 12.0; d += step) {
        diag.strokes.push_back(makeLine({origin.x() - 3.0, origin.y() - d}, {origin.x() + 3.0, origin.y() - d}, color, width * 0.7));
        const QPointF tx(origin.x() - d * cos30, origin.y() + d * sin30);
        diag.strokes.push_back(makeLine({tx.x(), tx.y() - 3.0}, {tx.x(), tx.y() + 3.0}, color, width * 0.7));
        const QPointF ty(origin.x() + d * cos30, origin.y() + d * sin30);
        diag.strokes.push_back(makeLine({ty.x(), ty.y() - 3.0}, {ty.x(), ty.y() + 3.0}, color, width * 0.7));
    }

    diag.texts.push_back({nextItemId(), {posZ.x() + 6.0, posZ.y() - 4.0}, QStringLiteral("Z"), color, 11.0});
    diag.texts.push_back({nextItemId(), {posX.x() - 14.0, posX.y() + 2.0}, QStringLiteral("X"), color, 11.0});
    diag.texts.push_back({nextItemId(), {posY.x() + 4.0, posY.y() + 2.0}, QStringLiteral("Y"), color, 11.0});
    return diag;
}

QVector<Stroke> Beautifier::makeIsometricPatch(QRectF rect, double gridSize) {
    QVector<Stroke> out;
    const QRectF r = rect.normalized();
    if (r.width() < 24.0 || r.height() < 24.0) {
        return out;
    }

    // Layer 0 white background rectangle with subtle border covers underlying square grid cleanly.
    const QColor borderColor(148, 163, 184);
    const QColor isoLineColor(196, 210, 226);
    out.push_back(makeRect(r, borderColor, 1.0, true, 0));

    const double step = std::max(12.0, gridSize);
    const double dx = step * std::cos(kPi / 6.0);
    const double dy = step * std::sin(kPi / 6.0);
    const double slope = dy / dx;  // tan(30 deg)

    auto addClippedLine = [&](QPointF p1, QPointF p2) {
        // Liang-Barsky clip to r.
        double t0 = 0.0;
        double t1 = 1.0;
        const double ldx = p2.x() - p1.x();
        const double ldy = p2.y() - p1.y();
        const double p[4] = {-ldx, ldx, -ldy, ldy};
        const double q[4] = {p1.x() - r.left(), r.right() - p1.x(), p1.y() - r.top(), r.bottom() - p1.y()};
        for (int i = 0; i < 4; ++i) {
            if (std::abs(p[i]) < 1e-8) {
                if (q[i] < 0.0) {
                    return;
                }
            } else {
                const double t = q[i] / p[i];
                if (p[i] < 0.0) {
                    t0 = std::max(t0, t);
                } else {
                    t1 = std::min(t1, t);
                }
            }
        }
        if (t0 < t1) {
            Stroke s = makeLine(
                {p1.x() + t0 * ldx, p1.y() + t0 * ldy},
                {p1.x() + t1 * ldx, p1.y() + t1 * ldy},
                isoLineColor,
                0.70);
            s.layer = 0;
            out.push_back(s);
        }
    };

    // Vertical lines at spacing dx.
    for (double x = r.left() + dx; x < r.right() - 1.0; x += dx) {
        addClippedLine({x, r.top()}, {x, r.bottom()});
    }

    // +30 deg and -30 deg diagonal isometric families spaced by step vertically.
    const double spanY = r.width() * slope;
    for (double y = r.top() - spanY; y <= r.bottom() + spanY; y += step) {
        addClippedLine({r.left(), y}, {r.right(), y + spanY});
        addClippedLine({r.left(), y}, {r.right(), y - spanY});
    }

    return out;
}

QVector<Stroke> Beautifier::makeGridPatch(QRectF rect, double gridSize) {
    QVector<Stroke> out;
    const QRectF r = rect.normalized();
    if (r.width() < 24.0 || r.height() < 24.0) {
        return out;
    }

    const QColor borderColor(148, 163, 184);
    const QColor gridLineColor(206, 222, 240);
    out.push_back(makeRect(r, borderColor, 1.0, true, 0));

    const double step = std::max(10.0, gridSize);
    for (double x = r.left() + step; x < r.right() - 1.0; x += step) {
        Stroke s = makeLine({x, r.top()}, {x, r.bottom()}, gridLineColor, 0.70);
        s.layer = 0;
        out.push_back(s);
    }
    for (double y = r.top() + step; y < r.bottom() - 1.0; y += step) {
        Stroke s = makeLine({r.left(), y}, {r.right(), y}, gridLineColor, 0.70);
        s.layer = 0;
        out.push_back(s);
    }
    return out;
}

Stroke Beautifier::makeHighlightRect(QRectF rect, QColor color) {
    const QRectF r = rect.normalized();
    Stroke s;
    s.id = nextItemId();
    s.color = color;
    s.baseWidth = 1.0;
    s.isHighlighter = true;
    s.isHighlightRect = true;
    s.isShape = true;
    s.layer = 1;
    s.points = {
        {r.left(), r.top(), 0.5f},
        {r.right(), r.top(), 0.5f},
        {r.right(), r.bottom(), 0.5f},
        {r.left(), r.bottom(), 0.5f},
    };
    return s;
}

QPainterPath Beautifier::buildWordHighlightContour(const WordHighlight& wh) {
    if (wh.text.isEmpty()) {
        return {};
    }
    const QString key = wh.text + QLatin1Char('|') + wh.fontFamily + QLatin1Char('|') +
                        QString::number(qRound(wh.fontSize * 100.0));
    static std::mutex cacheMu;
    static QHash<QString, QPainterPath> contourCache;
    {
        std::lock_guard<std::mutex> lock(cacheMu);
        auto it = contourCache.constFind(key);
        if (it != contourCache.constEnd()) {
            return it.value().translated(wh.pos);
        }
    }

    static const QImage dpi72Ref = []() {
        QImage img(1, 1, QImage::Format_RGB32);
        img.setDotsPerMeterX(2835);
        img.setDotsPerMeterY(2835);
        return img;
    }();
    QFont f(wh.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : wh.fontFamily);
    f.setPointSizeF(std::max(4.5, wh.fontSize));
    f.setWeight(QFont::Light);

    QTextLayout layout(wh.text, f, &dpi72Ref);
    layout.beginLayout();
    QTextLine line = layout.createLine();
    if (line.isValid()) {
        line.setLineWidth(2000.0);
        line.setPosition(QPointF(0.0, 0.0));
    }
    layout.endLayout();

    QPainterPath relContour;
    const QList<QGlyphRun> runs = layout.glyphRuns();
    for (const QGlyphRun& run : runs) {
        const QRawFont rawFont = run.rawFont();
        const QVector<quint32> glyphs = run.glyphIndexes();
        const QVector<QPointF> positions = run.positions();
        const int count = std::min(glyphs.size(), positions.size());
        for (int i = 0; i < count; ++i) {
            QPainterPath gp = rawFont.pathForGlyph(glyphs[i]);
            gp.translate(positions[i]);
            relContour.addPath(gp);
        }
    }

    {
        std::lock_guard<std::mutex> lock(cacheMu);
        if (contourCache.size() > 512) {
            contourCache.clear();
        }
        contourCache.insert(key, relContour);
    }
    return relContour.translated(wh.pos);
}

QRectF Beautifier::wordHighlightBounds(const WordHighlight& wh) {
    const QPainterPath path = buildWordHighlightContour(wh);
    if (path.isEmpty()) {
        return {};
    }
    const double pad = std::max(2.0, wh.thickness * 0.55);
    return path.boundingRect().adjusted(-pad, -pad, pad, pad);
}

void Beautifier::renderWordHighlight(QPainter& p, const WordHighlight& wh) {
    const QPainterPath base = buildWordHighlightContour(wh);
    if (base.isEmpty()) {
        return;
    }
    const double strokeW = std::max(3.0, wh.thickness);
    const QString haloKey = wh.text + QLatin1Char('|') + wh.fontFamily + QLatin1Char('|') +
                            QString::number(qRound(wh.fontSize * 100.0)) + QLatin1Char('|') +
                            QString::number(qRound(strokeW * 20.0));
    static std::mutex haloMu;
    static QHash<QString, QPainterPath> haloCache;
    QPainterPath relHalo;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(haloMu);
        auto it = haloCache.constFind(haloKey);
        if (it != haloCache.constEnd()) {
            relHalo = it.value();
            found = true;
        }
    }
    if (!found) {
        const QPainterPath localBase = base.translated(-wh.pos);
        QPainterPathStroker stroker;
        stroker.setWidth(strokeW);
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        relHalo = stroker.createStroke(localBase).united(localBase);
        relHalo.setFillRule(Qt::WindingFill);
        std::lock_guard<std::mutex> lock(haloMu);
        if (haloCache.size() > 512) {
            haloCache.clear();
        }
        haloCache.insert(haloKey, relHalo);
    }

    QColor hc = wh.color;
    hc.setAlpha(138);
    p.save();
    p.setPen(Qt::NoPen);
    p.fillPath(relHalo.translated(wh.pos), hc);
    p.restore();
}

QString Beautifier::normalizeHandwrittenCase(const QString& text) {
    if (text.isEmpty()) {
        return text;
    }
    QString out = text.normalized(QString::NormalizationForm_C);
    int i = 0;
    while (i < out.size()) {
        while (i < out.size() && !out.at(i).isLetter()) {
            ++i;
        }
        if (i >= out.size()) {
            break;
        }
        const int start = i;
        int lowerCount = 0;
        int upperCount = 0;
        while (i < out.size() && out.at(i).isLetter()) {
            if (out.at(i).isUpper()) {
                ++upperCount;
            } else if (out.at(i).isLower()) {
                ++lowerCount;
            }
            ++i;
        }
        const int len = i - start;
        // Leave alphanumeric technical tokens (e.g. "IPv4", "IPv6", "H2O", "MHz2") untouched.
        const bool touchesDigit = (start > 0 && out.at(start - 1).isDigit()) ||
                                  (i < out.size() && out.at(i).isDigit());
        if (!touchesDigit && len >= 2 && lowerCount > 0 && upperCount > 0) {
            if (out.at(start).isLower()) {
                // Word starts lowercase (e.g. "entonceS", "gonOrrea"): clear spurious mid/end uppercase.
                for (int k = start; k < i; ++k) {
                    out[k] = out.at(k).toLower();
                }
            } else if (upperCount > 1) {
                // Word starts uppercase + contains lowercase + spurious mid/end uppercase ("VaInereta", "EntonceS"):
                // keep leading capital, lowercase the rest.
                for (int k = start + 1; k < i; ++k) {
                    out[k] = out.at(k).toLower();
                }
            }
        }
    }
    return out;
}

QVector<TextColorSpan> Beautifier::sliceColorSpans(const QVector<TextColorSpan>& spans, int start, int length) {
    QVector<TextColorSpan> out;
    if (length <= 0 || spans.isEmpty()) {
        return out;
    }
    const int end = start + length;
    for (const auto& sp : spans) {
        if (!sp.color.isValid() || sp.length <= 0) {
            continue;
        }
        const int s0 = std::max(start, sp.start);
        const int s1 = std::min(end, sp.start + sp.length);
        if (s1 > s0) {
            out.push_back({s0 - start, s1 - s0, sp.color});
        }
    }
    return out;
}

QVector<TextRange> Beautifier::sliceTextRanges(const QVector<TextRange>& spans, int start, int length) {
    QVector<TextRange> out;
    if (length <= 0 || spans.isEmpty()) {
        return out;
    }
    const int end = start + length;
    for (const auto& sp : spans) {
        if (sp.length <= 0) {
            continue;
        }
        const int s0 = std::max(start, sp.start);
        const int s1 = std::min(end, sp.start + sp.length);
        if (s1 > s0) {
            out.push_back({s0 - start, s1 - s0});
        }
    }
    return out;
}

void Beautifier::renderRichTextItem(QPainter& p, const TextItem& t, const QFont& font, double maxW) {
    if (t.colorSpans.isEmpty() && t.boldSpans.isEmpty()) {
        p.setPen(t.color);
        p.setFont(font);
        p.drawText(QRectF(t.pos.x(), t.pos.y(), maxW, 600.0), Qt::TextWordWrap, t.text);
        return;
    }
    p.save();
    p.setPen(t.color);
    p.setFont(font);
    const QFontMetricsF fm(font, p.device());
    const double lineSpacing = fm.lineSpacing();
    double curY = t.pos.y();

    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    int offset = 0;
    const QStringList paras = t.text.split(QLatin1Char('\n'));
    for (const QString& para : paras) {
        const int paraLen = para.size();
        if (paraLen > 0) {
            QTextLayout layout(para, font, p.device());
            layout.setTextOption(opt);

            QList<QTextLayout::FormatRange> formats;
            for (const auto& sp : t.colorSpans) {
                if (!sp.color.isValid() || sp.length <= 0) {
                    continue;
                }
                const int s0 = std::max(offset, sp.start);
                const int s1 = std::min(offset + paraLen, sp.start + sp.length);
                if (s1 > s0) {
                    QTextLayout::FormatRange fr;
                    fr.start = s0 - offset;
                    fr.length = s1 - s0;
                    fr.format.setForeground(sp.color);
                    formats.push_back(fr);
                }
            }
            for (const auto& br : t.boldSpans) {
                if (br.length <= 0) {
                    continue;
                }
                const int s0 = std::max(offset, br.start);
                const int s1 = std::min(offset + paraLen, br.start + br.length);
                if (s1 > s0) {
                    QTextLayout::FormatRange fr;
                    fr.start = s0 - offset;
                    fr.length = s1 - s0;
                    fr.format.setFontWeight(QFont::Bold);
                    formats.push_back(fr);
                }
            }
            if (!formats.isEmpty()) {
                layout.setFormats(formats);
            }

            layout.beginLayout();
            while (true) {
                QTextLine line = layout.createLine();
                if (!line.isValid()) {
                    break;
                }
                line.setLineWidth(maxW);
                line.setPosition(QPointF(0.0, curY - t.pos.y()));
                curY += std::max(lineSpacing, line.height());
            }
            layout.endLayout();
            layout.draw(&p, t.pos);
        } else {
            curY += lineSpacing;
        }
        offset += paraLen + 1;
    }
    p.restore();
}

QRectF Beautifier::richTextItemBounds(const TextItem& t, const QFont& font, const QPaintDevice* device, double maxW) {
    if (!t.boldSpans.isEmpty()) {
        double totalH = 0.0;
        double maxLineW = 0.0;
        const QFontMetricsF fm(font, device);
        const double lineSpacing = fm.lineSpacing();
        QTextOption opt;
        opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        int offset = 0;
        for (const QString& para : t.text.split(QLatin1Char('\n'))) {
            const int paraLen = para.size();
            if (paraLen > 0) {
                QTextLayout layout(para, font, device);
                layout.setTextOption(opt);
                QList<QTextLayout::FormatRange> formats;
                for (const auto& br : t.boldSpans) {
                    if (br.length <= 0) continue;
                    const int s0 = std::max(offset, br.start);
                    const int s1 = std::min(offset + paraLen, br.start + br.length);
                    if (s1 > s0) {
                        QTextLayout::FormatRange fr;
                        fr.start = s0 - offset;
                        fr.length = s1 - s0;
                        fr.format.setFontWeight(QFont::Bold);
                        formats.push_back(fr);
                    }
                }
                if (!formats.isEmpty()) {
                    layout.setFormats(formats);
                }
                layout.beginLayout();
                while (true) {
                    QTextLine line = layout.createLine();
                    if (!line.isValid()) break;
                    line.setLineWidth(maxW);
                    line.setPosition(QPointF(0.0, totalH));
                    maxLineW = std::max(maxLineW, line.naturalTextWidth());
                    totalH += std::max(lineSpacing, line.height());
                }
                layout.endLayout();
            } else {
                totalH += lineSpacing;
            }
            offset += paraLen + 1;
        }
        return QRectF(t.pos.x(), t.pos.y(), std::max(8.0, maxLineW), std::max(fm.height(), totalH));
    }
    const QFontMetricsF fm(font, device);
    QRectF br = fm.boundingRect(QRectF(t.pos.x(), t.pos.y(), maxW, 600.0), Qt::TextWordWrap, t.text);
    if (br.width() < 4.0) {
        br.setWidth(8.0);
    }
    if (br.height() < 6.0) {
        br.setHeight(fm.height());
    }
    return br;
}

double Beautifier::richTextItemLastBaselineOffset(const TextItem& t, const QFont& font, const QPaintDevice* device, double maxW) {
    const QFontMetricsF fm(font, device);
    if (t.text.isEmpty()) {
        return fm.ascent();
    }
    const double lineSpacing = fm.lineSpacing();
    double totalH = 0.0;
    double lastBaseline = fm.ascent();
    bool sawLine = false;
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    int offset = 0;
    for (const QString& para : t.text.split(QLatin1Char('\n'))) {
        const int paraLen = para.size();
        if (paraLen > 0) {
            QTextLayout layout(para, font, device);
            layout.setTextOption(opt);
            if (!t.boldSpans.isEmpty()) {
                QList<QTextLayout::FormatRange> formats;
                for (const auto& br : t.boldSpans) {
                    if (br.length <= 0) continue;
                    const int s0 = std::max(offset, br.start);
                    const int s1 = std::min(offset + paraLen, br.start + br.length);
                    if (s1 > s0) {
                        QTextLayout::FormatRange fr;
                        fr.start = s0 - offset;
                        fr.length = s1 - s0;
                        fr.format.setFontWeight(QFont::Bold);
                        formats.push_back(fr);
                    }
                }
                if (!formats.isEmpty()) {
                    layout.setFormats(formats);
                }
            }
            layout.beginLayout();
            while (true) {
                QTextLine line = layout.createLine();
                if (!line.isValid()) break;
                line.setLineWidth(maxW);
                line.setPosition(QPointF(0.0, totalH));
                lastBaseline = totalH + line.ascent();
                sawLine = true;
                totalH += std::max(lineSpacing, line.height());
            }
            layout.endLayout();
        } else {
            lastBaseline = totalH + fm.ascent();
            totalH += lineSpacing;
        }
        offset += paraLen + 1;
    }
    return sawLine ? lastBaseline : fm.ascent();
}

QPointF Beautifier::snapPointToGrid(QPointF pt, double gridSize) {
    if (gridSize <= 1.0) {
        return pt;
    }
    return {std::round(pt.x() / gridSize) * gridSize, std::round(pt.y() / gridSize) * gridSize};
}

QPointF Beautifier::snapAngle(QPointF a, QPointF b, double stepDegrees) {
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double len = std::hypot(dx, dy);
    if (len < 1e-4) {
        return b;
    }
    const double stepRad = stepDegrees * kPi / 180.0;
    const double angle = std::round(std::atan2(dy, dx) / stepRad) * stepRad;
    return {a.x() + len * std::cos(angle), a.y() + len * std::sin(angle)};
}

}  // namespace judanotes
