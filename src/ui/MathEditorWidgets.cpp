#include "ui/MathEditorWidgets.h"

#include "model/MathLayout.h"
#include "ui/MathBlockNav.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QTabletEvent>
#include <algorithm>
#include <climits>
#include <cmath>

namespace judanotes {

namespace {

double padPointToSegmentDist(QPointF p, QPointF a, QPointF b) {
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double lenSq = dx * dx + dy * dy;
    if (lenSq < 1e-6) {
        return std::hypot(p.x() - a.x(), p.y() - a.y());
    }
    const double t = std::clamp(((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / lenSq, 0.0, 1.0);
    return std::hypot(p.x() - (a.x() + t * dx), p.y() - (a.y() + t * dy));
}

bool padStrokeHitsCircle(const Stroke& s, QPointF center, double radius) {
    if (s.points.isEmpty()) {
        return false;
    }
    if (!s.boundingBox().adjusted(-radius, -radius, radius, radius).contains(center)) {
        return false;
    }
    if (s.points.size() == 1) {
        return std::hypot(center.x() - s.points[0].x, center.y() - s.points[0].y) <= radius;
    }
    for (int i = 0; i + 1 < s.points.size(); ++i) {
        if (padPointToSegmentDist(center,
                                  QPointF(s.points[i].x, s.points[i].y),
                                  QPointF(s.points[i + 1].x, s.points[i + 1].y)) <= radius) {
            return true;
        }
    }
    return false;
}

double strokePolyLength(const QVector<StrokePoint>& pts) {
    double total = 0.0;
    for (int i = 0; i + 1 < pts.size(); ++i) {
        total += std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y);
    }
    return total;
}

bool erasePadStrokeByCircle(const Stroke& s, QPointF center, double radius, QVector<Stroke>& outPieces) {
    outPieces.clear();
    if (!padStrokeHitsCircle(s, center, radius)) {
        return false;
    }
    if (s.points.size() <= 1) {
        return true;
    }

    const double rSq = radius * radius;
    auto inside = [&](const StrokePoint& pt) {
        const double dx = pt.x - center.x();
        const double dy = pt.y - center.y();
        return (dx * dx + dy * dy) <= rSq;
    };
    auto lerpPt = [](const StrokePoint& a, const StrokePoint& b, double t) -> StrokePoint {
        return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                static_cast<float>(a.pressure + (b.pressure - a.pressure) * t)};
    };

    QVector<QVector<StrokePoint>> runs;
    QVector<StrokePoint> curRun;
    auto flushRun = [&]() {
        if (curRun.size() >= 2 && strokePolyLength(curRun) >= 0.8) {
            runs.push_back(curRun);
        }
        curRun.clear();
    };

    for (int i = 0; i + 1 < s.points.size(); ++i) {
        const StrokePoint& a = s.points[i];
        const StrokePoint& b = s.points[i + 1];
        const bool aIn = inside(a);
        const bool bIn = inside(b);

        if (aIn && bIn) {
            flushRun();
            continue;
        }

        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double fx = a.x - center.x();
        const double fy = a.y - center.y();
        const double A = dx * dx + dy * dy;
        const double B = 2.0 * (fx * dx + fy * dy);
        const double C = fx * fx + fy * fy - rSq;
        const double disc = B * B - 4.0 * A * C;

        if (A < 1e-8 || disc <= 0.0) {
            if (curRun.isEmpty()) {
                curRun.push_back(a);
            }
            curRun.push_back(b);
            continue;
        }

        const double sqrtD = std::sqrt(disc);
        const double t1 = (-B - sqrtD) / (2.0 * A);
        const double t2 = (-B + sqrtD) / (2.0 * A);

        if (!aIn && bIn) {
            const double tCut = std::clamp(t1, 0.0, 1.0);
            if (curRun.isEmpty()) {
                curRun.push_back(a);
            }
            curRun.push_back(lerpPt(a, b, tCut));
            flushRun();
        } else if (aIn && !bIn) {
            const double tCut = std::clamp(t2, 0.0, 1.0);
            flushRun();
            curRun.push_back(lerpPt(a, b, tCut));
            curRun.push_back(b);
        } else if (t2 > 0.0 && t1 < 1.0 && t1 < t2) {
            if (curRun.isEmpty()) {
                curRun.push_back(a);
            }
            curRun.push_back(lerpPt(a, b, std::clamp(t1, 0.0, 1.0)));
            flushRun();
            curRun.push_back(lerpPt(a, b, std::clamp(t2, 0.0, 1.0)));
            curRun.push_back(b);
        } else {
            if (curRun.isEmpty()) {
                curRun.push_back(a);
            }
            curRun.push_back(b);
        }
    }
    flushRun();

    for (auto& run : runs) {
        Stroke piece = s;
        piece.points = std::move(run);
        outPieces.push_back(std::move(piece));
    }
    return true;
}

}  // namespace

MiniInkPadWidget::MiniInkPadWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("miniInkPadCanvas"));
    setMinimumHeight(86);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_TabletTracking, true);
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
    setToolTip(QStringLiteral(
        "Dibuja con lápiz o ratón. Mantén el botón borrador del lápiz Huion "
        "(clic derecho o botón 'Borrador') para borrar solo una parte sin limpiar todo."));
}

void MiniInkPadWidget::clear() {
    m_strokes.clear();
    m_current = Stroke{};
    m_drawing = false;
    m_erasing = false;
    if (m_manualEraserMode) {
        setEraserMode(false);
    } else {
        updateHoverEraser(false);
        update();
    }
}

void MiniInkPadWidget::setEraserMode(bool enabled) {
    if (m_manualEraserMode == enabled) {
        return;
    }
    m_manualEraserMode = enabled;
    updateHoverEraser(m_manualEraserMode || m_erasing);
    emit eraserModeChanged(m_manualEraserMode);
    update();
}

void MiniInkPadWidget::setEraserRadius(double radiusPx) {
    const double clamped = std::clamp(radiusPx, 2.0, 28.0);
    if (std::abs(m_eraserRadius - clamped) < 0.05) {
        return;
    }
    m_eraserRadius = clamped;
    if (m_hoverVisible && (m_hoverEraser || m_erasing || m_manualEraserMode)) {
        update();
    }
}

bool MiniInkPadWidget::eraseAtPoint(const QPointF& pt) {
    bool changed = false;
    QVector<Stroke> pieces;
    for (int i = m_strokes.size() - 1; i >= 0; --i) {
        if (erasePadStrokeByCircle(m_strokes[i], pt, m_eraserRadius, pieces)) {
            m_strokes.removeAt(i);
            for (int k = 0; k < pieces.size(); ++k) {
                m_strokes.insert(i + k, std::move(pieces[k]));
            }
            changed = true;
        }
    }
    if (changed) {
        update();
    }
    return changed;
}

void MiniInkPadWidget::updateHoverEraser(bool isEraser) {
    const bool showEraser = isEraser || m_manualEraserMode || m_erasing;
    const bool changed = (m_hoverEraser != showEraser);
    m_hoverEraser = showEraser;
    if (m_hoverVisible && showEraser) {
        setCursor(Qt::BlankCursor);
    } else {
        setCursor(Qt::CrossCursor);
    }
    if (changed) {
        update();
    }
}

void MiniInkPadWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool eraserActive = m_hoverEraser || m_erasing || m_manualEraserMode;
    const QRectF r = rect().adjusted(1, 1, -1, -1);
    p.setBrush(QColor(255, 255, 255));
    p.setPen(eraserActive ? QPen(QColor(220, 38, 38, 210), 1.6)
                          : QPen(QColor(86, 98, 120), 1.2));
    p.drawRoundedRect(r, 6.0, 6.0);

    // Baseline & faint guide rule (draw 2 writing baselines when expanded tall in TextBuilderDialog)
    p.setPen(QPen(QColor(218, 226, 240), 1.0, Qt::DashLine));
    if (height() >= 135) {
        p.drawLine(QPointF(10.0, height() * 0.38), QPointF(width() - 10.0, height() * 0.38));
        p.drawLine(QPointF(10.0, height() * 0.76), QPointF(width() - 10.0, height() * 0.76));
    } else {
        const double baseY = height() * 0.72;
        p.drawLine(QPointF(10.0, baseY), QPointF(width() - 10.0, baseY));
    }

    if (m_strokes.isEmpty() && !m_drawing) {
        p.setPen(QColor(156, 165, 180));
        QFont f = font();
        f.setPointSize(9);
        p.setFont(f);
        p.drawText(rect().adjusted(8, 4, -8, -4), Qt::AlignCenter,
                   QStringLiteral("Área opcional de escritura a mano (lápiz o ratón)"));
    } else {
        auto drawOneStroke = [&p](const Stroke& st) {
            if (st.points.isEmpty()) {
                return;
            }
            p.setPen(QPen(QColor(25, 32, 48), 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (st.points.size() == 1) {
                p.drawPoint(QPointF(st.points[0].x, st.points[0].y));
                return;
            }
            QPainterPath path;
            path.moveTo(st.points[0].x, st.points[0].y);
            for (int i = 1; i < st.points.size(); ++i) {
                path.lineTo(st.points[i].x, st.points[i].y);
            }
            p.drawPath(path);
        };

        for (const auto& s : m_strokes) {
            drawOneStroke(s);
        }
        if (m_drawing) {
            drawOneStroke(m_current);
        }
    }

    if (eraserActive) {
        // Subtle pill badge so user immediately sees eraser mode is engaged.
        QFont bf = font();
        bf.setPointSizeF(7.5);
        bf.setBold(true);
        p.setFont(bf);
        const QFontMetricsF fm(bf);
        const QString badgeText = QStringLiteral("Borrador");
        const QRectF pill(width() - fm.horizontalAdvance(badgeText) - 20.0, 5.0,
                          fm.horizontalAdvance(badgeText) + 12.0, 15.0);
        p.setBrush(QColor(239, 68, 68, 30));
        p.setPen(QPen(QColor(220, 38, 38, 170), 1.0));
        p.drawRoundedRect(pill, 4.0, 4.0);
        p.setPen(QColor(185, 28, 28));
        p.drawText(pill, Qt::AlignCenter, badgeText);
    }

    if (m_hoverVisible && eraserActive) {
        // Mirror CanvasWidget's crisp red dashed circular eraser cursor + center crosshair.
        const double rPx = std::max(2.5, m_eraserRadius);
        p.setBrush(QColor(239, 68, 68, 26));
        p.setPen(QPen(QColor(255, 255, 255, 220), 2.2));
        p.drawEllipse(m_hoverPos, rPx, rPx);
        p.setPen(QPen(QColor(220, 38, 38, 215), 1.3, Qt::DashLine));
        p.drawEllipse(m_hoverPos, rPx, rPx);
        p.setPen(QPen(QColor(220, 38, 38, 220), 1.2));
        p.drawLine(QPointF(m_hoverPos.x() - 2.5, m_hoverPos.y()),
                   QPointF(m_hoverPos.x() + 2.5, m_hoverPos.y()));
        p.drawLine(QPointF(m_hoverPos.x(), m_hoverPos.y() - 2.5),
                   QPointF(m_hoverPos.x(), m_hoverPos.y() + 2.5));
    }
}

void MiniInkPadWidget::tabletEvent(QTabletEvent* ev) {
    const QPointF pt = ev->position();
    const bool isEraserBtn = (ev->pointerType() == QPointingDevice::PointerType::Eraser ||
                              (ev->buttons() & Qt::RightButton) != 0);
    switch (ev->type()) {
    case QEvent::TabletEnterProximity:
        m_hoverPos = pt;
        m_hoverVisible = true;
        updateHoverEraser(isEraserBtn);
        ev->accept();
        break;
    case QEvent::TabletLeaveProximity:
        m_hoverVisible = false;
        if (!m_erasing) {
            updateHoverEraser(false);
        }
        update();
        ev->accept();
        break;
    case QEvent::TabletPress:
        m_tabletDown = true;
        m_hoverPos = pt;
        m_hoverVisible = true;
        if (isEraserBtn || ev->button() == Qt::RightButton || m_manualEraserMode) {
            updateHoverEraser(true);
            beginErase(pt);
        } else {
            updateHoverEraser(false);
            beginStroke(pt, ev->pressure());
        }
        ev->accept();
        break;
    case QEvent::TabletMove: {
        m_hoverPos = pt;
        m_hoverVisible = true;
        if (m_erasing) {
            updateHoverEraser(true);
            eraseAlongTo(pt);
            update();
            ev->accept();
        } else if (m_drawing) {
            updateHoverEraser(false);
            appendPoint(pt, ev->pressure());
            ev->accept();
        } else {
            const bool wasEraser = m_hoverEraser;
            updateHoverEraser(isEraserBtn);
            if (m_hoverEraser || wasEraser) {
                update();
            }
            ev->accept();
        }
        break;
    }
    case QEvent::TabletRelease:
        m_hoverPos = pt;
        if (m_erasing) {
            endErase();
        } else if (m_drawing) {
            endStroke();
        }
        m_tabletDown = false;
        updateHoverEraser(isEraserBtn);
        update();
        ev->accept();
        break;
    default:
        ev->ignore();
        break;
    }
}

void MiniInkPadWidget::mousePressEvent(QMouseEvent* ev) {
    if (m_tabletDown) {
        return;
    }
    const QPointF pt = ev->position();
    m_hoverPos = pt;
    m_hoverVisible = true;
    if (ev->button() == Qt::RightButton || (ev->button() == Qt::LeftButton && m_manualEraserMode)) {
        updateHoverEraser(true);
        beginErase(pt);
        ev->accept();
        return;
    }
    if (ev->button() == Qt::LeftButton) {
        updateHoverEraser(false);
        beginStroke(pt, 1.0f);
        ev->accept();
    }
}

void MiniInkPadWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (m_tabletDown) {
        return;
    }
    const QPointF pt = ev->position();
    m_hoverPos = pt;
    m_hoverVisible = true;
    if (m_erasing) {
        eraseAlongTo(pt);
        update();
        ev->accept();
        return;
    }
    if (m_drawing) {
        appendPoint(pt, 1.0f);
        ev->accept();
        return;
    }
    const bool wantEraser = (ev->buttons() & Qt::RightButton) != 0 || m_manualEraserMode;
    const bool wasEraser = m_hoverEraser;
    updateHoverEraser(wantEraser);
    if (m_hoverEraser || wasEraser) {
        update();
    }
}

void MiniInkPadWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (m_tabletDown) {
        return;
    }
    if (m_erasing && (ev->button() == Qt::RightButton || ev->button() == Qt::LeftButton)) {
        endErase();
        updateHoverEraser((ev->buttons() & Qt::RightButton) != 0);
        update();
        ev->accept();
        return;
    }
    if (m_drawing && ev->button() == Qt::LeftButton) {
        endStroke();
        ev->accept();
    }
}

void MiniInkPadWidget::leaveEvent(QEvent* ev) {
    m_hoverVisible = false;
    if (!m_erasing) {
        m_hoverEraser = m_manualEraserMode;
        setCursor(Qt::CrossCursor);
    }
    update();
    QWidget::leaveEvent(ev);
}

void MiniInkPadWidget::beginStroke(const QPointF& pt, float pressure) {
    m_drawing = true;
    m_erasing = false;
    m_current = Stroke{};
    m_current.color = QColor(25, 32, 48);
    m_current.baseWidth = 2.2;
    m_current.points.push_back(StrokePoint{pt.x(), pt.y(), pressure > 0.0f ? pressure : 1.0f});
    update();
}

void MiniInkPadWidget::appendPoint(const QPointF& pt, float pressure) {
    if (!m_current.points.isEmpty()) {
        const auto& last = m_current.points.last();
        if (std::hypot(pt.x() - last.x, pt.y() - last.y) < 1.2) {
            return;
        }
    }
    m_current.points.push_back(StrokePoint{pt.x(), pt.y(), pressure > 0.0f ? pressure : 1.0f});
    update();
}

void MiniInkPadWidget::endStroke() {
    m_drawing = false;
    if (!m_current.points.isEmpty()) {
        m_strokes.push_back(std::move(m_current));
    }
    m_current = Stroke{};
    update();
}

void MiniInkPadWidget::beginErase(const QPointF& pt) {
    m_drawing = false;
    m_erasing = true;
    m_lastErasePt = pt;
    eraseAtPoint(pt);
    update();
}

void MiniInkPadWidget::eraseAlongTo(const QPointF& pt) {
    const double dist = std::hypot(pt.x() - m_lastErasePt.x(), pt.y() - m_lastErasePt.y());
    const double step = std::max(1.0, m_eraserRadius * 0.45);
    if (dist <= step) {
        eraseAtPoint(pt);
    } else {
        const int n = std::max(1, static_cast<int>(std::ceil(dist / step)));
        for (int k = 1; k <= n; ++k) {
            const double t = static_cast<double>(k) / static_cast<double>(n);
            eraseAtPoint(QPointF(m_lastErasePt.x() + (pt.x() - m_lastErasePt.x()) * t,
                                 m_lastErasePt.y() + (pt.y() - m_lastErasePt.y()) * t));
        }
    }
    m_lastErasePt = pt;
}

void MiniInkPadWidget::endErase() {
    m_erasing = false;
}

namespace {

// Filter hitTargets down to atomic leaf targets (no other valid target strictly nested inside)
// so clicking/dragging selects exact characters/tokens instead of swallowing giant container blocks.
QVector<MathSlotTarget> extractLeafTargets(const QVector<MathSlotTarget>& all) {
    QVector<MathSlotTarget> valid;
    valid.reserve(all.size());
    for (const auto& t : all) {
        if (t.srcEnd > t.srcStart && t.rect.isValid()) {
            valid.push_back(t);
        }
    }
    QVector<MathSlotTarget> leaves;
    leaves.reserve(valid.size());
    for (int i = 0; i < valid.size(); ++i) {
        const auto& a = valid[i];
        bool hasStrictChild = false;
        for (int j = 0; j < valid.size(); ++j) {
            if (i == j) continue;
            const auto& b = valid[j];
            const bool nested = (b.srcStart >= a.srcStart && b.srcEnd <= a.srcEnd) &&
                                (b.srcEnd - b.srcStart < a.srcEnd - a.srcStart);
            if (nested) {
                hasStrictChild = true;
                break;
            }
        }
        if (!hasStrictChild) {
            leaves.push_back(a);
        }
    }
    return leaves.isEmpty() ? valid : leaves;
}

QRectF unionRectForCleanSpan(const QVector<MathSlotTarget>& leaves, int startClean, int endClean) {
    QRectF out;
    for (const auto& t : leaves) {
        if (t.srcEnd > startClean && t.srcStart < endClean) {
            out = out.isNull() ? t.rect : out.united(t.rect);
        }
    }
    return out;
}

int findNearestLeafIndex(const QVector<MathSlotTarget>& leaves, const QPointF& pt) {
    // 1) Prefer exact strict hit on the smallest-area atom (no bloated margin stealing adjacent ')' vs 'i'!).
    int bestIdx = -1;
    double bestArea = 1e18;
    for (int i = 0; i < leaves.size(); ++i) {
        if (leaves[i].rect.contains(pt)) {
            const double area = leaves[i].rect.width() * leaves[i].rect.height();
            if (area < bestArea) {
                bestArea = area;
                bestIdx = i;
            }
        }
    }
    if (bestIdx >= 0) {
        return bestIdx;
    }
    // 2) Vertical-column priority for short horizontal operators ('-', '+', '=', '·', ',') so clicking
    // slightly above or below a minus sign hits '-' cleanly instead of jumping sideways to tall 'i'!
    double bestColDist = 1e18;
    double bestColArea = 1e18;
    for (int i = 0; i < leaves.size(); ++i) {
        const QRectF& r = leaves[i].rect;
        if (pt.x() >= r.left() - 1.5 && pt.x() <= r.right() + 1.5 &&
            pt.y() >= r.top() - 9.0 && pt.y() <= r.bottom() + 9.0) {
            const double dx = std::abs(pt.x() - r.center().x());
            const double area = r.width() * r.height();
            if (dx < bestColDist - 0.1 || (std::abs(dx - bestColDist) <= 0.1 && area < bestColArea)) {
                bestColDist = dx;
                bestColArea = area;
                bestIdx = i;
            }
        }
    }
    if (bestIdx >= 0) {
        return bestIdx;
    }
    // 3) Tiny 1.5 pt tolerance for thin symbols like ')', '|', '-', ','.
    for (int i = 0; i < leaves.size(); ++i) {
        if (leaves[i].rect.adjusted(-1.5, -1.5, 1.5, 1.5).contains(pt)) {
            const double area = leaves[i].rect.width() * leaves[i].rect.height();
            if (area < bestArea) {
                bestArea = area;
                bestIdx = i;
            }
        }
    }
    if (bestIdx >= 0) {
        return bestIdx;
    }
    double bestDist = 1e18;
    for (int i = 0; i < leaves.size(); ++i) {
        const QRectF& r = leaves[i].rect;
        const double dx = (pt.x() < r.left()) ? (r.left() - pt.x()) : (pt.x() > r.right() ? (pt.x() - r.right()) : 0.0);
        const double dy = (pt.y() < r.top()) ? (r.top() - pt.y()) : (pt.y() > r.bottom() ? (pt.y() - r.bottom()) : 0.0);
        const double d = std::hypot(dx, dy);
        if (d < bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    return bestIdx;
}

QString compactSelectionLabel(const QString& cleanLatex, int s, int e) {
    QString raw = cleanLatex.mid(s, std::max(0, e - s)).trimmed();
    raw.replace(QStringLiteral("\\left("), QStringLiteral("("));
    raw.replace(QStringLiteral("\\right)"), QStringLiteral(")"));
    raw.replace(QStringLiteral("\\left["), QStringLiteral("["));
    raw.replace(QStringLiteral("\\right]"), QStringLiteral("]"));
    raw.replace(QStringLiteral("\\left\\langle"), QStringLiteral("⟨"));
    raw.replace(QStringLiteral("\\right\\rangle"), QStringLiteral("⟩"));
    raw.replace(QStringLiteral("\\left\\{"), QStringLiteral("{"));
    raw.replace(QStringLiteral("\\right\\}"), QStringLiteral("}"));
    raw.replace(QStringLiteral("\\left|"), QStringLiteral("|"));
    raw.replace(QStringLiteral("\\right|"), QStringLiteral("|"));
    raw.replace(QStringLiteral("\\times"), QStringLiteral("×"));
    raw.replace(QStringLiteral("\\cdot"), QStringLiteral("·"));
    raw.replace(QStringLiteral("\\sin"), QStringLiteral("sin"));
    raw.replace(QStringLiteral("\\cos"), QStringLiteral("cos"));
    raw.replace(QStringLiteral("\\tan"), QStringLiteral("tan"));
    static const QRegularExpression reCol(QStringLiteral("\\\\color\\{[^{}]+\\}\\{([^{}]*)\\}"));
    raw.replace(reCol, QStringLiteral("\\1"));
    raw = raw.simplified();
    if (raw.size() > 30) {
        raw = raw.left(29) + QStringLiteral("…");
    }
    return raw;
}

}  // namespace

MathPreviewWidget::MathPreviewWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("mathPreviewCanvas"));
    setMinimumSize(280, 165);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setAttribute(Qt::WA_TabletTracking, true);
}

void MathPreviewWidget::setPreviewItem(const MathItem& item) {
    m_item = item;
    update();
}

void MathPreviewWidget::setInteractiveSelectionState(bool enabled,
                                                   const MathItem& cleanItem,
                                                   int selStartClean,
                                                   int selEndClean) {
    m_interactive = enabled;
    m_cleanItem = cleanItem;
    m_selStartClean = selStartClean;
    m_selEndClean = selEndClean;
    setCursor(enabled ? Qt::IBeamCursor : Qt::ArrowCursor);
    if (enabled) {
        setToolTip(QStringLiteral(
            "Clic: mover cursor · Arrastrar: seleccionar término exacto (con vista previa en vivo) · "
            "Doble clic: seleccionar grupo completo (paréntesis, fracción, exponente)."));
    }
    update();
}

void MathPreviewWidget::setEditBoxes(bool enabled, const QVector<QPair<int, int>>& cleanRanges) {
    m_showEditBoxes = enabled;
    m_editBoxRangesClean = cleanRanges;
    update();
}

bool MathPreviewWidget::computeMapping(QRectF& frameOut, double& scaleOut, QPointF& boundsCenterOut) const {
    frameOut = QRectF(rect()).adjusted(2, 2, -2, -2);
    if (m_item.latex.trimmed().isEmpty()) {
        scaleOut = 1.0;
        boundsCenterOut = QPointF(0.0, 0.0);
        return false;
    }
    MathItem local = m_item;
    local.pos = QPointF(0.0, 0.0);
    const QRectF b = MathLayout::bounds(local);
    const double availW = std::max(40.0, frameOut.width() - 18.0);
    const double availH = std::max(32.0, frameOut.height() - 12.0);
    const double fitScale = std::min(availW / std::max(8.0, b.width()),
                                     availH / std::max(8.0, b.height()));
    scaleOut = std::clamp(fitScale * 0.94, 0.45, 4.6);
    boundsCenterOut = b.center();
    return true;
}

QPointF MathPreviewWidget::widgetToMathLocal(QPointF widgetPt) const {
    QRectF frame;
    double scale = 1.0;
    QPointF bc;
    if (!computeMapping(frame, scale, bc)) {
        return QPointF(0.0, 0.0);
    }
    return (widgetPt - frame.center()) / std::max(0.01, scale) + bc;
}

double MathPreviewWidget::computeScaleForCurrentSize() const {
    if (m_item.latex.trimmed().isEmpty()) {
        return 1.0;
    }
    MathItem local = m_item;
    local.pos = QPointF(0.0, 0.0);
    const QRectF b = MathLayout::bounds(local);
    const double w = std::max(280.0, double(width()));
    const double h = std::max(165.0, double(height()));
    const double availW = std::max(40.0, w - 30.0);
    const double availH = std::max(40.0, h - 24.0);
    const double fitScale = std::min(availW / std::max(8.0, b.width()),
                                     availH / std::max(8.0, b.height()));
    return std::clamp(fitScale * 0.86, 0.35, 4.6);
}

void MathPreviewWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF frame = rect().adjusted(2, 2, -2, -2);
    p.setBrush(Qt::white);
    p.setPen(QPen(QColor(72, 85, 108), 1.4));
    p.drawRoundedRect(frame, 8.0, 8.0);

    p.save();
    p.setClipRect(frame.adjusted(2, 2, -2, -2));

    QRectF dummyFrame;
    double scale = 1.0;
    QPointF bc;
    if (!computeMapping(dummyFrame, scale, bc)) {
        p.restore();
        return;
    }
    m_lastScaleUsed = scale;

    // Subtle proportional notebook grid lines matching the magnified preview
    p.setPen(QPen(QColor(238, 242, 248), 1.0));
    const double gridStep = 24.0 * std::clamp(scale * 0.55, 1.0, 2.2);
    for (double y = frame.top() + gridStep; y < frame.bottom(); y += gridStep) {
        p.drawLine(QPointF(frame.left(), y), QPointF(frame.right(), y));
    }
    for (double x = frame.left() + gridStep; x < frame.right(); x += gridStep) {
        p.drawLine(QPointF(x, frame.top()), QPointF(x, frame.bottom()));
    }

    p.save();
    p.translate(frame.center());
    p.scale(scale, scale);

    if (m_interactive && !m_cleanItem.latex.trimmed().isEmpty()) {
        MathItem cleanLocal = m_cleanItem;
        cleanLocal.pos = QPointF(0.0, 0.0);
        const auto allTargets = MathLayout::hitTargets(cleanLocal);
        const auto leafTargets = extractLeafTargets(allTargets);

        // 1) Faint dashed editable boxes around navigable structural groups (edit mode / existing formulas).
        if (m_showEditBoxes && !m_editBoxRangesClean.isEmpty()) {
            p.setBrush(QColor(148, 163, 184, 18));
            p.setPen(QPen(QColor(100, 116, 139, 95), 0.75 / std::max(0.5, scale), Qt::DashLine));
            for (const auto& rg : m_editBoxRangesClean) {
                const QRectF box = unionRectForCleanSpan(leafTargets, rg.first, rg.second);
                if (!box.isNull()) {
                    p.drawRoundedRect(box.translated(-bc).adjusted(-1.2, -1.0, 1.2, 1.0), 2.0, 2.0);
                }
            }
        }

        // 2) Subtle hover outline so user sees exact atom BEFORE clicking/dragging.
        if (!m_draggingSel && m_hoverEndClean > m_hoverStartClean) {
            const QRectF hb = unionRectForCleanSpan(leafTargets, m_hoverStartClean, m_hoverEndClean);
            if (!hb.isNull()) {
                p.setBrush(QColor(59, 130, 246, 26));
                p.setPen(QPen(QColor(59, 130, 246, 150), 0.9 / std::max(0.5, scale)));
                p.drawRoundedRect(hb.translated(-bc).adjusted(-1.2, -1.0, 1.2, 1.0), 2.2, 2.2);
            }
        }

        // 3) Active selection highlight (shows LIVE drag selection while dragging, or committed selection otherwise!).
        const int drawSelS = (m_draggingSel && m_liveDragEndClean > m_liveDragStartClean) ? m_liveDragStartClean : m_selStartClean;
        const int drawSelE = (m_draggingSel && m_liveDragEndClean > m_liveDragStartClean) ? m_liveDragEndClean : m_selEndClean;
        if (drawSelE > drawSelS) {
            const QRectF selBox = unionRectForCleanSpan(leafTargets, drawSelS, drawSelE);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(59, 130, 246, m_draggingSel ? 76 : 56));
            for (const auto& t : leafTargets) {
                if (t.srcEnd > drawSelS && t.srcStart < drawSelE) {
                    p.drawRoundedRect(t.rect.translated(-bc).adjusted(-1.2, -1.0, 1.2, 1.0), 2.4, 2.4);
                }
            }
            if (!selBox.isNull()) {
                const QRectF sb = selBox.translated(-bc).adjusted(-1.6, -1.2, 1.6, 1.2);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(QColor(37, 99, 235, m_draggingSel ? 235 : 195), 1.1 / std::max(0.5, scale), Qt::SolidLine));
                p.drawRoundedRect(sb, 2.8, 2.8);
                // Crisp edge handles while actively selecting so start/end boundaries are unmistakable.
                if (m_draggingSel) {
                    p.setPen(QPen(QColor(29, 78, 216), 1.8 / std::max(0.5, scale)));
                    p.drawLine(QPointF(sb.left(), sb.top() - 1.5), QPointF(sb.left(), sb.bottom() + 1.5));
                    p.drawLine(QPointF(sb.right(), sb.top() - 1.5), QPointF(sb.right(), sb.bottom() + 1.5));
                }
            }
        }
    }

    MathItem local = m_item;
    local.pos = QPointF(-bc.x(), -bc.y());
    MathLayout::render(p, local, true);
    p.restore();

    if (m_interactive && m_draggingSel) {
        const double moveDist = std::hypot(m_currWidgetPt.x() - m_pressWidgetPt.x(),
                                           m_currWidgetPt.y() - m_pressWidgetPt.y());
        if (moveDist > 4.0) {
            const QRectF r = QRectF(m_pressWidgetPt, m_currWidgetPt).normalized();
            p.setPen(QPen(QColor(37, 99, 235, 130), 1.0, Qt::DotLine));
            p.setBrush(QColor(59, 130, 246, 18));
            p.drawRoundedRect(r, 3.0, 3.0);
        }
    }

    // Crisp subtle status badge showing the exact live dragged, selected, or hovered expression!
    if (m_interactive && !m_cleanItem.latex.trimmed().isEmpty()) {
        QString badgeText;
        QColor badgeBg(30, 64, 175, 215);
        if (m_draggingSel && m_liveDragEndClean > m_liveDragStartClean) {
            badgeText = QStringLiteral("Sel: ") + compactSelectionLabel(m_cleanItem.latex, m_liveDragStartClean, m_liveDragEndClean);
        } else if (m_selEndClean > m_selStartClean) {
            badgeText = QStringLiteral("Sel: ") + compactSelectionLabel(m_cleanItem.latex, m_selStartClean, m_selEndClean);
        } else if (!m_draggingSel && m_hoverEndClean > m_hoverStartClean) {
            badgeText = compactSelectionLabel(m_cleanItem.latex, m_hoverStartClean, m_hoverEndClean);
            badgeBg = QColor(51, 65, 85, 190);
        }
        if (!badgeText.isEmpty()) {
            QFont bf = font();
            bf.setPixelSize(10);
            bf.setBold(true);
            p.setFont(bf);
            const QFontMetrics fm(bf);
            const QRect tr = fm.boundingRect(badgeText).adjusted(-5, -2, 5, 2);
            const QRectF pill(frame.left() + 6.0, frame.top() + 5.0, tr.width(), tr.height());
            p.setPen(Qt::NoPen);
            p.setBrush(badgeBg);
            p.drawRoundedRect(pill, 4.0, 4.0);
            p.setPen(Qt::white);
            p.drawText(pill, Qt::AlignCenter, badgeText);
        }
    }
    p.restore();
}

void MathPreviewWidget::updateHoverAt(QPointF widgetPt) {
    if (!m_interactive || m_cleanItem.latex.trimmed().isEmpty()) {
        if (m_hoverEndClean > m_hoverStartClean) {
            m_hoverStartClean = -1;
            m_hoverEndClean = -1;
            update();
        }
        return;
    }
    MathItem cleanLocal = m_cleanItem;
    cleanLocal.pos = QPointF(0.0, 0.0);
    const auto leaves = extractLeafTargets(MathLayout::hitTargets(cleanLocal));
    const QPointF pt = widgetToMathLocal(widgetPt);
    int bestIdx = -1;
    double bestArea = 1e18;
    for (int i = 0; i < leaves.size(); ++i) {
        if (leaves[i].rect.contains(pt)) {
            const double area = leaves[i].rect.width() * leaves[i].rect.height();
            if (area < bestArea) {
                bestArea = area;
                bestIdx = i;
            }
        }
    }
    if (bestIdx < 0) {
        double bestColDist = 1e18;
        for (int i = 0; i < leaves.size(); ++i) {
            const QRectF& r = leaves[i].rect;
            if (pt.x() >= r.left() - 1.5 && pt.x() <= r.right() + 1.5 &&
                pt.y() >= r.top() - 9.0 && pt.y() <= r.bottom() + 9.0) {
                const double dx = std::abs(pt.x() - r.center().x());
                if (dx < bestColDist) {
                    bestColDist = dx;
                    bestIdx = i;
                }
            }
        }
    }
    const int ns = (bestIdx >= 0) ? leaves[bestIdx].srcStart : -1;
    const int ne = (bestIdx >= 0) ? leaves[bestIdx].srcEnd : -1;
    if (ns != m_hoverStartClean || ne != m_hoverEndClean) {
        m_hoverStartClean = ns;
        m_hoverEndClean = ne;
        update();
    }
}

bool MathPreviewWidget::computeDragRangeClean(QPointF pStartWidget, QPointF pEndWidget, int& outStart, int& outEnd) const {
    outStart = -1;
    outEnd = -1;
    if (m_cleanItem.latex.trimmed().isEmpty()) {
        return false;
    }
    MathItem cleanLocal = m_cleanItem;
    cleanLocal.pos = QPointF(0.0, 0.0);
    const auto leaves = extractLeafTargets(MathLayout::hitTargets(cleanLocal));
    if (leaves.isEmpty()) {
        return false;
    }
    const QPointF p1 = widgetToMathLocal(pStartWidget);
    const QPointF p2 = widgetToMathLocal(pEndWidget);

    // Granular leaf sweep: anchor leaf -> current leaf by srcStart order!
    // When dragging mainly horizontally, avoid grabbing unrelated taller lines/exponents outside the sweep band.
    const int idx1 = findNearestLeafIndex(leaves, p1);
    const int idx2 = findNearestLeafIndex(leaves, p2);
    if (idx1 < 0 || idx2 < 0) {
        return false;
    }
    int s = std::min(leaves[idx1].srcStart, leaves[idx2].srcStart);
    int e = std::max(leaves[idx1].srcEnd, leaves[idx2].srcEnd);

    // Also include any leaf whose center lies inside the drag rectangle (for 2D boxes across fractions/matrices).
    const QRectF dragRect = QRectF(p1, p2).normalized();
    if (dragRect.height() > 14.0) {
        for (const auto& t : leaves) {
            if (dragRect.contains(t.rect.center())) {
                s = std::min(s, t.srcStart);
                e = std::max(e, t.srcEnd);
            }
        }
    }

    mathnav::snapSpanToBalancedLatex(m_cleanItem.latex, s, e);
    if (e > s) {
        outStart = s;
        outEnd = e;
        return true;
    }
    return false;
}

void MathPreviewWidget::handlePointerPress(QPointF widgetPt) {
    m_draggingSel = true;
    m_pressWidgetPt = widgetPt;
    m_currWidgetPt = widgetPt;
    m_liveDragStartClean = -1;
    m_liveDragEndClean = -1;
    update();
}

void MathPreviewWidget::handlePointerMove(QPointF widgetPt) {
    if (!m_draggingSel) {
        updateHoverAt(widgetPt);
        return;
    }
    m_currWidgetPt = widgetPt;
    const double moveDist = std::hypot(m_currWidgetPt.x() - m_pressWidgetPt.x(),
                                       m_currWidgetPt.y() - m_pressWidgetPt.y());
    if (moveDist > 4.0) {
        computeDragRangeClean(m_pressWidgetPt, m_currWidgetPt, m_liveDragStartClean, m_liveDragEndClean);
    } else {
        m_liveDragStartClean = -1;
        m_liveDragEndClean = -1;
    }
    update();
}

void MathPreviewWidget::handlePointerRelease(QPointF widgetPt) {
    if (!m_draggingSel) {
        return;
    }
    m_draggingSel = false;
    m_currWidgetPt = widgetPt;
    const int liveS = m_liveDragStartClean;
    const int liveE = m_liveDragEndClean;
    m_liveDragStartClean = -1;
    m_liveDragEndClean = -1;
    update();

    if (m_cleanItem.latex.trimmed().isEmpty()) {
        return;
    }
    const double moveDist = std::hypot(m_currWidgetPt.x() - m_pressWidgetPt.x(),
                                       m_currWidgetPt.y() - m_pressWidgetPt.y());
    if (moveDist > 4.0) {
        int s = liveS;
        int e = liveE;
        if (e <= s) {
            computeDragRangeClean(m_pressWidgetPt, m_currWidgetPt, s, e);
        }
        if (e > s) {
            emit rangeSelected(s, e);
        }
        return;
    }

    MathItem cleanLocal = m_cleanItem;
    cleanLocal.pos = QPointF(0.0, 0.0);
    const auto leaves = extractLeafTargets(MathLayout::hitTargets(cleanLocal));
    if (leaves.isEmpty()) {
        return;
    }
    const QPointF pt = widgetToMathLocal(m_currWidgetPt);
    const int bestIdx = findNearestLeafIndex(leaves, pt);
    if (bestIdx >= 0) {
        const auto& t = leaves[bestIdx];
        const bool rightHalf = pt.x() >= t.rect.center().x();
        emit targetClicked(t.srcStart, t.srcEnd, t.isSlot, rightHalf);
    }
}

void MathPreviewWidget::mousePressEvent(QMouseEvent* ev) {
    if (m_tabletDown || !m_interactive || ev->button() != Qt::LeftButton || m_cleanItem.latex.trimmed().isEmpty()) {
        QWidget::mousePressEvent(ev);
        return;
    }
    handlePointerPress(ev->position());
    ev->accept();
}

void MathPreviewWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (m_tabletDown) {
        ev->accept();
        return;
    }
    if (m_interactive) {
        handlePointerMove(ev->position());
        ev->accept();
        return;
    }
    QWidget::mouseMoveEvent(ev);
}

void MathPreviewWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (m_tabletDown || !m_interactive || !m_draggingSel || ev->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(ev);
        return;
    }
    handlePointerRelease(ev->position());
    ev->accept();
}

void MathPreviewWidget::mouseDoubleClickEvent(QMouseEvent* ev) {
    if (!m_interactive || ev->button() != Qt::LeftButton || m_cleanItem.latex.trimmed().isEmpty()) {
        QWidget::mouseDoubleClickEvent(ev);
        return;
    }
    MathItem cleanLocal = m_cleanItem;
    cleanLocal.pos = QPointF(0.0, 0.0);
    const auto leaves = extractLeafTargets(MathLayout::hitTargets(cleanLocal));
    const int idx = findNearestLeafIndex(leaves, widgetToMathLocal(ev->position()));
    if (idx >= 0) {
        emit groupDoubleClicked(leaves[idx].srcStart, leaves[idx].srcEnd);
    }
    ev->accept();
}

void MathPreviewWidget::leaveEvent(QEvent* ev) {
    if (!m_draggingSel && m_hoverEndClean > m_hoverStartClean) {
        m_hoverStartClean = -1;
        m_hoverEndClean = -1;
        update();
    }
    QWidget::leaveEvent(ev);
}

void MathPreviewWidget::tabletEvent(QTabletEvent* ev) {
    if (!m_interactive || m_cleanItem.latex.trimmed().isEmpty()) {
        QWidget::tabletEvent(ev);
        return;
    }
    switch (ev->type()) {
    case QEvent::TabletPress:
        m_tabletDown = true;
        handlePointerPress(ev->position());
        ev->accept();
        break;
    case QEvent::TabletMove:
        handlePointerMove(ev->position());
        ev->accept();
        break;
    case QEvent::TabletRelease:
        handlePointerRelease(ev->position());
        m_tabletDown = false;
        ev->accept();
        break;
    default:
        QWidget::tabletEvent(ev);
        break;
    }
}

}  // namespace judanotes
