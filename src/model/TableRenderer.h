#pragma once

#include "model/NoteTypes.h"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

class QPainter;

namespace judanotes {

/// Computed geometry of a TableItem in US Letter 72-DPI page coordinates.
struct TableLayout {
    int rows = 0;
    int cols = 0;
    double scale = 1.0;
    QVector<double> colWidths;       // Unscaled widths (sum fits within usable page width)
    QVector<double> rowHeights;      // Unscaled heights (auto-grown to fit wrapped text / math)
    QVector<double> colOffsets;      // Unscaled left offsets relative to table.pos.x()
    QVector<double> rowOffsets;      // Unscaled top offsets relative to table.pos.y()
    QVector<double> cellMathScale;   // Row-major scale factor (<= 1.0) for Math cells wider than column
    double totalWidth = 0.0;         // Scaled total width
    double totalHeight = 0.0;        // Scaled total height
    QVector<QRectF> cellRects;       // Row-major cell rectangles in page coords (scaled)
};

/// Parametric auto-sizing table renderer supporting mixed rich text and LaTeX math cells.
/// Columns hug natural content when space allows; when many columns or long text would
/// exceed the printable page width, wider columns shrink proportionally and wrap downward
/// while narrow columns keep readable widths and formulas scale cleanly to stay inside borders.
class TableRenderer {
public:
    static TableItem makeDefaultTable(int rows,
                                      int cols,
                                      QPointF pos,
                                      const QColor& textColor,
                                      double fontSize,
                                      const QString& fontFamily);

    static void ensureGridShape(TableItem& table);
    static TableCell& cellAt(TableItem& table, int row, int col);
    static const TableCell& cellAt(const TableItem& table, int row, int col);
    static void addRow(TableItem& table, int insertAt = -1);
    static void removeRow(TableItem& table, int rowIdx);
    static void addColumn(TableItem& table, int insertAt = -1);
    static void removeColumn(TableItem& table, int colIdx);
    static bool hasAnyContent(const TableItem& table);

    static TableLayout computeLayout(const TableItem& table, double pageWidth = kLetterWidthPt);
    static QRectF bounds(const TableItem& table, double pageWidth = kLetterWidthPt);
    static bool hitTestCell(const TableItem& table,
                            double pageWidth,
                            QPointF pagePos,
                            int* rowOut = nullptr,
                            int* colOut = nullptr);

    /// Renders the table in page coordinates. When activeRow/activeCol >= 0, highlights the
    /// active editing cell (used in live Table Builder preview).
    static void render(QPainter& p,
                       const TableItem& table,
                       double pageWidth = kLetterWidthPt,
                       int activeRow = -1,
                       int activeCol = -1,
                       bool showDragHandleHint = false);

    /// Applies a word/cell highlight inside table cells intersected by dragRect (supports Text and Math cells).
    static bool applyWordHighlightToTable(TableItem& table,
                                          double pageWidth,
                                          const QRectF& dragRect,
                                          const QColor& hlColor);

    /// Removes any word/cell highlights inside table cells intersected by dragRect.
    static bool removeHighlightsInTable(TableItem& table,
                                        double pageWidth,
                                        const QRectF& dragRect);

    static QString searchableText(const TableItem& table);
};

}  // namespace judanotes
