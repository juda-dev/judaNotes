#pragma once

#include "model/NoteTypes.h"

#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>

class QPainter;

namespace judanotes {

struct MathSlotTarget {
    QRectF rect;
    int srcStart = 0;
    int srcEnd = 0;
    bool isSlot = false;
    bool isMainOperator = false;
    int removeWrapperStart = -1;
    int removeWrapperEnd = -1;
};

/// Recursive 2D LaTeX parser and layout/rendering engine that draws math
/// expressions (integrals with limits, fractions, roots, matrices, scripts,
/// summations, and Greek/calculus symbols) in the user's selected font.
class MathLayout {
public:
    /// Cleans raw OCR/BPE LaTeX (collapses token spaces, unwraps \mathrm/\mathbf,
    /// converts \underset/\overset on big operators into standard _{}^{} limits).
    static QString normalizeLatex(const QString& rawLatex);

    /// Removes visual preview caret / active-slot markers (\caret, \activeslot) before saving/inserting.
    static QString stripPreviewMarkers(const QString& latexWithMarkers);

    /// Measures exact 2D bounding box of `item` in 72-DPI page coordinates.
    static QRectF bounds(const MathItem& item);

    /// Distance from `item.pos.y()` down to its typographic baseline (bottom of main-row letters) in 72-DPI page coords.
    static double baselineOffset(const MathItem& item);

    /// Renders `item` cleanly onto `p` (supports screen QPixmap, thumbnails, and 72-DPI QPdfWriter).
    static void render(QPainter& p, const MathItem& item, bool showSlots = true);

    /// Returns 2D page-coordinate hit boxes and LaTeX source spans for every editable token/slot.
    static QVector<MathSlotTarget> hitTargets(const MathItem& item);

    /// Surgically erases ONLY the sub-part(s) of `item` touched by `(pagePos, radius)`.
    /// Replaces erased token/limit with a `\slot` placeholder (or deletes empty slot when `allowDeleteSlot` is true).
    /// Sets `removeItemOut = true` when no meaningful expression remains.
    static bool eraseAt(MathItem& item, QPointF pagePos, double radius, bool allowDeleteSlot, bool& removeItemOut);

    /// Inserts or replaces LaTeX (`replacementLatex`) into an existing `\slot` (or empty limit / close edge) near `targetBounds`.
    static bool fillSlotNear(MathItem& item, const QRectF& targetBounds, const QString& replacementLatex);

    /// Contextually applies post-write math appendages (wrapping/inserting parentheses or brackets,
    /// attaching missing exponents `^{...}` / subscripts `_{...}`, or merging adjacent prefix/suffix
    /// terms) onto `item`. Sets `shiftXOut` when left-side insertions widen `item` leftward.
    static bool applyContextualEdit(MathItem& item, const QRectF& strokeBounds, const QString& rawNewLatex, double& shiftXOut);

    /// Wraps a LaTeX expression in full-height auto-scaling delimiters (e.g. `\left(...\right)`),
    /// upgrading any accidental tiny outer parentheses `(...)` or `[...]`.
    static QString wrapInScaledDelimiters(const QString& latex,
                                          const QString& openDelim = QStringLiteral("\\left("),
                                          const QString& closeDelim = QStringLiteral("\\right)"));

    /// Estimates a clean plain-text search snippet from a LaTeX expression.
    static QString toSearchableText(const QString& latex);
};

}  // namespace judanotes
