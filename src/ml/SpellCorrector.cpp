#include "ml/SpellCorrector.h"

#include "model/Beautifier.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <hunspell/hunspell.hxx>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace judanotes {

struct SpellCorrector::Impl {
    mutable std::mutex mutex;
    std::unique_ptr<Hunspell> hunspell;
    SpellLanguage lang = SpellLanguage::SpanishLatAm;
    QString loadedCode;
    QString dicPath;
    bool enabled = true;
    mutable QHash<QString, bool> validCache;
    mutable QHash<QString, QString> fixCache;

    bool spellLocked(const QString& w) const;
    QString suggestBestLocked(const QString& rawWord) const;
};

namespace {

QString foldAccentsLower(const QString& s) {
    const QString kd = s.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(kd.size());
    for (QChar c : kd) {
        if (c.category() != QChar::Mark_NonSpacing && c.category() != QChar::Mark_SpacingCombining) {
            out.append(c.toLower());
        }
    }
    return out;
}

int editDistance(const QString& a, const QString& b) {
    const int n = a.size();
    const int m = b.size();
    if (std::abs(n - m) > 3) {
        return 99;
    }
    std::vector<int> prev(m + 1), curr(m + 1), pprev(m + 1);
    for (int j = 0; j <= m; ++j) prev[j] = j;
    for (int i = 1; i <= n; ++i) {
        curr[0] = i;
        for (int j = 1; j <= m; ++j) {
            const int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int val = std::min({prev[j] + 1, curr[j - 1] + 1, prev[j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                val = std::min(val, pprev[j - 2] + 1);
            }
            curr[j] = val;
        }
        pprev.swap(prev);
        prev.swap(curr);
    }
    return prev[m];
}

bool isAllLetters(const QString& w) {
    if (w.isEmpty()) return false;
    for (QChar c : w) {
        if (!c.isLetter()) return false;
    }
    return true;
}

bool isAllUpperAcronym(const QString& w) {
    if (w.size() < 2 || w.size() > 7) return false;
    for (QChar c : w) {
        if (!c.isLetter() || !c.isUpper()) return false;
    }
    return true;
}

bool isStrongFunctionWord(const QString& lower, SpellLanguage lang) {
    if (lang == SpellLanguage::SpanishLatAm) {
        static const QSet<QString> kEsFn = {
            QStringLiteral("a"),   QStringLiteral("y"),   QStringLiteral("e"),   QStringLiteral("o"),
            QStringLiteral("u"),   QStringLiteral("de"),  QStringLiteral("la"),  QStringLiteral("el"),
            QStringLiteral("en"),  QStringLiteral("es"),  QStringLiteral("se"),  QStringLiteral("lo"),
            QStringLiteral("le"),  QStringLiteral("un"),  QStringLiteral("su"),  QStringLiteral("al"),
            QStringLiteral("no"),  QStringLiteral("si"),  QStringLiteral("sí"),  QStringLiteral("ni"),
            QStringLiteral("me"),  QStringLiteral("te"),  QStringLiteral("mi"),  QStringLiteral("tu"),
            QStringLiteral("del"), QStringLiteral("las"), QStringLiteral("los"), QStringLiteral("una"),
            QStringLiteral("uno"), QStringLiteral("por"), QStringLiteral("con"), QStringLiteral("sin"),
            QStringLiteral("que"), QStringLiteral("qué"),
        };
        return kEsFn.contains(lower);
    }
    static const QSet<QString> kEnFn = {
        QStringLiteral("a"),   QStringLiteral("i"),   QStringLiteral("an"),  QStringLiteral("as"),
        QStringLiteral("at"),  QStringLiteral("be"),  QStringLiteral("by"),  QStringLiteral("do"),
        QStringLiteral("go"),  QStringLiteral("he"),  QStringLiteral("if"),  QStringLiteral("in"),
        QStringLiteral("is"),  QStringLiteral("it"),  QStringLiteral("me"),  QStringLiteral("my"),
        QStringLiteral("no"),  QStringLiteral("of"),  QStringLiteral("on"),  QStringLiteral("or"),
        QStringLiteral("so"),  QStringLiteral("to"),  QStringLiteral("up"),  QStringLiteral("us"),
        QStringLiteral("we"),  QStringLiteral("the"), QStringLiteral("and"), QStringLiteral("for"),
        QStringLiteral("but"), QStringLiteral("not"),
    };
    return kEnFn.contains(lower);
}

bool isSingleCharConjunction(const QString& lower, SpellLanguage lang) {
    if (lower.size() != 1) return false;
    if (lang == SpellLanguage::SpanishLatAm) {
        return lower == QStringLiteral("y") || lower == QStringLiteral("e") ||
               lower == QStringLiteral("o") || lower == QStringLiteral("u") ||
               lower == QStringLiteral("a");
    }
    return lower == QStringLiteral("a") || lower == QStringLiteral("i");
}

bool isCommonShortStandalone(const QString& lower, SpellLanguage lang) {
    if (lang == SpellLanguage::SpanishLatAm) {
        static const QSet<QString> kEs = {
            QStringLiteral("a"),  QStringLiteral("y"),  QStringLiteral("o"),  QStringLiteral("u"),
            QStringLiteral("e"),  QStringLiteral("de"), QStringLiteral("la"), QStringLiteral("el"),
            QStringLiteral("en"), QStringLiteral("es"), QStringLiteral("se"), QStringLiteral("lo"),
            QStringLiteral("le"), QStringLiteral("un"), QStringLiteral("su"), QStringLiteral("al"),
            QStringLiteral("mi"), QStringLiteral("tu"), QStringLiteral("si"), QStringLiteral("sí"),
            QStringLiteral("no"), QStringLiteral("me"), QStringLiteral("te"), QStringLiteral("ni"),
            QStringLiteral("ya"), QStringLiteral("va"), QStringLiteral("ha"), QStringLiteral("he"),
            QStringLiteral("ir"), QStringLiteral("da"), QStringLiteral("di"), QStringLiteral("vi"),
            QStringLiteral("yo"), QStringLiteral("tú"), QStringLiteral("él"), QStringLiteral("fe"),
            QStringLiteral("ti"), QStringLiteral("del"),QStringLiteral("las"),QStringLiteral("los"),
            QStringLiteral("una"),QStringLiteral("uno"),QStringLiteral("por"),QStringLiteral("con"),
            QStringLiteral("sin"),QStringLiteral("que"),QStringLiteral("qué"),QStringLiteral("mas"),
            QStringLiteral("más"),QStringLiteral("nos"),QStringLiteral("les"),QStringLiteral("sus"),
            QStringLiteral("mis"),QStringLiteral("tus"),QStringLiteral("ser"),QStringLiteral("ver"),
            QStringLiteral("son"),QStringLiteral("hay"),QStringLiteral("muy"),QStringLiteral("tan"),
            QStringLiteral("fue"),QStringLiteral("vez"),QStringLiteral("dos"),QStringLiteral("hoy"),
            QStringLiteral("día"),QStringLiteral("uso"),QStringLiteral("red"),QStringLiteral("fin"),
            QStringLiteral("ley"),QStringLiteral("sol"),QStringLiteral("mar"),QStringLiteral("paz"),
            QStringLiteral("luz"),QStringLiteral("gas"),QStringLiteral("cal"),QStringLiteral("pie"),
            QStringLiteral("pan"),QStringLiteral("mal"),QStringLiteral("par"),QStringLiteral("voz"),
            QStringLiteral("dar"),QStringLiteral("mes"),QStringLiteral("año"),QStringLiteral("sur"),
            QStringLiteral("van"),QStringLiteral("ese"),QStringLiteral("esa"),QStringLiteral("eso"),
            QStringLiteral("era"),QStringLiteral("sea"),QStringLiteral("cuy"),QStringLiteral("tal"),
            QStringLiteral("don"),QStringLiteral("dos"),QStringLiteral("mil"),QStringLiteral("cie"),
        };
        return kEs.contains(lower);
    }
    static const QSet<QString> kEn = {
        QStringLiteral("a"),   QStringLiteral("i"),   QStringLiteral("an"),  QStringLiteral("as"),
        QStringLiteral("at"),  QStringLiteral("be"),  QStringLiteral("by"),  QStringLiteral("do"),
        QStringLiteral("go"),  QStringLiteral("he"),  QStringLiteral("if"),  QStringLiteral("in"),
        QStringLiteral("is"),  QStringLiteral("it"),  QStringLiteral("me"),  QStringLiteral("my"),
        QStringLiteral("no"),  QStringLiteral("of"),  QStringLiteral("on"),  QStringLiteral("or"),
        QStringLiteral("so"),  QStringLiteral("to"),  QStringLiteral("up"),  QStringLiteral("us"),
        QStringLiteral("we"),  QStringLiteral("all"), QStringLiteral("and"), QStringLiteral("are"),
        QStringLiteral("but"), QStringLiteral("can"), QStringLiteral("for"), QStringLiteral("get"),
        QStringLiteral("had"), QStringLiteral("has"), QStringLiteral("her"), QStringLiteral("him"),
        QStringLiteral("his"), QStringLiteral("how"), QStringLiteral("its"), QStringLiteral("let"),
        QStringLiteral("may"), QStringLiteral("new"), QStringLiteral("not"), QStringLiteral("now"),
        QStringLiteral("one"), QStringLiteral("our"), QStringLiteral("out"), QStringLiteral("own"),
        QStringLiteral("put"), QStringLiteral("run"), QStringLiteral("say"), QStringLiteral("see"),
        QStringLiteral("set"), QStringLiteral("she"), QStringLiteral("the"), QStringLiteral("too"),
        QStringLiteral("two"), QStringLiteral("use"), QStringLiteral("was"), QStringLiteral("way"),
        QStringLiteral("who"), QStringLiteral("why"), QStringLiteral("yes"), QStringLiteral("yet"),
        QStringLiteral("you"),
    };
    return kEn.contains(lower);
}

}  // namespace

bool SpellCorrector::Impl::spellLocked(const QString& w) const {
    if (!hunspell || w.isEmpty()) {
        return true;
    }
    auto it = validCache.constFind(w);
    if (it != validCache.constEnd()) {
        return it.value();
    }
    const bool ok = hunspell->spell(w.toUtf8().toStdString());
    if (validCache.size() > 8192) {
        validCache.clear();
    }
    validCache.insert(w, ok);
    return ok;
}

namespace {

bool findDictionaryPair(SpellLanguage lang, QString& affOut, QString& dicOut, QString& codeOut) {
    const QStringList candidates =
        (lang == SpellLanguage::SpanishLatAm)
            ? QStringList{QStringLiteral("es_CO"), QStringLiteral("es_MX"), QStringLiteral("es_419"),
                          QStringLiteral("es_AR"), QStringLiteral("es_ES"), QStringLiteral("es")}
            : QStringList{QStringLiteral("en_US"), QStringLiteral("en_US-large"), QStringLiteral("en_GB"),
                          QStringLiteral("en")};
    const QStringList dirs = {
        QStringLiteral("/usr/share/hunspell"),
        QStringLiteral("/usr/share/myspell/dicts"),
        QStringLiteral("/usr/local/share/hunspell"),
    };
    for (const QString& code : candidates) {
        for (const QString& dir : dirs) {
            const QString aff = dir + QLatin1Char('/') + code + QStringLiteral(".aff");
            const QString dic = dir + QLatin1Char('/') + code + QStringLiteral(".dic");
            if (QFileInfo::exists(aff) && QFileInfo::exists(dic)) {
                affOut = aff;
                dicOut = dic;
                codeOut = code;
                return true;
            }
        }
    }
    return false;
}

struct Token {
    QString text;
    bool isWord = false;
    bool isSpace = false;
};

QVector<Token> tokenize(const QString& line) {
    QVector<Token> toks;
    int i = 0;
    const int n = line.size();
    while (i < n) {
        const QChar c = line[i];
        if (c.isSpace()) {
            const int s = i;
            while (i < n && line[i].isSpace()) ++i;
            toks.push_back({line.mid(s, i - s), false, true});
        } else if (c.isLetter() || c == QLatin1Char('\'') || c == QChar(0x2019)) {
            const int s = i;
            while (i < n && (line[i].isLetter() || line[i] == QLatin1Char('\'') || line[i] == QChar(0x2019))) ++i;
            toks.push_back({line.mid(s, i - s), true, false});
        } else {
            const int s = i;
            while (i < n && !line[i].isSpace() && !line[i].isLetter()) ++i;
            toks.push_back({line.mid(s, i - s), false, false});
        }
    }
    return toks;
}

QString preserveLeadCase(const QString& orig, const QString& replacement) {
    if (orig.isEmpty() || replacement.isEmpty()) return replacement;
    if (orig[0].isUpper()) {
        QString out = replacement;
        out[0] = out[0].toUpper();
        return out;
    }
    return replacement;
}

/// Rare archaic/regional Hunspell entries that collide with everyday OCR typos
/// (e.g. es_CO.dic accepts "establee" from archaic verb "establear", masking "establece").
QString bogusWordOverride(const QString& lower, SpellLanguage lang) {
    if (lang == SpellLanguage::SpanishLatAm) {
        if (lower == QStringLiteral("establee")) return QStringLiteral("establece");
        if (lower == QStringLiteral("estableen")) return QStringLiteral("establecen");
    }
    return {};
}

bool isHyphenChar(QChar c) {
    return c == QLatin1Char('-') || c == QChar(0x2013) /*–*/ || c == QChar(0x2014) /*—*/;
}

}  // namespace

QString SpellCorrector::Impl::suggestBestLocked(const QString& rawWord) const {
    if (!hunspell || rawWord.size() < 3 || !isAllLetters(rawWord)) {
        return rawWord;
    }
    if (isAllUpperAcronym(rawWord)) {
        return rawWord;
    }
    const QString lower = rawWord.toLower();
    const QString forced = bogusWordOverride(lower, lang);
    if (!forced.isEmpty()) {
        return preserveLeadCase(rawWord, forced);
    }
    if (spellLocked(rawWord) || spellLocked(lower)) {
        return rawWord;
    }

    auto cached = fixCache.constFind(rawWord);
    if (cached != fixCache.constEnd()) {
        return cached.value();
    }

    const QString foldedOrig = foldAccentsLower(rawWord);
    const std::vector<std::string> suggs = hunspell->suggest(rawWord.toUtf8().toStdString());
    QString best = rawWord;
    int bestRank = 999;

    const int maxDist = (rawWord.size() <= 4) ? 1 : 2;
    const int limit = std::min<int>(static_cast<int>(suggs.size()), 8);
    for (int i = 0; i < limit; ++i) {
        const QString cand = QString::fromUtf8(suggs[i].c_str()).normalized(QString::NormalizationForm_C);
        if (cand.isEmpty() || cand.contains(QLatin1Char(' ')) || cand.contains(QLatin1Char('-'))) {
            continue;
        }
        const QString candLower = cand.toLower();
        // Priority 0: Exact match ignoring accents (e.g. "direccion" -> "dirección", "arbol" -> "árbol")!
        if (foldAccentsLower(candLower) == foldedOrig) {
            best = preserveLeadCase(rawWord, candLower);
            bestRank = -1;
            break;
        }
        const int d = editDistance(lower, candLower);
        if (d <= maxDist) {
            // Favor smaller edit distance and Hunspell's top-ranked order.
            const int rank = d * 10 + i;
            if (rank < bestRank) {
                bestRank = rank;
                best = preserveLeadCase(rawWord, candLower);
            }
        }
    }

    if (fixCache.size() > 4096) {
        fixCache.clear();
    }
    fixCache.insert(rawWord, best);
    return best;
}

SpellCorrector::SpellCorrector() : m_impl(std::make_unique<Impl>()) {
    setLanguage(SpellLanguage::SpanishLatAm, nullptr);
}

SpellCorrector::~SpellCorrector() = default;

bool SpellCorrector::setLanguage(SpellLanguage lang, QString* errorOut) {
    QString aff, dic, code;
    if (!findDictionaryPair(lang, aff, dic, code)) {
        if (errorOut) {
            *errorOut = QStringLiteral("No se encontró diccionario Hunspell para %1.")
                            .arg(lang == SpellLanguage::SpanishLatAm ? QStringLiteral("Español") : QStringLiteral("Inglés"));
        }
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->lang = lang;
        m_impl->hunspell.reset();
        m_impl->loadedCode.clear();
        m_impl->dicPath.clear();
        m_impl->validCache.clear();
        m_impl->fixCache.clear();
        return false;
    }

    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (m_impl->hunspell && m_impl->lang == lang && m_impl->dicPath == dic) {
        return true;
    }
    try {
        m_impl->hunspell = std::make_unique<Hunspell>(aff.toUtf8().constData(), dic.toUtf8().constData());
        m_impl->lang = lang;
        m_impl->loadedCode = code;
        m_impl->dicPath = dic;
        m_impl->validCache.clear();
        m_impl->fixCache.clear();
        return true;
    } catch (...) {
        m_impl->hunspell.reset();
        if (errorOut) *errorOut = QStringLiteral("No se pudo inicializar Hunspell con %1").arg(dic);
        return false;
    }
}

SpellLanguage SpellCorrector::language() const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->lang;
}

QString SpellCorrector::languageCode() const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->loadedCode;
}

QString SpellCorrector::dictionaryPath() const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->dicPath;
}

bool SpellCorrector::isReady() const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->hunspell != nullptr;
}

void SpellCorrector::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    m_impl->enabled = enabled;
}

bool SpellCorrector::isEnabled() const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->enabled;
}

bool SpellCorrector::isWordValid(const QString& word) const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->enabled || !m_impl->hunspell || word.isEmpty()) return true;
    const QString lower = word.toLower();
    if (!bogusWordOverride(lower, m_impl->lang).isEmpty()) return false;
    return m_impl->spellLocked(word) || m_impl->spellLocked(lower);
}

QStringList SpellCorrector::suggestionsForWord(const QString& word, int maxSuggestions) const {
    QStringList out;
    if (word.isEmpty() || maxSuggestions <= 0) return out;
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->enabled || !m_impl->hunspell) return out;

    const QString lower = word.toLower();
    const QString forced = bogusWordOverride(lower, m_impl->lang);
    if (!forced.isEmpty()) {
        out.push_back(preserveLeadCase(word, forced));
        return out;
    }
    if (m_impl->spellLocked(word) || m_impl->spellLocked(lower)) {
        return out;
    }

    const std::vector<std::string> suggs = m_impl->hunspell->suggest(word.toUtf8().toStdString());
    const int limit = std::min<int>(static_cast<int>(suggs.size()), maxSuggestions * 2);
    for (int i = 0; i < limit && out.size() < maxSuggestions; ++i) {
        const QString cand = QString::fromUtf8(suggs[i].c_str()).normalized(QString::NormalizationForm_C);
        if (cand.isEmpty() || cand.contains(QLatin1Char('-'))) continue;
        const QString cased = preserveLeadCase(word, cand);
        if (!out.contains(cased, Qt::CaseSensitive)) {
            out.push_back(cased);
        }
    }
    return out;
}

QString SpellCorrector::normalizePunctuationSpacing(const QString& text) {
    if (text.size() < 2) return text;
    QString out;
    out.reserve(text.size() + 8);
    const int n = text.size();
    for (int i = 0; i < n; ++i) {
        const QChar c = text[i];
        out.append(c);
        if ((c == QLatin1Char(',') || c == QLatin1Char(';') || c == QLatin1Char(':')) && i + 1 < n) {
            const QChar next = text[i + 1];
            const bool isUrlColon = (c == QLatin1Char(':') && next == QLatin1Char('/'));
            const bool isWordCharAfter = next.isLetter();
            if (!isUrlColon && isWordCharAfter) {
                // Always space after ',', ';', ':' before a letter ("Sesión:Estable" -> "Sesión: Estable",
                // "e,admini" -> "e, admini"), while leaving "3,14", "12:30", "http://" intact.
                out.append(QLatin1Char(' '));
            }
        }
    }
    return out;
}

QString SpellCorrector::correctLine(const QString& rawText) const {
    if (rawText.isEmpty()) {
        return rawText;
    }
    // Always run fast casing cleanup first (even if dictionary missing/disabled).
    QString text = Beautifier::normalizeHandwrittenCase(rawText).normalized(QString::NormalizationForm_C);

    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->enabled || !m_impl->hunspell) {
        return text;
    }

    QVector<Token> toks = tokenize(text);

    // Pass 0.5: Repair stray OCR hyphens injected inside a word (e.g. "admini-tea" -> "administra",
    // "admi-nistra" -> "administra", "con-ecta" -> "conecta").
    // Preserves legitimate compound hyphenations where both halves are valid words (e.g. "teórico-práctico"),
    // acronyms ("TCP-IP"), and digit-adjacent tokens ("UTF-8").
    for (int i = 0; i + 2 < toks.size(); ++i) {
        if (!toks[i].isWord || toks[i + 1].isWord || toks[i + 1].isSpace || !toks[i + 2].isWord) {
            continue;
        }
        if (toks[i + 1].text.size() != 1 || !isHyphenChar(toks[i + 1].text[0])) {
            continue;
        }
        const QString& w1 = toks[i].text;
        const QString& w2 = toks[i + 2].text;
        if (!isAllLetters(w1) || !isAllLetters(w2) || isAllUpperAcronym(w1) || isAllUpperAcronym(w2)) {
            continue;
        }
        const bool digitLeft = (i > 0 && !toks[i - 1].isSpace && !toks[i - 1].text.isEmpty() && toks[i - 1].text.back().isDigit());
        const bool digitRight = (i + 3 < toks.size() && !toks[i + 3].isSpace && !toks[i + 3].text.isEmpty() && toks[i + 3].text.front().isDigit());
        if (digitLeft || digitRight) {
            continue;
        }
        const QString joined = w1 + w2.toLower();
        if (joined.size() < 4 || joined.size() > 26) {
            continue;
        }
        const QString joinedLow = joined.toLower();
        const bool w1Valid = m_impl->spellLocked(w1) || m_impl->spellLocked(w1.toLower());
        const bool w2Valid = m_impl->spellLocked(w2) || m_impl->spellLocked(w2.toLower());
        const QString forcedJoined = bogusWordOverride(joinedLow, m_impl->lang);
        if (!forcedJoined.isEmpty()) {
            toks[i].text = preserveLeadCase(w1, forcedJoined);
            toks.remove(i + 1, 2);
            continue;
        }
        if (m_impl->spellLocked(joined) || m_impl->spellLocked(joinedLow)) {
            toks[i].text = joined;
            toks.remove(i + 1, 2);
            continue;
        }
        if (!w1Valid || !w2Valid) {
            const QString fixed = m_impl->suggestBestLocked(joined);
            if (fixed != joined) {
                toks[i].text = fixed;
                toks.remove(i + 1, 2);
                continue;
            }
        }
    }

    // Pass 1: Rejoin mistakenly split words across 2..8 consecutive single-space-separated fragments.
    // Handles both exact/accent-restored multi-splits ("con fi gu ra cion" -> "configuración",
    // "te le co mu ni ca cio nes" -> "telecomunicaciones") AND 1-edit OCR drops across splits
    // ("in de pe diente e ideal" -> "independiente e ideal").
    // Never touches punctuation/digit boundaries, acronyms, or valid common standalone phrases.
    constexpr int kMaxJoinSpan = 8;
    for (int i = 0; i < toks.size(); ) {
        if (!toks[i].isWord || !isAllLetters(toks[i].text) || isAllUpperAcronym(toks[i].text)) {
            ++i;
            continue;
        }
        // Collect consecutive word token indices separated strictly by single spaces.
        QVector<int> wordIdxs;
        wordIdxs.reserve(kMaxJoinSpan);
        wordIdxs.push_back(i);
        int cur = i;
        while (wordIdxs.size() < kMaxJoinSpan && cur + 2 < toks.size() &&
               toks[cur + 1].isSpace && toks[cur + 1].text == QStringLiteral(" ") &&
               toks[cur + 2].isWord && isAllLetters(toks[cur + 2].text) &&
               !isAllUpperAcronym(toks[cur + 2].text)) {
            wordIdxs.push_back(cur + 2);
            cur += 2;
        }
        if (wordIdxs.size() < 2) {
            ++i;
            continue;
        }

        // Precompute validity / fragment flags for this short window.
        const int maxK = wordIdxs.size();
        QVector<bool> isValid(maxK), isSusp(maxK), isFn(maxK);
        QVector<QString> lows(maxK);
        for (int k = 0; k < maxK; ++k) {
            const QString& wt = toks[wordIdxs[k]].text;
            lows[k] = wt.toLower();
            isValid[k] = m_impl->spellLocked(wt) || m_impl->spellLocked(lows[k]);
            isFn[k] = isStrongFunctionWord(lows[k], m_impl->lang);
            isSusp[k] = !isValid[k] || (lows[k].size() <= 3 && !isCommonShortStandalone(lows[k], m_impl->lang));
        }

        auto buildJoined = [&](int count) {
            QString s = toks[wordIdxs[0]].text;
            for (int k = 1; k < count; ++k) {
                s += lows[k];
            }
            return s;
        };

        int bestExactK = -1;
        QString bestExactText;
        int bestFuzzyK = -1;
        QString bestFuzzyText;

        // 1a) Longest EXACT or accent-folded 0-edit dictionary match first (skips long valid words in suggest()).
        // Checking accent-folded per-k ensures "con fi gu ra cion" -> "configuración" (k=5) beats "configura" (k=4).
        for (int k = maxK; k >= 2; --k) {
            int suspCnt = 0;
            int invCnt = 0;
            bool allFn = true;
            bool hasLongValid = false;
            for (int t = 0; t < k; ++t) {
                if (isSusp[t]) ++suspCnt;
                if (!isValid[t]) ++invCnt;
                if (!isFn[t]) allFn = false;
                if (isValid[t] && lows[t].size() >= 7) hasLongValid = true;
            }
            if (suspCnt == 0 || allFn) {
                continue;
            }
            const QString joined = buildJoined(k);
            if (joined.size() > 24) {
                continue;
            }
            const QString joinedLow = joined.toLower();
            if (m_impl->spellLocked(joined) || m_impl->spellLocked(joinedLow)) {
                // Guard against accidentally fusing two standalone short words when a longer phrase exists:
                // for 2-token exact joins, never fuse a trailing single-letter conjunction ("y","e","o","a").
                if (k == 2 && isSingleCharConjunction(lows[1], m_impl->lang) && isValid[0]) {
                    continue;
                }
                bestExactK = k;
                bestExactText = joined;
                break;
            }
            if (!hasLongValid && (invCnt >= 1 || suspCnt >= 2) && joined.size() >= 6 && joined.size() <= 22 &&
                !isSingleCharConjunction(lows[k - 1], m_impl->lang)) {
                const QString fixed = m_impl->suggestBestLocked(joined);
                if (fixed != joined && foldAccentsLower(fixed) == foldAccentsLower(joined)) {
                    bestExactK = k;
                    bestExactText = fixed;
                    break;
                }
            }
        }

        // 1b) If still no exact/accent match, allow conservative 1-edit recovery across split fragments
        // (e.g. "in de pe diente e ideal" -> "independiente e ideal").
        // Strictly forbids swallowing a leading/trailing strong function word so "e" in "... e ideal" stays separate!
        if (bestExactK < 0) {
            for (int k = maxK; k >= 2; --k) {
                if (isFn[0] || isFn[k - 1]) {
                    continue;
                }
                int suspCnt = 0;
                int invCnt = 0;
                bool hasLongValid = false;
                for (int t = 0; t < k; ++t) {
                    if (isSusp[t]) ++suspCnt;
                    if (!isValid[t]) ++invCnt;
                    if (isValid[t] && lows[t].size() >= 7) hasLongValid = true;
                }
                const bool strongEvidence = !hasLongValid && ((invCnt >= 1 && k >= 2) || (suspCnt >= 2 && k >= 3));
                if (!strongEvidence) {
                    continue;
                }
                const QString joined = buildJoined(k);
                if (joined.size() < 7 || joined.size() > 22) {
                    continue;
                }
                const QString fixed = m_impl->suggestBestLocked(joined);
                if (fixed != joined && editDistance(joined.toLower(), fixed.toLower()) == 1) {
                    bestFuzzyK = k;
                    bestFuzzyText = fixed;
                    break;
                }
            }
        }

        if (bestExactK >= 2) {
            toks[wordIdxs[0]].text = bestExactText;
            toks.remove(wordIdxs[0] + 1, (bestExactK - 1) * 2);
            continue;
        }
        if (bestFuzzyK >= 2) {
            toks[wordIdxs[0]].text = bestFuzzyText;
            toks.remove(wordIdxs[0] + 1, (bestFuzzyK - 1) * 2);
            continue;
        }
        ++i;
    }

    // Pass 2: Normalize accidental mid-sentence uppercase on dictionary-known regular words
    // only when mixed-case OCR glitches slip through, then conservative spell/accent fix.
    for (int i = 0; i < toks.size(); ++i) {
        if (!toks[i].isWord) {
            continue;
        }
        QString& w = toks[i].text;
        // Skip isolated single letters or all-caps acronyms (TCP, IP, OSI, SQL...)
        if (w.size() <= 2 || isAllUpperAcronym(w) || !isAllLetters(w)) {
            continue;
        }
        w = m_impl->suggestBestLocked(w);
    }

    QString out;
    out.reserve(text.size() + 8);
    for (const auto& t : toks) {
        out += t.text;
    }
    return out;
}

namespace {

bool isStrictTitleCaseWord(const QString& w) {
    if (w.size() < 2 || !w[0].isUpper()) {
        return false;
    }
    bool hasLower = false;
    for (int i = 1; i < w.size(); ++i) {
        const QChar c = w[i];
        if (!c.isLetter()) {
            return false;
        }
        if (c.isUpper()) {
            return false;
        }
        if (c.isLower()) {
            hasLower = true;
        }
    }
    return hasLower;
}

bool isSiUnitPair(const QString& w) {
    if (w.size() != 2) {
        return false;
    }
    static const QSet<QString> kUnits = {
        QStringLiteral("Hz"), QStringLiteral("Pa"), QStringLiteral("Wb"),
        QStringLiteral("Bq"), QStringLiteral("Gy"), QStringLiteral("Sv"),
        QStringLiteral("Cd"), QStringLiteral("Lm"), QStringLiteral("Lx"),
    };
    return kUnits.contains(w);
}

bool isSentenceStartAfterContext(const QString& prevText) {
    for (int i = prevText.size() - 1; i >= 0; --i) {
        const QChar c = prevText[i];
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
            return true;
        }
        if (c.isSpace() || c == QChar(0x00BF) /*¿*/ || c == QChar(0x00A1) /*¡*/ ||
            c == QLatin1Char('"') || c == QLatin1Char('\'') || c == QChar(0x00AB) /*«*/ ||
            c == QChar(0x201C) || c == QChar(0x201D)) {
            continue;
        }
        return c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?') ||
               c == QChar(0x2022) /*•*/ || c == QChar(0x2023) /*‣*/ ||
               c == QChar(0x25AA) /*▪*/ || c == QChar(0x25E6) /*◦*/;
    }
    return true;
}

}  // namespace

QString SpellCorrector::normalizeMidSentenceCase(const QString& rawText,
                                                 const QString& precedingContext) const {
    if (rawText.isEmpty()) {
        return rawText;
    }
    QString text = rawText.normalized(QString::NormalizationForm_C);
    QVector<Token> toks = tokenize(text);
    bool atSentenceStart = isSentenceStartAfterContext(precedingContext);

    std::lock_guard<std::mutex> lock(m_impl->mutex);
    const bool useDict = m_impl->enabled && (m_impl->hunspell != nullptr);

    for (int i = 0; i < toks.size(); ++i) {
        Token& tok = toks[i];
        if (tok.isSpace) {
            if (tok.text.contains(QLatin1Char('\n')) || tok.text.contains(QLatin1Char('\r'))) {
                atSentenceStart = true;
            }
            continue;
        }
        if (!tok.isWord) {
            // Update sentence boundary across punctuation runs while leaving opening quotes/¿¡ transparent.
            for (QChar c : tok.text) {
                if (c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?') ||
                    c == QChar(0x2022) /*•*/ || c == QChar(0x2023) /*‣*/ ||
                    c == QChar(0x25AA) /*▪*/ || c == QChar(0x25E6) /*◦*/) {
                    atSentenceStart = true;
                } else if (c == QChar(0x00BF) || c == QChar(0x00A1) || c == QLatin1Char('"') ||
                           c == QLatin1Char('\'') || c == QChar(0x00AB) ||
                           c == QChar(0x201C) || c == QChar(0x201D)) {
                    // Preserve existing sentence-start state.
                } else {
                    atSentenceStart = false;
                }
            }
            continue;
        }

        const bool touchesDigit =
            (i > 0 && !toks[i - 1].isSpace && !toks[i - 1].isWord && !toks[i - 1].text.isEmpty() &&
             toks[i - 1].text.back().isDigit()) ||
            (i + 1 < toks.size() && !toks[i + 1].isSpace && !toks[i + 1].isWord &&
             !toks[i + 1].text.isEmpty() && toks[i + 1].text.front().isDigit());

        QString& w = tok.text;
        if (!atSentenceStart && !touchesDigit && isStrictTitleCaseWord(w) && !isSiUnitPair(w)) {
            const QString lower = w.toLower();
            const bool isCommonDictWord = useDict
                                              ? m_impl->spellLocked(lower)
                                              : (isCommonShortStandalone(lower, m_impl->lang) ||
                                                 isStrongFunctionWord(lower, m_impl->lang));
            if (isCommonDictWord) {
                w[0] = w[0].toLower();
            }
        }
        atSentenceStart = false;
    }

    QString out;
    out.reserve(text.size());
    for (const auto& t : toks) {
        out += t.text;
    }
    return out;
}

}  // namespace judanotes
