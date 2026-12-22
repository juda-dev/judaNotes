#pragma once

#include "ml/SpellCorrector.h"
#include "model/NoteTypes.h"

#include <QString>
#include <QVector>
#include <memory>

namespace judanotes {

struct RecognizedLine {
    QString text;
    QRectF bounds;       // Bounding box of handwritten strokes in page coordinates
    double baselineY = 0.0;
    double estimatedCapHeight = 12.0;
    QVector<uint64_t> strokeIds;
    float confidence = 0.0f;
};

class HandwritingRecognizer {
public:
    HandwritingRecognizer();
    ~HandwritingRecognizer();

    bool initialize(const QString& modelPath, const QString& dictPath, QString* errorOut = nullptr);
    bool isReady() const;

    /// Groups handwritten ink strokes into horizontal lines and recognizes Spanish text per line.
    QVector<RecognizedLine> recognizeStrokes(const QVector<Stroke>& strokes) const;

    /// Recognizes a single cropped line of strokes (raw, without spellcheck, safe for math tokens).
    QString recognizeSingleLine(const QVector<Stroke>& lineStrokes, float* confidenceOut = nullptr) const;

    /// Switches active Hunspell dictionary used to post-process recognized text lines.
    bool setSpellLanguage(SpellLanguage lang, QString* errorOut = nullptr);
    SpellLanguage spellLanguage() const;
    QString spellLanguageCode() const;
    void setSpellCheckEnabled(bool enabled);
    bool isSpellCheckEnabled() const;
    const SpellCorrector& spellCorrector() const;

    /// Lowercases spurious initial capitals on mid-sentence dictionary words while preserving
    /// sentence starts, proper nouns, unknown names, acronyms, and all-caps words.
    QString normalizeMidSentenceCase(const QString& text, const QString& precedingContext = QString()) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace judanotes
