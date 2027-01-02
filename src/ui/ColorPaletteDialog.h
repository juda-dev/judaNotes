#pragma once

#include <QColor>
#include <QPointer>
#include <QString>
#include <QVector>

class QDialog;
class QWidget;

namespace judanotes {

enum class StudyColorCategory {
    Ink = 0,          // Base + 4 importance levels for notes & formulas
    TitleHighlighter, // 4 cascading levels (H1-H4) exclusively for title highlights
    Shape             // 3 structural levels (F1-F3) for shapes, arrows & diagrams
};

struct StudyColorSpec {
    QString name;
    QColor color;
    QString roleHint;
    bool isHighlighter = false;
    StudyColorCategory category = StudyColorCategory::Ink;
    QString badge;    // Short rank tag: BASE, N1..N4, H1..H4, F1..F3
};

/// Returns the curated study ink & highlighter color palette in canonical display order.
const QVector<StudyColorSpec>& studyColorPalette();

/// Opens the harmonic study color guide dialog with descriptions and Huion Button 5 / 6 support.
/// Returns true if the user selected a color (populating `chosenColorOut`).
bool execHarmonicColorPaletteDialog(QWidget* parent,
                                    const QColor& activeColor,
                                    QColor& chosenColorOut,
                                    QString* chosenNameOut = nullptr,
                                    QString* chosenHintOut = nullptr,
                                    QPointer<QDialog>* openTracker = nullptr);

}  // namespace judanotes
