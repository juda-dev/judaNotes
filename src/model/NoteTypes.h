#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <cstdint>

namespace judanotes {

// US Letter in PostScript points (1 pt = 1/72 inch): 8.5 x 11 inches = 612 x 792 pt.
inline constexpr double kLetterWidthPt = 612.0;
inline constexpr double kLetterHeightPt = 792.0;
// 18 pt = 0.25 inch (~6.35 mm), crisp standard grid unit.
inline constexpr double kDefaultGridPt = 18.0;

enum class ToolKind {
    WritingPen = 0,   // Pen that automatically converts handwriting to aligned text
    FreePen,          // Freehand calligraphic drawing pen (never converts to text)
    MathPen,          // Math equation pen (integrals, limits, fractions, roots -> formatted math)
    WordHighlighter,  // Click/swipe straight contour highlighter for words and titles
    HighlightEraser,  // Removes word highlights & highlighter strokes without touching text/ink
    Highlighter,      // Freehand transparent highlighter
    Eraser,
    Lasso,
    Hand,
    Text,
    Line,
    Arrow,
    DoubleArrow,
    Rect,
    Ellipse,
    IsoPatch,
    GridPatch
};

enum class BackgroundKind {
    Blank = 0,
    Grid,
    Ruled,
    Isometric
};

struct StrokePoint {
    double x = 0.0;
    double y = 0.0;
    float pressure = 0.5f;
};

struct Stroke {
    uint64_t id = 0;
    QVector<StrokePoint> points;
    QColor color = QColor(18, 22, 32);
    double baseWidth = 1.65;
    bool isHighlighter = false;
    bool isHighlightRect = false;
    bool isFillWhite = false;
    bool isDashed = false;
    bool isShape = false;
    int layer = 1;  // 0 = background patches (isometric/grid), 1 = ink & drawings

    QRectF boundingBox() const {
        if (points.isEmpty()) {
            return {};
        }
        double minX = points.first().x;
        double maxX = minX;
        double minY = points.first().y;
        double maxY = minY;
        for (const auto& pt : points) {
            minX = std::min(minX, pt.x);
            maxX = std::max(maxX, pt.x);
            minY = std::min(minY, pt.y);
            maxY = std::max(maxY, pt.y);
        }
        const double pad = isHighlightRect ? 1.0 : std::max(2.0, baseWidth * 1.5);
        return QRectF(minX - pad, minY - pad, (maxX - minX) + 2.0 * pad, (maxY - minY) + 2.0 * pad);
    }
};

struct TextItem {
    uint64_t id = 0;
    QPointF pos;
    QString text;
    QColor color = QColor(18, 22, 32);
    double fontSize = 14.0;  // In US Letter page points (72 DPI)
    QString fontFamily = QStringLiteral("Coming Soon");
};

struct WordHighlight {
    uint64_t id = 0;
    QPointF pos;            // Top-left of highlighted word/slice in 72 DPI page coords
    QString text;
    QString fontFamily = QStringLiteral("Coming Soon");
    double fontSize = 14.0;
    QColor color = QColor(242, 193, 78);  // Ámbar dorado editorial
    double thickness = 9.0; // Contour outline glow thickness around letter glyphs
};

struct MathItem {
    uint64_t id = 0;
    QPointF pos;            // Top-left bounding anchor in 72 DPI page coords
    QString latex;
    QColor color = QColor(18, 22, 32);
    double fontSize = 18.0; // Base font size in 72 DPI page points
    QString fontFamily = QStringLiteral("Coming Soon");
};

struct ImageItem {
    uint64_t id = 0;
    QRectF rect;  // Position and size in US Letter page coordinates
    QImage image;
    double opacity = 1.0;
};

struct Page {
    BackgroundKind background = BackgroundKind::Blank;
    double width = kLetterWidthPt;
    double height = kLetterHeightPt;
    double gridSize = kDefaultGridPt;
    QVector<ImageItem> images;
    QVector<Stroke> strokes;
    QVector<WordHighlight> wordHighlights;
    QVector<TextItem> texts;
    QVector<MathItem> maths;
    bool bookmarked = false;
    QString bookmarkTitle;
    QStringList tags;
    QString pdfSourcePath;
    int pdfPageIndex = -1;
    QImage pdfFallbackImage;
};

struct Notebook {
    QString title = QStringLiteral("Cuaderno sin título");
    QVector<Page> pages;
};

inline uint64_t nextItemId() {
    static uint64_t counter = 1;
    return counter++;
}

}  // namespace judanotes
