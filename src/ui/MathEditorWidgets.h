#pragma once

#include "model/NoteTypes.h"

#include <QPointF>
#include <QRectF>
#include <QVector>
#include <QWidget>

#include <QPair>
#include <QVector>

namespace judanotes {

/// Stylus- and mouse-friendly ink pad embedded inside math authoring dialogs.
class MiniInkPadWidget final : public QWidget {
    Q_OBJECT
public:
    explicit MiniInkPadWidget(QWidget* parent = nullptr);

    void clear();
    bool hasInk() const { return !m_strokes.isEmpty(); }
    const QVector<Stroke>& strokes() const { return m_strokes; }

    bool isEraserMode() const { return m_manualEraserMode; }
    void setEraserMode(bool enabled);
    double eraserRadius() const { return m_eraserRadius; }
    void setEraserRadius(double radiusPx);
    bool eraseAtPoint(const QPointF& pt);

signals:
    void eraserModeChanged(bool enabled);

protected:
    void paintEvent(QPaintEvent* ev) override;
    void tabletEvent(QTabletEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void leaveEvent(QEvent* ev) override;

private:
    void beginStroke(const QPointF& pt, float pressure);
    void appendPoint(const QPointF& pt, float pressure);
    void endStroke();
    void beginErase(const QPointF& pt);
    void eraseAlongTo(const QPointF& pt);
    void endErase();
    void updateHoverEraser(bool isEraser);

    QVector<Stroke> m_strokes;
    Stroke m_current;
    bool m_drawing = false;
    bool m_erasing = false;
    bool m_tabletDown = false;
    bool m_manualEraserMode = false;
    bool m_hoverVisible = false;
    bool m_hoverEraser = false;
    double m_eraserRadius = 7.0;
    QPointF m_lastErasePt;
    QPointF m_hoverPos;
};

/// Auto-zoomed white sheet preview showing how a LaTeX `MathItem` renders at actual sheet typography.
/// Optionally interactive: clicking or dragging selects tokens/ranges directly on the rendered equation.
class MathPreviewWidget final : public QWidget {
    Q_OBJECT
public:
    explicit MathPreviewWidget(QWidget* parent = nullptr);

    void setPreviewItem(const MathItem& item);
    void setInteractiveSelectionState(bool enabled,
                                     const MathItem& cleanItem,
                                     int selStartClean = -1,
                                     int selEndClean = -1);
    void setEditBoxes(bool enabled, const QVector<QPair<int, int>>& cleanRanges);
    double computeScaleForCurrentSize() const;
    double lastScaleUsed() const { return m_lastScaleUsed; }

signals:
    void targetClicked(int srcStartClean, int srcEndClean, bool isSlot, bool preferRightEdge);
    void rangeSelected(int srcStartClean, int srcEndClean);
    void groupDoubleClicked(int srcStartClean, int srcEndClean);

protected:
    void paintEvent(QPaintEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseDoubleClickEvent(QMouseEvent* ev) override;
    void leaveEvent(QEvent* ev) override;
    void tabletEvent(QTabletEvent* ev) override;

private:
    bool computeMapping(QRectF& frameOut, double& scaleOut, QPointF& boundsCenterOut) const;
    QPointF widgetToMathLocal(QPointF widgetPt) const;
    void updateHoverAt(QPointF widgetPt);
    bool computeDragRangeClean(QPointF pStartWidget, QPointF pEndWidget, int& outStart, int& outEnd) const;
    void handlePointerPress(QPointF widgetPt);
    void handlePointerMove(QPointF widgetPt);
    void handlePointerRelease(QPointF widgetPt);

    MathItem m_item;
    MathItem m_cleanItem;
    bool m_interactive = false;
    bool m_showEditBoxes = false;
    QVector<QPair<int, int>> m_editBoxRangesClean;
    int m_selStartClean = -1;
    int m_selEndClean = -1;
    int m_hoverStartClean = -1;
    int m_hoverEndClean = -1;
    int m_liveDragStartClean = -1;
    int m_liveDragEndClean = -1;
    bool m_draggingSel = false;
    bool m_tabletDown = false;
    QPointF m_pressWidgetPt;
    QPointF m_currWidgetPt;
    double m_lastScaleUsed = 1.0;
};

}  // namespace judanotes
