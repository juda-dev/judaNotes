#pragma once

#include <QColor>
#include <QPair>
#include <QPlainTextEdit>
#include <QString>
#include <QVector>

namespace judanotes::mathnav {

/// Strips an outer `\color{#hex}{...}` wrapper if it encloses the entire string.
bool stripOuterColorWrapper(QString& text);

/// Strips an outer `\boldsymbol{...}` / `\mathbf{...}` / `\textbf{...}` / `\bm{...}` wrapper if it encloses the entire string.
bool stripOuterBoldWrapper(QString& text);

/// Returns a safe cursor index for injecting the visual `\caret` marker in live previews.
int safePreviewInsertionIndex(const QString& raw, int cursorPos);

/// Builds the preview LaTeX string containing `\activeslot` or `\caret`.
QString buildPreviewWithVisualCursor(const QString& raw, int selStart, int selEnd);

/// Human-readable Spanish location badge describing where the cursor currently sits.
QString describeCursorLocation(const QString& raw, int selStart, int selEnd);

/// Maps a clean rendered character offset back into the raw editor LaTeX string.
int mapCleanPosToRawPos(const QString& raw, const QString& clean, int cleanIdx);

/// Expands [startPos, endPos) so it never cuts across unbalanced LaTeX braces/commands.
void snapSpanToBalancedLatex(const QString& s, int& startPos, int& endPos);

/// Steps cursor out of the current enclosing block (`{...}`, `\frac{...}{...}`, `\left...\right`, `\begin...\end`).
bool exitCurrentBlock(QPlainTextEdit* edit);

/// Smart `Sig. [ ]` / `Ant. [ ]` navigation: exits sub-blocks (_{...}, ^{...}, \sqrt{...}, \frac, accents, \left...\right)
/// onto the central baseline before advancing to the next matrix cell / `\slot`.
/// When editing an existing formula with no `\slot` placeholders, smoothly cycles through navigable
/// sub-expression boxes (exponents, subscripts, fraction num/den, radicands, matrix cells, delimited groups).
bool selectNextSlot(QPlainTextEdit* edit, bool backwards = false);

/// Returns sorted reading-order editable sub-expression ranges `[start, end)` in `raw` LaTeX.
/// Used both to draw faint editable slot boxes in edit mode and to power `Ant.`/`Sig.` on existing formulas.
QVector<QPair<int, int>> findNavigableEditRanges(const QString& raw);

/// Returns true when `expr` is a compound/multi-term expression that should be auto-wrapped in `\left(...\right)`
/// before attaching a power/exponent (and is not already enclosed in matching outer delimiters).
bool needsAutoParensForPower(const QString& expr);

/// Erases the selected expression or the logical LaTeX block immediately before the cursor.
bool eraseBlockOrSelection(QPlainTextEdit* edit);

/// Inserts a snippet at cursor, wrapping any non-slot selection inside the first `\slot`.
void insertSnippet(QPlainTextEdit* edit, const QString& snippet);

/// Wraps selection or entire expression in scalable delimiters (`\left( ... \right)`, etc.).
void wrapSelectionOrAllInDelimiters(QPlainTextEdit* edit, const QString& openDelim, const QString& closeDelim);

/// Applies a per-part color to selection or inserts a `\color{#hex}{\slot}` block.
void applyPartColor(QPlainTextEdit* edit, const QColor& baseInkColor, const QColor& color);

/// Toggles bold (`\boldsymbol{...}`) on selection or inserts/exits a `\boldsymbol{\slot}` block.
void toggleBoldOnSelectionOrCursor(QPlainTextEdit* edit);

/// Jumps editor cursor based on a hit-test inside MathPreviewWidget.
void jumpCursorFromPreviewHit(QPlainTextEdit* edit, const QString& cleanLatex,
                              int cleanStart, int cleanEnd, bool isSlot, bool rightEdge);

/// Selects a balanced range in the editor from MathPreviewWidget drag coordinates.
void selectRangeInPreviewCoords(QPlainTextEdit* edit, const QString& cleanLatex,
                                int cleanStart, int cleanEnd);

/// Expands selection to the tightest enclosing balanced group/term around a double-clicked atom.
void selectEnclosingGroupAt(QPlainTextEdit* edit, const QString& cleanLatex,
                            int cleanStart, int cleanEnd);

/// Produces the normalized final LaTeX (without `\slot` placeholders or preview markers).
QString cleanResultLatex(const QPlainTextEdit* edit);

}  // namespace judanotes::mathnav
