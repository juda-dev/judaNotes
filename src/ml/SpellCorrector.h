#pragma once

#include <QString>
#include <memory>

namespace judanotes {

enum class SpellLanguage {
    SpanishLatAm = 0,  // es_CO (fallback es_ES / es)
    EnglishUS,         // en_US (fallback en_GB / en)
};

/// Fast Hunspell-backed post-processor for OCR/HTR output.
/// Cleans accidental mid-word uppercase, rejoins mistakenly split words
/// ("trans fiere" -> "transfiere"), restores Spanish accents, and fixes
/// conservative 1-2 edit OCR typos without stalling handwriting conversion.
class SpellCorrector {
public:
    SpellCorrector();
    ~SpellCorrector();

    SpellCorrector(const SpellCorrector&) = delete;
    SpellCorrector& operator=(const SpellCorrector&) = delete;

    /// Loads dictionaries for the requested language (lazy-friendly, fast ~15 ms).
    bool setLanguage(SpellLanguage lang, QString* errorOut = nullptr);
    SpellLanguage language() const;
    QString languageCode() const;  // "es_CO" or "en_US"
    QString dictionaryPath() const;
    bool isReady() const;

    void setEnabled(bool enabled);
    bool isEnabled() const;

    /// Returns true if the word is accepted by the active dictionary.
    bool isWordValid(const QString& word) const;

    /// Applies casing cleanup, split-word joining, accent restoration, and
    /// conservative spell correction to a recognized line of text.
    QString correctLine(const QString& text) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace judanotes
