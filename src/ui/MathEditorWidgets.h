#pragma once

#include "model/NoteTypes.h"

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
class MathPreviewWidget final : public QWidget {
    Q_OBJECT
public:
    explicit MathPreviewWidget(QWidget* parent = nullptr);

    void setPreviewItem(const MathItem& item);
    double computeScaleForCurrentSize() const;
    double lastScaleUsed() const { return m_lastScaleUsed; }

protected:
    void paintEvent(QPaintEvent* ev) override;

private:
    MathItem m_item;
    double m_lastScaleUsed = 1.0;
};

}  // namespace judanotes
