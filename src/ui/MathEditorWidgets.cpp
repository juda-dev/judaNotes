#include "ui/MathEditorWidgets.h"

#include "model/MathLayout.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <algorithm>
#include <climits>
#include <cmath>

namespace judanotes {

MiniInkPadWidget::MiniInkPadWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("miniInkPadCanvas"));
    setMinimumHeight(86);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_TabletTracking, true);
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
    setToolTip(QStringLiteral("Dibuja aquí con el lápiz o ratón y pulsa 'Pasar al campo' / 'Pasar al cursor'."));
}

void MiniInkPadWidget::clear() {
    m_strokes.clear();
    m_current = Stroke{};
    m_drawing = false;
    update();
}

void MiniInkPadWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF r = rect().adjusted(1, 1, -1, -1);
    p.setBrush(QColor(255, 255, 255));
    p.setPen(QPen(QColor(86, 98, 120), 1.2));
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
        return;
    }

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

void MiniInkPadWidget::tabletEvent(QTabletEvent* ev) {
    const QPointF pt = ev->position();
    switch (ev->type()) {
    case QEvent::TabletPress:
        m_tabletDown = true;
        beginStroke(pt, ev->pressure());
        ev->accept();
        break;
    case QEvent::TabletMove:
        if (m_drawing) {
            appendPoint(pt, ev->pressure());
            ev->accept();
        }
        break;
    case QEvent::TabletRelease:
        if (m_drawing) {
            endStroke();
            ev->accept();
        }
        m_tabletDown = false;
        break;
    default:
        ev->ignore();
        break;
    }
}

void MiniInkPadWidget::mousePressEvent(QMouseEvent* ev) {
    if (m_tabletDown || ev->button() != Qt::LeftButton) {
        return;
    }
    beginStroke(ev->position(), 1.0f);
    ev->accept();
}

void MiniInkPadWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (m_tabletDown || !m_drawing) {
        return;
    }
    appendPoint(ev->position(), 1.0f);
    ev->accept();
}

void MiniInkPadWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (m_tabletDown || !m_drawing || ev->button() != Qt::LeftButton) {
        return;
    }
    endStroke();
    ev->accept();
}

void MiniInkPadWidget::beginStroke(const QPointF& pt, float pressure) {
    m_drawing = true;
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

MathPreviewWidget::MathPreviewWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("mathPreviewCanvas"));
    setMinimumSize(280, 165);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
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
        setToolTip(QStringLiteral("Haz clic sobre cualquier parte para mover allí el cursor, o arrastra para seleccionarla y cambiarle el color / borrarla."));
    }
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
    const double availW = std::max(40.0, frameOut.width() - 30.0);
    const double availH = std::max(40.0, frameOut.height() - 24.0);
    const double fitScale = std::min(availW / std::max(8.0, b.width()),
                                     availH / std::max(8.0, b.height()));
    scaleOut = std::clamp(fitScale * 0.86, 0.35, 4.6);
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

    if (m_interactive && m_selEndClean > m_selStartClean && !m_cleanItem.latex.trimmed().isEmpty()) {
        MathItem cleanLocal = m_cleanItem;
        cleanLocal.pos = QPointF(0.0, 0.0);
        const auto targets = MathLayout::hitTargets(cleanLocal);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(59, 130, 246, 56));
        for (const auto& t : targets) {
            if (t.srcEnd > m_selStartClean && t.srcStart < m_selEndClean) {
                p.drawRoundedRect(t.rect.translated(-bc).adjusted(-1.2, -1.0, 1.2, 1.0), 2.5, 2.5);
            }
        }
    }

    MathItem local = m_item;
    local.pos = QPointF(-bc.x(), -bc.y());
    MathLayout::render(p, local, true);
    p.restore();

    if (m_interactive && m_draggingSel) {
        const QRectF r = QRectF(m_pressWidgetPt, m_currWidgetPt).normalized();
        p.setPen(QPen(QColor(37, 99, 235), 1.3, Qt::DashLine));
        p.setBrush(QColor(59, 130, 246, 36));
        p.drawRoundedRect(r, 4.0, 4.0);
    }
    p.restore();
}

void MathPreviewWidget::mousePressEvent(QMouseEvent* ev) {
    if (!m_interactive || ev->button() != Qt::LeftButton || m_cleanItem.latex.trimmed().isEmpty()) {
        QWidget::mousePressEvent(ev);
        return;
    }
    m_draggingSel = true;
    m_pressWidgetPt = ev->position();
    m_currWidgetPt = ev->position();
    ev->accept();
}

void MathPreviewWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (m_interactive && m_draggingSel) {
        m_currWidgetPt = ev->position();
        update();
        ev->accept();
        return;
    }
    QWidget::mouseMoveEvent(ev);
}

void MathPreviewWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (!m_interactive || !m_draggingSel || ev->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(ev);
        return;
    }
    m_draggingSel = false;
    m_currWidgetPt = ev->position();
    update();

    MathItem cleanLocal = m_cleanItem;
    cleanLocal.pos = QPointF(0.0, 0.0);
    const auto targets = MathLayout::hitTargets(cleanLocal);
    if (targets.isEmpty()) {
        return;
    }

    const double moveDist = std::hypot(m_currWidgetPt.x() - m_pressWidgetPt.x(),
                                       m_currWidgetPt.y() - m_pressWidgetPt.y());
    if (moveDist > 6.0) {
        const QPointF p1 = widgetToMathLocal(m_pressWidgetPt);
        const QPointF p2 = widgetToMathLocal(m_currWidgetPt);
        const QRectF dragRect = QRectF(p1, p2).normalized();
        int minStart = INT_MAX;
        int maxEnd = -1;
        for (const auto& t : targets) {
            if (t.rect.intersects(dragRect)) {
                minStart = std::min(minStart, t.srcStart);
                maxEnd = std::max(maxEnd, t.srcEnd);
            }
        }
        if (maxEnd > minStart) {
            emit rangeSelected(minStart, maxEnd);
        }
    } else {
        const QPointF pt = widgetToMathLocal(m_currWidgetPt);
        int bestIdx = -1;
        double bestArea = 1e18;
        for (int i = 0; i < targets.size(); ++i) {
            if (targets[i].rect.adjusted(-4.0, -4.0, 4.0, 4.0).contains(pt)) {
                const double area = targets[i].rect.width() * targets[i].rect.height();
                if (area < bestArea) {
                    bestArea = area;
                    bestIdx = i;
                }
            }
        }
        if (bestIdx < 0) {
            double bestDist = 1e18;
            for (int i = 0; i < targets.size(); ++i) {
                const double d = std::hypot(pt.x() - targets[i].rect.center().x(),
                                            pt.y() - targets[i].rect.center().y());
                if (d < bestDist) {
                    bestDist = d;
                    bestIdx = i;
                }
            }
        }
        if (bestIdx >= 0) {
            const auto& t = targets[bestIdx];
            const bool rightHalf = pt.x() >= t.rect.center().x();
            emit targetClicked(t.srcStart, t.srcEnd, t.isSlot, rightHalf);
        }
    }
    ev->accept();
}

}  // namespace judanotes
