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

/// Offline handwritten mathematical expression recognition (HMER) engine backed
/// by Pix2Text-MFR-1.5 ONNX Runtime encoder/decoder models. Thread-safe.
class MathRecognizer {
public:
    MathRecognizer();
    ~MathRecognizer();

    bool initialize(const QString& modelDir, QString* errorOut = nullptr);
    bool isReady() const;

    /// Clusters raw math strokes into equations and recognizes each block to LaTeX.
    QVector<RecognizedMath> recognizeStrokes(const QVector<Stroke>& strokes,
                                             const HandwritingRecognizer* fallbackHtr = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace judanotes
