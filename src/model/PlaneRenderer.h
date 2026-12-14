#pragma once

#include "model/NoteTypes.h"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

class QPainter;

namespace judanotes {

/// Cohesive parametric 2D/3D coordinate plane renderer and geometry helper.
/// Uses a single uniform `pixelsPerUnit` scale so aspect ratio is always preserved.
class PlaneRenderer {
public:
    static PlaneItem makeDefaultPlane(bool is3D, QPointF originPage, const QColor& color, double strokeWidth, const QString& fontFamily);
    static QVector<PlaneTick> generateUniformTicks(double minVal, double maxVal, double step);
    static double niceStepForRange(double minVal, double maxVal, int targetIntervals = 8);
    static double maxSpanUnits(const PlaneItem& plane);
    static QString formatNumber(double v);
    static QString formatTickLabel(const PlaneTick& tick, const QString& unit, bool appendUnit);

    static void effectiveExtents(const PlaneItem& plane,
                                 double& minXOut, double& maxXOut,
                                 double& minYOut, double& maxYOut,
                                 double& minZOut, double& maxZOut);

    static QPointF mapMathToOffset(const PlaneItem& plane, double x, double y, double z = 0.0);
    static QPointF mapMathToPage(const PlaneItem& plane, double x, double y, double z = 0.0);

    static QRectF bounds(const PlaneItem& plane);
    static void render(QPainter& p, const PlaneItem& plane);
    static QString searchableText(const PlaneItem& plane);
};

}  // namespace judanotes
