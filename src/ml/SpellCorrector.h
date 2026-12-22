#pragma once

#include <QString>
#include <QStringList>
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

    /// Returns top spelling suggestions for a single word (empty if valid or disabled).
    QStringList suggestionsForWord(const QString& word, int maxSuggestions = 6) const;

    /// Cleans missing spaces after punctuation (`Sesión:Estable` -> `Sesión: Estable`,
    /// `e,admini` -> `e, admini`) while preserving numbers (`3,14`, `12:30`) and URLs (`http://`).
    static QString normalizePunctuationSpacing(const QString& text);

    /// Applies casing cleanup, split-word joining, accent restoration, and
    /// conservative spell correction to a recognized line of text.
    QString correctLine(const QString& text) const;

    /// Lowers spurious initial uppercase letters on mid-sentence regular dictionary words
    /// (e.g. OCR outputting "una Fuerza Normal" -> "una fuerza normal") while preserving:
    ///   - Sentence starts (empty `precedingContext` or after `.`, `!`, `?`, newline, bullet)
    ///   - All-caps words and acronyms (`TCP`, `LVK`, `IMPORTANTE`)
    ///   - Proper nouns accepted only capitalized or absent from the dictionary
    ///     (`Carlos`, `Colombia`, `María`, `Gauss`, `Fourier`, `Monday`, ...)
    ///   - Single-letter variables/pronouns (`I`, `A`, `F`, ...) and alphanumeric tokens (`IPv4`).
    QString normalizeMidSentenceCase(const QString& text, const QString& precedingContext = QString()) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace judanotes
