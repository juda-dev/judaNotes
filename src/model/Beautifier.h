#pragma once

#include "model/NoteTypes.h"

class QFont;
class QPaintDevice;
class QPainter;
class QPainterPath;

namespace judanotes {

struct BeautifyOptions {
    bool alignToGrid = true;
    bool levelBaseline = true;
    bool smoothCurves = true;
    bool normalizeSlant = true;
    int smoothingPasses = 3;
};

struct GeneratedDiagram {
    QVector<Stroke> strokes;
    QVector<TextItem> texts;
};

class Beautifier {
public:
    /// Light, corner-preserving smoothing applied right when a stroke finishes.
    static QVector<StrokePoint> smoothStroke(const QVector<StrokePoint>& raw, int strength = 2);

    /// Beautifies handwriting strokes while preserving each writer's personal glyph structure
    /// and aligning each line of text cleanly onto the nearest baseline.
    static QVector<Stroke> beautifyAndAlignStrokes(
        const QVector<Stroke>& strokes,
        double gridSize,
        const BeautifyOptions& opts = {});

    /// Geometric shape generators (return strokes marked with isShape = true).
    static Stroke makeLine(QPointF a, QPointF b, QColor color, double width, bool dashed = false);
    static Stroke makeRect(QRectF rect, QColor color, double width, bool fillWhite = false, int layer = 1);
    static Stroke makeEllipse(QRectF rect, QColor color, double width);
    static QVector<Stroke> makeArrow(QPointF a, QPointF b, bool doubleEnded, QColor color, double width, bool dashed = false);

    /// Coordinate planes (with negative axes), local isometric grid patch, and local square grid patch.
    static GeneratedDiagram makeCartesian2D(QPointF center, double halfSpan, double gridSize, QColor color, double width);
    static GeneratedDiagram makeCartesian3D(QPointF origin, double axisLen, double gridSize, QColor color, double width);
    static QVector<Stroke> makeIsometricPatch(QRectF rect, double gridSize);
    static QVector<Stroke> makeGridPatch(QRectF rect, double gridSize);
    static Stroke makeHighlightRect(QRectF rect, QColor color);

    /// Builds and renders a per-letter contour highlight hugging each glyph of a word without a square block.
    static QPainterPath buildWordHighlightContour(const WordHighlight& wh);
    static QRectF wordHighlightBounds(const WordHighlight& wh);
    static void renderWordHighlight(QPainter& p, const WordHighlight& wh);

    /// Normalizes spurious mid/end uppercase OCR artifacts (e.g. "entonceS", "gonOrrea", "VaInereta")
    /// while keeping intentional ALL-CAPS acronyms and standard Title Case intact.
    static QString normalizeHandwrittenCase(const QString& text);

    /// Renders and measures a TextItem, honoring optional per-range TextColorSpans and boldSpans with clean word wrap.
    static void renderRichTextItem(QPainter& p, const TextItem& t, const QFont& font, double maxW);
    static QRectF richTextItemBounds(const TextItem& t, const QFont& font, const QPaintDevice* device, double maxW);
    /// Distance from `t.pos.y()` down to the typographic baseline of the bottom-most rendered line.
    static double richTextItemLastBaselineOffset(const TextItem& t, const QFont& font, const QPaintDevice* device, double maxW);
    static QVector<TextColorSpan> sliceColorSpans(const QVector<TextColorSpan>& spans, int start, int length);
    static QVector<TextRange> sliceTextRanges(const QVector<TextRange>& spans, int start, int length);

    /// Snaps a point to the nearest grid intersection.
    static QPointF snapPointToGrid(QPointF pt, double gridSize);
    /// Snaps segment end b to nearest stepDegrees angle from a.
    static QPointF snapAngle(QPointF a, QPointF b, double stepDegrees = 15.0);
};

}  // namespace judanotes
