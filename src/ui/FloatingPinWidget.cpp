#include "ui/FloatingPinWidget.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <QToolButton>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace judanotes {

FloatingPinWidget::FloatingPinWidget(const QPixmap& sourcePixmap,
                                     const QSizeF& naturalSizePt,
                                     const QString& sourceLabel,
                                     QWidget* parent)
    : QWidget(parent),
      m_sourcePixmap(sourcePixmap),
      m_sourceLabel(sourceLabel.isEmpty() ? QStringLiteral("Recorte") : sourceLabel) {
    setObjectName(QStringLiteral("floatingPinWidget"));
    setAttribute(Qt::WA_Hover, true);
    setMouseTracking(true);
    setCursor(Qt::OpenHandCursor);

    const double w = std::max(80.0, naturalSizePt.width() > 1.0 ? naturalSizePt.width() : sourcePixmap.width() / 2.0);
    const double h = std::max(44.0, naturalSizePt.height() > 1.0 ? naturalSizePt.height() : sourcePixmap.height() / 2.0);
    // Keep initial floating card comfortably sized (~140..420 px wide) so it never covers the whole sheet.
    double initScale = 1.35;
    if (w * initScale > 400.0) {
        initScale = 400.0 / w;
    } else if (w * initScale < 160.0) {
        initScale = std::min(2.0, 160.0 / w);
    }
    if (h * initScale > 290.0) {
        initScale = std::min(initScale, 290.0 / h);
    }
    m_naturalSize = QSizeF(w * initScale, h * initScale);

    m_header = new QWidget(this);
    m_header->setObjectName(QStringLiteral("floatingPinHeader"));
    m_header->setFixedHeight(kHeaderHeight);
    m_header->setStyleSheet(QStringLiteral(
        "QWidget#floatingPinHeader { background: #1e293b; border-top-left-radius: 6px; border-top-right-radius: 6px; }"
        "QLabel { color: #e2e8f0; background: transparent; font-size: 10.5px; font-weight: 600; }"
        "QToolButton { background: transparent; color: #cbd5e1; border: none; border-radius: 3px; "
        "font-size: 11px; padding: 0px 3px; min-width: 22px; min-height: 20px; }"
        "QToolButton:hover { background: #334155; color: #ffffff; }"
        "QToolButton#btnPinClose:hover { background: #dc2626; color: #ffffff; }"));

    auto* hLay = new QHBoxLayout(m_header);
    hLay->setContentsMargins(6, 2, 4, 2);
    hLay->setSpacing(2);

    m_lblTitle = new QLabel(QStringLiteral("📌 ") + m_sourceLabel, m_header);
    m_lblTitle->setMinimumWidth(40);
    m_lblTitle->setToolTip(QStringLiteral("Arrastra para mover este recorte · Rueda para hacer zoom"));
    hLay->addWidget(m_lblTitle, 1);

    m_btnZoomOut = new QToolButton(m_header);
    m_btnZoomOut->setObjectName(QStringLiteral("btnPinZoomOut"));
    m_btnZoomOut->setText(QStringLiteral("−"));
    m_btnZoomOut->setToolTip(QStringLiteral("Alejar recorte"));
    m_btnZoomOut->setFocusPolicy(Qt::NoFocus);

    m_btnZoomIn = new QToolButton(m_header);
    m_btnZoomIn->setObjectName(QStringLiteral("btnPinZoomIn"));
    m_btnZoomIn->setText(QStringLiteral("+"));
    m_btnZoomIn->setToolTip(QStringLiteral("Acercar recorte"));
    m_btnZoomIn->setFocusPolicy(Qt::NoFocus);

    m_btnOpacity = new QToolButton(m_header);
    m_btnOpacity->setObjectName(QStringLiteral("btnPinOpacity"));
    m_btnOpacity->setText(QStringLiteral("◐"));
    m_btnOpacity->setToolTip(QStringLiteral("Cambiar opacidad (100% / 75% / 50%)"));
    m_btnOpacity->setFocusPolicy(Qt::NoFocus);

    m_btnCollapse = new QToolButton(m_header);
    m_btnCollapse->setObjectName(QStringLiteral("btnPinCollapse"));
    m_btnCollapse->setText(QStringLiteral("–"));
    m_btnCollapse->setToolTip(QStringLiteral("Contraer / expandir recorte"));
    m_btnCollapse->setFocusPolicy(Qt::NoFocus);

    m_btnClose = new QToolButton(m_header);
    m_btnClose->setObjectName(QStringLiteral("btnPinClose"));
    m_btnClose->setText(QStringLiteral("✕"));
    m_btnClose->setToolTip(QStringLiteral("Cerrar este recorte flotante"));
    m_btnClose->setFocusPolicy(Qt::NoFocus);

    hLay->addWidget(m_btnZoomOut);
    hLay->addWidget(m_btnZoomIn);
    hLay->addWidget(m_btnOpacity);
    hLay->addWidget(m_btnCollapse);
    hLay->addWidget(m_btnClose);

    connect(m_btnZoomOut, &QToolButton::clicked, this, [this]() { setZoomFactor(m_zoom / 1.2); });
    connect(m_btnZoomIn, &QToolButton::clicked, this, [this]() { setZoomFactor(m_zoom * 1.2); });
    connect(m_btnOpacity, &QToolButton::clicked, this, &FloatingPinWidget::cycleOpacity);
    connect(m_btnCollapse, &QToolButton::clicked, this, [this]() { setCollapsed(!m_collapsed); });
    connect(m_btnClose, &QToolButton::clicked, this, [this]() { emit closeRequested(this); });

    // Guard header buttons against duplicate synthesized mouse clicks after a handled Huion tablet tap.
    for (QToolButton* btn : {m_btnZoomOut, m_btnZoomIn, m_btnOpacity, m_btnCollapse, m_btnClose}) {
        btn->installEventFilter(this);
    }

    applyCardSize();
}

void FloatingPinWidget::setZoomFactor(double factor) {
    const double clamped = std::clamp(factor, 0.4, 3.0);
    if (std::abs(clamped - m_zoom) < 0.005) {
        return;
    }
    m_zoom = clamped;
    applyCardSize();
    clampToParent();
    update();
}

void FloatingPinWidget::cycleOpacity() {
    if (m_opacity > 0.85) {
        m_opacity = 0.72;
    } else if (m_opacity > 0.60) {
        m_opacity = 0.46;
    } else {
        m_opacity = 1.0;
    }
    m_btnOpacity->setToolTip(
        QStringLiteral("Opacidad: %1% (clic para cambiar)").arg(static_cast<int>(std::round(m_opacity * 100.0))));
    update();
}

void FloatingPinWidget::setCollapsed(bool collapsed) {
    if (m_collapsed == collapsed) {
        return;
    }
    m_collapsed = collapsed;
    m_btnCollapse->setText(m_collapsed ? QStringLiteral("□") : QStringLiteral("–"));
    m_btnZoomOut->setVisible(!m_collapsed);
    m_btnZoomIn->setVisible(!m_collapsed);
    m_btnOpacity->setVisible(!m_collapsed);
    applyCardSize();
    clampToParent();
    update();
}

void FloatingPinWidget::applyCardSize() {
    if (m_collapsed) {
        const int w = std::clamp(190, 150, 260);
        const int h = kHeaderHeight + 2 * kBorder;
        resize(w, h);
        m_header->setGeometry(kBorder, kBorder, w - 2 * kBorder, kHeaderHeight);
        return;
    }
    const int contentW = std::max(150, static_cast<int>(std::round(m_naturalSize.width() * m_zoom)));
    const int contentH = std::max(40, static_cast<int>(std::round(m_naturalSize.height() * m_zoom)));
    const int totalW = contentW + 2 * kBorder;
    const int totalH = kHeaderHeight + contentH + 2 * kBorder;
    resize(totalW, totalH);
    m_header->setGeometry(kBorder, kBorder, contentW, kHeaderHeight);
}

void FloatingPinWidget::clampToParent() {
    QWidget* p = parentWidget();
    if (!p) {
        return;
    }
    const int minX = 4;
    const int minY = 58;  // stay below main toolbars when possible
    const int maxX = std::max(minX, p->width() - width() - 4);
    const int maxY = std::max(minY, p->height() - height() - 28);
    const int nx = std::clamp(x(), minX, maxX);
    const int ny = std::clamp(y(), minY, maxY);
    if (nx != x() || ny != y()) {
        move(nx, ny);
    }
}

bool FloatingPinWidget::isInResizeGrip(const QPoint& pos) const {
    if (m_collapsed) {
        return false;
    }
    return pos.x() >= width() - kGripSize - 2 && pos.y() >= height() - kGripSize - 2;
}

void FloatingPinWidget::beginDragOrResize(const QPoint& localPos, const QPointF& globalPos) {
    raise();
    emit activated(this);
    m_dragStartGlobal = globalPos;
    if (isInResizeGrip(localPos)) {
        m_resizing = true;
        m_dragging = false;
        m_resizeStartZoom = m_zoom;
        m_resizeStartWidth = std::max(80.0, m_naturalSize.width());
        setCursor(Qt::SizeFDiagCursor);
    } else {
        m_dragging = true;
        m_resizing = false;
        m_dragStartWidgetPos = pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void FloatingPinWidget::updateDragOrResize(const QPointF& globalPos) {
    const QPointF delta = globalPos - m_dragStartGlobal;
    if (m_resizing) {
        const double targetZoom = m_resizeStartZoom + (delta.x() / m_resizeStartWidth);
        setZoomFactor(targetZoom);
    } else if (m_dragging) {
        move(m_dragStartWidgetPos + QPoint(static_cast<int>(std::round(delta.x())),
                                           static_cast<int>(std::round(delta.y()))));
        clampToParent();
    }
}

void FloatingPinWidget::endDragOrResize() {
    m_dragging = false;
    m_resizing = false;
    setCursor(Qt::OpenHandCursor);
}

void FloatingPinWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setOpacity(m_opacity);

    const QRectF cardRect(0.5, 0.5, width() - 1.0, height() - 1.0);
    QPainterPath clipPath;
    clipPath.addRoundedRect(cardRect, 7.0, 7.0);
    p.save();
    p.setClipPath(clipPath);

    // Card background
    p.fillRect(rect(), m_collapsed ? QColor(30, 41, 59) : QColor(255, 255, 255));

    if (!m_collapsed && !m_sourcePixmap.isNull()) {
        const QRectF imgRect(kBorder, kBorder + kHeaderHeight,
                             width() - 2 * kBorder, height() - 2 * kBorder - kHeaderHeight);
        p.drawPixmap(imgRect, m_sourcePixmap, QRectF(m_sourcePixmap.rect()));

        // Subtle bottom-right resize grip indicator
        p.setPen(QPen(m_hovered ? QColor(59, 130, 246) : QColor(100, 116, 139, 180), 1.5, Qt::SolidLine, Qt::RoundCap));
        const double gx = width() - 4.0;
        const double gy = height() - 4.0;
        p.drawLine(QPointF(gx - 8, gy), QPointF(gx, gy - 8));
        p.drawLine(QPointF(gx - 4, gy), QPointF(gx, gy - 4));
    }
    p.restore();

    // Crisp focus/hover border
    const QColor borderCol = (m_hovered || m_dragging || m_resizing)
                                 ? QColor(59, 130, 246)
                                 : QColor(71, 85, 105);
    p.setPen(QPen(borderCol, (m_hovered || m_dragging || m_resizing) ? 2.0 : 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(cardRect, 7.0, 7.0);
}

void FloatingPinWidget::mousePressEvent(QMouseEvent* event) {
    if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 180) {
        return;
    }
    if (event->button() == Qt::LeftButton) {
        beginDragOrResize(event->position().toPoint(), event->globalPosition());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FloatingPinWidget::mouseMoveEvent(QMouseEvent* event) {
    if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 180) {
        return;
    }
    if (m_dragging || m_resizing) {
        updateDragOrResize(event->globalPosition());
        event->accept();
        return;
    }
    setCursor(isInResizeGrip(event->position().toPoint()) ? Qt::SizeFDiagCursor : Qt::OpenHandCursor);
    QWidget::mouseMoveEvent(event);
}

void FloatingPinWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 180) {
        return;
    }
    if (m_dragging || m_resizing) {
        endDragOrResize();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void FloatingPinWidget::tabletEvent(QTabletEvent* event) {
    m_lastTabletMs = QDateTime::currentMSecsSinceEpoch();
    const QPoint localPt = event->position().toPoint();
    auto buttonAt = [this](const QPoint& p) -> QToolButton* {
        QWidget* w = childAt(p);
        while (w && w != this) {
            if (auto* btn = qobject_cast<QToolButton*>(w)) {
                return btn->isVisible() && btn->isEnabled() ? btn : nullptr;
            }
            w = w->parentWidget();
        }
        return nullptr;
    };
    auto isNearBtn = [this](QToolButton* btn, const QPoint& pInSelf) -> bool {
        if (!btn || !btn->isVisible()) return false;
        const QPoint pInBtn = btn->mapFrom(this, pInSelf);
        return btn->rect().adjusted(-4, -4, 4, 4).contains(pInBtn);
    };

    if (event->type() == QEvent::TabletPress) {
        if (QToolButton* btn = buttonAt(localPt)) {
            raise();
            emit activated(this);
            m_tabletBtn = btn;
            m_tabletBtn->setDown(true);
            m_dragging = false;
            m_resizing = false;
            event->accept();
            return;
        }
        beginDragOrResize(localPt, event->globalPosition());
        event->accept();
        return;
    }
    if (event->type() == QEvent::TabletMove) {
        if (m_tabletBtn) {
            m_tabletBtn->setDown(isNearBtn(m_tabletBtn, localPt));
            event->accept();
            return;
        }
        if (m_dragging || m_resizing) {
            updateDragOrResize(event->globalPosition());
        }
        event->accept();
        return;
    }
    if (event->type() == QEvent::TabletRelease) {
        if (m_tabletBtn) {
            QToolButton* btn = m_tabletBtn;
            m_tabletBtn = nullptr;
            const bool inside = isNearBtn(btn, localPt);
            btn->setDown(false);
            event->accept();
            if (inside) {
                btn->click();
            }
            return;
        }
        if (m_dragging || m_resizing) {
            endDragOrResize();
        }
        event->accept();
        return;
    }
    QWidget::tabletEvent(event);
}

bool FloatingPinWidget::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonPress ||
        event->type() == QEvent::MouseButtonRelease ||
        event->type() == QEvent::MouseButtonDblClick) {
        if (watched == m_btnZoomOut || watched == m_btnZoomIn || watched == m_btnOpacity ||
            watched == m_btnCollapse || watched == m_btnClose) {
            if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 220) {
                event->accept();
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FloatingPinWidget::wheelEvent(QWheelEvent* event) {
    if (!m_collapsed && event->angleDelta().y() != 0) {
        setZoomFactor(m_zoom * (event->angleDelta().y() > 0 ? 1.12 : (1.0 / 1.12)));
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

void FloatingPinWidget::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QWidget::enterEvent(event);
}

void FloatingPinWidget::leaveEvent(QEvent* event) {
    m_hovered = false;
    update();
    QWidget::leaveEvent(event);
}

}  // namespace judanotes
