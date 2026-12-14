#pragma once

#include <QColor>
#include <QPointer>
#include <QString>
#include <QVector>

class QDialog;
class QWidget;

namespace judanotes {

struct StudyColorSpec {
    QString name;
    QColor color;
    QString roleHint;
    bool isHighlighter = false;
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
