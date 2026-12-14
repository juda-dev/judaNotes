#pragma once

#include <QFrame>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QWidget>

class QLabel;
class QToolButton;

namespace judanotes {

/// Interactive pan-and-zoom viewer for the currently visible notebook sheet fragment.
/// Automatically detects inked content bounds so handwritten problem statements stay centered.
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

    static constexpr double kMinZoom = 0.75;
    static constexpr double kMaxZoom = 4.0;

protected:
    void paintEvent(QPaintEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseDoubleClickEvent(QMouseEvent* ev) override;
    void wheelEvent(QWheelEvent* ev) override;

private:
    QPixmap m_snapshot;
    QRect m_inkCropRect;
    bool m_autoCropInk = true;
    double m_userZoom = kMaxZoom;
    QPointF m_panOffset;
    bool m_panning = false;
    QPointF m_lastPos;
};

/// Framed card wrapping `SheetReferenceWidget` with focus, zoom, and reset toolbar controls.
class SheetReferencePanel final : public QFrame {
    Q_OBJECT
public:
    explicit SheetReferencePanel(QWidget* parent = nullptr);

    void setSnapshot(const QPixmap& snapshot);
    bool hasSnapshot() const;
    QRect inkCropRect() const;
    SheetReferenceWidget* viewer() const { return m_viewer; }

private:
    SheetReferenceWidget* m_viewer = nullptr;
    QToolButton* m_btnAutoCrop = nullptr;
};

}  // namespace judanotes
