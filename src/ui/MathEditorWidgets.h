#pragma once

#include "model/NoteTypes.h"

#include <QPointF>
#include <QRectF>
#include <QVector>
#include <QWidget>

namespace judanotes {

/// Stylus- and mouse-friendly ink pad embedded inside math authoring dialogs.
class MiniInkPadWidget final : public QWidget {
    Q_OBJECT
public:
    explicit MiniInkPadWidget(QWidget* parent = nullptr);

    void clear();
    bool hasInk() const { return !m_strokes.isEmpty(); }
    const QVector<Stroke>& strokes() const { return m_strokes; }

protected:
    void paintEvent(QPaintEvent* ev) override;
    void tabletEvent(QTabletEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;

private:
    void beginStroke(const QPointF& pt, float pressure);
    void appendPoint(const QPointF& pt, float pressure);
    void endStroke();

    QVector<Stroke> m_strokes;
    Stroke m_current;
    bool m_drawing = false;
    bool m_tabletDown = false;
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
    double computeScaleForCurrentSize() const;
    double lastScaleUsed() const { return m_lastScaleUsed; }

signals:
    void targetClicked(int srcStartClean, int srcEndClean, bool isSlot, bool preferRightEdge);
    void rangeSelected(int srcStartClean, int srcEndClean);

protected:
    void paintEvent(QPaintEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;

private:
    bool computeMapping(QRectF& frameOut, double& scaleOut, QPointF& boundsCenterOut) const;
    QPointF widgetToMathLocal(QPointF widgetPt) const;

    MathItem m_item;
    MathItem m_cleanItem;
    bool m_interactive = false;
    int m_selStartClean = -1;
    int m_selEndClean = -1;
    bool m_draggingSel = false;
    QPointF m_pressWidgetPt;
    QPointF m_currWidgetPt;
    double m_lastScaleUsed = 1.0;
};

}  // namespace judanotes
