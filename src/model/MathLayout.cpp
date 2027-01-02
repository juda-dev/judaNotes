#include "model/MathLayout.h"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QRawFont>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>

namespace judanotes {

namespace {

const QImage& dpi72Ref() {
    static const QImage ref = []() {
        QImage img(1, 1, QImage::Format_RGB32);
        img.setDotsPerMeterX(2835);
        img.setDotsPerMeterY(2835);
        return img;
    }();
    return ref;
}

thread_local bool g_mathBoldActive = false;

struct ScopedMathBold {
    bool prev;
    explicit ScopedMathBold(bool on) : prev(g_mathBoldActive) { g_mathBoldActive = on; }
    ~ScopedMathBold() { g_mathBoldActive = prev; }
};

QFont makeFontPageCoords(const QString& family, double ptSize) {
    QFont f(family.isEmpty() ? QStringLiteral("Coming Soon") : family);
    f.setPointSizeF(std::max(5.5, ptSize));
    f.setWeight(g_mathBoldActive ? QFont::Bold : QFont::Light);
    return f;
}

QFont makeFontForDevice(const QString& family, double ptSize, const QPaintDevice* dev) {
    QFont f(family.isEmpty() ? QStringLiteral("Coming Soon") : family);
    const double dpiY = dev ? std::max(72.0, static_cast<double>(dev->logicalDpiY())) : 72.0;
    f.setPointSizeF(std::max(4.5, ptSize * 72.0 / dpiY));
    f.setWeight(g_mathBoldActive ? QFont::Bold : QFont::Light);
    return f;
}

bool fontSupportsChar(const QString& family, QChar ch) {
    if (ch.unicode() < 128) {
        return true;
    }
    static QHash<QString, QHash<ushort, bool>> cache;
    auto& famMap = cache[family];
    auto it = famMap.constFind(ch.unicode());
    if (it != famMap.constEnd()) {
        return it.value();
    }
    const QRawFont rf = QRawFont::fromFont(makeFontPageCoords(family, 20.0));
    const bool ok = rf.isValid() && rf.supportsCharacter(ch);
    famMap.insert(ch.unicode(), ok);
    return ok;
}

double measureMixedTextWidth(const QString& txt, const QString& family, double ptSize,
                             double* maxAsc = nullptr, double* maxDesc = nullptr) {
    const QFontMetricsF fmPrimary(makeFontPageCoords(family, ptSize), &dpi72Ref());
    const QFontMetricsF fmFallback(makeFontPageCoords(QStringLiteral("DejaVu Sans"), ptSize * 0.86), &dpi72Ref());
    double w = 0.0;
    double asc = fmPrimary.ascent();
    double desc = fmPrimary.descent();

    int i = 0;
    while (i < txt.size()) {
        const bool usePrimary = fontSupportsChar(family, txt.at(i));
        int j = i + 1;
        while (j < txt.size() && fontSupportsChar(family, txt.at(j)) == usePrimary) {
            ++j;
        }
        const QString seg = txt.mid(i, j - i);
        const QFontMetricsF& fm = usePrimary ? fmPrimary : fmFallback;
        w += fm.horizontalAdvance(seg);
        asc = std::max(asc, fm.ascent());
        desc = std::max(desc, fm.descent());
        i = j;
    }
    if (maxAsc) *maxAsc = asc;
    if (maxDesc) *maxDesc = desc;
    return w;
}

void drawMixedText(QPainter& p, QPointF baselinePos, const QString& txt,
                   const QString& family, double ptSize) {
    const QFont fPrimary = makeFontForDevice(family, ptSize, p.device());
    const QFont fFallback = makeFontForDevice(QStringLiteral("DejaVu Sans"), ptSize * 0.86, p.device());
    const QFontMetricsF fmPrimary(makeFontPageCoords(family, ptSize), &dpi72Ref());
    const QFontMetricsF fmFallback(makeFontPageCoords(QStringLiteral("DejaVu Sans"), ptSize * 0.86), &dpi72Ref());

    double x = baselinePos.x();
    int i = 0;
    while (i < txt.size()) {
        const bool usePrimary = fontSupportsChar(family, txt.at(i));
        int j = i + 1;
        while (j < txt.size() && fontSupportsChar(family, txt.at(j)) == usePrimary) {
            ++j;
        }
        const QString seg = txt.mid(i, j - i);
        p.setFont(usePrimary ? fPrimary : fFallback);
        p.drawText(QPointF(x, baselinePos.y()), seg);
        x += (usePrimary ? fmPrimary : fmFallback).horizontalAdvance(seg);
        i = j;
    }
}

const QHash<QString, QString>& symbolTable() {
    static const QHash<QString, QString> tbl = {
        // Greek lowercase
        {QStringLiteral("alpha"), QStringLiteral("α")},   {QStringLiteral("beta"), QStringLiteral("β")},
        {QStringLiteral("gamma"), QStringLiteral("γ")},   {QStringLiteral("delta"), QStringLiteral("δ")},
        {QStringLiteral("epsilon"), QStringLiteral("ε")}, {QStringLiteral("varepsilon"), QStringLiteral("ε")},
        {QStringLiteral("zeta"), QStringLiteral("ζ")},    {QStringLiteral("eta"), QStringLiteral("η")},
        {QStringLiteral("theta"), QStringLiteral("θ")},   {QStringLiteral("vartheta"), QStringLiteral("ϑ")},
        {QStringLiteral("iota"), QStringLiteral("ι")},    {QStringLiteral("kappa"), QStringLiteral("κ")},
        {QStringLiteral("lambda"), QStringLiteral("λ")},  {QStringLiteral("mu"), QStringLiteral("μ")},
        {QStringLiteral("nu"), QStringLiteral("ν")},      {QStringLiteral("xi"), QStringLiteral("ξ")},
        {QStringLiteral("pi"), QStringLiteral("π")},      {QStringLiteral("rho"), QStringLiteral("ρ")},
        {QStringLiteral("sigma"), QStringLiteral("σ")},   {QStringLiteral("tau"), QStringLiteral("τ")},
        {QStringLiteral("upsilon"), QStringLiteral("υ")}, {QStringLiteral("phi"), QStringLiteral("φ")},
        {QStringLiteral("varphi"), QStringLiteral("φ")},  {QStringLiteral("chi"), QStringLiteral("χ")},
        {QStringLiteral("psi"), QStringLiteral("ψ")},     {QStringLiteral("omega"), QStringLiteral("ω")},
        // Greek uppercase
        {QStringLiteral("Gamma"), QStringLiteral("Γ")},   {QStringLiteral("Delta"), QStringLiteral("Δ")},
        {QStringLiteral("Theta"), QStringLiteral("Θ")},   {QStringLiteral("Lambda"), QStringLiteral("Λ")},
        {QStringLiteral("Xi"), QStringLiteral("Ξ")},      {QStringLiteral("Pi"), QStringLiteral("Π")},
        {QStringLiteral("Sigma"), QStringLiteral("Σ")},   {QStringLiteral("Upsilon"), QStringLiteral("Υ")},
        {QStringLiteral("Phi"), QStringLiteral("Φ")},     {QStringLiteral("Psi"), QStringLiteral("Ψ")},
        {QStringLiteral("Omega"), QStringLiteral("Ω")},
        // Arithmetic & Operators
        {QStringLiteral("pm"), QStringLiteral("±")},      {QStringLiteral("mp"), QStringLiteral("∓")},
        {QStringLiteral("times"), QStringLiteral("×")},   {QStringLiteral("div"), QStringLiteral("÷")},
        {QStringLiteral("cdot"), QStringLiteral("·")},    {QStringLiteral("ast"), QStringLiteral("*")},
        {QStringLiteral("star"), QStringLiteral("⋆")},    {QStringLiteral("circ"), QStringLiteral("∘")},
        {QStringLiteral("bullet"), QStringLiteral("•")},  {QStringLiteral("oplus"), QStringLiteral("⊕")},
        {QStringLiteral("otimes"), QStringLiteral("⊗")},  {QStringLiteral("prime"), QStringLiteral("′")},
        {QStringLiteral("degree"), QStringLiteral("°")},
        // Relations
        {QStringLiteral("lt"), QStringLiteral("<")},       {QStringLiteral("gt"), QStringLiteral(">")},
        {QStringLiteral("le"), QStringLiteral("≤")},      {QStringLiteral("leq"), QStringLiteral("≤")},
        {QStringLiteral("ge"), QStringLiteral("≥")},      {QStringLiteral("geq"), QStringLiteral("≥")},
        {QStringLiteral("ne"), QStringLiteral("≠")},      {QStringLiteral("neq"), QStringLiteral("≠")},
        {QStringLiteral("approx"), QStringLiteral("≈")},  {QStringLiteral("equiv"), QStringLiteral("≡")},
        {QStringLiteral("sim"), QStringLiteral("∼")},     {QStringLiteral("simeq"), QStringLiteral("≃")},
        {QStringLiteral("cong"), QStringLiteral("≅")},    {QStringLiteral("propto"), QStringLiteral("∝")},
        {QStringLiteral("ll"), QStringLiteral("≪")},      {QStringLiteral("gg"), QStringLiteral("≫")},
        {QStringLiteral("perp"), QStringLiteral("⊥")},    {QStringLiteral("parallel"), QStringLiteral("∥")},
        {QStringLiteral("mid"), QStringLiteral("|")},
        // Calculus, Logic & Set Theory
        {QStringLiteral("infty"), QStringLiteral("∞")},   {QStringLiteral("partial"), QStringLiteral("∂")},
        {QStringLiteral("nabla"), QStringLiteral("∇")},   {QStringLiteral("forall"), QStringLiteral("∀")},
        {QStringLiteral("exists"), QStringLiteral("∃")},  {QStringLiteral("nexists"), QStringLiteral("∄")},
        {QStringLiteral("in"), QStringLiteral("∈")},      {QStringLiteral("notin"), QStringLiteral("∉")},
        {QStringLiteral("ni"), QStringLiteral("∋")},      {QStringLiteral("subset"), QStringLiteral("⊂")},
        {QStringLiteral("subseteq"), QStringLiteral("⊆")},{QStringLiteral("supset"), QStringLiteral("⊃")},
        {QStringLiteral("supseteq"), QStringLiteral("⊇")},{QStringLiteral("cup"), QStringLiteral("∪")},
        {QStringLiteral("cap"), QStringLiteral("∩")},     {QStringLiteral("emptyset"), QStringLiteral("∅")},
        {QStringLiteral("varnothing"), QStringLiteral("∅")},{QStringLiteral("setminus"), QStringLiteral("∖")},
        {QStringLiteral("neg"), QStringLiteral("¬")},     {QStringLiteral("land"), QStringLiteral("∧")},
        {QStringLiteral("lor"), QStringLiteral("∨")},     {QStringLiteral("therefore"), QStringLiteral("∴")},
        {QStringLiteral("because"), QStringLiteral("∵")}, {QStringLiteral("angle"), QStringLiteral("∠")},
        {QStringLiteral("triangle"), QStringLiteral("△")},
        // Arrows
        {QStringLiteral("to"), QStringLiteral("→")},      {QStringLiteral("rightarrow"), QStringLiteral("→")},
        {QStringLiteral("leftarrow"), QStringLiteral("←")},{QStringLiteral("leftrightarrow"), QStringLiteral("↔")},
        {QStringLiteral("Rightarrow"), QStringLiteral("⇒")},{QStringLiteral("Leftarrow"), QStringLiteral("⇐")},
        {QStringLiteral("Leftrightarrow"), QStringLiteral("⇔")},{QStringLiteral("implies"), QStringLiteral("⇒")},
        {QStringLiteral("iff"), QStringLiteral("⇔")},     {QStringLiteral("mapsto"), QStringLiteral("↦")},
        {QStringLiteral("uparrow"), QStringLiteral("↑")}, {QStringLiteral("downarrow"), QStringLiteral("↓")},
        // Misc punctuation/spaces
        {QStringLiteral("ldots"), QStringLiteral("…")},   {QStringLiteral("cdots"), QStringLiteral("⋯")},
        {QStringLiteral("vdots"), QStringLiteral("⋮")},   {QStringLiteral("ddots"), QStringLiteral("⋱")},
        {QStringLiteral("{"), QStringLiteral("{")},       {QStringLiteral("}"), QStringLiteral("}")},
        {QStringLiteral("langle"), QStringLiteral("⟨")},  {QStringLiteral("rangle"), QStringLiteral("⟩")},
        {QStringLiteral("lfloor"), QStringLiteral("⌊")},  {QStringLiteral("rfloor"), QStringLiteral("⌋")},
        {QStringLiteral("lceil"), QStringLiteral("⌈")},   {QStringLiteral("rceil"), QStringLiteral("⌉")},
    };
    return tbl;
}

bool isNamedFunction(const QString& cmd) {
    static const QSet<QString> fns = {
        QStringLiteral("sin"),    QStringLiteral("cos"),    QStringLiteral("tan"),
        QStringLiteral("cot"),    QStringLiteral("sec"),    QStringLiteral("csc"),
        QStringLiteral("arcsin"), QStringLiteral("arccos"), QStringLiteral("arctan"),
        QStringLiteral("sinh"),   QStringLiteral("cosh"),   QStringLiteral("tanh"),
        QStringLiteral("ln"),     QStringLiteral("log"),    QStringLiteral("exp"),
        QStringLiteral("det"),    QStringLiteral("dim"),    QStringLiteral("ker"),
        QStringLiteral("gcd"),    QStringLiteral("max"),    QStringLiteral("min"),
        QStringLiteral("sup"),    QStringLiteral("inf"),    QStringLiteral("arg"),
        QStringLiteral("mod"),    QStringLiteral("deg"),    QStringLiteral("sgn"),
    };
    return fns.contains(cmd);
}

bool isBigOperator(const QString& cmd) {
    return cmd == QStringLiteral("int") || cmd == QStringLiteral("iint") ||
           cmd == QStringLiteral("iiint") || cmd == QStringLiteral("oint") ||
           cmd == QStringLiteral("sum") || cmd == QStringLiteral("prod") ||
           cmd == QStringLiteral("coprod") || cmd == QStringLiteral("bigcup") ||
           cmd == QStringLiteral("bigcap") || cmd == QStringLiteral("lim");
}

struct Node;
using NodePtr = std::shared_ptr<Node>;

struct Node {
    enum class Kind {
        Row,
        Text,
        Slot,
        Fraction,
        Sqrt,
        Script,
        BigOp,
        Accent,
        Delimited,
        Matrix,
        Color,
        Bold,
        Caret,
    };

    Kind kind = Kind::Row;
    QString text;
    QString op;          // BigOp cmd or Accent cmd
    QString leftDelim;
    QString rightDelim;
    QColor color;
    bool isActiveSlot = false;
    bool spacedOperator = false;

    QVector<NodePtr> children;
    NodePtr a;  // num / radicand / base / body
    NodePtr b;  // den / sqrt index / sub
    NodePtr c;  // sup
    QVector<QVector<NodePtr>> grid;

    // Source span [srcStart, srcEnd) inside normalized LaTeX string.
    int srcStart = 0;
    int srcEnd = 0;
    int leftDelimEnd = -1;
    int rightDelimStart = -1;
    int subWrapStart = -1;
    int subWrapEnd = -1;
    int supWrapStart = -1;
    int supWrapEnd = -1;

    // Measured geometry in page coords relative to node origin (left, baseline).
    double width = 0.0;
    double ascent = 0.0;
    double descent = 0.0;
    double mathAxis = 0.0;
};

class Parser {
public:
    explicit Parser(const QString& src) : m_src(src) {}

    NodePtr parseDocument() {
        return parseUntil({});
    }

private:
    void skipWs() {
        while (m_pos < m_src.size() && m_src.at(m_pos).isSpace()) {
            ++m_pos;
        }
    }

    QString readCommandName() {
        // Expects m_pos right after '\\'
        if (m_pos >= m_src.size()) {
            return {};
        }
        if (!m_src.at(m_pos).isLetter()) {
            return m_src.mid(m_pos++, 1);
        }
        const int start = m_pos;
        while (m_pos < m_src.size() && m_src.at(m_pos).isLetter()) {
            ++m_pos;
        }
        return m_src.mid(start, m_pos - start);
    }

    QString readRawGroup() {
        skipWs();
        if (m_pos >= m_src.size()) {
            return {};
        }
        if (m_src.at(m_pos) != QLatin1Char('{')) {
            return m_src.mid(m_pos++, 1);
        }
        ++m_pos;
        const int start = m_pos;
        int depth = 1;
        while (m_pos < m_src.size() && depth > 0) {
            if (m_src.at(m_pos) == QLatin1Char('{')) ++depth;
            else if (m_src.at(m_pos) == QLatin1Char('}')) --depth;
            if (depth > 0) ++m_pos;
        }
        const QString inner = m_src.mid(start, m_pos - start);
        if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('}')) {
            ++m_pos;
        }
        return inner;
    }

    QString readDelimToken() {
        skipWs();
        if (m_pos >= m_src.size()) {
            return {};
        }
        if (m_src.at(m_pos) == QLatin1Char('\\')) {
            ++m_pos;
            const QString cmd = readCommandName();
            if (cmd == QStringLiteral("{") || cmd == QStringLiteral("lbrace")) return QStringLiteral("{");
            if (cmd == QStringLiteral("}") || cmd == QStringLiteral("rbrace")) return QStringLiteral("}");
            if (cmd == QStringLiteral("langle")) return QStringLiteral("⟨");
            if (cmd == QStringLiteral("rangle")) return QStringLiteral("⟩");
            if (cmd == QStringLiteral("|") || cmd == QStringLiteral("Vert")) return QStringLiteral("‖");
            if (cmd == QStringLiteral("lvert") || cmd == QStringLiteral("rvert")) return QStringLiteral("|");
            if (cmd == QStringLiteral("lfloor")) return QStringLiteral("⌊");
            if (cmd == QStringLiteral("rfloor")) return QStringLiteral("⌋");
            if (cmd == QStringLiteral("lceil")) return QStringLiteral("⌈");
            if (cmd == QStringLiteral("rceil")) return QStringLiteral("⌉");
            return cmd;
        }
        return m_src.mid(m_pos++, 1);
    }

    NodePtr parseRequiredArg() {
        skipWs();
        if (m_pos >= m_src.size()) {
            auto empty = std::make_shared<Node>();
            empty->srcStart = m_pos;
            empty->srcEnd = m_pos;
            return empty;
        }
        if (m_src.at(m_pos) == QLatin1Char('{')) {
            const int openPos = m_pos;
            ++m_pos;
            NodePtr inner = parseUntil({QStringLiteral("}")});
            if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('}')) {
                ++m_pos;
            }
            if (inner->kind == Node::Kind::Row && inner->children.isEmpty()) {
                inner->srcStart = openPos;
                inner->srcEnd = m_pos;
            }
            return inner;
        }
        return parseAtom();
    }

    NodePtr parseOptionalBracketArg() {
        skipWs();
        if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('[')) {
            ++m_pos;
            NodePtr inner = parseUntil({QStringLiteral("]")});
            if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char(']')) {
                ++m_pos;
            }
            return inner;
        }
        return nullptr;
    }

    NodePtr parseMatrix(const QString& env) {
        auto mat = std::make_shared<Node>();
        mat->kind = Node::Kind::Matrix;
        const int matStart = m_pos;
        if (env == QStringLiteral("pmatrix")) {
            mat->leftDelim = QStringLiteral("(");
            mat->rightDelim = QStringLiteral(")");
        } else if (env == QStringLiteral("bmatrix")) {
            mat->leftDelim = QStringLiteral("[");
            mat->rightDelim = QStringLiteral("]");
        } else if (env == QStringLiteral("vmatrix")) {
            mat->leftDelim = QStringLiteral("|");
            mat->rightDelim = QStringLiteral("|");
        } else if (env == QStringLiteral("Bmatrix")) {
            mat->leftDelim = QStringLiteral("{");
            mat->rightDelim = QStringLiteral("}");
        } else if (env == QStringLiteral("cases")) {
            mat->leftDelim = QStringLiteral("{");
            mat->rightDelim = QStringLiteral(".");
        }

        const QString endTag = QStringLiteral("\\end{") + env + QStringLiteral("}");
        QVector<NodePtr> currentRow;
        while (m_pos < m_src.size()) {
            skipWs();
            if (m_src.mid(m_pos).startsWith(endTag)) {
                m_pos += endTag.size();
                break;
            }
            NodePtr cell = parseUntil({QStringLiteral("&"), QStringLiteral("\\\\"), endTag});
            currentRow.push_back(cell);
            skipWs();
            if (m_src.mid(m_pos).startsWith(endTag)) {
                m_pos += endTag.size();
                mat->grid.push_back(currentRow);
                currentRow.clear();
                break;
            } else if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('&')) {
                ++m_pos;
            } else if (m_src.mid(m_pos).startsWith(QStringLiteral("\\\\"))) {
                m_pos += 2;
                mat->grid.push_back(currentRow);
                currentRow.clear();
            } else {
                break;
            }
        }
        if (!currentRow.isEmpty()) {
            mat->grid.push_back(currentRow);
        }
        mat->srcStart = matStart;
        mat->srcEnd = m_pos;
        return mat;
    }

    NodePtr parseAtom() {
        skipWs();
        if (m_pos >= m_src.size()) {
            return nullptr;
        }
        const int atomStart = m_pos;
        const QChar ch = m_src.at(m_pos);

        if (ch == QLatin1Char('{')) {
            ++m_pos;
            NodePtr inner = parseUntil({QStringLiteral("}")});
            if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('}')) {
                ++m_pos;
            }
            if (inner->kind == Node::Kind::Row && inner->children.isEmpty()) {
                inner->srcStart = atomStart;
                inner->srcEnd = m_pos;
            }
            return inner;
        }

        if (ch == QLatin1Char('\\')) {
            ++m_pos;
            const QString cmd = readCommandName();

            if (cmd == QStringLiteral("slot") || cmd == QStringLiteral("activeslot")) {
                auto sl = std::make_shared<Node>();
                sl->kind = Node::Kind::Slot;
                sl->isActiveSlot = (cmd == QStringLiteral("activeslot"));
                sl->srcStart = atomStart;
                sl->srcEnd = m_pos;
                return sl;
            }
            if (cmd == QStringLiteral("caret")) {
                auto ct = std::make_shared<Node>();
                ct->kind = Node::Kind::Caret;
                ct->srcStart = atomStart;
                ct->srcEnd = m_pos;
                return ct;
            }

            if (cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) {
                auto fn = std::make_shared<Node>();
                fn->kind = Node::Kind::Fraction;
                fn->a = parseRequiredArg();
                fn->b = parseRequiredArg();
                fn->srcStart = atomStart;
                fn->srcEnd = m_pos;
                return fn;
            }
            if (cmd == QStringLiteral("sqrt")) {
                auto sq = std::make_shared<Node>();
                sq->kind = Node::Kind::Sqrt;
                sq->b = parseOptionalBracketArg();
                sq->a = parseRequiredArg();
                sq->srcStart = atomStart;
                sq->srcEnd = m_pos;
                return sq;
            }
            if (isBigOperator(cmd)) {
                auto bo = std::make_shared<Node>();
                bo->kind = Node::Kind::BigOp;
                bo->op = cmd;
                bo->srcStart = atomStart;
                bo->srcEnd = m_pos;
                return bo;
            }
            if (cmd == QStringLiteral("vec") || cmd == QStringLiteral("hat") || cmd == QStringLiteral("widehat") ||
                cmd == QStringLiteral("bar") || cmd == QStringLiteral("overline") || cmd == QStringLiteral("underline") ||
                cmd == QStringLiteral("tilde") || cmd == QStringLiteral("widetilde") ||
                cmd == QStringLiteral("dot") || cmd == QStringLiteral("ddot")) {
                auto ac = std::make_shared<Node>();
                ac->kind = Node::Kind::Accent;
                ac->op = cmd;
                ac->a = parseRequiredArg();
                ac->srcStart = atomStart;
                ac->srcEnd = m_pos;
                return ac;
            }
            if (cmd == QStringLiteral("left")) {
                const QString ld = readDelimToken();
                const int ldEnd = m_pos;
                NodePtr inner = parseUntil({QStringLiteral("\\right")});
                QString rd = QStringLiteral(".");
                int rdStart = m_pos;
                if (m_src.mid(m_pos).startsWith(QStringLiteral("\\right"))) {
                    rdStart = m_pos;
                    m_pos += 6;
                    rd = readDelimToken();
                }
                auto del = std::make_shared<Node>();
                del->kind = Node::Kind::Delimited;
                del->leftDelim = ld;
                del->rightDelim = rd;
                del->a = inner;
                del->srcStart = atomStart;
                del->leftDelimEnd = ldEnd;
                del->rightDelimStart = rdStart;
                del->srcEnd = m_pos;
                return del;
            }
            if (cmd == QStringLiteral("begin")) {
                const QString env = readRawGroup().trimmed();
                NodePtr mat = parseMatrix(env);
                mat->srcStart = atomStart;
                mat->srcEnd = m_pos;
                return mat;
            }
            if (cmd == QStringLiteral("mathbb")) {
                const QString raw = readRawGroup().trimmed();
                QString mapped;
                for (QChar c : raw) {
                    if (c == QLatin1Char('R')) mapped += QStringLiteral("ℝ");
                    else if (c == QLatin1Char('N')) mapped += QStringLiteral("ℕ");
                    else if (c == QLatin1Char('Z')) mapped += QStringLiteral("ℤ");
                    else if (c == QLatin1Char('Q')) mapped += QStringLiteral("ℚ");
                    else if (c == QLatin1Char('C')) mapped += QStringLiteral("ℂ");
                    else mapped += c;
                }
                auto tn = std::make_shared<Node>();
                tn->kind = Node::Kind::Text;
                tn->text = mapped;
                tn->srcStart = atomStart;
                tn->srcEnd = m_pos;
                return tn;
            }
            if (cmd == QStringLiteral("mathbf") || cmd == QStringLiteral("boldsymbol") ||
                cmd == QStringLiteral("textbf") || cmd == QStringLiteral("bm")) {
                auto bn = std::make_shared<Node>();
                bn->kind = Node::Kind::Bold;
                bn->a = parseRequiredArg();
                bn->srcStart = atomStart;
                bn->srcEnd = m_pos;
                return bn;
            }
            if (cmd == QStringLiteral("text") || cmd == QStringLiteral("textrm") ||
                cmd == QStringLiteral("mathrm") ||
                cmd == QStringLiteral("mathit") || cmd == QStringLiteral("operatorname") ||
                cmd == QStringLiteral("mathcal")) {
                return parseRequiredArg();
            }
            if (cmd == QStringLiteral("color") || cmd == QStringLiteral("textcolor")) {
                const QString rawCol = readRawGroup().trimmed();
                QColor parsedCol(rawCol);
                if (!parsedCol.isValid()) {
                    const QString lc = rawCol.toLower();
                    if (lc == QStringLiteral("rojo") || lc == QStringLiteral("red")) parsedCol = QColor(220, 38, 38);
                    else if (lc == QStringLiteral("azul") || lc == QStringLiteral("blue")) parsedCol = QColor(37, 99, 235);
                    else if (lc == QStringLiteral("verde") || lc == QStringLiteral("green")) parsedCol = QColor(21, 128, 61);
                    else if (lc == QStringLiteral("naranja") || lc == QStringLiteral("orange")) parsedCol = QColor(234, 88, 12);
                    else if (lc == QStringLiteral("morado") || lc == QStringLiteral("purple")) parsedCol = QColor(126, 34, 206);
                    else if (lc == QStringLiteral("negro") || lc == QStringLiteral("black")) parsedCol = QColor(18, 22, 32);
                }
                auto cn = std::make_shared<Node>();
                cn->kind = Node::Kind::Color;
                cn->color = parsedCol;
                cn->a = parseRequiredArg();
                cn->srcStart = atomStart;
                cn->srcEnd = m_pos;
                return cn;
            }
            if (cmd == QStringLiteral("limits") || cmd == QStringLiteral("nolimits") ||
                cmd == QStringLiteral(",") || cmd == QStringLiteral(";") ||
                cmd == QStringLiteral("!") || cmd == QStringLiteral("quad") ||
                cmd == QStringLiteral("qquad") || cmd == QStringLiteral(" ")) {
                auto sp = std::make_shared<Node>();
                sp->kind = Node::Kind::Text;
                sp->text = (cmd == QStringLiteral("quad") || cmd == QStringLiteral("qquad")) ? QStringLiteral("  ") : QString();
                sp->srcStart = atomStart;
                sp->srcEnd = m_pos;
                return sp;
            }
            if (isNamedFunction(cmd)) {
                auto tn = std::make_shared<Node>();
                tn->kind = Node::Kind::Text;
                tn->text = cmd;
                tn->spacedOperator = true;
                tn->srcStart = atomStart;
                tn->srcEnd = m_pos;
                return tn;
            }
            const auto& symTbl = symbolTable();
            auto tn = std::make_shared<Node>();
            tn->kind = Node::Kind::Text;
            tn->text = symTbl.contains(cmd) ? symTbl.value(cmd) : cmd;
            static const QSet<QString> spacedSym = {
                QStringLiteral("pm"), QStringLiteral("mp"), QStringLiteral("times"), QStringLiteral("div"),
                QStringLiteral("cdot"), QStringLiteral("lt"), QStringLiteral("gt"),
                QStringLiteral("le"), QStringLiteral("leq"), QStringLiteral("ge"),
                QStringLiteral("geq"), QStringLiteral("ne"), QStringLiteral("neq"), QStringLiteral("approx"),
                QStringLiteral("equiv"), QStringLiteral("sim"), QStringLiteral("in"), QStringLiteral("notin"),
                QStringLiteral("subset"), QStringLiteral("subseteq"), QStringLiteral("cup"), QStringLiteral("cap"),
                QStringLiteral("to"), QStringLiteral("rightarrow"), QStringLiteral("leftarrow"),
                QStringLiteral("leftrightarrow"), QStringLiteral("Rightarrow"), QStringLiteral("implies"),
                QStringLiteral("iff"), QStringLiteral("mapsto"),
            };
            tn->spacedOperator = spacedSym.contains(cmd);
            tn->srcStart = atomStart;
            tn->srcEnd = m_pos;
            return tn;
        }

        // Plain characters / digits / variables / operators
        auto tn = std::make_shared<Node>();
        tn->kind = Node::Kind::Text;
        if (ch == QLatin1Char('+') || ch == QLatin1Char('-') || ch == QLatin1Char('=') ||
            ch == QLatin1Char('<') || ch == QLatin1Char('>') || ch == QLatin1Char(',') ||
            ch == QChar(0x00B1) /* ± */ || ch == QChar(0x00D7) /* × */ || ch == QChar(0x00F7) /* ÷ */ ||
            ch == QChar(0x00B7) /* · */ || ch == QChar(0x2264) /* ≤ */ || ch == QChar(0x2265) /* ≥ */ ||
            ch == QChar(0x2260) /* ≠ */ || ch == QChar(0x2248) /* ≈ */ || ch == QChar(0x2192) /* → */ ||
            ch == QChar(0x21D2) /* ⇒ */ || ch == QChar(0x21D4) /* ⇔ */ || ch == QChar(0x2208) /* ∈ */ ||
            ch == QChar(0x2209) /* ∉ */ || ch == QChar(0x22A5) /* ⊥ */ || ch == QChar(0x2225) /* ∥ */) {
            tn->text = QString(ch);
            tn->spacedOperator = true;
            ++m_pos;
            tn->srcStart = atomStart;
            tn->srcEnd = m_pos;
            return tn;
        }
        tn->text = m_src.mid(m_pos++, 1);
        tn->srcStart = atomStart;
        tn->srcEnd = m_pos;
        return tn;
    }

    NodePtr parseScriptAtom() {
        skipWs();
        const int wholeStart = m_pos;
        NodePtr base = parseAtom();
        if (!base) {
            return nullptr;
        }
        NodePtr sub;
        NodePtr sup;
        int subWStart = -1;
        int subWEnd = -1;
        int supWStart = -1;
        int supWEnd = -1;
        while (true) {
            skipWs();
            if (m_pos >= m_src.size()) {
                break;
            }
            if (m_src.at(m_pos) == QLatin1Char('_')) {
                subWStart = m_pos;
                ++m_pos;
                sub = parseRequiredArg();
                subWEnd = m_pos;
            } else if (m_src.at(m_pos) == QLatin1Char('^')) {
                supWStart = m_pos;
                ++m_pos;
                sup = parseRequiredArg();
                supWEnd = m_pos;
            } else {
                break;
            }
        }
        if (sub || sup) {
            if (base->kind == Node::Kind::BigOp) {
                base->b = sub;
                base->c = sup;
                base->subWrapStart = subWStart;
                base->subWrapEnd = subWEnd;
                base->supWrapStart = supWStart;
                base->supWrapEnd = supWEnd;
                base->srcStart = wholeStart;
                base->srcEnd = m_pos;
                return base;
            }
            auto sc = std::make_shared<Node>();
            sc->kind = Node::Kind::Script;
            sc->a = base;
            sc->b = sub;
            sc->c = sup;
            sc->subWrapStart = subWStart;
            sc->subWrapEnd = subWEnd;
            sc->supWrapStart = supWStart;
            sc->supWrapEnd = supWEnd;
            sc->srcStart = wholeStart;
            sc->srcEnd = m_pos;
            return sc;
        }
        return base;
    }

    bool atStopToken(const QStringList& stops) const {
        for (const QString& st : stops) {
            if (!st.isEmpty() && m_src.mid(m_pos).startsWith(st)) {
                return true;
            }
        }
        return false;
    }

    NodePtr parseUntil(const QStringList& stops) {
        auto row = std::make_shared<Node>();
        row->kind = Node::Kind::Row;
        const int rowStart = m_pos;
        while (m_pos < m_src.size()) {
            skipWs();
            if (m_pos >= m_src.size() || atStopToken(stops)) {
                break;
            }
            if (m_src.at(m_pos) == QLatin1Char('}') || m_src.at(m_pos) == QLatin1Char('&')) {
                break;
            }
            NodePtr child = parseScriptAtom();
            if (!child) {
                ++m_pos;
                continue;
            }
            if (child->kind == Node::Kind::Text && child->text.isEmpty() && !child->spacedOperator) {
                continue;
            }
            row->children.push_back(child);
        }
        row->srcStart = row->children.isEmpty() ? rowStart : row->children.first()->srcStart;
        row->srcEnd = row->children.isEmpty() ? m_pos : row->children.last()->srcEnd;
        if (row->children.size() == 1) {
            return row->children.first();
        }
        return row;
    }

    QString m_src;
    int m_pos = 0;
};

void measureNode(const NodePtr& node, const QString& family, double ptSize) {
    if (!node) {
        return;
    }
    const QFontMetricsF fm(makeFontPageCoords(family, ptSize), &dpi72Ref());
    const double xH = std::max(5.0, fm.xHeight());
    node->mathAxis = xH * 0.48;

    switch (node->kind) {
        case Node::Kind::Slot: {
            node->width = std::max(8.5, ptSize * 0.68);
            node->ascent = std::max(8.5, fm.capHeight() * 1.05);
            node->descent = std::max(1.5, ptSize * 0.14);
            return;
        }

        case Node::Kind::Caret: {
            node->width = std::max(2.0, ptSize * 0.14);
            node->ascent = std::max(8.0, fm.capHeight() * 1.02);
            node->descent = std::max(1.5, fm.descent() * 0.72);
            return;
        }

        case Node::Kind::Text: {
            if (node->text.isEmpty()) {
                node->width = 0.0;
                node->ascent = fm.ascent() * 0.6;
                node->descent = fm.descent() * 0.4;
                return;
            }
            double asc = 0.0;
            double desc = 0.0;
            double w = measureMixedTextWidth(node->text, family, ptSize, &asc, &desc);
            if (node->spacedOperator) {
                w += ptSize * 0.18;
            }
            node->width = w;
            node->ascent = std::max(fm.capHeight() * 1.10, asc * 0.85);
            node->descent = std::max(desc * 0.72, ptSize * 0.16);
            return;
        }

        case Node::Kind::Row: {
            double w = 0.0;
            double asc = fm.capHeight() * 0.9;
            double desc = fm.descent() * 0.6;
            for (int i = 0; i < node->children.size(); ++i) {
                const auto& ch = node->children[i];
                measureNode(ch, family, ptSize);
                if (i > 0) {
                    const auto& prev = node->children[i - 1];
                    if (ch->spacedOperator || prev->spacedOperator) {
                        w += ptSize * 0.12;
                    }
                }
                w += ch->width;
                asc = std::max(asc, ch->ascent);
                desc = std::max(desc, ch->descent);
            }
            node->width = w;
            node->ascent = asc;
            node->descent = desc;
            return;
        }

        case Node::Kind::Fraction: {
            const double childPt = std::max(6.5, ptSize * 0.78);
            measureNode(node->a, family, childPt);
            measureNode(node->b, family, childPt);
            const double gap = std::max(2.2, ptSize * 0.14);
            const double numH = node->a->ascent + node->a->descent;
            const double denH = node->b->ascent + node->b->descent;
            node->width = std::max(node->a->width, node->b->width) + ptSize * 0.36;
            node->ascent = node->mathAxis + gap + numH;
            node->descent = std::max(0.0, gap + denH - node->mathAxis);
            return;
        }

        case Node::Kind::Sqrt: {
            measureNode(node->a, family, ptSize);
            const double radAsc = node->a->ascent + std::max(3.0, ptSize * 0.22);
            const double radDesc = node->a->descent + 1.5;
            double hookW = std::max(8.0, ptSize * 0.62);
            if (node->b) {
                measureNode(node->b, family, std::max(5.5, ptSize * 0.55));
                hookW = std::max(hookW, node->b->width + ptSize * 0.35);
            }
            node->width = hookW + node->a->width + ptSize * 0.22;
            node->ascent = radAsc;
            node->descent = radDesc;
            return;
        }

        case Node::Kind::Script: {
            measureNode(node->a, family, ptSize);
            const double scrPt = std::max(5.5, ptSize * 0.64);
            double scrW = 0.0;
            double asc = node->a->ascent;
            double desc = node->a->descent;
            if (node->b) {
                measureNode(node->b, family, scrPt);
                scrW = std::max(scrW, node->b->width);
                desc = std::max(desc, ptSize * 0.24 + node->b->descent);
            }
            if (node->c) {
                measureNode(node->c, family, scrPt);
                scrW = std::max(scrW, node->c->width);
                const double supBaselineLift = std::max(node->a->ascent * 0.55, ptSize * 0.42);
                asc = std::max(asc, supBaselineLift + node->c->ascent);
            }
            node->width = node->a->width + scrW + 1.5;
            node->ascent = asc;
            node->descent = desc;
            return;
        }

        case Node::Kind::BigOp: {
            const double limPt = std::max(5.5, ptSize * 0.62);
            if (node->b) measureNode(node->b, family, limPt);
            if (node->c) measureNode(node->c, family, limPt);

            const bool isIntegral = node->op.endsWith(QStringLiteral("int"));
            const bool isLimText = (node->op == QStringLiteral("lim"));
            if (isIntegral) {
                const int intCount = (node->op == QStringLiteral("iiint")) ? 3 :
                                     (node->op == QStringLiteral("iint")) ? 2 : 1;
                const double symW = ptSize * (0.58 + (intCount - 1) * 0.38);
                const double symAsc = ptSize * 1.05;
                const double symDesc = ptSize * 0.58;
                double limW = 0.0;
                if (node->b) limW = std::max(limW, node->b->width);
                if (node->c) limW = std::max(limW, node->c->width);
                node->width = symW + limW + ptSize * 0.24;
                node->ascent = symAsc + (node->c ? node->c->ascent * 0.42 : 0.0);
                node->descent = symDesc + (node->b ? node->b->descent * 0.55 : 0.0);
            } else if (isLimText) {
                const double txtW = measureMixedTextWidth(QStringLiteral("lim"), family, ptSize);
                const double limW = node->b ? node->b->width : 0.0;
                node->width = std::max(txtW, limW) + ptSize * 0.22;
                node->ascent = fm.capHeight() * 1.15;
                node->descent = fm.descent() * 0.6 + (node->b ? node->b->ascent + node->b->descent + 2.0 : 0.0);
            } else {
                // \sum, \prod, \bigcup, \bigcap
                const double symW = ptSize * 0.92;
                double maxW = symW;
                if (node->b) maxW = std::max(maxW, node->b->width);
                if (node->c) maxW = std::max(maxW, node->c->width);
                node->width = maxW + ptSize * 0.24;
                node->ascent = ptSize * 0.88 + (node->c ? node->c->ascent + node->c->descent + 2.0 : 0.0);
                node->descent = ptSize * 0.36 + (node->b ? node->b->ascent + node->b->descent + 2.0 : 0.0);
            }
            return;
        }

        case Node::Kind::Accent: {
            measureNode(node->a, family, ptSize);
            const double extraTop = std::max(4.5, ptSize * 0.32);
            const double extraBot = (node->op == QStringLiteral("underline")) ? 4.0 : 0.0;
            node->width = std::max(node->a->width, ptSize * 0.35);
            node->ascent = node->a->ascent + extraTop;
            node->descent = node->a->descent + extraBot;
            return;
        }

        case Node::Kind::Delimited: {
            measureNode(node->a, family, ptSize);
            auto delimW = [&](const QString& d) {
                if (d.isEmpty() || d == QStringLiteral(".")) return 0.0;
                if (d == QStringLiteral("⟨") || d == QStringLiteral("⟩")) return std::max(5.5, ptSize * 0.42);
                return std::max(4.5, ptSize * 0.32);
            };
            node->width = node->a->width + delimW(node->leftDelim) + delimW(node->rightDelim);
            node->ascent = node->a->ascent + 1.5;
            node->descent = node->a->descent + 1.5;
            return;
        }

        case Node::Kind::Matrix: {
            const double cellPt = std::max(6.5, ptSize * 0.86);
            int maxCols = 0;
            for (const auto& row : node->grid) {
                maxCols = std::max(maxCols, static_cast<int>(row.size()));
            }
            QVector<double> colW(maxCols, 0.0);
            double totalH = 0.0;
            const double colGap = ptSize * 0.55;
            const double rowGap = ptSize * 0.30;
            for (int r = 0; r < node->grid.size(); ++r) {
                double rAsc = cellPt * 0.7;
                double rDesc = cellPt * 0.3;
                for (int c = 0; c < node->grid[r].size(); ++c) {
                    measureNode(node->grid[r][c], family, cellPt);
                    colW[c] = std::max(colW[c], node->grid[r][c]->width);
                    rAsc = std::max(rAsc, node->grid[r][c]->ascent);
                    rDesc = std::max(rDesc, node->grid[r][c]->descent);
                }
                totalH += rAsc + rDesc;
                if (r + 1 < node->grid.size()) totalH += rowGap;
            }
            double innerW = 0.0;
            for (int c = 0; c < maxCols; ++c) {
                innerW += colW[c];
                if (c + 1 < maxCols) innerW += colGap;
            }
            const double delimW = std::max(5.0, ptSize * 0.38);
            double w = innerW;
            if (!node->leftDelim.isEmpty() && node->leftDelim != QStringLiteral(".")) w += delimW;
            if (!node->rightDelim.isEmpty() && node->rightDelim != QStringLiteral(".")) w += delimW;
            node->width = w;
            node->ascent = node->mathAxis + totalH * 0.5 + 2.0;
            node->descent = std::max(0.0, totalH * 0.5 - node->mathAxis + 2.0);
            return;
        }

        case Node::Kind::Color: {
            measureNode(node->a, family, ptSize);
            node->width = node->a->width;
            node->ascent = node->a->ascent;
            node->descent = node->a->descent;
            return;
        }

        case Node::Kind::Bold: {
            ScopedMathBold guard(true);
            measureNode(node->a, family, ptSize);
            node->width = node->a->width;
            node->ascent = node->a->ascent;
            node->descent = node->a->descent;
            return;
        }
    }
}

void drawDelimiter(QPainter& p, const QString& d, double x, double topY, double botY, double ptSize) {
    if (d.isEmpty() || d == QStringLiteral(".")) {
        return;
    }
    const double h = std::max(8.0, botY - topY);
    const double w = std::max(4.0, ptSize * 0.28);
    const double midY = 0.5 * (topY + botY);
    const double strokeW = std::clamp(ptSize * 0.075, 0.85, 2.2);

    p.save();
    QPen pen = p.pen();
    pen.setWidthF(strokeW);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    if (d == QStringLiteral("(")) {
        QPainterPath path;
        path.moveTo(x + w * 0.85, topY);
        path.quadTo(x + w * 0.05, midY, x + w * 0.85, botY);
        p.drawPath(path);
    } else if (d == QStringLiteral(")")) {
        QPainterPath path;
        path.moveTo(x + w * 0.15, topY);
        path.quadTo(x + w * 0.95, midY, x + w * 0.15, botY);
        p.drawPath(path);
    } else if (d == QStringLiteral("[")) {
        QPainterPath path;
        path.moveTo(x + w * 0.85, topY);
        path.lineTo(x + w * 0.25, topY);
        path.lineTo(x + w * 0.25, botY);
        path.lineTo(x + w * 0.85, botY);
        p.drawPath(path);
    } else if (d == QStringLiteral("]")) {
        QPainterPath path;
        path.moveTo(x + w * 0.15, topY);
        path.lineTo(x + w * 0.75, topY);
        path.lineTo(x + w * 0.75, botY);
        path.lineTo(x + w * 0.15, botY);
        p.drawPath(path);
    } else if (d == QStringLiteral("{")) {
        QPainterPath path;
        path.moveTo(x + w * 0.90, topY);
        path.quadTo(x + w * 0.45, topY, x + w * 0.45, midY - h * 0.08);
        path.lineTo(x + w * 0.10, midY);
        path.lineTo(x + w * 0.45, midY + h * 0.08);
        path.quadTo(x + w * 0.45, botY, x + w * 0.90, botY);
        p.drawPath(path);
    } else if (d == QStringLiteral("}")) {
        QPainterPath path;
        path.moveTo(x + w * 0.10, topY);
        path.quadTo(x + w * 0.55, topY, x + w * 0.55, midY - h * 0.08);
        path.lineTo(x + w * 0.90, midY);
        path.lineTo(x + w * 0.55, midY + h * 0.08);
        path.quadTo(x + w * 0.55, botY, x + w * 0.10, botY);
        p.drawPath(path);
    } else if (d == QStringLiteral("|")) {
        p.drawLine(QPointF(x + w * 0.5, topY), QPointF(x + w * 0.5, botY));
    } else if (d == QStringLiteral("‖")) {
        p.drawLine(QPointF(x + w * 0.3, topY), QPointF(x + w * 0.3, botY));
        p.drawLine(QPointF(x + w * 0.7, topY), QPointF(x + w * 0.7, botY));
    } else if (d == QStringLiteral("⟨") || d == QStringLiteral("⟩")) {
        const double angW = std::max(5.5, ptSize * 0.42);
        QPainterPath path;
        if (d == QStringLiteral("⟨")) {
            path.moveTo(x + angW * 0.88, topY);
            path.lineTo(x + angW * 0.12, midY);
            path.lineTo(x + angW * 0.88, botY);
        } else {
            path.moveTo(x + angW * 0.12, topY);
            path.lineTo(x + angW * 0.88, midY);
            path.lineTo(x + angW * 0.12, botY);
        }
        p.drawPath(path);
    }
    p.restore();
}

void drawIntegralGlyph(QPainter& p, double cx, double topY, double botY, double ptSize, bool loop) {
    const double h = std::max(14.0, botY - topY);
    const double w = ptSize * 0.34;
    const double strokeW = std::clamp(ptSize * 0.085, 1.0, 2.5);
    p.save();
    QPen pen = p.pen();
    pen.setWidthF(strokeW);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    QPainterPath path;
    path.moveTo(cx + w * 0.65, topY + h * 0.06);
    path.cubicTo(cx + w * 0.15, topY - h * 0.03, cx + w * 0.02, topY + h * 0.25, cx, topY + h * 0.50);
    path.cubicTo(cx - w * 0.02, botY - h * 0.25, cx - w * 0.15, botY + h * 0.03, cx - w * 0.65, botY - h * 0.06);
    p.drawPath(path);

    // Small terminal hooks for classic integral elegance
    p.setBrush(pen.color());
    p.drawEllipse(QPointF(cx + w * 0.68, topY + h * 0.06), strokeW * 0.75, strokeW * 0.75);
    p.drawEllipse(QPointF(cx - w * 0.68, botY - h * 0.06), strokeW * 0.75, strokeW * 0.75);
    if (loop) {
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(cx, 0.5 * (topY + botY)), w * 0.55, w * 0.55);
    }
    p.restore();
}

void drawNode(QPainter& p, const NodePtr& node, const QString& family, double ptSize, double leftX, double baselineY, bool showSlots) {
    if (!node) {
        return;
    }
    const double penW = std::clamp(ptSize * 0.075, 0.85, 2.2);

    switch (node->kind) {
        case Node::Kind::Text: {
            if (!node->text.isEmpty()) {
                const double xOff = node->spacedOperator ? ptSize * 0.09 : 0.0;
                drawMixedText(p, QPointF(leftX + xOff, baselineY), node->text, family, ptSize);
            }
            return;
        }

        case Node::Kind::Slot: {
            if (showSlots) {
                p.save();
                if (node->isActiveSlot) {
                    const QColor activeBlue(37, 99, 235);
                    QColor fill = activeBlue;
                    fill.setAlpha(58);
                    QPen boxPen(activeBlue, std::max(1.3, ptSize * 0.09), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                    p.setPen(boxPen);
                    p.setBrush(fill);
                    const QRectF box(leftX + 0.8,
                                     baselineY - node->ascent + 0.8,
                                     std::max(6.5, node->width - 1.6),
                                     std::max(6.5, node->ascent + node->descent * 0.4 - 1.6));
                    p.drawRoundedRect(box, 2.4, 2.4);
                } else {
                    QColor c = p.pen().color();
                    QColor fill = c;
                    fill.setAlpha(20);
                    QColor stroke = c;
                    stroke.setAlpha(165);
                    QPen boxPen(stroke, std::max(0.85, ptSize * 0.065), Qt::DashLine, Qt::RoundCap, Qt::RoundJoin);
                    p.setPen(boxPen);
                    p.setBrush(fill);
                    const QRectF box(leftX + 1.0,
                                     baselineY - node->ascent + 1.0,
                                     std::max(6.0, node->width - 2.0),
                                     std::max(6.0, node->ascent + node->descent * 0.4 - 2.0));
                    p.drawRoundedRect(box, 2.2, 2.2);
                }
                p.restore();
            }
            return;
        }

        case Node::Kind::Caret: {
            if (showSlots) {
                p.save();
                const QColor caretCol(37, 99, 235);
                const double cx = leftX + node->width * 0.5;
                const double topY = baselineY - node->ascent * 0.96;
                const double botY = baselineY + node->descent * 0.88;
                const double bw = std::clamp(ptSize * 0.11, 1.3, 2.4);
                QColor halo = caretCol;
                halo.setAlpha(50);
                p.setPen(Qt::NoPen);
                p.setBrush(halo);
                p.drawRoundedRect(QRectF(cx - bw * 1.4, topY, bw * 2.8, botY - topY), 1.5, 1.5);
                p.setPen(QPen(caretCol, bw, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(QPointF(cx, topY), QPointF(cx, botY));
                const double serifW = std::clamp(ptSize * 0.15, 1.6, 3.0);
                p.drawLine(QPointF(cx - serifW, topY), QPointF(cx + serifW, topY));
                p.drawLine(QPointF(cx - serifW, botY), QPointF(cx + serifW, botY));
                p.restore();
            }
            return;
        }

        case Node::Kind::Row: {
            double x = leftX;
            for (int i = 0; i < node->children.size(); ++i) {
                const auto& ch = node->children[i];
                if (i > 0 && (ch->spacedOperator || node->children[i - 1]->spacedOperator)) {
                    x += ptSize * 0.12;
                }
                drawNode(p, ch, family, ptSize, x, baselineY, showSlots);
                x += ch->width;
            }
            return;
        }

        case Node::Kind::Fraction: {
            const double childPt = std::max(6.5, ptSize * 0.78);
            const double barY = baselineY - node->mathAxis;
            const double gap = std::max(2.2, ptSize * 0.14);

            const double numBaseY = barY - gap - node->a->descent;
            const double denBaseY = barY + gap + node->b->ascent;
            const double numX = leftX + 0.5 * (node->width - node->a->width);
            const double denX = leftX + 0.5 * (node->width - node->b->width);

            drawNode(p, node->a, family, childPt, numX, numBaseY, showSlots);
            p.save();
            QPen barPen = p.pen();
            barPen.setWidthF(std::max(0.9, penW));
            barPen.setCapStyle(Qt::RoundCap);
            p.setPen(barPen);
            p.drawLine(QPointF(leftX + ptSize * 0.08, barY), QPointF(leftX + node->width - ptSize * 0.08, barY));
            p.restore();
            drawNode(p, node->b, family, childPt, denX, denBaseY, showSlots);
            return;
        }

        case Node::Kind::Sqrt: {
            const double topY = baselineY - node->ascent;
            const double botY = baselineY + node->descent;
            double hookW = std::max(8.0, ptSize * 0.62);
            if (node->b) {
                hookW = std::max(hookW, node->b->width + ptSize * 0.35);
                const double idxPt = std::max(5.5, ptSize * 0.55);
                drawNode(p, node->b, family, idxPt, leftX + 1.0, baselineY - node->mathAxis * 1.15, showSlots);
            }
            const double radStartX = leftX + hookW - ptSize * 0.12;
            p.save();
            QPen pen = p.pen();
            pen.setWidthF(penW);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            QPainterPath path;
            path.moveTo(leftX + hookW * 0.15, baselineY - node->mathAxis * 0.5);
            path.lineTo(leftX + hookW * 0.42, botY - 1.5);
            path.lineTo(radStartX, topY + 1.0);
            path.lineTo(leftX + node->width - 1.0, topY + 1.0);
            p.drawPath(path);
            p.restore();
            drawNode(p, node->a, family, ptSize, radStartX + ptSize * 0.12, baselineY, showSlots);
            return;
        }

        case Node::Kind::Script: {
            drawNode(p, node->a, family, ptSize, leftX, baselineY, showSlots);
            const double scrPt = std::max(5.5, ptSize * 0.64);
            const double scrX = leftX + node->a->width + 1.0;
            if (node->b) {
                drawNode(p, node->b, family, scrPt, scrX, baselineY + ptSize * 0.24, showSlots);
            }
            if (node->c) {
                const double lift = std::max(node->a->ascent * 0.55, ptSize * 0.42);
                drawNode(p, node->c, family, scrPt, scrX, baselineY - lift, showSlots);
            }
            return;
        }

        case Node::Kind::BigOp: {
            const double limPt = std::max(5.5, ptSize * 0.62);
            const bool isIntegral = node->op.endsWith(QStringLiteral("int"));
            const bool isLimText = (node->op == QStringLiteral("lim"));
            if (isIntegral) {
                const int intCount = (node->op == QStringLiteral("iiint")) ? 3 :
                                     (node->op == QStringLiteral("iint")) ? 2 : 1;
                const double topY = baselineY - ptSize * 1.02;
                const double botY = baselineY + ptSize * 0.54;
                const double spacing = ptSize * 0.36;
                const double firstCx = leftX + ptSize * 0.30;
                for (int k = 0; k < intCount; ++k) {
                    drawIntegralGlyph(p, firstCx + k * spacing, topY, botY, ptSize,
                                      node->op == QStringLiteral("oint"));
                }
                const double symRight = leftX + ptSize * (0.58 + (intCount - 1) * 0.38);
                if (node->c) {
                    drawNode(p, node->c, family, limPt, symRight + 1.5, topY + node->c->ascent * 0.55, showSlots);
                }
                if (node->b) {
                    drawNode(p, node->b, family, limPt, symRight - 1.5, botY + node->b->ascent * 0.45, showSlots);
                }
            } else if (isLimText) {
                const double txtW = measureMixedTextWidth(QStringLiteral("lim"), family, ptSize);
                drawMixedText(p, QPointF(leftX + 0.5 * (node->width - txtW), baselineY),
                              QStringLiteral("lim"), family, ptSize);
                if (node->b) {
                    const double limX = leftX + 0.5 * (node->width - node->b->width);
                    const double limBase = baselineY + ptSize * 0.25 + node->b->ascent;
                    drawNode(p, node->b, family, limPt, limX, limBase, showSlots);
                }
            } else {
                // \sum, \prod, \bigcup, \bigcap
                const double cx = leftX + node->width * 0.5;
                const double topY = baselineY - ptSize * 0.85;
                const double botY = baselineY + ptSize * 0.32;
                const double halfW = ptSize * 0.38;
                p.save();
                QPen pen = p.pen();
                pen.setWidthF(penW * 1.15);
                pen.setCapStyle(Qt::RoundCap);
                pen.setJoinStyle(Qt::RoundJoin);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                if (node->op == QStringLiteral("prod") || node->op == QStringLiteral("coprod")) {
                    const double barY = (node->op == QStringLiteral("prod")) ? topY : botY;
                    p.drawLine(QPointF(cx - halfW, barY), QPointF(cx + halfW, barY));
                    p.drawLine(QPointF(cx - halfW * 0.62, topY), QPointF(cx - halfW * 0.62, botY));
                    p.drawLine(QPointF(cx + halfW * 0.62, topY), QPointF(cx + halfW * 0.62, botY));
                } else if (node->op == QStringLiteral("bigcup") || node->op == QStringLiteral("bigcap")) {
                    drawMixedText(p, QPointF(cx - ptSize * 0.36, baselineY + ptSize * 0.12),
                                  node->op == QStringLiteral("bigcup") ? QStringLiteral("⋃") : QStringLiteral("⋂"),
                                  QStringLiteral("DejaVu Sans"), ptSize * 1.25);
                } else {
                    // Classic vector Sigma
                    QPainterPath sig;
                    sig.moveTo(cx + halfW, topY + 2.0);
                    sig.lineTo(cx + halfW, topY);
                    sig.lineTo(cx - halfW, topY);
                    sig.lineTo(cx + halfW * 0.08, 0.5 * (topY + botY));
                    sig.lineTo(cx - halfW, botY);
                    sig.lineTo(cx + halfW, botY);
                    sig.lineTo(cx + halfW, botY - 2.0);
                    p.drawPath(sig);
                }
                p.restore();
                if (node->c) {
                    drawNode(p, node->c, family, limPt, cx - node->c->width * 0.5, topY - node->c->descent - 2.0, showSlots);
                }
                if (node->b) {
                    drawNode(p, node->b, family, limPt, cx - node->b->width * 0.5, botY + node->b->ascent + 2.0, showSlots);
                }
            }
            return;
        }

        case Node::Kind::Accent: {
            const double bodyX = leftX + 0.5 * (node->width - node->a->width);
            drawNode(p, node->a, family, ptSize, bodyX, baselineY, showSlots);
            const double yAcc = baselineY - node->a->ascent * 0.86 - std::max(2.0, ptSize * 0.10);
            const double x0 = leftX + 1.0;
            const double x1 = leftX + node->width - 1.0;
            const double cx = 0.5 * (x0 + x1);
            p.save();
            QPen pen = p.pen();
            pen.setWidthF(std::max(0.85, penW * 0.9));
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            p.setPen(pen);
            if (node->op == QStringLiteral("vec")) {
                p.drawLine(QPointF(x0, yAcc), QPointF(x1, yAcc));
                p.drawLine(QPointF(x1 - 3.0, yAcc - 2.2), QPointF(x1, yAcc));
                p.drawLine(QPointF(x1 - 3.0, yAcc + 2.2), QPointF(x1, yAcc));
            } else if (node->op == QStringLiteral("hat") || node->op == QStringLiteral("widehat")) {
                p.drawLine(QPointF(x0, yAcc + 1.5), QPointF(cx, yAcc - 2.5));
                p.drawLine(QPointF(cx, yAcc - 2.5), QPointF(x1, yAcc + 1.5));
            } else if (node->op == QStringLiteral("bar") || node->op == QStringLiteral("overline")) {
                p.drawLine(QPointF(x0, yAcc), QPointF(x1, yAcc));
            } else if (node->op == QStringLiteral("underline")) {
                const double yUnd = baselineY + node->a->descent + 1.5;
                p.drawLine(QPointF(x0, yUnd), QPointF(x1, yUnd));
            } else if (node->op == QStringLiteral("dot")) {
                p.setBrush(pen.color());
                p.drawEllipse(QPointF(cx, yAcc), 1.1, 1.1);
            } else if (node->op == QStringLiteral("ddot")) {
                p.setBrush(pen.color());
                p.drawEllipse(QPointF(cx - 2.2, yAcc), 1.0, 1.0);
                p.drawEllipse(QPointF(cx + 2.2, yAcc), 1.0, 1.0);
            } else {
                QPainterPath til;
                til.moveTo(x0, yAcc + 1.0);
                til.cubicTo(cx - 1.5, yAcc - 2.5, cx + 1.5, yAcc + 2.5, x1, yAcc - 1.0);
                p.drawPath(til);
            }
            p.restore();
            return;
        }

        case Node::Kind::Delimited: {
            auto delimW = [&](const QString& d) {
                if (d.isEmpty() || d == QStringLiteral(".")) return 0.0;
                if (d == QStringLiteral("⟨") || d == QStringLiteral("⟩")) return std::max(5.5, ptSize * 0.42);
                return std::max(4.5, ptSize * 0.32);
            };
            const double leftW = delimW(node->leftDelim);
            const double topY = baselineY - node->ascent + 1.0;
            const double botY = baselineY + node->descent - 1.0;
            double curX = leftX;
            if (leftW > 0.0) {
                drawDelimiter(p, node->leftDelim, curX, topY, botY, ptSize);
                curX += leftW;
            }
            drawNode(p, node->a, family, ptSize, curX, baselineY, showSlots);
            curX += node->a->width;
            if (delimW(node->rightDelim) > 0.0) {
                drawDelimiter(p, node->rightDelim, curX, topY, botY, ptSize);
            }
            return;
        }

        case Node::Kind::Matrix: {
            const double cellPt = std::max(6.5, ptSize * 0.86);
            int maxCols = 0;
            for (const auto& row : node->grid) {
                maxCols = std::max(maxCols, static_cast<int>(row.size()));
            }
            QVector<double> colW(maxCols, 0.0);
            QVector<double> rowAsc(node->grid.size(), cellPt * 0.7);
            QVector<double> rowDesc(node->grid.size(), cellPt * 0.3);
            for (int r = 0; r < node->grid.size(); ++r) {
                for (int c = 0; c < node->grid[r].size(); ++c) {
                    colW[c] = std::max(colW[c], node->grid[r][c]->width);
                    rowAsc[r] = std::max(rowAsc[r], node->grid[r][c]->ascent);
                    rowDesc[r] = std::max(rowDesc[r], node->grid[r][c]->descent);
                }
            }
            const double colGap = ptSize * 0.55;
            const double rowGap = ptSize * 0.30;
            const double delimW = std::max(5.0, ptSize * 0.38);
            const double topY = baselineY - node->ascent + 1.5;
            const double botY = baselineY + node->descent - 1.5;

            double curX = leftX;
            if (!node->leftDelim.isEmpty() && node->leftDelim != QStringLiteral(".")) {
                drawDelimiter(p, node->leftDelim, curX, topY, botY, ptSize);
                curX += delimW;
            }
            double curY = topY + 2.0;
            for (int r = 0; r < node->grid.size(); ++r) {
                const double rBaseY = curY + rowAsc[r];
                double cellX = curX;
                for (int c = 0; c < node->grid[r].size(); ++c) {
                    const auto& cell = node->grid[r][c];
                    drawNode(p, cell, family, cellPt, cellX + 0.5 * (colW[c] - cell->width), rBaseY, showSlots);
                    cellX += colW[c] + colGap;
                }
                curY += rowAsc[r] + rowDesc[r] + rowGap;
            }
            if (!node->rightDelim.isEmpty() && node->rightDelim != QStringLiteral(".")) {
                drawDelimiter(p, node->rightDelim, leftX + node->width - delimW, topY, botY, ptSize);
            }
            return;
        }

        case Node::Kind::Color: {
            p.save();
            if (node->color.isValid()) {
                QPen cpen = p.pen();
                cpen.setColor(node->color);
                p.setPen(cpen);
            }
            drawNode(p, node->a, family, ptSize, leftX, baselineY, showSlots);
            p.restore();
            return;
        }

        case Node::Kind::Bold: {
            ScopedMathBold guard(true);
            drawNode(p, node->a, family, ptSize, leftX, baselineY, showSlots);
            return;
        }
    }
}

void collectTargets(const NodePtr& node,
                    double leftX,
                    double baselineY,
                    double ptSize,
                    QVector<MathSlotTarget>& out,
                    int wrapStart = -1,
                    int wrapEnd = -1) {
    if (!node) {
        return;
    }

    switch (node->kind) {
        case Node::Kind::Text: {
            if (!node->text.isEmpty() && node->srcEnd > node->srcStart) {
                MathSlotTarget t;
                t.rect = QRectF(leftX, baselineY - node->ascent,
                                std::max(6.0, node->width),
                                std::max(8.0, node->ascent + node->descent));
                t.srcStart = node->srcStart;
                t.srcEnd = node->srcEnd;
                t.isSlot = false;
                t.removeWrapperStart = wrapStart;
                t.removeWrapperEnd = wrapEnd;
                out.push_back(t);
            }
            return;
        }

        case Node::Kind::Slot: {
            if (node->srcEnd > node->srcStart) {
                MathSlotTarget t;
                t.rect = QRectF(leftX, baselineY - node->ascent,
                                std::max(8.5, node->width),
                                std::max(8.5, node->ascent + node->descent));
                t.srcStart = node->srcStart;
                t.srcEnd = node->srcEnd;
                t.isSlot = true;
                t.removeWrapperStart = wrapStart;
                t.removeWrapperEnd = wrapEnd;
                out.push_back(t);
            }
            return;
        }

        case Node::Kind::Caret:
            return;

        case Node::Kind::Row: {
            double x = leftX;
            const bool forwardWrap = (node->children.size() == 1);
            for (int i = 0; i < node->children.size(); ++i) {
                const auto& ch = node->children[i];
                if (i > 0 && (ch->spacedOperator || node->children[i - 1]->spacedOperator)) {
                    x += ptSize * 0.12;
                }
                collectTargets(ch, x, baselineY, ptSize, out,
                               forwardWrap ? wrapStart : -1,
                               forwardWrap ? wrapEnd : -1);
                x += ch->width;
            }
            return;
        }

        case Node::Kind::Fraction: {
            const double childPt = std::max(6.5, ptSize * 0.78);
            const double barY = baselineY - node->mathAxis;
            const double gap = std::max(2.2, ptSize * 0.14);
            const double numBaseY = barY - gap - node->a->descent;
            const double denBaseY = barY + gap + node->b->ascent;
            const double numX = leftX + 0.5 * (node->width - node->a->width);
            const double denX = leftX + 0.5 * (node->width - node->b->width);
            collectTargets(node->a, numX, numBaseY, childPt, out);
            collectTargets(node->b, denX, denBaseY, childPt, out);
            if (node->srcEnd > node->srcStart) {
                MathSlotTarget bar;
                bar.rect = QRectF(leftX + ptSize * 0.08, barY - 2.0,
                                  std::max(8.0, node->width - ptSize * 0.16), 4.0);
                bar.srcStart = node->srcStart;
                bar.srcEnd = node->srcEnd;
                bar.isMainOperator = true;
                out.push_back(bar);
            }
            return;
        }

        case Node::Kind::Sqrt: {
            double hookW = std::max(8.0, ptSize * 0.62);
            if (node->b) {
                hookW = std::max(hookW, node->b->width + ptSize * 0.35);
                const double idxPt = std::max(5.5, ptSize * 0.55);
                collectTargets(node->b, leftX + 1.0, baselineY - node->mathAxis * 1.15, idxPt, out);
            }
            const double radStartX = leftX + hookW - ptSize * 0.12;
            collectTargets(node->a, radStartX + ptSize * 0.12, baselineY, ptSize, out);
            if (node->srcEnd > node->srcStart) {
                MathSlotTarget rad;
                rad.rect = QRectF(leftX, baselineY - node->ascent,
                                  std::max(6.0, hookW * 0.8),
                                  std::max(10.0, node->ascent + node->descent));
                rad.srcStart = node->srcStart;
                rad.srcEnd = node->srcEnd;
                rad.isMainOperator = true;
                out.push_back(rad);
            }
            return;
        }

        case Node::Kind::Script: {
            collectTargets(node->a, leftX, baselineY, ptSize, out);
            const double scrPt = std::max(5.5, ptSize * 0.64);
            const double scrX = leftX + node->a->width + 1.0;
            if (node->b) {
                collectTargets(node->b, scrX, baselineY + ptSize * 0.24, scrPt, out,
                               node->subWrapStart, node->subWrapEnd);
            }
            if (node->c) {
                const double lift = std::max(node->a->ascent * 0.55, ptSize * 0.42);
                collectTargets(node->c, scrX, baselineY - lift, scrPt, out,
                               node->supWrapStart, node->supWrapEnd);
            }
            return;
        }

        case Node::Kind::BigOp: {
            const double limPt = std::max(5.5, ptSize * 0.62);
            const bool isIntegral = node->op.endsWith(QStringLiteral("int"));
            const bool isLimText = (node->op == QStringLiteral("lim"));
            QRectF opRect;
            if (isIntegral) {
                const int intCount = (node->op == QStringLiteral("iiint")) ? 3 :
                                     (node->op == QStringLiteral("iint")) ? 2 : 1;
                const double topY = baselineY - ptSize * 1.02;
                const double botY = baselineY + ptSize * 0.54;
                const double symW = ptSize * (0.58 + (intCount - 1) * 0.38);
                const double symRight = leftX + symW;
                opRect = QRectF(leftX, topY, symW, botY - topY);
                if (node->c) {
                    collectTargets(node->c, symRight + 1.5, topY + node->c->ascent * 0.55, limPt, out,
                                   node->supWrapStart, node->supWrapEnd);
                }
                if (node->b) {
                    collectTargets(node->b, symRight - 1.5, botY + node->b->ascent * 0.45, limPt, out,
                                   node->subWrapStart, node->subWrapEnd);
                }
            } else if (isLimText) {
                opRect = QRectF(leftX, baselineY - node->ascent, node->width, node->ascent + ptSize * 0.2);
                if (node->b) {
                    const double limX = leftX + 0.5 * (node->width - node->b->width);
                    const double limBase = baselineY + ptSize * 0.25 + node->b->ascent;
                    collectTargets(node->b, limX, limBase, limPt, out,
                                   node->subWrapStart, node->subWrapEnd);
                }
            } else {
                const double cx = leftX + node->width * 0.5;
                const double topY = baselineY - ptSize * 0.85;
                const double botY = baselineY + ptSize * 0.32;
                const double halfW = ptSize * 0.38;
                opRect = QRectF(cx - halfW, topY, halfW * 2.0, botY - topY);
                if (node->c) {
                    collectTargets(node->c, cx - node->c->width * 0.5, topY - node->c->descent - 2.0, limPt, out,
                                   node->supWrapStart, node->supWrapEnd);
                }
                if (node->b) {
                    collectTargets(node->b, cx - node->b->width * 0.5, botY + node->b->ascent + 2.0, limPt, out,
                                   node->subWrapStart, node->subWrapEnd);
                }
            }
            if (node->srcEnd > node->srcStart && !opRect.isEmpty()) {
                MathSlotTarget opTarget;
                opTarget.rect = opRect;
                opTarget.srcStart = node->srcStart;
                opTarget.srcEnd = node->srcEnd;
                opTarget.isMainOperator = true;
                out.push_back(opTarget);
            }
            return;
        }

        case Node::Kind::Accent: {
            const double bodyX = leftX + 0.5 * (node->width - node->a->width);
            collectTargets(node->a, bodyX, baselineY, ptSize, out);
            return;
        }

        case Node::Kind::Delimited: {
            auto delimW = [&](const QString& d) {
                if (d.isEmpty() || d == QStringLiteral(".")) return 0.0;
                if (d == QStringLiteral("⟨") || d == QStringLiteral("⟩")) return std::max(5.5, ptSize * 0.42);
                return std::max(4.5, ptSize * 0.32);
            };
            const double leftW = delimW(node->leftDelim);
            const double rightW = delimW(node->rightDelim);
            const double topY = baselineY - node->ascent + 1.0;
            const double h = std::max(8.0, node->ascent + node->descent - 2.0);
            if (leftW > 0.0 && node->leftDelimEnd > node->srcStart) {
                MathSlotTarget lt;
                lt.rect = QRectF(leftX, topY, leftW, h);
                lt.srcStart = node->srcStart;
                lt.srcEnd = node->leftDelimEnd;
                lt.isSlot = false;
                lt.removeWrapperStart = wrapStart;
                lt.removeWrapperEnd = wrapEnd;
                out.push_back(lt);
            }
            collectTargets(node->a, leftX + leftW, baselineY, ptSize, out);
            if (rightW > 0.0 && node->rightDelimStart >= 0 && node->srcEnd > node->rightDelimStart) {
                MathSlotTarget rt;
                rt.rect = QRectF(leftX + leftW + node->a->width, topY, rightW, h);
                rt.srcStart = node->rightDelimStart;
                rt.srcEnd = node->srcEnd;
                rt.isSlot = false;
                rt.removeWrapperStart = wrapStart;
                rt.removeWrapperEnd = wrapEnd;
                out.push_back(rt);
            }
            return;
        }

        case Node::Kind::Matrix: {
            const double cellPt = std::max(6.5, ptSize * 0.86);
            int maxCols = 0;
            for (const auto& row : node->grid) {
                maxCols = std::max(maxCols, static_cast<int>(row.size()));
            }
            QVector<double> colW(maxCols, 0.0);
            QVector<double> rowAsc(node->grid.size(), cellPt * 0.7);
            QVector<double> rowDesc(node->grid.size(), cellPt * 0.3);
            for (int r = 0; r < node->grid.size(); ++r) {
                for (int c = 0; c < node->grid[r].size(); ++c) {
                    colW[c] = std::max(colW[c], node->grid[r][c]->width);
                    rowAsc[r] = std::max(rowAsc[r], node->grid[r][c]->ascent);
                    rowDesc[r] = std::max(rowDesc[r], node->grid[r][c]->descent);
                }
            }
            const double colGap = ptSize * 0.55;
            const double rowGap = ptSize * 0.30;
            const double delimW = std::max(5.0, ptSize * 0.38);
            const double topY = baselineY - node->ascent + 1.5;

            double curX = leftX;
            if (!node->leftDelim.isEmpty() && node->leftDelim != QStringLiteral(".")) {
                curX += delimW;
            }
            double curY = topY + 2.0;
            for (int r = 0; r < node->grid.size(); ++r) {
                const double rBaseY = curY + rowAsc[r];
                double cellX = curX;
                for (int c = 0; c < node->grid[r].size(); ++c) {
                    const auto& cell = node->grid[r][c];
                    collectTargets(cell, cellX + 0.5 * (colW[c] - cell->width), rBaseY, cellPt, out);
                    cellX += colW[c] + colGap;
                }
                curY += rowAsc[r] + rowDesc[r] + rowGap;
            }
            return;
        }

        case Node::Kind::Color: {
            collectTargets(node->a, leftX, baselineY, ptSize, out);
            return;
        }

        case Node::Kind::Bold: {
            ScopedMathBold guard(true);
            collectTargets(node->a, leftX, baselineY, ptSize, out);
            return;
        }
    }
}

bool rectHitsCircle(const QRectF& rect, QPointF center, double radius) {
    const double cx = std::clamp(center.x(), rect.left(), rect.right());
    const double cy = std::clamp(center.y(), rect.top(), rect.bottom());
    const double dx = center.x() - cx;
    const double dy = center.y() - cy;
    return (dx * dx + dy * dy) <= (radius * radius + 1e-6);
}

bool readBalancedBraces(const QString& s, int pos, int& outEnd, QString& outInner) {
    while (pos < s.size() && s.at(pos).isSpace()) {
        ++pos;
    }
    if (pos >= s.size()) {
        return false;
    }
    if (s.at(pos) != QLatin1Char('{')) {
        outInner = s.mid(pos, 1);
        outEnd = pos + 1;
        return true;
    }
    int depth = 1;
    int startInner = pos + 1;
    int i = startInner;
    while (i < s.size() && depth > 0) {
        if (s.at(i) == QLatin1Char('{')) ++depth;
        else if (s.at(i) == QLatin1Char('}')) --depth;
        if (depth > 0) ++i;
    }
    outInner = s.mid(startInner, i - startInner);
    outEnd = (i < s.size() && s.at(i) == QLatin1Char('}')) ? (i + 1) : i;
    return true;
}

void unwrapEmptyFractions(QString& s) {
    for (int pass = 0; pass < 6; ++pass) {
        bool changed = false;
        static const QRegularExpression reFrac(QStringLiteral("\\\\(?:dfrac|tfrac|frac)(?![a-zA-Z])"));
        auto it = reFrac.globalMatch(s);
        if (!it.hasNext()) {
            break;
        }
        QRegularExpressionMatch m = it.next();
        const int cmdStart = m.capturedStart();
        int end1 = m.capturedEnd();
        QString arg1;
        if (!readBalancedBraces(s, end1, end1, arg1)) {
            break;
        }
        int end2 = end1;
        QString arg2;
        if (!readBalancedBraces(s, end2, end2, arg2)) {
            break;
        }
        const bool e1 = arg1.trimmed().isEmpty();
        const bool e2 = arg2.trimmed().isEmpty();
        if (e1 && e2) {
            s.remove(cmdStart, end2 - cmdStart);
            changed = true;
        } else if (e1) {
            s.replace(cmdStart, end2 - cmdStart, arg2.trimmed());
            changed = true;
        } else if (e2) {
            s.replace(cmdStart, end2 - cmdStart, arg1.trimmed());
            changed = true;
        }
        if (!changed) {
            break;
        }
    }
}

QString cleanPostEraseLatex(QString s) {
    while (true) {
        QString next = s;
        next.replace(QRegularExpression(QStringLiteral("\\\\slot\\s+\\\\slot(?![a-zA-Z])|\\\\slot\\\\slot(?![a-zA-Z])")),
                     QStringLiteral("\\slot"));
        if (next == s) {
            break;
        }
        s = next;
    }
    s.replace(QRegularExpression(QStringLiteral("[_^]\\{\\s*\\}")), QString());
    s.replace(QRegularExpression(QStringLiteral("\\\\sqrt(?:\\[[^\\]]*\\])?\\{\\s*\\}")), QString());
    s.replace(QRegularExpression(QStringLiteral("\\\\(?:vec|hat|widehat|bar|overline|underline|tilde|widetilde|dot|ddot)\\{\\s*\\}")),
              QString());
    unwrapEmptyFractions(s);
    s.replace(QRegularExpression(QStringLiteral("[_^](?=\\s*(?:$|\\}))")), QString());
    return MathLayout::normalizeLatex(s);
}

struct CachedMeasuredMath {
    QString norm;
    NodePtr root;
    QVector<MathSlotTarget> relTargets;
    double width = 0.0;
    double ascent = 0.0;
    double descent = 0.0;
};

CachedMeasuredMath getCachedMathLayout(const MathItem& item) {
    const QString key = item.latex + QLatin1Char('|') + item.fontFamily + QLatin1Char('|') +
                        QString::number(qRound(item.fontSize * 100.0));
    static std::mutex cacheMu;
    static QHash<QString, CachedMeasuredMath> cache;
    {
        std::lock_guard<std::mutex> lock(cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) {
            return it.value();
        }
    }

    CachedMeasuredMath entry;
    entry.norm = MathLayout::normalizeLatex(item.latex);
    if (!entry.norm.isEmpty()) {
        Parser parser(entry.norm);
        entry.root = parser.parseDocument();
        measureNode(entry.root, item.fontFamily, item.fontSize);
        entry.width = entry.root->width;
        entry.ascent = entry.root->ascent;
        entry.descent = entry.root->descent;
        collectTargets(entry.root, 0.0, entry.ascent, item.fontSize, entry.relTargets);
    }

    std::lock_guard<std::mutex> lock(cacheMu);
    if (cache.size() > 256) {
        cache.clear();
    }
    cache.insert(key, entry);
    return entry;
}

void measureAndCollectTargets(const MathItem& item, const QString& norm, QVector<MathSlotTarget>& out) {
    Q_UNUSED(norm);
    out.clear();
    const auto& cached = getCachedMathLayout(item);
    out.reserve(cached.relTargets.size());
    for (auto t : cached.relTargets) {
        t.rect.translate(item.pos);
        out.push_back(std::move(t));
    }
}

}  // namespace

QString MathLayout::stripPreviewMarkers(const QString& latexWithMarkers) {
    QString s = latexWithMarkers;
    s.replace(QStringLiteral("\\activeslot"), QStringLiteral("\\slot"));
    s.remove(QStringLiteral("\\caret"));
    return normalizeLatex(s);
}

QString MathLayout::normalizeLatex(const QString& rawLatex) {
    QString s = rawLatex.trimmed();
    while (s.startsWith(QLatin1Char('$'))) s.remove(0, 1);
    while (s.endsWith(QLatin1Char('$'))) s.chop(1);
    s = s.trimmed();

    static const QRegularExpression reTildeSpace(QStringLiteral("(?<!\\\\)~+"));
    s.replace(reTildeSpace, QStringLiteral(" "));

    // Collapse BPE spaces inside LaTeX markup: "\frac { x + 1 } { 2 }" -> "\frac{x + 1}{2}"
    static const QRegularExpression reSpaceOpenBrace(QStringLiteral("\\s+\\{"));
    static const QRegularExpression reOpenBraceSpace(QStringLiteral("\\{\\s+"));
    static const QRegularExpression reSpaceCloseBrace(QStringLiteral("\\s+\\}"));
    static const QRegularExpression reScriptSpace(QStringLiteral("\\s*([_^])\\s*"));
    static const QRegularExpression reCmdBracket(QStringLiteral("(\\\\[a-zA-Z]+)\\s+([\\(\\[\\{])"));
    s.replace(reCmdBracket, QStringLiteral("\\1\\2"));
    s.replace(reScriptSpace, QStringLiteral("\\1"));
    s.replace(reSpaceOpenBrace, QStringLiteral("{"));
    s.replace(reOpenBraceSpace, QStringLiteral("{"));
    s.replace(reSpaceCloseBrace, QStringLiteral("}"));

    // Strip redundant font/text wrappers emitted by MFR while preserving standard blackboard sets (R, N, Z, Q, C)
    static const QRegularExpression reBfWrap(QStringLiteral("\\{\\s*\\\\bf\\s+([^{}]+)\\}"));
    static const QRegularExpression reBbNonSetWrap(QStringLiteral("\\\\mathbb\\{([^{}RNZQC])\\}"));
    static const QRegularExpression reRmWrap(
        QStringLiteral("\\\\(?:mathrm|mathbf|mathit|text|textrm|textit|operatorname)\\{([^{}]+)\\}"));
    for (int pass = 0; pass < 3; ++pass) {
        s.replace(reBfWrap, QStringLiteral("\\1"));
        s.replace(reBbNonSetWrap, QStringLiteral("\\1"));
        s.replace(reRmWrap, QStringLiteral("\\1"));
    }

    // Strip \limits and thin/quad spacer noise emitted by MFR BPE
    s.replace(QStringLiteral("\\limits"), QString());
    s.replace(QStringLiteral("\\qquad"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\quad"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\,"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\;"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\!"), QString());

    // Clean spaces inside "\left (" / "\right )" and standard brackets / juxtaposition like "2 a" -> "2a"
    s.replace(QStringLiteral("\\left ("), QStringLiteral("\\left("));
    s.replace(QStringLiteral("\\right )"), QStringLiteral("\\right)"));
    s.replace(QStringLiteral("\\left ["), QStringLiteral("\\left["));
    s.replace(QStringLiteral("\\right ]"), QStringLiteral("\\right]"));
    s.replace(QStringLiteral("\\left |"), QStringLiteral("\\left|"));
    s.replace(QStringLiteral("\\right |"), QStringLiteral("\\right|"));
    s.replace(QStringLiteral("\\left \\langle"), QStringLiteral("\\left\\langle"));
    s.replace(QStringLiteral("\\right \\rangle"), QStringLiteral("\\right\\rangle"));
    s.replace(QStringLiteral("\\left \\{"), QStringLiteral("\\left\\{"));
    s.replace(QStringLiteral("\\right \\}"), QStringLiteral("\\right\\}"));
    static const QRegularExpression reOpenDelimSpace(QStringLiteral("([\\(\\[⟨])\\s+"));
    static const QRegularExpression reCloseDelimSpace(QStringLiteral("\\s+([\\)\\]⟩,;!?])"));
    static const QRegularExpression reCoeffLetter(QStringLiteral("(\\d)\\s+([a-zA-Z\\(\\[])"));
    s.replace(reOpenDelimSpace, QStringLiteral("\\1"));
    s.replace(reCloseDelimSpace, QStringLiteral("\\1"));
    s.replace(reCoeffLetter, QStringLiteral("\\1\\2"));

    // Clean unary minus after start / ( / [ / { / = / , ("a = - 2i" -> "a = -2i", "(- 4i)" -> "(-4i)")
    static const QRegularExpression reUnaryEqSpace(QStringLiteral("([=,])\\s*-\\s+([0-9a-zA-Z\\\\\\(\\[])"));
    s.replace(reUnaryEqSpace, QStringLiteral("\\1 -\\2"));
    static const QRegularExpression reUnaryBracketSpace(QStringLiteral("([\\(\\[\\{])\\s*-\\s+([0-9a-zA-Z\\\\\\(\\[])"));
    s.replace(reUnaryBracketSpace, QStringLiteral("\\1-\\2"));
    static const QRegularExpression reSpaceAfterLeadingMinus(QStringLiteral("^\\s*-\\s+([0-9a-zA-Z\\\\\\(\\[])"));
    s.replace(reSpaceAfterLeadingMinus, QStringLiteral("-\\1"));

    // Clean inline slash spacing ("d y / d x" -> "dy/dx") and spaces between isolated single letters ("q v B" -> "qvB")
    static const QRegularExpression reSlashSpace(QStringLiteral("\\s*/\\s*"));
    s.replace(reSlashSpace, QStringLiteral("/"));
    static const QRegularExpression reSingleLetterJoin(
        QStringLiteral("(?<![\\\\a-zA-Z])([a-zA-Z])\\s+(?=[a-zA-Z](?![a-zA-Z]))"));
    for (int pass = 0; pass < 3; ++pass) {
        s.replace(reSingleLetterJoin, QStringLiteral("\\1"));
    }

    // Canonicalize \underset{A}{\overset{B}{\sum}} -> \sum_{A}^{B}
    static const QRegularExpression reUnderOver(
        QStringLiteral("\\\\underset\\{([^{}]+)\\}\\{\\\\overset\\{([^{}]+)\\}\\{(\\\\[a-zA-Z]+)\\}\\}"));
    s.replace(reUnderOver, QStringLiteral("\\3_{\\1}^{\\2}"));

    static const QRegularExpression reOverUnder(
        QStringLiteral("\\\\overset\\{([^{}]+)\\}\\{\\\\underset\\{([^{}]+)\\}\\{(\\\\[a-zA-Z]+)\\}\\}"));
    s.replace(reOverUnder, QStringLiteral("\\3_{\\2}^{\\1}"));

    static const QRegularExpression reUnderOnly(
        QStringLiteral("\\\\underset\\{([^{}]+)\\}\\{(\\\\[a-zA-Z]+)\\}"));
    s.replace(reUnderOnly, QStringLiteral("\\2_{\\1}"));

    static const QRegularExpression reOverOnly(
        QStringLiteral("\\\\overset\\{([^{}]+)\\}\\{(\\\\[a-zA-Z]+)\\}"));
    s.replace(reOverOnly, QStringLiteral("\\2^{\\1}"));

    static const QRegularExpression reMultiSpace(QStringLiteral("\\s{2,}"));
    s.replace(reMultiSpace, QStringLiteral(" "));
    return s.trimmed();
}

QRectF MathLayout::bounds(const MathItem& item) {
    const auto& cached = getCachedMathLayout(item);
    if (cached.norm.isEmpty() || !cached.root) {
        return QRectF(item.pos.x(), item.pos.y(), 24.0, item.fontSize);
    }
    return QRectF(item.pos.x(), item.pos.y(), std::max(12.0, cached.width),
                  std::max(12.0, cached.ascent + cached.descent));
}

double MathLayout::baselineOffset(const MathItem& item) {
    const auto& cached = getCachedMathLayout(item);
    if (cached.norm.isEmpty() || !cached.root) {
        return item.fontSize * 0.8;
    }
    return cached.ascent;
}

void MathLayout::render(QPainter& p, const MathItem& item, bool showSlots) {
    const auto& cached = getCachedMathLayout(item);
    if (cached.norm.isEmpty() || !cached.root) {
        return;
    }

    p.save();
    p.setPen(item.color);
    p.setBrush(Qt::NoBrush);
    drawNode(p, cached.root, item.fontFamily, item.fontSize, item.pos.x(), item.pos.y() + cached.ascent, showSlots);
    p.restore();
}

QVector<MathSlotTarget> MathLayout::hitTargets(const MathItem& item) {
    QVector<MathSlotTarget> targets;
    measureAndCollectTargets(item, QString(), targets);
    return targets;
}

bool MathLayout::eraseAt(MathItem& item, QPointF pagePos, double radius, bool allowDeleteSlot, bool& removeItemOut) {
    removeItemOut = false;
    const QString norm = normalizeLatex(item.latex);
    if (norm.isEmpty()) {
        removeItemOut = true;
        return true;
    }

    QVector<MathSlotTarget> targets;
    measureAndCollectTargets(item, norm, targets);
    if (targets.isEmpty()) {
        if (rectHitsCircle(bounds(item), pagePos, radius)) {
            item.latex.clear();
            removeItemOut = true;
            return true;
        }
        return false;
    }

    auto distSqToRect = [&](const QRectF& r) {
        const double cx = std::clamp(pagePos.x(), r.left(), r.right());
        const double cy = std::clamp(pagePos.y(), r.top(), r.bottom());
        const double dx = pagePos.x() - cx;
        const double dy = pagePos.y() - cy;
        return dx * dx + dy * dy;
    };

    const MathSlotTarget* bestLeaf = nullptr;
    double bestLeafDist = 1e18;
    const MathSlotTarget* bestOp = nullptr;
    double bestOpDist = 1e18;
    const double rLeafSq = radius * radius;
    const double opRadius = std::min(radius * 0.78, 6.5);
    const double rOpSq = opRadius * opRadius;

    for (const auto& t : targets) {
        const double dSq = distSqToRect(t.rect);
        if (!t.isMainOperator) {
            if (dSq <= rLeafSq + 1e-6 && dSq < bestLeafDist) {
                bestLeafDist = dSq;
                bestLeaf = &t;
            }
        } else {
            if ((t.rect.contains(pagePos) || dSq <= rOpSq + 1e-6) && dSq < bestOpDist) {
                bestOpDist = dSq;
                bestOp = &t;
            }
        }
    }

    QString updated = norm;
    if (bestLeaf) {
        if (bestLeaf->isSlot) {
            if (!allowDeleteSlot) {
                return false;
            }
            const int remStart = (bestLeaf->removeWrapperStart >= 0) ? bestLeaf->removeWrapperStart : bestLeaf->srcStart;
            const int remEnd = (bestLeaf->removeWrapperEnd > remStart) ? bestLeaf->removeWrapperEnd : bestLeaf->srcEnd;
            if (remEnd > remStart && remEnd <= updated.size()) {
                updated.remove(remStart, remEnd - remStart);
            } else {
                return false;
            }
        } else if (bestLeaf->srcEnd > bestLeaf->srcStart && bestLeaf->srcEnd <= updated.size()) {
            const bool needSpaceAfter =
                (bestLeaf->srcEnd < updated.size() && updated.at(bestLeaf->srcEnd).isLetter());
            int k = bestLeaf->srcStart - 1;
            while (k >= 0 && updated.at(k).isSpace()) {
                --k;
            }
            const bool bareScript =
                (k >= 0 && (updated.at(k) == QLatin1Char('_') || updated.at(k) == QLatin1Char('^')));
            QString rep = QStringLiteral("\\slot");
            if (bareScript) {
                rep = QStringLiteral("{\\slot}");
            } else if (needSpaceAfter) {
                rep = QStringLiteral("\\slot ");
            }
            updated.replace(bestLeaf->srcStart, bestLeaf->srcEnd - bestLeaf->srcStart, rep);
        } else {
            return false;
        }
    } else if (bestOp) {
        if (bestOp->srcEnd > bestOp->srcStart && bestOp->srcEnd <= updated.size()) {
            updated.remove(bestOp->srcStart, bestOp->srcEnd - bestOp->srcStart);
        } else {
            return false;
        }
    } else {
        return false;
    }

    updated = cleanPostEraseLatex(updated);
    if (updated.isEmpty()) {
        item.latex.clear();
        removeItemOut = true;
        return true;
    }
    if (updated == norm) {
        return false;
    }
    item.latex = updated;
    return true;
}

bool MathLayout::fillSlotNear(MathItem& item, const QRectF& targetBounds, const QString& replacementLatex) {
    QString rep = normalizeLatex(replacementLatex);
    if (rep.isEmpty() || rep == QStringLiteral("\\slot")) {
        return false;
    }
    const QString norm = normalizeLatex(item.latex);
    if (norm.isEmpty()) {
        return false;
    }
    QVector<MathSlotTarget> targets;
    measureAndCollectTargets(item, norm, targets);

    const MathSlotTarget* bestSlot = nullptr;
    double bestScore = 1e18;
    const QPointF tc = targetBounds.center();
    for (const auto& t : targets) {
        if (!t.isSlot) {
            continue;
        }
        if (!t.rect.adjusted(-28.0, -28.0, 28.0, 28.0).intersects(targetBounds)) {
            continue;
        }
        const QPointF sc = t.rect.center();
        double score = std::hypot(sc.x() - tc.x(), sc.y() - tc.y());
        if (t.rect.intersects(targetBounds)) {
            score -= 8.0;
        }
        if (score < bestScore) {
            bestScore = score;
            bestSlot = &t;
        }
    }
    if (!bestSlot || bestSlot->srcEnd <= bestSlot->srcStart || bestSlot->srcEnd > norm.size()) {
        return false;
    }

    int k = bestSlot->srcStart - 1;
    while (k >= 0 && norm.at(k).isSpace()) {
        --k;
    }
    const bool bareScript = (k >= 0 && (norm.at(k) == QLatin1Char('_') || norm.at(k) == QLatin1Char('^')));
    if (bareScript && (rep.size() > 1 || rep.startsWith(QLatin1Char('\\')))) {
        rep = QStringLiteral("{") + rep + QStringLiteral("}");
    }
    static const QRegularExpression reEndsWithCmd(QStringLiteral("\\\\[a-zA-Z]+$"));
    if (reEndsWithCmd.match(rep).hasMatch() && bestSlot->srcEnd < norm.size() &&
        norm.at(bestSlot->srcEnd).isLetter()) {
        rep += QLatin1Char(' ');
    }

    QString updated = norm;
    updated.replace(bestSlot->srcStart, bestSlot->srcEnd - bestSlot->srcStart, rep);
    item.latex = normalizeLatex(updated);
    return true;
}

bool MathLayout::applyContextualEdit(MathItem& item, const QRectF& strokeBounds, const QString& rawNewLatex, double& shiftXOut) {
    shiftXOut = 0.0;
    const QString rep = normalizeLatex(rawNewLatex);
    if (rep.isEmpty() || rep == QStringLiteral("\\slot")) {
        return false;
    }
    const QString norm = normalizeLatex(item.latex);
    if (norm.isEmpty()) {
        return false;
    }
    const QRectF itemBox = bounds(item);
    const double outerH = std::max(14.0, item.fontSize * 1.15);
    const double outerV = std::max(12.0, item.fontSize * 1.10);
    if (!strokeBounds.intersects(itemBox.adjusted(-outerH, -outerV, outerH, outerV))) {
        return false;
    }

    const QVector<MathSlotTarget> targets = hitTargets(item);
    if (targets.isEmpty()) {
        return false;
    }

    auto skipTrailingScripts = [&](int pos) {
        int cur = pos;
        while (cur < norm.size()) {
            int probe = cur;
            while (probe < norm.size() && norm.at(probe).isSpace()) ++probe;
            if (probe < norm.size() && (norm.at(probe) == QLatin1Char('_') || norm.at(probe) == QLatin1Char('^'))) {
                int endPos = probe + 1;
                QString dummy;
                if (readBalancedBraces(norm, endPos, endPos, dummy)) {
                    cur = endPos;
                    continue;
                }
            }
            break;
        }
        return cur;
    };

    const double vOverlap = std::min(strokeBounds.bottom(), itemBox.bottom()) - std::max(strokeBounds.top(), itemBox.top());
    const bool sameVertBand = (vOverlap >= -8.0 &&
                               strokeBounds.bottom() >= itemBox.top() - 10.0 &&
                               strokeBounds.top() <= itemBox.bottom() + 10.0);

    // 1) Paired delimiters ("()" / "[]" / "{}") drawn wrapping an existing sub-expression inside `item`.
    auto hasTallSyntax = [](const QString& s) {
        return s.contains(QStringLiteral("\\frac")) ||
               s.contains(QStringLiteral("\\dfrac")) ||
               s.contains(QStringLiteral("\\sum")) ||
               s.contains(QStringLiteral("\\int")) ||
               s.contains(QStringLiteral("\\iint")) ||
               s.contains(QStringLiteral("\\iiint")) ||
               s.contains(QStringLiteral("\\prod")) ||
               s.contains(QStringLiteral("\\sqrt")) ||
               s.contains(QStringLiteral("\\begin{"));
    };

    const bool isParenPair = (rep == QStringLiteral("()") || rep == QStringLiteral("\\left(\\right)"));
    const bool isBracketPair = (rep == QStringLiteral("[]") || rep == QStringLiteral("\\left[\\right]"));
    const bool isBracePair = (rep == QStringLiteral("{}") || rep == QStringLiteral("\\{\\}") || rep == QStringLiteral("\\left\\{\\right\\}"));
    if ((isParenPair || isBracketPair || isBracePair) && sameVertBand) {
        QVector<const MathSlotTarget*> insideTargets;
        const double edgeInset = (strokeBounds.width() >= 14.0) ? 2.5 : 0.0;
        const double innerL = strokeBounds.left() + edgeInset;
        const double innerR = strokeBounds.right() - edgeInset;
        for (const auto& t : targets) {
            const double cx = t.rect.center().x();
            if (cx >= innerL && cx <= innerR &&
                t.rect.bottom() >= strokeBounds.top() - 8.0 && t.rect.top() <= strokeBounds.bottom() + 8.0) {
                insideTargets.push_back(&t);
            }
        }
        std::sort(insideTargets.begin(), insideTargets.end(), [](const MathSlotTarget* a, const MathSlotTarget* b) {
            return a->srcStart < b->srcStart;
        });
        auto isBinaryOpTok = [&](const QString& op) {
            return op == QStringLiteral("+") || op == QStringLiteral("-") || op == QStringLiteral("=") ||
                   op == QStringLiteral("<") || op == QStringLiteral(">") || op == QStringLiteral(",") ||
                   op == QStringLiteral("\\cdot") || op == QStringLiteral("\\times") || op == QStringLiteral("\\div");
        };
        while (insideTargets.size() > 1) {
            const QString lastOp =
                norm.mid(insideTargets.last()->srcStart, insideTargets.last()->srcEnd - insideTargets.last()->srcStart).trimmed();
            if (isBinaryOpTok(lastOp)) {
                insideTargets.pop_back();
            } else {
                break;
            }
        }
        while (insideTargets.size() > 1) {
            const QString firstOp =
                norm.mid(insideTargets.first()->srcStart, insideTargets.first()->srcEnd - insideTargets.first()->srcStart).trimmed();
            if (firstOp == QStringLiteral("+") || firstOp == QStringLiteral("=") || firstOp == QStringLiteral(",")) {
                insideTargets.pop_front();
            } else {
                break;
            }
        }
        int minStart = -1;
        int maxEnd = -1;
        for (const auto* t : insideTargets) {
            minStart = (minStart < 0) ? t->srcStart : std::min(minStart, t->srcStart);
            maxEnd = std::max(maxEnd, t->srcEnd);
        }
        if (minStart >= 0 && maxEnd > minStart && maxEnd <= norm.size()) {
            maxEnd = skipTrailingScripts(maxEnd);
            const QString innerSpan = norm.mid(minStart, maxEnd - minStart);
            const bool tall = hasTallSyntax(innerSpan);
            QString openD = isBracketPair ? QStringLiteral("[") : (isBracePair ? QStringLiteral("\\{") : QStringLiteral("("));
            QString closeD = isBracketPair ? QStringLiteral("]") : (isBracePair ? QStringLiteral("\\}") : QStringLiteral(")"));
            if (tall && !isBracePair) {
                openD.prepend(QStringLiteral("\\left"));
                closeD.prepend(QStringLiteral("\\right"));
            }
            QString updated = norm;
            updated.insert(maxEnd, closeD);
            updated.insert(minStart, openD);
            const QString nextNorm = normalizeLatex(updated);
            if (nextNorm != norm) {
                if (minStart == 0) {
                    shiftXOut = -std::max(4.5, item.fontSize * 0.34);
                }
                item.latex = nextNorm;
                return true;
            }
        }
    }

    // 2) Single opening or closing delimiter added onto an already converted formula (e.g. '(' or ')').
    const bool isOpenDelim = (rep == QStringLiteral("(") || rep == QStringLiteral("[") ||
                              rep == QStringLiteral("\\left(") || rep == QStringLiteral("\\left["));
    const bool isCloseDelim = (rep == QStringLiteral(")") || rep == QStringLiteral("]") ||
                               rep == QStringLiteral("\\right)") || rep == QStringLiteral("\\right]"));
    if ((isOpenDelim || isCloseDelim) && sameVertBand) {
        struct DelimTok {
            int pos = -1;
            int len = 0;
            bool isOpen = false;
            bool hasScalePrefix = false; // \left or \right
        };
        auto tokenizeDelims = [](const QString& s, QChar openCh, QChar closeCh) {
            QVector<DelimTok> out;
            int i = 0;
            while (i < s.size()) {
                if (s.mid(i).startsWith(QStringLiteral("\\left")) && i + 5 < s.size() && s.at(i + 5) == openCh) {
                    out.push_back({i, 6, true, true});
                    i += 6;
                    continue;
                }
                if (s.mid(i).startsWith(QStringLiteral("\\right")) && i + 6 < s.size() && s.at(i + 6) == closeCh) {
                    out.push_back({i, 7, false, true});
                    i += 7;
                    continue;
                }
                if (s.at(i) == openCh && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) {
                    out.push_back({i, 1, true, false});
                } else if (s.at(i) == closeCh && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) {
                    out.push_back({i, 1, false, false});
                }
                ++i;
            }
            return out;
        };

        const double sbCx = strokeBounds.center().x();
        const double tieTol = std::max(3.5, item.fontSize * 0.25);
        auto pickEdgeTarget = [&](bool opening) -> const MathSlotTarget* {
            const MathSlotTarget* bestT = nullptr;
            double bestDist = 1e18;
            int bestSpan = -1;
            for (const auto& t : targets) {
                if (t.removeWrapperStart >= 0) continue;
                const bool inBounds = opening ? (t.rect.right() >= strokeBounds.left() - 6.0)
                                              : (t.rect.left() <= strokeBounds.right() + 6.0);
                if (!inBounds) continue;
                const double d = std::abs((opening ? t.rect.left() : t.rect.right()) - sbCx);
                const int span = t.srcEnd - t.srcStart;
                const bool betterTie = std::abs(d - bestDist) <= tieTol &&
                                       ((t.isMainOperator && (!bestT || !bestT->isMainOperator)) || span > bestSpan);
                if (d + tieTol < bestDist || betterTie) {
                    bestDist = d;
                    bestSpan = span;
                    bestT = &t;
                }
            }
            return bestT;
        };

        const bool isBracket = (rep.endsWith(QLatin1Char('[')) || rep.endsWith(QLatin1Char(']')));
        const QChar openCh = isBracket ? QLatin1Char('[') : QLatin1Char('(');
        const QChar closeCh = isBracket ? QLatin1Char(']') : QLatin1Char(')');
        const QString dChar(isOpenDelim ? openCh : closeCh);

        if (isOpenDelim && strokeBounds.left() <= itemBox.right() + 6.0 && strokeBounds.right() >= itemBox.left() - 28.0) {
            int insertPos = -1;
            if (sbCx <= itemBox.left() + 6.0) {
                insertPos = 0;
            } else if (const MathSlotTarget* bestT = pickEdgeTarget(true)) {
                if (bestT->srcStart >= 0 && bestT->srcStart <= norm.size()) {
                    insertPos = bestT->srcStart;
                }
            } else if (!targets.isEmpty() && sbCx <= itemBox.left() + 8.0) {
                insertPos = 0;
            }
            if (insertPos >= 0 && insertPos <= norm.size()) {
                QString updated = norm;
                // Find first unmatched closing delimiter after insertPos to pair with, or inspect trailing expression.
                const auto delims = tokenizeDelims(updated, openCh, closeCh);
                int depth = 0;
                DelimTok matchingClose;
                for (const auto& tk : delims) {
                    if (tk.pos < insertPos) continue;
                    if (tk.isOpen) {
                        ++depth;
                    } else if (depth == 0) {
                        matchingClose = tk;
                        break;
                    } else {
                        --depth;
                    }
                }
                const int spanEnd = (matchingClose.pos >= insertPos) ? matchingClose.pos : updated.size();
                const QString innerSpan = updated.mid(insertPos, spanEnd - insertPos);
                if (hasTallSyntax(innerSpan)) {
                    if (matchingClose.pos >= insertPos && !matchingClose.hasScalePrefix) {
                        updated.replace(matchingClose.pos, matchingClose.len, QStringLiteral("\\right") + closeCh);
                    }
                    updated.insert(insertPos, QStringLiteral("\\left") + openCh);
                } else {
                    updated.insert(insertPos, dChar);
                }
                item.latex = normalizeLatex(updated);
                if (insertPos == 0) {
                    shiftXOut = -std::max(4.5, item.fontSize * 0.34);
                }
                return true;
            }
        } else if (isCloseDelim && strokeBounds.right() >= itemBox.left() - 6.0 && strokeBounds.left() <= itemBox.right() + 28.0) {
            int insPos = -1;
            if (sbCx >= itemBox.right() - 6.0) {
                insPos = norm.size();
            } else if (const MathSlotTarget* bestT = pickEdgeTarget(false)) {
                if (bestT->srcEnd > 0 && bestT->srcEnd <= norm.size()) {
                    insPos = skipTrailingScripts(bestT->srcEnd);
                }
            } else if (!targets.isEmpty() && sbCx >= itemBox.right() - 8.0) {
                insPos = norm.size();
            }
            if (insPos > 0 && insPos <= norm.size()) {
                QString updated = norm;
                const auto delims = tokenizeDelims(updated, openCh, closeCh);
                QVector<DelimTok> openStack;
                for (const auto& tk : delims) {
                    if (tk.pos >= insPos) break;
                    if (tk.isOpen) {
                        openStack.push_back(tk);
                    } else if (!openStack.isEmpty()) {
                        openStack.pop_back();
                    }
                }
                if (!openStack.isEmpty()) {
                    const DelimTok matchOpen = openStack.last();
                    const int innerStart = matchOpen.pos + matchOpen.len;
                    const QString innerSpan = updated.mid(innerStart, insPos - innerStart);
                    if (matchOpen.hasScalePrefix) {
                        updated.insert(insPos, QStringLiteral("\\right") + closeCh);
                    } else if (hasTallSyntax(innerSpan)) {
                        updated.insert(insPos, QStringLiteral("\\right") + closeCh);
                        updated.replace(matchOpen.pos, matchOpen.len, QStringLiteral("\\left") + openCh);
                    } else {
                        updated.insert(insPos, dChar);
                    }
                } else {
                    updated.insert(insPos, dChar);
                }
                item.latex = normalizeLatex(updated);
                return true;
            }
        }
    }

    // 3) Missing exponent (superscript ^{...}) or subscript (_{...}) written at upper-right / lower-right shoulder of a token.
    QString scriptBody = rep;
    const bool explicitSup = scriptBody.startsWith(QLatin1Char('^'));
    const bool explicitSub = scriptBody.startsWith(QLatin1Char('_'));
    if (explicitSup || explicitSub) {
        scriptBody.remove(0, 1);
        scriptBody = scriptBody.trimmed();
        if (scriptBody.startsWith(QLatin1Char('{')) && scriptBody.endsWith(QLatin1Char('}')) && scriptBody.size() >= 2) {
            scriptBody = scriptBody.mid(1, scriptBody.size() - 2).trimmed();
        }
    }
    const bool suitableForScript = !scriptBody.isEmpty() && !scriptBody.contains(QLatin1Char('=')) &&
                                   scriptBody != QStringLiteral("\\cdot") &&
                                   scriptBody != QStringLiteral("\\times") &&
                                   !(scriptBody.size() == 1 && (scriptBody == QStringLiteral("+") ||
                                                                scriptBody == QStringLiteral("-") ||
                                                                scriptBody == QStringLiteral(".") ||
                                                                scriptBody == QStringLiteral(",") ||
                                                                scriptBody == QStringLiteral("(") ||
                                                                scriptBody == QStringLiteral(")")));
    if (suitableForScript) {
        const MathSlotTarget* bestSupT = nullptr;
        double bestSupDist = 1e18;
        const MathSlotTarget* bestSubT = nullptr;
        double bestSubDist = 1e18;

        for (const auto& t : targets) {
            if (t.isSlot) continue;
            const QString tokStr = norm.mid(t.srcStart, t.srcEnd - t.srcStart);
            if (t.isMainOperator && !tokStr.startsWith(QStringLiteral("\\int")) && !tokStr.startsWith(QStringLiteral("\\sum"))) {
                continue;
            }
            if (tokStr == QStringLiteral("+") || tokStr == QStringLiteral("-") ||
                tokStr == QStringLiteral("=") || tokStr == QStringLiteral("<") ||
                tokStr == QStringLiteral(">") || tokStr == QStringLiteral(",")) {
                continue;
            }
            const double gapX = strokeBounds.left() - t.rect.right();
            if (gapX < -6.0 || gapX > std::max(10.0, item.fontSize * 0.78) ||
                strokeBounds.center().x() < t.rect.center().x()) {
                continue;
            }
            if (strokeBounds.height() > std::max(item.fontSize * 1.18, t.rect.height() * 0.95)) {
                continue;
            }
            const double dx = std::abs(gapX);
            const bool inUpperShoulder =
                explicitSup ||
                (strokeBounds.center().y() <= t.rect.top() + t.rect.height() * 0.44 &&
                 strokeBounds.bottom() <= t.rect.bottom() - t.rect.height() * 0.22);
            const bool inLowerFoot =
                explicitSub ||
                (strokeBounds.center().y() >= t.rect.bottom() - t.rect.height() * 0.36 &&
                 strokeBounds.top() >= t.rect.top() + t.rect.height() * 0.28);

            if (inUpperShoulder && !inLowerFoot && dx < bestSupDist) {
                bestSupDist = dx;
                bestSupT = &t;
            } else if (inLowerFoot && !inUpperShoulder && dx < bestSubDist) {
                bestSubDist = dx;
                bestSubT = &t;
            }
        }

        const bool attachSup = (bestSupT != nullptr) && (!bestSubT || bestSupDist <= bestSubDist);
        const MathSlotTarget* chosen = attachSup ? bestSupT : bestSubT;
        if (chosen && chosen->srcEnd > 0 && chosen->srcEnd <= norm.size()) {
            const int insPos = attachSup ? skipTrailingScripts(chosen->srcEnd) : chosen->srcEnd;
            const QChar marker = attachSup ? QLatin1Char('^') : QLatin1Char('_');
            QString updated = norm;
            updated.insert(insPos, QStringLiteral("%1{%2}").arg(marker).arg(scriptBody));
            item.latex = normalizeLatex(updated);
            return true;
        }
    }

    // 4) Inline horizontal continuation (append right or prepend left on the same equation baseline).
    const bool isLowInlinePunct = (rep == QStringLiteral(",") || rep == QStringLiteral("."));
    const bool vertAlignedForInline =
        isLowInlinePunct
            ? (strokeBounds.center().y() >= itemBox.center().y() - 4.0 && strokeBounds.top() <= itemBox.bottom() + 5.0)
            : (std::abs(strokeBounds.center().y() - itemBox.center().y()) <= std::max(7.0, item.fontSize * 0.55));
    if (sameVertBand && vertAlignedForInline) {
        const double gapRight = strokeBounds.left() - itemBox.right();
        const double gapLeft = itemBox.left() - strokeBounds.right();
        const double rightThresh = std::max(9.0, item.fontSize * 0.85);
        const double leftThresh = std::max(8.0, item.fontSize * 0.72);
        auto startsWithBinaryOp = [](const QString& expr) {
            return expr.startsWith(QLatin1Char('+')) || expr.startsWith(QLatin1Char('-')) ||
                   expr.startsWith(QLatin1Char('=')) || expr.startsWith(QLatin1Char(',')) ||
                   expr.startsWith(QLatin1Char('*')) || expr.startsWith(QLatin1Char('/')) ||
                   expr.startsWith(QStringLiteral("\\cdot")) || expr.startsWith(QStringLiteral("\\times")) ||
                   expr.startsWith(QStringLiteral("\\div")) || expr.startsWith(QStringLiteral("\\pm"));
        };
        auto endsWithBinaryOp = [](const QString& expr) {
            return expr.endsWith(QLatin1Char('+')) || expr.endsWith(QLatin1Char('-')) ||
                   expr.endsWith(QLatin1Char('=')) || expr.endsWith(QLatin1Char(',')) ||
                   expr.endsWith(QLatin1Char('*')) || expr.endsWith(QLatin1Char('/')) ||
                   expr.endsWith(QStringLiteral("\\cdot")) || expr.endsWith(QStringLiteral("\\times")) ||
                   expr.endsWith(QStringLiteral("\\div")) || expr.endsWith(QStringLiteral("\\pm"));
        };
        const bool repStartsOp = startsWithBinaryOp(rep);
        const bool normEndsOp = endsWithBinaryOp(norm);
        const bool allowRight = normEndsOp || repStartsOp ||
                                (!norm.contains(QLatin1Char('=')) && !rep.contains(QLatin1Char('=')) &&
                                 gapRight <= std::max(7.5, item.fontSize * 0.65));
        const bool allowLeft = (!norm.contains(QLatin1Char('=')) && !rep.contains(QLatin1Char('='))) ||
                               endsWithBinaryOp(rep);

        if (allowRight && gapRight >= -6.0 && gapRight <= rightThresh) {
            item.latex = normalizeLatex(norm + QLatin1Char(' ') + rep);
            return true;
        }
        if (allowLeft && gapLeft >= -6.0 && gapLeft <= leftThresh) {
            const double oldW = itemBox.width();
            item.latex = normalizeLatex(rep + QLatin1Char(' ') + norm);
            const double newW = bounds(item).width();
            shiftXOut = -(newW - oldW);
            return true;
        }
    }
    return false;
}

QString MathLayout::wrapInScaledDelimiters(const QString& latex,
                                          const QString& openDelim,
                                          const QString& closeDelim) {
    QString s = normalizeLatex(latex).trimmed();
    if (s.isEmpty()) {
        return {};
    }

    auto matchesFullSpan = [](const QString& str, const QString& op, const QString& cl) {
        if (!str.startsWith(op) || !str.endsWith(cl) || str.size() < op.size() + cl.size()) {
            return false;
        }
        int depth = 0;
        int i = 0;
        while (i < str.size()) {
            if (str.mid(i).startsWith(op)) {
                ++depth;
                i += op.size();
                continue;
            }
            if (str.mid(i).startsWith(cl)) {
                --depth;
                i += cl.size();
                if (depth == 0) {
                    return (i == str.size());
                }
                if (depth < 0) {
                    return false;
                }
                continue;
            }
            ++i;
        }
        return false;
    };

    // Already identically scaled from start to end -> avoid double wrapping.
    if (matchesFullSpan(s, openDelim, closeDelim)) {
        return s;
    }

    // Upgrade tiny plain outer delimiters matching the requested delimiter type:
    // e.g. "(\frac{a}{b})" -> "\left(\frac{a}{b}\right)", or "⟨\frac{a}{b}⟩" -> "\left\langle\frac{a}{b}\right\rangle".
    QString plainOpen;
    QString plainClose;
    if (openDelim == QStringLiteral("\\left(") && closeDelim == QStringLiteral("\\right)")) {
        plainOpen = QStringLiteral("(");
        plainClose = QStringLiteral(")");
    } else if (openDelim == QStringLiteral("\\left[") && closeDelim == QStringLiteral("\\right]")) {
        plainOpen = QStringLiteral("[");
        plainClose = QStringLiteral("]");
    } else if (openDelim == QStringLiteral("\\left\\langle") && closeDelim == QStringLiteral("\\right\\rangle")) {
        plainOpen = QStringLiteral("⟨");
        plainClose = QStringLiteral("⟩");
    } else if (openDelim == QStringLiteral("\\left\\{") && closeDelim == QStringLiteral("\\right\\}")) {
        plainOpen = QStringLiteral("\\{");
        plainClose = QStringLiteral("\\}");
    }
    if (!plainOpen.isEmpty() && !plainClose.isEmpty()) {
        if (matchesFullSpan(s, plainOpen, plainClose)) {
            s = s.mid(plainOpen.size(), s.size() - plainOpen.size() - plainClose.size()).trimmed();
        } else if (plainOpen.size() == 1 && plainClose.size() == 1) {
            int openCnt = 0;
            int closeCnt = 0;
            for (int i = 0; i < s.size(); ++i) {
                if (s.at(i) == plainOpen.at(0) && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) ++openCnt;
                if (s.at(i) == plainClose.at(0) && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) ++closeCnt;
            }
            if (openCnt == closeCnt + 1 && s.startsWith(plainOpen) && !s.startsWith(openDelim)) {
                s = s.mid(plainOpen.size()).trimmed();
            } else if (closeCnt == openCnt + 1 && s.endsWith(plainClose) && !s.endsWith(closeDelim)) {
                s.chop(plainClose.size());
                s = s.trimmed();
            }
        }
    }

    if (s.isEmpty()) {
        return {};
    }
    return normalizeLatex(openDelim + s + closeDelim);
}

QString MathLayout::toSearchableText(const QString& latex) {
    QString s = normalizeLatex(latex);
    static const QRegularExpression reColorTag(QStringLiteral("\\\\(?:text)?color\\{[^{}]*\\}"));
    s.remove(reColorTag);
    s.replace(QStringLiteral("\\slot"), QString());
    s.remove(QLatin1Char('{'));
    s.remove(QLatin1Char('}'));
    s.remove(QLatin1Char('\\'));
    return s.simplified();
}

}  // namespace judanotes
