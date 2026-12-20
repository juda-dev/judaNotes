#include "ui/SheetReferenceWidget.h"

#include "model/Beautifier.h"
#include "model/MathLayout.h"

#include <QFont>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

const QPaintDevice& refDpi72Device() {
    static const QImage img = []() {
        QImage d(1, 1, QImage::Format_ARGB32_Premultiplied);
        d.setDotsPerMeterX(2835);
        d.setDotsPerMeterY(2835);
        return d;
    }();
    return img;
}

QPointF piecePos(const SheetComposePiece& p) {
    return (p.kind == SheetComposePiece::Kind::Text) ? p.textItem.pos : p.mathItem.pos;
}

void setPiecePos(SheetComposePiece& p, QPointF pt) {
    if (p.kind == SheetComposePiece::Kind::Text) {
        p.textItem.pos = pt;
    } else {
        p.mathItem.pos = pt;
    }
}

}  // namespace

SheetReferenceWidget::SheetReferenceWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sheetReferenceCanvas"));
    setMouseTracking(true);
    setMinimumHeight(112);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::OpenHandCursor);
    setToolTip(QStringLiteral(
        "Arrastra verticalmente para mover tu hoja · Clic para ubicar aquí · Rueda para desplazarte"));
    m_active.kind = SheetComposePiece::Kind::Math;
    m_active.textItem.pos = m_initialAnchorPt;
    m_active.mathItem.pos = m_initialAnchorPt;
}

void SheetReferenceWidget::setSnapshot(const QPixmap& snapshot) {
    m_snapshot = snapshot;
    m_hasFullPageContext = false;
    m_userZoom = kMaxZoom;
    m_panOffset = QPointF(0.0, 0.0);
    m_pendingCenterPageY = -1.0;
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

void SheetReferenceWidget::setComposeMode(bool enabled) {
    if (m_composeMode == enabled) {
        return;
    }
    m_composeMode = enabled;
    m_panOffset = QPointF(0.0, 0.0);
    setCursor(enabled ? Qt::CrossCursor : Qt::OpenHandCursor);
    update();
}

void SheetReferenceWidget::setPageComposeContext(const QPixmap& fullPageSnapshot,
                                                 const QSizeF& pageSizePt,
                                                 const QPointF& initialAnchorPt) {
    m_composeMode = true;
    m_snapshot = fullPageSnapshot;
    m_pageSizePt = QSizeF(std::max(200.0, pageSizePt.width()), std::max(200.0, pageSizePt.height()));
    m_hasFullPageContext = !m_snapshot.isNull();
    m_inkCropRect = m_hasFullPageContext ? QRect(QPoint(0, 0), m_snapshot.size()) : QRect();
    m_initialAnchorPt = QPointF(std::clamp(initialAnchorPt.x(), kLeftBindingMarginPt, std::max(kLeftBindingMarginPt, m_pageSizePt.width() - 80.0)),
                                std::clamp(initialAnchorPt.y(), 20.0, m_pageSizePt.height() - 30.0));
    if (!m_userPositionedActive && m_committed.isEmpty()) {
        setPiecePos(m_active, m_initialAnchorPt);
    }
    m_panOffset = QPointF(0.0, 0.0);
    m_pendingCenterPageY = m_initialAnchorPt.y();
    if (isVisible() && width() >= 240) {
        ensureInitialVerticalFocus();
    }
    update();
    emit compositionStateChanged();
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
    if (usesLockedHorizontalCompose()) {
        scrollVerticallyBy((factor > 1.0) ? -48.0 : 48.0);
        return;
    }
    m_userZoom = std::clamp(m_userZoom * factor, kMinZoom, kMaxZoom);
    update();
}

void SheetReferenceWidget::resetView() {
    m_userZoom = kMaxZoom;
    m_panOffset = QPointF(0.0, 0.0);
    if (usesLockedHorizontalCompose()) {
        m_pendingCenterPageY = m_initialAnchorPt.y();
        ensureInitialVerticalFocus();
    }
    update();
}

void SheetReferenceWidget::setFontStyle(const QString& family, double baseFontSizePt) {
    m_fontFamily = family.isEmpty() ? QStringLiteral("Coming Soon") : family;
    m_baseFontSizePt = std::clamp(baseFontSizePt, 8.0, 48.0);
    update();
}

void SheetReferenceWidget::setActivePiece(const SheetComposePiece& piece, bool hasContent) {
    // Keep user's placed anchor and sheet pan steady (never jump up/down on typing!)
    const QPointF keepPos = activeAnchorPos();
    m_active = piece;
    setPiecePos(m_active, keepPos);
    m_activeHasContent = hasContent;
    update();
}

QPointF SheetReferenceWidget::activeAnchorPos() const {
    return piecePos(m_active);
}

void SheetReferenceWidget::setActiveAnchorPos(QPointF pagePos) {
    const QRectF sz = pieceBoundsPage(m_active);
    const QPointF clamped = clampPiecePagePos(pagePos, sz);
    setPiecePos(m_active, clamped);
    m_userPositionedActive = true;
    update();
    emit compositionStateChanged();
}

void SheetReferenceWidget::setCommittedPieces(const QVector<SheetComposePiece>& pieces) {
    m_committed = pieces;
    update();
    emit compositionStateChanged();
}

int SheetReferenceWidget::addCommittedPiece(const SheetComposePiece& rawPiece) {
    SheetComposePiece piece = rawPiece;
    setPiecePos(piece, clampPiecePagePos(piecePos(piece), pieceBoundsPage(piece)));
    m_committed.push_back(piece);
    update();
    emit compositionStateChanged();
    return static_cast<int>(m_committed.size()) - 1;
}

void SheetReferenceWidget::clearCommittedPieces() {
    if (m_committed.isEmpty()) {
        return;
    }
    m_committed.clear();
    update();
    emit compositionStateChanged();
}

void SheetReferenceWidget::scrollVerticallyBy(double deltaViewportPx) {
    if (!usesLockedHorizontalCompose()) {
        return;
    }
    const ComposeTransform tr = computeComposeTransform();
    m_panOffset.setX(0.0);
    m_panOffset.setY(std::clamp(m_panOffset.y() + deltaViewportPx, tr.minPanY, 0.0));
    update();
}

QPointF SheetReferenceWidget::suggestedNextAnchorAfter(const SheetComposePiece& justCommitted) const {
    const QRectF br = pieceBoundsPage(justCommitted);
    const double curY = piecePos(justCommitted).y();
    const double nextX = br.right() + std::max(14.0, m_baseFontSizePt * 0.9);
    if (nextX <= m_pageSizePt.width() - 96.0) {
        return {nextX, curY};
    }
    const double stepY = std::max(26.0, m_baseFontSizePt * 1.9);
    return {std::max(kLeftBindingMarginPt, 36.0), std::min(m_pageSizePt.height() - 32.0, curY + stepY)};
}

QRectF SheetReferenceWidget::pieceBoundsPage(const SheetComposePiece& piece) const {
    if (piece.kind == SheetComposePiece::Kind::Text) {
        if (piece.textItem.text.trimmed().isEmpty()) {
            return QRectF(piece.textItem.pos.x(), piece.textItem.pos.y(), 64.0, m_baseFontSizePt * 1.35);
        }
        QFont f(piece.textItem.fontFamily.isEmpty() ? m_fontFamily : piece.textItem.fontFamily);
        f.setPointSizeF(std::max(6.0, piece.textItem.fontSize > 0.0 ? piece.textItem.fontSize : m_baseFontSizePt));
        f.setWeight(QFont::Light);
        const double maxW = std::max(40.0, m_pageSizePt.width() - piece.textItem.pos.x() - 16.0);
        return Beautifier::richTextItemBounds(piece.textItem, f, &refDpi72Device(), maxW);
    }
    if (piece.mathItem.latex.trimmed().isEmpty()) {
        return QRectF(piece.mathItem.pos.x(), piece.mathItem.pos.y(), 44.0, m_baseFontSizePt * 1.4);
    }
    return MathLayout::bounds(piece.mathItem);
}

bool SheetReferenceWidget::usesLockedHorizontalCompose() const {
    return m_composeMode && (m_hasFullPageContext || m_snapshot.isNull());
}

SheetReferenceWidget::ComposeTransform SheetReferenceWidget::computeComposeTransform() const {
    ComposeTransform tr;
    const QRectF frame = rect().adjusted(2, 2, -2, -2);
    tr.clipArea = frame.adjusted(3, 3, -3, -3);
    const double pageW = std::max(200.0, m_pageSizePt.width());
    const double pageH = std::max(200.0, m_pageSizePt.height());
    // Horizontal is strictly locked to the full width of the sheet (zero horizontal drift/scroll).
    tr.scale = std::max(0.1, tr.clipArea.width() / pageW);
    const double drawW = tr.clipArea.width();
    const double drawH = pageH * tr.scale;
    tr.minPanY = std::min(0.0, tr.clipArea.height() - drawH);
    const double panY = std::clamp(m_panOffset.y(), tr.minPanY, 0.0);
    tr.dstRect = QRectF(tr.clipArea.left(), tr.clipArea.top() + panY, drawW, drawH);
    return tr;
}

void SheetReferenceWidget::ensureInitialVerticalFocus() {
    if (!isVisible() || m_pendingCenterPageY < 0.0 || height() < 48 || width() < 240) {
        return;
    }
    const ComposeTransform tr = computeComposeTransform();
    const double targetScreenOffset = tr.clipArea.height() * 0.42 - m_pendingCenterPageY * tr.scale;
    m_panOffset.setX(0.0);
    m_panOffset.setY(std::clamp(targetScreenOffset, tr.minPanY, 0.0));
    m_pendingCenterPageY = -1.0;
}

QPointF SheetReferenceWidget::widgetToPage(QPointF widgetPt) const {
    const ComposeTransform tr = computeComposeTransform();
    const double sc = std::max(0.05, tr.scale);
    return QPointF((widgetPt.x() - tr.dstRect.left()) / sc,
                   (widgetPt.y() - tr.dstRect.top()) / sc);
}

QPointF SheetReferenceWidget::clampPiecePagePos(QPointF pt, const QRectF& boxSize) const {
    const double pageW = std::max(200.0, m_pageSizePt.width());
    const double pageH = std::max(200.0, m_pageSizePt.height());
    const double minX = kLeftBindingMarginPt;
    const double w = std::clamp(boxSize.width(), 18.0, std::max(24.0, pageW - minX - 12.0));
    const double h = std::clamp(boxSize.height(), 14.0, pageH - 40.0);
    const double maxX = std::max(minX, pageW - w - 12.0);
    const double maxY = std::max(12.0, pageH - h - 12.0);
    return QPointF(std::clamp(pt.x(), minX, maxX), std::clamp(pt.y(), 10.0, maxY));
}

int SheetReferenceWidget::hitTestCommitted(QPointF pagePt) const {
    for (int i = static_cast<int>(m_committed.size()) - 1; i >= 0; --i) {
        if (pieceBoundsPage(m_committed[i]).adjusted(-6.0, -5.0, 6.0, 5.0).contains(pagePt)) {
            return i;
        }
    }
    return -1;
}

bool SheetReferenceWidget::hitTestActive(QPointF pagePt) const {
    return pieceBoundsPage(m_active).adjusted(-6.0, -5.0, 6.0, 5.0).contains(pagePt);
}

void SheetReferenceWidget::renderComposePiece(QPainter& p, const SheetComposePiece& piece) const {
    if (piece.kind == SheetComposePiece::Kind::Text) {
        if (piece.textItem.text.trimmed().isEmpty()) {
            return;
        }
        QFont f(piece.textItem.fontFamily.isEmpty() ? m_fontFamily : piece.textItem.fontFamily);
        f.setPointSizeF(std::max(6.0, piece.textItem.fontSize > 0.0 ? piece.textItem.fontSize : m_baseFontSizePt));
        f.setWeight(QFont::Light);
        const double maxW = std::max(40.0, m_pageSizePt.width() - piece.textItem.pos.x() - 16.0);
        Beautifier::renderRichTextItem(p, piece.textItem, f, maxW);
        return;
    }
    MathLayout::render(p, piece.mathItem, true);
}

void SheetReferenceWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF frame = rect().adjusted(2, 2, -2, -2);
    p.setBrush(Qt::white);
    p.setPen(QPen(QColor(72, 85, 108), 1.3));
    p.drawRoundedRect(frame, 6.0, 6.0);

    if (usesLockedHorizontalCompose()) {
        ensureInitialVerticalFocus();
        const ComposeTransform tr = computeComposeTransform();
        p.save();
        p.setClipRect(tr.clipArea);

        if (!m_snapshot.isNull()) {
            p.drawPixmap(tr.dstRect, m_snapshot, QRectF(QPoint(0, 0), m_snapshot.size()));
        } else {
            p.fillRect(tr.dstRect, Qt::white);
            p.setPen(QPen(QColor(224, 234, 246), 1.0));
            const double stepPx = 18.0 * tr.scale;
            for (double y = tr.dstRect.top() + stepPx; y < tr.dstRect.bottom(); y += stepPx) {
                p.drawLine(QPointF(tr.dstRect.left(), y), QPointF(tr.dstRect.right(), y));
            }
        }

        // Transform painter into page-point space for crisp live & committed items over the sheet
        p.translate(tr.dstRect.topLeft());
        p.scale(tr.scale, tr.scale);

        // Draw restricted 1 cm left binding margin visually so builders clearly match the main canvas.
        p.save();
        p.fillRect(QRectF(0.0, 0.0, kLeftBindingMarginPt, m_pageSizePt.height()), QColor(249, 115, 22, 22));
        p.setPen(QPen(QColor(249, 115, 22, 165), 1.0 / std::max(0.25, tr.scale), Qt::DashLine));
        p.drawLine(QPointF(kLeftBindingMarginPt, 0.0), QPointF(kLeftBindingMarginPt, m_pageSizePt.height()));
        p.restore();

        // Fixed/committed items placed on the sheet (clickable to select/edit, draggable to reposition)
        for (const auto& cp : m_committed) {
            const QRectF b = pieceBoundsPage(cp).adjusted(-3.0, -2.0, 3.0, 2.0);
            p.save();
            p.setPen(QPen(QColor(34, 150, 96, 175), 0.85, Qt::DotLine));
            p.setBrush(QColor(240, 253, 244, 110));
            p.drawRoundedRect(b, 3.0, 3.0);
            p.restore();
            renderComposePiece(p, cp);
        }

        // Active live item or insertion target marker
        const QRectF actBox = pieceBoundsPage(m_active).adjusted(-4.0, -2.5, 4.0, 2.5);
        p.save();
        p.setPen(QPen(QColor(37, 99, 235, 220), 1.1, Qt::DashLine));
        p.setBrush(QColor(59, 130, 246, m_activeHasContent ? 24 : 34));
        p.drawRoundedRect(actBox, 3.5, 3.5);
        p.restore();

        if (m_activeHasContent) {
            renderComposePiece(p, m_active);
        } else {
            p.save();
            p.setPen(QColor(37, 99, 235, 210));
            QFont hf(m_fontFamily);
            hf.setPointSizeF(std::clamp(m_baseFontSizePt * 0.72, 8.0, 11.5));
            p.setFont(hf);
            p.drawText(actBox.adjusted(3.0, 1.0, -2.0, -1.0), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Aquí"));
            p.restore();
        }

        p.restore();
        return;
    }

    if (m_snapshot.isNull()) {
        p.setPen(QColor(130, 140, 156));
        p.drawText(frame, Qt::AlignCenter, QStringLiteral("Sin captura previa de hoja."));
        return;
    }

    // Legacy read-only / snapshot reference mode (PlaneEditorDialog, MathTemplateDialog, tests)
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

void SheetReferenceWidget::resizeEvent(QResizeEvent* ev) {
    QWidget::resizeEvent(ev);
    if (usesLockedHorizontalCompose()) {
        ensureInitialVerticalFocus();
        const ComposeTransform tr = computeComposeTransform();
        m_panOffset.setX(0.0);
        m_panOffset.setY(std::clamp(m_panOffset.y(), tr.minPanY, 0.0));
    }
}

void SheetReferenceWidget::mousePressEvent(QMouseEvent* ev) {
    if (!ev || ev->button() != Qt::LeftButton) {
        return;
    }
    if (usesLockedHorizontalCompose()) {
        const QPointF pagePt = widgetToPage(ev->position());
        m_didDragMove = false;
        m_pressPosWidget = ev->position();
        m_lastPos = ev->position();
        m_dragStartPagePt = pagePt;
        m_dragCommittedIdx = -1;

        if (hitTestActive(pagePt)) {
            m_dragMode = DragMode::MoveActive;
            m_dragOrigAnchor = activeAnchorPos();
            setCursor(Qt::ClosedHandCursor);
        } else if (const int ci = hitTestCommitted(pagePt); ci >= 0) {
            m_dragMode = DragMode::MoveCommitted;
            m_dragCommittedIdx = ci;
            m_dragOrigAnchor = piecePos(m_committed[ci]);
            setCursor(Qt::ClosedHandCursor);
        } else {
            m_dragMode = DragMode::PanVerticalOrPlace;
            setCursor(Qt::OpenHandCursor);
        }
        ev->accept();
        return;
    }

    if (!m_snapshot.isNull()) {
        m_dragMode = DragMode::LegacyPan;
        m_lastPos = ev->position();
        setCursor(Qt::ClosedHandCursor);
        ev->accept();
    }
}

void SheetReferenceWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (!ev) {
        return;
    }
    if (usesLockedHorizontalCompose()) {
        const QPointF pagePt = widgetToPage(ev->position());
        if (m_dragMode == DragMode::None) {
            const bool overPiece = hitTestActive(pagePt) || (hitTestCommitted(pagePt) >= 0);
            setCursor(overPiece ? Qt::OpenHandCursor : Qt::CrossCursor);
            return;
        }
        const double distPx = std::hypot(ev->position().x() - m_pressPosWidget.x(),
                                         ev->position().y() - m_pressPosWidget.y());
        if (distPx >= 3.5) {
            m_didDragMove = true;
        }
        if (m_dragMode == DragMode::MoveActive && m_didDragMove) {
            const QPointF rawNext = m_dragOrigAnchor + (pagePt - m_dragStartPagePt);
            setActiveAnchorPos(rawNext);
            emit activeAnchorMoved(activeAnchorPos());
        } else if (m_dragMode == DragMode::MoveCommitted && m_didDragMove &&
                   m_dragCommittedIdx >= 0 && m_dragCommittedIdx < m_committed.size()) {
            const QRectF sz = pieceBoundsPage(m_committed[m_dragCommittedIdx]);
            const QPointF clamped = clampPiecePagePos(m_dragOrigAnchor + (pagePt - m_dragStartPagePt), sz);
            setPiecePos(m_committed[m_dragCommittedIdx], clamped);
            update();
            emit committedPieceMoved(m_dragCommittedIdx, clamped);
        } else if (m_dragMode == DragMode::PanVerticalOrPlace && m_didDragMove) {
            // Strictly vertical pan ONLY (X stays locked to full width!), boosted sensitivity for fast page navigation
            const ComposeTransform tr = computeComposeTransform();
            const double drawH = m_pageSizePt.height() * tr.scale;
            const double gain = std::clamp((drawH / std::max(120.0, tr.clipArea.height())) * 0.65, 2.6, 4.5);
            scrollVerticallyBy((ev->position().y() - m_lastPos.y()) * gain);
            setCursor(Qt::ClosedHandCursor);
        }
        m_lastPos = ev->position();
        ev->accept();
        return;
    }

    if (m_dragMode == DragMode::LegacyPan) {
        m_panOffset += (ev->position() - m_lastPos);
        m_lastPos = ev->position();
        update();
        ev->accept();
    }
}

void SheetReferenceWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (!ev || ev->button() != Qt::LeftButton) {
        return;
    }
    if (usesLockedHorizontalCompose()) {
        const DragMode mode = m_dragMode;
        const bool moved = m_didDragMove;
        const int clickedIdx = m_dragCommittedIdx;
        m_dragMode = DragMode::None;
        m_dragCommittedIdx = -1;
        setCursor(Qt::CrossCursor);

        if (!moved) {
            if (mode == DragMode::MoveCommitted && clickedIdx >= 0 && clickedIdx < m_committed.size()) {
                emit committedPieceClicked(clickedIdx);
            } else if (mode == DragMode::PanVerticalOrPlace) {
                const QPointF pagePt = widgetToPage(ev->position());
                const QPointF target(pagePt.x(), pagePt.y() - m_baseFontSizePt * 0.45);
                setActiveAnchorPos(target);
                emit activeAnchorMoved(activeAnchorPos());
            }
        }
        ev->accept();
        return;
    }

    if (m_dragMode == DragMode::LegacyPan) {
        m_dragMode = DragMode::None;
        setCursor(Qt::OpenHandCursor);
        ev->accept();
    }
}

void SheetReferenceWidget::mouseDoubleClickEvent(QMouseEvent* ev) {
    if (!ev || ev->button() != Qt::LeftButton) {
        return;
    }
    if (usesLockedHorizontalCompose()) {
        const QPointF pagePt = widgetToPage(ev->position());
        if (hitTestCommitted(pagePt) < 0) {
            const QPointF target(pagePt.x(), pagePt.y() - m_baseFontSizePt * 0.45);
            emit doubleClickedEmptySpace(clampPiecePagePos(target, pieceBoundsPage(m_active)));
            ev->accept();
        }
        return;
    }
    resetView();
    ev->accept();
}

void SheetReferenceWidget::wheelEvent(QWheelEvent* ev) {
    if (!ev) {
        return;
    }
    if (usesLockedHorizontalCompose()) {
        const int dy = ev->angleDelta().y();
        if (dy != 0) {
            scrollVerticallyBy(static_cast<double>(dy) * 1.15);
            ev->accept();
        }
        return;
    }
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
    sheetLay->setContentsMargins(10, 6, 10, 7);
    sheetLay->setSpacing(4);

    auto* ctrlBar = new QHBoxLayout();
    ctrlBar->setSpacing(5);
    m_lblTitle = new QLabel(
        QStringLiteral("Fragmento visible de tu hoja (arrastra para mover · rueda para zoom)"), this);
    m_lblTitle->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11px; color: #dbe4f3; border: none;"));

    m_btnAutoCrop = new QToolButton(this);
    m_btnAutoCrop->setObjectName(QStringLiteral("btnSheetAutoCrop"));
    m_btnAutoCrop->setText(QStringLiteral("Enfocar apuntes"));
    m_btnAutoCrop->setCheckable(true);
    m_btnAutoCrop->setChecked(true);
    m_btnAutoCrop->setFocusPolicy(Qt::NoFocus);

    m_btnZoomOut = new QToolButton(this);
    m_btnZoomOut->setText(QStringLiteral("−"));
    m_btnZoomOut->setFocusPolicy(Qt::NoFocus);

    m_btnZoomIn = new QToolButton(this);
    m_btnZoomIn->setText(QStringLiteral("+"));
    m_btnZoomIn->setFocusPolicy(Qt::NoFocus);

    m_btnCommit = new QPushButton(QStringLiteral("✓ Fijar y nueva"), this);
    m_btnCommit->setFocusPolicy(Qt::NoFocus);
    m_btnCommit->setMinimumHeight(24);
    m_btnCommit->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e463a; color: #bbf7d0; border: 1px solid #22c55e; "
        "font-weight: 600; padding: 2px 9px; border-radius: 5px; }"
        "QPushButton:hover { background: #26594a; }"));
    m_btnCommit->setToolTip(QStringLiteral("Fijar esta parte en tu hoja sin mover la vista y empezar una nueva"));
    m_btnCommit->setVisible(false);

    m_btnClearPieces = new QToolButton(this);
    m_btnClearPieces->setText(QStringLiteral("↺ Limpiar fijadas"));
    m_btnClearPieces->setFocusPolicy(Qt::NoFocus);
    m_btnClearPieces->setMinimumHeight(24);
    m_btnClearPieces->setEnabled(false);
    m_btnClearPieces->setVisible(false);

    m_btnScrollUp = new QToolButton(this);
    m_btnScrollUp->setText(QStringLiteral("↑"));
    m_btnScrollUp->setToolTip(QStringLiteral("Subir por la hoja"));
    m_btnScrollUp->setFocusPolicy(Qt::NoFocus);
    m_btnScrollUp->setMinimumHeight(24);
    m_btnScrollUp->setVisible(false);

    m_btnScrollDown = new QToolButton(this);
    m_btnScrollDown->setText(QStringLiteral("↓"));
    m_btnScrollDown->setToolTip(QStringLiteral("Bajar por la hoja"));
    m_btnScrollDown->setFocusPolicy(Qt::NoFocus);
    m_btnScrollDown->setMinimumHeight(24);
    m_btnScrollDown->setVisible(false);

    m_btnReset = new QToolButton(this);
    m_btnReset->setText(QStringLiteral("Centrar"));
    m_btnReset->setToolTip(QStringLiteral("Volver a centrar verticalmente sin borrar lo fijado"));
    m_btnReset->setFocusPolicy(Qt::NoFocus);
    m_btnReset->setMinimumHeight(24);

    ctrlBar->addWidget(m_lblTitle, 1);
    ctrlBar->addWidget(m_btnCommit);
    ctrlBar->addWidget(m_btnClearPieces);
    ctrlBar->addWidget(m_btnAutoCrop);
    ctrlBar->addWidget(m_btnScrollUp);
    ctrlBar->addWidget(m_btnScrollDown);
    ctrlBar->addWidget(m_btnZoomOut);
    ctrlBar->addWidget(m_btnZoomIn);
    ctrlBar->addWidget(m_btnReset);
    sheetLay->addLayout(ctrlBar);

    m_viewer = new SheetReferenceWidget(this);
    sheetLay->addWidget(m_viewer, 1);

    connect(m_btnAutoCrop, &QToolButton::toggled, this, [this](bool on) {
        if (m_viewer) {
            m_viewer->setAutoCropInk(on);
        }
    });
    connect(m_btnZoomIn, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->adjustZoom(1.2);
        }
    });
    connect(m_btnZoomOut, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->adjustZoom(1.0 / 1.2);
        }
    });
    connect(m_btnScrollUp, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->scrollVerticallyBy(160.0);
        }
    });
    connect(m_btnScrollDown, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->scrollVerticallyBy(-160.0);
        }
    });
    connect(m_btnReset, &QToolButton::clicked, this, [this]() {
        if (m_viewer) {
            m_viewer->resetView();
        }
    });
    connect(m_btnCommit, &QPushButton::clicked, this, &SheetReferencePanel::commitRequested);
    connect(m_btnClearPieces, &QToolButton::clicked, this, &SheetReferencePanel::clearPiecesRequested);
    connect(m_viewer, &SheetReferenceWidget::compositionStateChanged, this, &SheetReferencePanel::syncComposeControls);
}

void SheetReferencePanel::setComposeMode(bool enabled) {
    if (m_viewer) {
        m_viewer->setComposeMode(enabled);
    }
    if (m_lblTitle) {
        if (enabled && m_editSingleMode) {
            m_lblTitle->setText(
                QStringLiteral("Tu hoja (sube/baja verticalmente · arrastra el cuadro azul si deseas reubicarlo)"));
        } else if (enabled) {
            m_lblTitle->setText(
                QStringLiteral("Tu hoja (clic ubica · arrastra pieza o sube/baja verticalmente · clic en verde edita)"));
        } else {
            m_lblTitle->setText(
                QStringLiteral("Fragmento visible de tu hoja (arrastra para mover · rueda para zoom)"));
        }
    }
    if (m_btnCommit) m_btnCommit->setVisible(enabled && !m_editSingleMode);
    if (m_btnClearPieces) m_btnClearPieces->setVisible(enabled && !m_editSingleMode);
    if (m_btnScrollUp) m_btnScrollUp->setVisible(enabled);
    if (m_btnScrollDown) m_btnScrollDown->setVisible(enabled);
    if (m_btnAutoCrop) m_btnAutoCrop->setVisible(!enabled);
    if (m_btnZoomOut) m_btnZoomOut->setVisible(!enabled);
    if (m_btnZoomIn) m_btnZoomIn->setVisible(!enabled);
    if (m_btnReset) m_btnReset->setText(enabled ? QStringLiteral("Centrar") : QStringLiteral("Restablecer"));
    syncComposeControls();
}

void SheetReferencePanel::setEditSingleMode(bool enabled) {
    m_editSingleMode = enabled;
    setComposeMode(m_viewer ? m_viewer->isComposeMode() : true);
}

void SheetReferencePanel::syncComposeControls() {
    if (m_btnClearPieces && m_viewer) {
        m_btnClearPieces->setEnabled(!m_viewer->committedPieces().isEmpty());
    }
}

void SheetReferencePanel::setSnapshot(const QPixmap& snapshot) {
    if (m_viewer) {
        m_viewer->setSnapshot(snapshot);
    }
}

void SheetReferencePanel::setPageComposeContext(const QPixmap& fullPageSnapshot,
                                                const QSizeF& pageSizePt,
                                                const QPointF& initialAnchorPt) {
    setComposeMode(true);
    if (m_viewer) {
        m_viewer->setPageComposeContext(fullPageSnapshot, pageSizePt, initialAnchorPt);
    }
    syncComposeControls();
}

bool SheetReferencePanel::hasSnapshot() const {
    return m_viewer && m_viewer->hasSnapshot();
}

QRect SheetReferencePanel::inkCropRect() const {
    return m_viewer ? m_viewer->inkCropRect() : QRect();
}

}  // namespace judanotes
