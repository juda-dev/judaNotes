#pragma once

#include <QColor>
#include <QPlainTextEdit>
#include <QString>

namespace judanotes::mathnav {

/// Strips an outer `\color{#hex}{...}` wrapper if it encloses the entire string.
bool stripOuterColorWrapper(QString& text);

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

/// Smart `Sig. [ ]` navigation: exits sub-blocks (_{...}, ^{...}, \sqrt{...}, \frac, accents, \left...\right)
/// onto the central baseline before advancing to the next matrix cell / `\slot`.
bool selectNextSlot(QPlainTextEdit* edit, bool backwards = false);

/// Erases the selected expression or the logical LaTeX block immediately before the cursor.
bool eraseBlockOrSelection(QPlainTextEdit* edit);

/// Inserts a snippet at cursor, wrapping any non-slot selection inside the first `\slot`.
void insertSnippet(QPlainTextEdit* edit, const QString& snippet);

/// Wraps selection or entire expression in scalable delimiters (`\left( ... \right)`, etc.).
void wrapSelectionOrAllInDelimiters(QPlainTextEdit* edit, const QString& openDelim, const QString& closeDelim);

/// Applies a per-part color to selection or inserts a `\color{#hex}{\slot}` block.
void applyPartColor(QPlainTextEdit* edit, const QColor& baseInkColor, const QColor& color);

/// Jumps editor cursor based on a hit-test inside MathPreviewWidget.
void jumpCursorFromPreviewHit(QPlainTextEdit* edit, const QString& cleanLatex,
                              int cleanStart, int cleanEnd, bool isSlot, bool rightEdge);

/// Selects a balanced range in the editor from MathPreviewWidget drag coordinates.
void selectRangeInPreviewCoords(QPlainTextEdit* edit, const QString& cleanLatex,
                                int cleanStart, int cleanEnd);

/// Produces the normalized final LaTeX (without `\slot` placeholders or preview markers).
QString cleanResultLatex(const QPlainTextEdit* edit);

}  // namespace judanotes::mathnav
