#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <QWidget>

namespace judanotes {

struct ComposerPiece {
    enum class Kind { Text, Math };
    Kind kind = Kind::Math;
    TextItem textItem;
    MathItem mathItem;
};

/// Full-width (612 pt US Letter) 1-line-expandable interactive sheet composer preview.
/// Displays committed pieces alongside the live active item so users can compose, drag,
/// add lines, commit-and-start-new, or click any existing piece to re-edit before inserting.
class SheetComposerWidget final : public QWidget {
    Q_OBJECT
public:
    explicit SheetComposerWidget(QWidget* parent = nullptr);

    static constexpr double kPageWidthPt = 612.0;
    static constexpr double kLeftMarginPt = 36.0;
    static constexpr double kTopPadPt = 10.0;

    void setFontStyle(const QString& family, double baseFontSizePt);
    void setLineCount(int lines);
    int lineCount() const { return m_lineCount; }
    double lineStepPt() const;
    double lineBaselineTopY(int lineIndex) const;

    void setActivePiece(const ComposerPiece& piece, bool hasContent);
    const ComposerPiece& activePiece() const { return m_active; }
    bool activeHasContent() const { return m_activeHasContent; }
    QPointF activeAnchorPos() const;
    void setActiveAnchorPos(QPointF pagePos);
    bool userPositionedActiveHorizontally() const { return m_userMovedActiveX; }

    void setCommittedPieces(const QVector<ComposerPiece>& pieces);
    const QVector<ComposerPiece>& committedPieces() const { return m_committed; }
    int addCommittedPiece(const ComposerPiece& piece);
    void clearAllPieces();

    QPointF suggestedNextAnchorAfter(const ComposerPiece& justCommitted) const;
    QPointF suggestedNewLineAnchor(int lineIdx) const;
    QRectF pieceBoundsPage(const ComposerPiece& piece) const;

    int preferredMaxViewportHeight() const;
    QSize sizeHint() const override;

signals:
    void activeAnchorMoved(QPointF pagePos);
    void committedPieceClicked(int index);
    void committedPieceMoved(int index, QPointF newPos);
    void doubleClickedEmptySpace(QPointF pagePos);
    void layoutHeightChanged();

protected:
    void paintEvent(QPaintEvent* ev) override;
    void resizeEvent(QResizeEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseDoubleClickEvent(QMouseEvent* ev) override;

private:
    double currentScale() const;
    double totalHeightPt() const;
    void syncFixedHeight();
    QPointF widgetToPage(QPointF wPt) const;
    QPointF clampPagePos(QPointF pt, const QRectF& boxSize) const;
    double snapYToLineIfClose(double y) const;
    int hitTestCommitted(QPointF pagePt) const;
    bool hitTestActive(QPointF pagePt) const;
    void renderPiece(QPainter& p, const ComposerPiece& piece) const;

    QString m_fontFamily = QStringLiteral("Coming Soon");
    double m_baseFontSizePt = 15.0;
    int m_lineCount = 1;

    ComposerPiece m_active;
    bool m_activeHasContent = false;
    bool m_userMovedActiveX = false;
    QVector<ComposerPiece> m_committed;

    bool m_dragging = false;
    bool m_didDragMove = false;
    int m_dragCommittedIdx = -1;  // -2 = dragging active, >=0 = committed index
    int m_lastHeightCalcWidth = -1;
    QPointF m_dragStartPagePt;
    QPointF m_dragOrigAnchor;
};

}  // namespace judanotes
