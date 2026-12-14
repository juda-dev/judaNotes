#include "ui/SheetReferenceWidget.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace judanotes {

SheetReferenceWidget::SheetReferenceWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sheetReferenceCanvas"));
    setMinimumHeight(112);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::OpenHandCursor);
    setToolTip(QStringLiteral(
        "Arrastra para desplazarte por el fragmento de tu hoja · Rueda del ratón para hacer zoom · Doble clic para restablecer"));
}

void SheetReferenceWidget::setSnapshot(const QPixmap& snapshot) {
    m_snapshot = snapshot;
    m_userZoom = kMaxZoom;
    m_panOffset = QPointF(0.0, 0.0);
    m_inkCropRect = QRect();

    if (!m_snapshot.isNull()) {
        const QImage img = m_snapshot.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const int w = img.width();
        const int h = img.height();
        int minX = w;
        int minY = h;
        int maxX = -1;
        int maxY = -1;
        const int margin = 2;
        for (int y = margin; y < h - margin; y += 2) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = margin; x < w - margin; x += 2) {
                const QRgb px = row[x];
                const int r = qRed(px);
                const int g = qGreen(px);
                const int b = qBlue(px);
                const int cmin = std::min({r, g, b});
                const int cmax = std::max({r, g, b});
                // Detect ink, highlights, planes, shapes, and images while ignoring white paper/subtle grid.
                if (cmin < 200 || (cmax - cmin) > 34) {
                    minX = std::min(minX, x);
                    minY = std::min(minY, y);
                    maxX = std::max(maxX, x);
                    maxY = std::max(maxY, y);
                }
            }
        }
        if (maxX - minX >= 24 && maxY - minY >= 20) {
            const double dpr = std::max(1.0, m_snapshot.devicePixelRatio());
            const int padX = static_cast<int>(std::round(26.0 * dpr));
            const int padY = static_cast<int>(std::round(18.0 * dpr));
            m_inkCropRect = QRect(QPoint(std::max(0, minX - padX), std::max(0, minY - padY)),
                                  QPoint(std::min(w - 1, maxX + padX), std::min(h - 1, maxY + padY)));
        } else {
            m_inkCropRect = QRect(QPoint(0, 0), QSize(w, h));
        }
    }
    update();
}

void SheetReferenceWidget::setAutoCropInk(bool enabled) {
    if (m_autoCropInk != enabled) {
        m_autoCropInk = enabled;
        m_userZoom = kMaxZoom;
        m_panOffset = QPointF(0.0, 0.0);
        update();
    }
}

void SheetReferenceWidget::adjustZoom(double factor) {
    m_userZoom = std::clamp(m_userZoom * factor, kMinZoom, kMaxZoom);
    update();
}

void SheetReferenceWidget::resetView() {
    m_userZoom = kMaxZoom;
    m_panOffset = QPointF(0.0, 0.0);
    update();
}

void SheetReferenceWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF frame = rect().adjusted(2, 2, -2, -2);
    p.setBrush(Qt::white);
    p.setPen(QPen(QColor(72, 85, 108), 1.3));
    p.drawRoundedRect(frame, 6.0, 6.0);

    if (m_snapshot.isNull()) {
        p.setPen(QColor(130, 140, 156));
        p.drawText(frame, Qt::AlignCenter, QStringLiteral("Sin captura previa de hoja."));
        return;
    }

    const QRect fullImgRect(QPoint(0, 0), m_snapshot.size());
    const QRectF srcRect = (m_autoCropInk && m_inkCropRect.isValid() && !m_inkCropRect.isEmpty())
                               ? QRectF(m_inkCropRect)
                               : QRectF(fullImgRect);
    const QRectF clipArea = frame.adjusted(3, 3, -3, -3);
    const double fitScale = std::min(clipArea.width() / std::max(1.0, srcRect.width()),
                                     clipArea.height() / std::max(1.0, srcRect.height()));
    const double scale = fitScale * m_userZoom;
    const double drawW = srcRect.width() * scale;
    const double drawH = srcRect.height() * scale;

    const QPointF center = clipArea.center() + m_panOffset;
    const QRectF dstRect(center.x() - drawW * 0.5, center.y() - drawH * 0.5, drawW, drawH);

    p.save();
    p.setClipRect(clipArea);
    p.drawPixmap(dstRect, m_snapshot, srcRect);
    p.restore();
}

void SheetReferenceWidget::mousePressEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton && !m_snapshot.isNull()) {
        m_panning = true;
        m_lastPos = ev->position();
        setCursor(Qt::ClosedHandCursor);
        ev->accept();
    }
}

void SheetReferenceWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (m_panning) {
        m_panOffset += (ev->position() - m_lastPos);
        m_lastPos = ev->position();
        update();
        ev->accept();
    }
}

void SheetReferenceWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton && m_panning) {
        m_panning = false;
        setCursor(Qt::OpenHandCursor);
        ev->accept();
    }
}

void SheetReferenceWidget::mouseDoubleClickEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton) {
        resetView();
        ev->accept();
    }
}

void SheetReferenceWidget::wheelEvent(QWheelEvent* ev) {
    if (m_snapshot.isNull()) {
        return;
    }
    const int dy = ev->angleDelta().y();
    if (dy != 0) {
        adjustZoom(dy > 0 ? 1.15 : (1.0 / 1.15));
        ev->accept();
    }
}

SheetReferencePanel::SheetReferencePanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("sheetReferenceCard"));
    setStyleSheet(QStringLiteral(
        "QFrame#sheetReferenceCard { background: #1d2330; border: 1px solid #353d4d; border-radius: 7px; }"));

    auto* sheetLay = new QVBoxLayout(this);
    sheetLay->setContentsMargins(10, 7, 10, 8);
    sheetLay->setSpacing(5);

    auto* ctrlBar = new QHBoxLayout();
    ctrlBar->setSpacing(6);
    auto* lblTitle = new QLabel(
        QStringLiteral("Fragmento visible de tu hoja (arrastra para mover · rueda para zoom)"), this);
    lblTitle->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11.5px; color: #dbe4f3; border: none;"));

    m_btnAutoCrop = new QToolButton(this);
    m_btnAutoCrop->setObjectName(QStringLiteral("btnSheetAutoCrop"));
    m_btnAutoCrop->setText(QStringLiteral("Enfocar apuntes"));
    m_btnAutoCrop->setCheckable(true);
    m_btnAutoCrop->setChecked(true);
    m_btnAutoCrop->setFocusPolicy(Qt::NoFocus);

    auto* btnZoomOut = new QToolButton(this);
    btnZoomOut->setText(QStringLiteral("−"));
    btnZoomOut->setFocusPolicy(Qt::NoFocus);

    auto* btnZoomIn = new QToolButton(this);
    btnZoomIn->setText(QStringLiteral("+"));
    btnZoomIn->setFocusPolicy(Qt::NoFocus);

    auto* btnReset = new QToolButton(this);
    btnReset->setText(QStringLiteral("Restablecer"));
    btnReset->setFocusPolicy(Qt::NoFocus);

    ctrlBar->addWidget(lblTitle);
    ctrlBar->addStretch(1);
    ctrlBar->addWidget(m_btnAutoCrop);
    ctrlBar->addWidget(btnZoomOut);
    ctrlBar->addWidget(btnZoomIn);
    ctrlBar->addWidget(btnReset);
    sheetLay->addLayout(ctrlBar);

    m_viewer = new SheetReferenceWidget(this);
    sheetLay->addWidget(m_viewer, 1);

    connect(m_btnAutoCrop, &QToolButton::toggled, this, [this](bool on) {
        if (m_viewer) {
            m_viewer->setAutoCropInk(on);
        }
    });
    connect(btnZoomIn, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->adjustZoom(1.2);
        }
    });
    connect(btnZoomOut, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->adjustZoom(1.0 / 1.2);
        }
    });
    connect(btnReset, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->resetView();
        }
    });
}

void SheetReferencePanel::setSnapshot(const QPixmap& snapshot) {
    if (m_viewer) {
        m_viewer->setSnapshot(snapshot);
    }
}

bool SheetReferencePanel::hasSnapshot() const {
    return m_viewer && m_viewer->hasSnapshot();
}

QRect SheetReferencePanel::inkCropRect() const {
    return m_viewer ? m_viewer->inkCropRect() : QRect();
}

}  // namespace judanotes
