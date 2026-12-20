#pragma once

#include "model/NoteTypes.h"

#include <QFrame>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSizeF>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QToolButton;

namespace judanotes {

struct SheetComposePiece {
    enum class Kind { Text, Math };
    Kind kind = Kind::Math;
    TextItem textItem;
    MathItem mathItem;
};

/// Interactive viewer for the visible/current notebook page fragment.
/// In reference mode (templates/planes) supports pan & zoom on ink crop.
/// In compose mode (freeform formula / text builders) locks horizontal width to the full US Letter sheet
/// so scrolling/panning only moves vertically while allowing placing, dragging, and selecting pieces directly on the page.
class SheetReferenceWidget final : public QWidget {
    Q_OBJECT
public:
    explicit SheetReferenceWidget(QWidget* parent = nullptr);

    void setSnapshot(const QPixmap& snapshot);
    bool hasSnapshot() const { return !m_snapshot.isNull(); }
    QRect inkCropRect() const { return m_inkCropRect; }

    void setAutoCropInk(bool enabled);
    bool autoCropInk() const { return m_autoCropInk; }

    void adjustZoom(double factor);
    void resetView();
    double userZoom() const { return m_userZoom; }

    // Unified vertical-only sheet composition mode
    void setComposeMode(bool enabled);
    bool isComposeMode() const { return m_composeMode; }
    void setPageComposeContext(const QPixmap& fullPageSnapshot,
                               const QSizeF& pageSizePt,
                               const QPointF& initialAnchorPt);
    bool hasFullPageContext() const { return m_hasFullPageContext; }
    QSizeF pageSizePt() const { return m_pageSizePt; }

    void setFontStyle(const QString& family, double baseFontSizePt);
    void setActivePiece(const SheetComposePiece& piece, bool hasContent);
    const SheetComposePiece& activePiece() const { return m_active; }
    bool activeHasContent() const { return m_activeHasContent; }
    QPointF activeAnchorPos() const;
    void setActiveAnchorPos(QPointF pagePos);
    bool userPositionedActive() const { return m_userPositionedActive; }

    void setCommittedPieces(const QVector<SheetComposePiece>& pieces);
    const QVector<SheetComposePiece>& committedPieces() const { return m_committed; }
    int addCommittedPiece(const SheetComposePiece& piece);
    void clearCommittedPieces();

    void scrollVerticallyBy(double deltaViewportPx);
    double verticalPanPx() const { return m_panOffset.y(); }

    QPointF suggestedNextAnchorAfter(const SheetComposePiece& justCommitted) const;
    QRectF pieceBoundsPage(const SheetComposePiece& piece) const;

    static constexpr double kMinZoom = 0.75;
    static constexpr double kMaxZoom = 4.0;

signals:
    void activeAnchorMoved(QPointF pagePos);
    void committedPieceClicked(int index);
    void committedPieceMoved(int index, QPointF newPos);
    void doubleClickedEmptySpace(QPointF pagePos);
    void compositionStateChanged();

protected:
    void paintEvent(QPaintEvent* ev) override;
    void resizeEvent(QResizeEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseDoubleClickEvent(QMouseEvent* ev) override;
    void wheelEvent(QWheelEvent* ev) override;

private:
    struct ComposeTransform {
        QRectF clipArea;
        QRectF dstRect;
        double scale = 1.0;
        double minPanY = 0.0;
    };
    enum class DragMode { None, LegacyPan, PanVerticalOrPlace, MoveActive, MoveCommitted };

    bool usesLockedHorizontalCompose() const;
    ComposeTransform computeComposeTransform() const;
    void ensureInitialVerticalFocus();
    QPointF widgetToPage(QPointF widgetPt) const;
    QPointF clampPiecePagePos(QPointF pt, const QRectF& boxSize) const;
    int hitTestCommitted(QPointF pagePt) const;
    bool hitTestActive(QPointF pagePt) const;
    void renderComposePiece(QPainter& p, const SheetComposePiece& piece) const;

    QPixmap m_snapshot;
    QRect m_inkCropRect;
    bool m_autoCropInk = true;
    double m_userZoom = kMaxZoom;
    QPointF m_panOffset;

    bool m_composeMode = false;
    bool m_hasFullPageContext = false;
    QSizeF m_pageSizePt = QSizeF(612.0, 792.0);
    QPointF m_initialAnchorPt = QPointF(40.0, 80.0);
    double m_pendingCenterPageY = -1.0;

    QString m_fontFamily = QStringLiteral("Coming Soon");
    double m_baseFontSizePt = 15.0;
    SheetComposePiece m_active;
    bool m_activeHasContent = false;
    bool m_userPositionedActive = false;
    QVector<SheetComposePiece> m_committed;

    DragMode m_dragMode = DragMode::None;
    bool m_didDragMove = false;
    int m_dragCommittedIdx = -1;
    QPointF m_lastPos;
    QPointF m_pressPosWidget;
    QPointF m_dragStartPagePt;
    QPointF m_dragOrigAnchor;
};

/// Framed card wrapping `SheetReferenceWidget` with focus, zoom/scroll, and composition controls.
class SheetReferencePanel final : public QFrame {
    Q_OBJECT
public:
    explicit SheetReferencePanel(QWidget* parent = nullptr);

    void setComposeMode(bool enabled);
    void setEditSingleMode(bool enabled);
    void setSnapshot(const QPixmap& snapshot);
    void setPageComposeContext(const QPixmap& fullPageSnapshot,
                               const QSizeF& pageSizePt,
                               const QPointF& initialAnchorPt);
    bool hasSnapshot() const;
    QRect inkCropRect() const;
    SheetReferenceWidget* viewer() const { return m_viewer; }

    QPushButton* commitButton() const { return m_btnCommit; }
    QToolButton* clearPiecesButton() const { return m_btnClearPieces; }
    void syncComposeControls();

signals:
    void commitRequested();
    void clearPiecesRequested();

private:
    SheetReferenceWidget* m_viewer = nullptr;
    QLabel* m_lblTitle = nullptr;
    QToolButton* m_btnAutoCrop = nullptr;
    QToolButton* m_btnZoomOut = nullptr;
    QToolButton* m_btnZoomIn = nullptr;
    QToolButton* m_btnScrollUp = nullptr;
    QToolButton* m_btnScrollDown = nullptr;
    QPushButton* m_btnCommit = nullptr;
    QToolButton* m_btnClearPieces = nullptr;
    QToolButton* m_btnReset = nullptr;
    bool m_editSingleMode = false;
};

}  // namespace judanotes
