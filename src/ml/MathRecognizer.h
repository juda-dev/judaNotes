#pragma once

#include "ml/HandwritingRecognizer.h"
#include "model/NoteTypes.h"

#include <QRectF>
#include <QString>
#include <QVector>
#include <memory>

namespace judanotes {

struct RecognizedMath {
    QString latex;
    QRectF bounds;
    double estimatedFontSize = 18.0;
    QVector<uint64_t> strokeIds;
};

/**
 * Clean 2D structural + neural handwriting math recognizer tailored for university
 * Mathematics (1-4) and Physics (1-3): numbers, variables, brackets, operations,
 * powers/subscripts, fractions, roots, integrals, summations, derivatives, and vectors.
 */
class MathRecognizer {
public:
    MathRecognizer();
    ~MathRecognizer();

    bool initialize(const QString& modelDir, QString* errorOut = nullptr);
    bool isReady() const;

    QVector<RecognizedMath> recognizeStrokes(const QVector<Stroke>& strokes,
                                             const HandwritingRecognizer* htr = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace judanotes
