#include "ui/SheetComposerWidget.h"

#include "model/Beautifier.h"
#include "model/MathLayout.h"

#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

const QPaintDevice& composerDpi72Device() {
    static const QImage img = []() {
        QImage d(1, 1, QImage::Format_ARGB32_Premultiplied);
        d.setDotsPerMeterX(2835);
        d.setDotsPerMeterY(2835);
        return d;
    }();
    return img;
}

QPointF piecePos(const ComposerPiece& p) {
    return (p.kind == ComposerPiece::Kind::Text) ? p.textItem.pos : p.mathItem.pos;
}

void setPiecePos(ComposerPiece& p, QPointF pt) {
    if (p.kind == ComposerPiece::Kind::Text) {
        p.textItem.pos = pt;
    } else {
        p.mathItem.pos = pt;
    }
}

}  // namespace

SheetComposerWidget::SheetComposerWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);
    m_active.kind = ComposerPiece::Kind::Math;
    m_active.textItem.pos = QPointF(kLeftMarginPt, kTopPadPt);
    m_active.mathItem.pos = QPointF(kLeftMarginPt, kTopPadPt);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    syncFixedHeight();
}

void SheetComposerWidget::setFontStyle(const QString& family, double baseFontSizePt) {
    m_fontFamily = family.isEmpty() ? QStringLiteral("Coming Soon") : family;
    m_baseFontSizePt = std::clamp(baseFontSizePt, 8.0, 48.0);
    syncFixedHeight();
    update();
}

double SheetComposerWidget::lineStepPt() const {
    return std::max(26.0, m_baseFontSizePt * 1.95);
}

double SheetComposerWidget::lineBaselineTopY(int lineIndex) const {
    return kTopPadPt + std::max(0, lineIndex) * lineStepPt();
}

void SheetComposerWidget::setLineCount(int lines) {
    const int clamped = std::clamp(lines, 1, 20);
    if (m_lineCount == clamped) {
        return;
    }
    m_lineCount = clamped;
    syncFixedHeight();
    update();
    emit layoutHeightChanged();
}

void SheetComposerWidget::setActivePiece(const ComposerPiece& piece, bool hasContent) {
    const QPointF keepPos = activeAnchorPos();
    m_active = piece;
    setPiecePos(m_active, keepPos);
    m_activeHasContent = hasContent;
    syncFixedHeight();
    update();
}

QPointF SheetComposerWidget::activeAnchorPos() const {
    return piecePos(m_active);
}

void SheetComposerWidget::setActiveAnchorPos(QPointF pagePos) {
    const QRectF sz = pieceBoundsPage(m_active);
    const QPointF clamped = clampPagePos(pagePos, sz);
    setPiecePos(m_active, clamped);
    if (std::abs(clamped.x() - kLeftMarginPt) > 1.5) {
        m_userMovedActiveX = true;
    }
    syncFixedHeight();
    update();
}

void SheetComposerWidget::setCommittedPieces(const QVector<ComposerPiece>& pieces) {
    m_committed = pieces;
    syncFixedHeight();
    update();
}

int SheetComposerWidget::addCommittedPiece(const ComposerPiece& piece) {
    m_committed.push_back(piece);
    syncFixedHeight();
    update();
    return static_cast<int>(m_committed.size()) - 1;
}

void SheetComposerWidget::clearAllPieces() {
    m_committed.clear();
    m_activeHasContent = false;
    m_userMovedActiveX = false;
    m_lineCount = 1;
    setPiecePos(m_active, QPointF(kLeftMarginPt, kTopPadPt));
    syncFixedHeight();
    update();
    emit layoutHeightChanged();
}

QPointF SheetComposerWidget::suggestedNextAnchorAfter(const ComposerPiece& justCommitted) const {
    const QRectF br = pieceBoundsPage(justCommitted);
    const double nextX = br.right() + std::max(14.0, m_baseFontSizePt * 0.9);
    const double curY = piecePos(justCommitted).y();
    if (nextX <= kPageWidthPt - 96.0) {
        return {nextX, curY};
    }
    return {kLeftMarginPt, curY + lineStepPt()};
}

QPointF SheetComposerWidget::suggestedNewLineAnchor(int lineIdx) const {
    return {kLeftMarginPt, lineBaselineTopY(lineIdx)};
}

QRectF SheetComposerWidget::pieceBoundsPage(const ComposerPiece& piece) const {
    if (piece.kind == ComposerPiece::Kind::Text) {
        if (piece.textItem.text.trimmed().isEmpty()) {
            return QRectF(piece.textItem.pos.x(), piece.textItem.pos.y(), 64.0, m_baseFontSizePt * 1.35);
        }
        QFont f(piece.textItem.fontFamily.isEmpty() ? m_fontFamily : piece.textItem.fontFamily);
        f.setPointSizeF(std::max(6.0, piece.textItem.fontSize > 0.0 ? piece.textItem.fontSize : m_baseFontSizePt));
        f.setWeight(QFont::Light);
        const double maxW = std::max(40.0, kPageWidthPt - piece.textItem.pos.x() - 16.0);
        return Beautifier::richTextItemBounds(piece.textItem, f, &composerDpi72Device(), maxW);
    }
    if (piece.mathItem.latex.trimmed().isEmpty()) {
        return QRectF(piece.mathItem.pos.x(), piece.mathItem.pos.y(), 44.0, m_baseFontSizePt * 1.4);
    }
    return MathLayout::bounds(piece.mathItem);
}

double SheetComposerWidget::currentScale() const {
    const int w = std::max(360, width());
    return static_cast<double>(w) / kPageWidthPt;
}

double SheetComposerWidget::totalHeightPt() const {
    double h = kTopPadPt + std::max(1, m_lineCount) * lineStepPt() + 8.0;
    if (m_activeHasContent) {
        h = std::max(h, pieceBoundsPage(m_active).bottom() + 8.0);
    }
    for (const auto& c : m_committed) {
        h = std::max(h, pieceBoundsPage(c).bottom() + 8.0);
    }
    return h;
}

int SheetComposerWidget::preferredMaxViewportHeight() const {
    const double sc = currentScale();
    const int desiredPx = static_cast<int>(std::ceil(totalHeightPt() * sc)) + 2;
    const int capPx = (m_lineCount <= 1) ? 116 : 188;
    return std::clamp(desiredPx, 60, capPx);
}

QSize SheetComposerWidget::sizeHint() const {
    const double sc = currentScale();
    return QSize(680, std::max(66, static_cast<int>(std::ceil(totalHeightPt() * sc))));
}

void SheetComposerWidget::syncFixedHeight() {
    const int curW = std::max(360, width());
    m_lastHeightCalcWidth = curW;
    const double sc = currentScale();
    const int pxH = std::max(58, static_cast<int>(std::ceil(totalHeightPt() * sc)));
    if (std::abs(height() - pxH) > 2 || minimumHeight() != pxH) {
        setMinimumHeight(pxH);
        setMaximumHeight(pxH);
        updateGeometry();
    }
}

QPointF SheetComposerWidget::widgetToPage(QPointF wPt) const {
    const double sc = std::max(0.1, currentScale());
    return QPointF(wPt.x() / sc, wPt.y() / sc);
}

QPointF SheetComposerWidget::clampPagePos(QPointF pt, const QRectF& boxSize) const {
    const double maxX = std::max(16.0, kPageWidthPt - std::min(160.0, std::max(24.0, boxSize.width())) - 12.0);
    const double maxY = std::max(kTopPadPt, totalHeightPt() - 16.0);
    return QPointF(std::clamp(pt.x(), 14.0, maxX), std::clamp(pt.y(), 4.0, maxY));
}

double SheetComposerWidget::snapYToLineIfClose(double y) const {
    double bestY = y;
    double bestDist = 7.5;
    const int lines = std::max(1, m_lineCount + 2);
    for (int r = 0; r < lines; ++r) {
        const double ly = lineBaselineTopY(r);
        const double d = std::abs(y - ly);
        if (d < bestDist) {
            bestDist = d;
            bestY = ly;
        }
    }
    return bestY;
}

int SheetComposerWidget::hitTestCommitted(QPointF pagePt) const {
    for (int i = static_cast<int>(m_committed.size()) - 1; i >= 0; --i) {
        if (pieceBoundsPage(m_committed[i]).adjusted(-6.0, -5.0, 6.0, 5.0).contains(pagePt)) {
            return i;
        }
    }
    return -1;
}

bool SheetComposerWidget::hitTestActive(QPointF pagePt) const {
    const QRectF b = pieceBoundsPage(m_active).adjusted(-6.0, -5.0, 6.0, 5.0);
    return b.contains(pagePt);
}

void SheetComposerWidget::renderPiece(QPainter& p, const ComposerPiece& piece) const {
    if (piece.kind == ComposerPiece::Kind::Text) {
        QFont f(piece.textItem.fontFamily.isEmpty() ? m_fontFamily : piece.textItem.fontFamily);
        f.setPointSizeF(std::max(6.0, piece.textItem.fontSize > 0.0 ? piece.textItem.fontSize : m_baseFontSizePt));
        f.setWeight(QFont::Light);
        const double maxW = std::max(40.0, kPageWidthPt - piece.textItem.pos.x() - 16.0);
        Beautifier::renderRichTextItem(p, piece.textItem, f, maxW);
        return;
    }
    MathLayout::render(p, piece.mathItem, true);
}

void SheetComposerWidget::paintEvent(QPaintEvent* ev) {
    Q_UNUSED(ev);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    p.fillRect(rect(), Qt::white);

    const double sc = currentScale();
    p.save();
    p.scale(sc, sc);
    const double hPt = static_cast<double>(height()) / sc;

    // Subtle Letter left margin guide + line guides (only as many lines as lineCount!)
    p.setPen(QPen(QColor(244, 182, 190, 150), 0.75));
    p.drawLine(QPointF(kLeftMarginPt - 4.0, 0.0), QPointF(kLeftMarginPt - 4.0, hPt));

    for (int r = 0; r < m_lineCount; ++r) {
        const double baseGuideY = lineBaselineTopY(r) + m_baseFontSizePt * 1.15;
        p.setPen(QPen(QColor(218, 228, 244), 0.65, Qt::DotLine));
        p.drawLine(QPointF(8.0, baseGuideY), QPointF(kPageWidthPt - 8.0, baseGuideY));
    }

    // Committed pieces (subtle frame to show they are placed on the sheet line)
    for (const auto& cp : m_committed) {
        const QRectF b = pieceBoundsPage(cp).adjusted(-2.5, -1.5, 2.5, 1.5);
        p.save();
        p.setPen(QPen(QColor(148, 163, 184, 145), 0.65, Qt::DotLine));
        p.setBrush(QColor(248, 250, 252, 90));
        p.drawRoundedRect(b, 3.0, 3.0);
        p.restore();
        renderPiece(p, cp);
    }

    // Live active working piece (or empty target marker where new text/formula will land)
    const QRectF actBox = pieceBoundsPage(m_active).adjusted(-3.5, -2.5, 3.5, 2.5);
    p.save();
    p.setPen(QPen(QColor(37, 99, 235, 210), 1.0, Qt::DashLine));
    p.setBrush(QColor(59, 130, 246, m_activeHasContent ? 20 : 28));
    p.drawRoundedRect(actBox, 3.5, 3.5);
    p.restore();

    if (m_activeHasContent) {
        renderPiece(p, m_active);
    } else {
        p.save();
        p.setPen(QColor(37, 99, 235, 190));
        QFont hintF(m_fontFamily);
        hintF.setPointSizeF(std::clamp(m_baseFontSizePt * 0.72, 8.0, 12.0));
        p.setFont(hintF);
        p.drawText(actBox.adjusted(3.0, 1.0, -2.0, -1.0), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Aquí"));
        p.restore();
    }

    p.restore();

    p.setPen(QPen(QColor(203, 213, 225), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void SheetComposerWidget::resizeEvent(QResizeEvent* ev) {
    QWidget::resizeEvent(ev);
    if (ev && (m_lastHeightCalcWidth < 0 || std::abs(ev->size().width() - m_lastHeightCalcWidth) > 24)) {
        const int targetW = ev->size().width();
        m_lastHeightCalcWidth = targetW;
        QTimer::singleShot(0, this, [this]() {
            syncFixedHeight();
            emit layoutHeightChanged();
        });
    }
}

void SheetComposerWidget::mousePressEvent(QMouseEvent* ev) {
    if (!ev || ev->button() != Qt::LeftButton) {
        return;
    }
    const QPointF pagePt = widgetToPage(ev->position());
    m_dragging = true;
    m_didDragMove = false;
    m_dragStartPagePt = pagePt;

    if (m_activeHasContent && hitTestActive(pagePt)) {
        m_dragCommittedIdx = -2;
        m_dragOrigAnchor = activeAnchorPos();
        setCursor(Qt::ClosedHandCursor);
    } else if (const int cIdx = hitTestCommitted(pagePt); cIdx >= 0) {
        m_dragCommittedIdx = cIdx;
        m_dragOrigAnchor = piecePos(m_committed[cIdx]);
        setCursor(Qt::ClosedHandCursor);
    } else {
        // Click on empty sheet space moves active insertion anchor directly there!
        m_dragCommittedIdx = -2;
        const QPointF snapped(pagePt.x(), snapYToLineIfClose(pagePt.y() - m_baseFontSizePt * 0.45));
        setActiveAnchorPos(snapped);
        m_dragOrigAnchor = activeAnchorPos();
        m_userMovedActiveX = true;
        emit activeAnchorMoved(m_dragOrigAnchor);
    }
    ev->accept();
}

void SheetComposerWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (!ev) {
        return;
    }
    const QPointF pagePt = widgetToPage(ev->position());
    if (!m_dragging) {
        const bool overPiece = (m_activeHasContent && hitTestActive(pagePt)) || (hitTestCommitted(pagePt) >= 0);
        setCursor(overPiece ? Qt::OpenHandCursor : Qt::CrossCursor);
        return;
    }
    const QPointF delta = pagePt - m_dragStartPagePt;
    if (std::hypot(delta.x(), delta.y()) > 2.5) {
        m_didDragMove = true;
    }
    if (!m_didDragMove) {
        return;
    }
    if (m_dragCommittedIdx == -2) {
        const QPointF rawNext = m_dragOrigAnchor + delta;
        const QPointF snapped(rawNext.x(), snapYToLineIfClose(rawNext.y()));
        setActiveAnchorPos(snapped);
        m_userMovedActiveX = true;
        emit activeAnchorMoved(activeAnchorPos());
    } else if (m_dragCommittedIdx >= 0 && m_dragCommittedIdx < m_committed.size()) {
        const QRectF sz = pieceBoundsPage(m_committed[m_dragCommittedIdx]);
        const QPointF rawNext = m_dragOrigAnchor + delta;
        const QPointF snapped = clampPagePos(QPointF(rawNext.x(), snapYToLineIfClose(rawNext.y())), sz);
        setPiecePos(m_committed[m_dragCommittedIdx], snapped);
        syncFixedHeight();
        update();
        emit committedPieceMoved(m_dragCommittedIdx, snapped);
    }
    ev->accept();
}

void SheetComposerWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (!ev || !m_dragging) {
        return;
    }
    const bool wasClickOnCommitted = (!m_didDragMove && m_dragCommittedIdx >= 0 && m_dragCommittedIdx < m_committed.size());
    const int clickedIdx = m_dragCommittedIdx;
    m_dragging = false;
    m_dragCommittedIdx = -1;
    setCursor(Qt::ArrowCursor);
    if (wasClickOnCommitted) {
        emit committedPieceClicked(clickedIdx);
    }
    ev->accept();
}

void SheetComposerWidget::mouseDoubleClickEvent(QMouseEvent* ev) {
    if (!ev || ev->button() != Qt::LeftButton) {
        return;
    }
    const QPointF pagePt = widgetToPage(ev->position());
    if (hitTestCommitted(pagePt) < 0) {
        const QPointF snapped(pagePt.x(), snapYToLineIfClose(pagePt.y() - m_baseFontSizePt * 0.45));
        emit doubleClickedEmptySpace(snapped);
    }
    ev->accept();
}

}  // namespace judanotes
