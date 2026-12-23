#pragma once

#include <QColor>
#include <QPixmap>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QWidget>

class QLabel;
class QToolButton;

namespace judanotes {

/// Always-available floating reference snippet card parented to MainWindow.
/// Survives page scrolling, notebook tab switches, and Builder Modes, and drags
/// smoothly pixel-by-pixel on Wayland/X11 with both mouse and Huion stylus.
class FloatingPinWidget final : public QWidget {
    Q_OBJECT
public:
    FloatingPinWidget(const QPixmap& sourcePixmap,
                      const QSizeF& naturalSizePt,
                      const QString& sourceLabel,
                      QWidget* parent);

    QString sourceLabel() const { return m_sourceLabel; }
    double zoomFactor() const { return m_zoom; }
    void setZoomFactor(double factor);
    double opacityLevel() const { return m_opacity; }
    void cycleOpacity();
    bool isCollapsed() const { return m_collapsed; }
    void setCollapsed(bool collapsed);

    /// Keeps the floating card comfortably inside its parent window bounds.
    void clampToParent();

signals:
    void closeRequested(FloatingPinWidget* self);
    void activated(FloatingPinWidget* self);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void tabletEvent(QTabletEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    static constexpr int kHeaderHeight = 26;
    static constexpr int kBorder = 2;
    static constexpr int kGripSize = 14;

    void applyCardSize();
    bool isInResizeGrip(const QPoint& pos) const;
    void beginDragOrResize(const QPoint& localPos, const QPointF& globalPos);
    void updateDragOrResize(const QPointF& globalPos);
    void endDragOrResize();

    QPixmap m_sourcePixmap;
    QSizeF m_naturalSize;
    QString m_sourceLabel;
    double m_zoom = 1.0;
    double m_opacity = 1.0;
    bool m_collapsed = false;
    bool m_hovered = false;
    bool m_dragging = false;
    bool m_resizing = false;
    QPointF m_dragStartGlobal;
    QPoint m_dragStartWidgetPos;
    double m_resizeStartZoom = 1.0;
    double m_resizeStartWidth = 100.0;
    qint64 m_lastTabletMs = 0;
    QToolButton* m_tabletBtn = nullptr;

    QWidget* m_header = nullptr;
    QLabel* m_lblTitle = nullptr;
    QToolButton* m_btnZoomOut = nullptr;
    QToolButton* m_btnZoomIn = nullptr;
    QToolButton* m_btnOpacity = nullptr;
    QToolButton* m_btnCollapse = nullptr;
    QToolButton* m_btnClose = nullptr;
};

}  // namespace judanotes
