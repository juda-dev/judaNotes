#pragma once

#include "model/NoteTypes.h"

#include <QRectF>
#include <QSizeF>
#include <QString>

class QPainter;

namespace judanotes {

/// Recursive 2D LaTeX parser and layout/rendering engine that draws math
/// expressions (integrals with limits, fractions, roots, matrices, scripts,
/// summations, and Greek/calculus symbols) in the user's selected font.
class MathLayout {
public:
    /// Cleans raw OCR/BPE LaTeX (collapses token spaces, unwraps \mathrm/\mathbf,
    /// converts \underset/\overset on big operators into standard _{}^{} limits).
    static QString normalizeLatex(const QString& rawLatex);

    /// Measures exact 2D bounding box of `item` in 72-DPI page coordinates.
    static QRectF bounds(const MathItem& item);

    /// Renders `item` cleanly onto `p` (supports screen QPixmap, thumbnails, and 72-DPI QPdfWriter).
    static void render(QPainter& p, const MathItem& item);

    /// Estimates a clean plain-text search snippet from a LaTeX expression.
    static QString toSearchableText(const QString& latex);
};

}  // namespace judanotes
