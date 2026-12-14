#include "ui/MathEditorWidgets.h"

#include "model/MathLayout.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <algorithm>
#include <cmath>

namespace judanotes {

MiniInkPadWidget::MiniInkPadWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("miniInkPadCanvas"));
    setFixedHeight(86);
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

    // Baseline & faint guide rule
    p.setPen(QPen(QColor(218, 226, 240), 1.0, Qt::DashLine));
    const double baseY = height() * 0.72;
    p.drawLine(QPointF(10.0, baseY), QPointF(width() - 10.0, baseY));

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

    if (m_item.latex.trimmed().isEmpty()) {
        p.restore();
        return;
    }

    MathItem local = m_item;
    local.pos = QPointF(0.0, 0.0);
    const QRectF b = MathLayout::bounds(local);
    const double availW = std::max(40.0, frame.width() - 30.0);
    const double availH = std::max(40.0, frame.height() - 24.0);
    const double fitScale = std::min(availW / std::max(8.0, b.width()),
                                     availH / std::max(8.0, b.height()));
    const double scale = std::clamp(fitScale * 0.86, 0.35, 4.6);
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

    p.translate(frame.center());
    p.scale(scale, scale);
    local.pos = QPointF(-b.center().x(), -b.center().y());
    MathLayout::render(p, local, true);
    p.restore();
}

}  // namespace judanotes
