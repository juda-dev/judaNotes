#include "model/MathLayout.h"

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

QFont makeFontPageCoords(const QString& family, double ptSize) {
    QFont f(family.isEmpty() ? QStringLiteral("Caveat") : family);
    f.setPointSizeF(std::max(5.5, ptSize));
    f.setWeight(QFont::Light);
    return f;
}

QFont makeFontForDevice(const QString& family, double ptSize, const QPaintDevice* dev) {
    QFont f(family.isEmpty() ? QStringLiteral("Caveat") : family);
    const double dpiY = dev ? std::max(72.0, static_cast<double>(dev->logicalDpiY())) : 72.0;
    f.setPointSizeF(std::max(4.5, ptSize * 72.0 / dpiY));
    f.setWeight(QFont::Light);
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
        Fraction,
        Sqrt,
        Script,
        BigOp,
        Accent,
        Delimited,
        Matrix,
    };

    Kind kind = Kind::Row;
    QString text;
    QString op;          // BigOp cmd or Accent cmd
    QString leftDelim;
    QString rightDelim;
    bool spacedOperator = false;

    QVector<NodePtr> children;
    NodePtr a;  // num / radicand / base / body
    NodePtr b;  // den / sqrt index / sub
    NodePtr c;  // sup
    QVector<QVector<NodePtr>> grid;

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
            return std::make_shared<Node>();
        }
        if (m_src.at(m_pos) == QLatin1Char('{')) {
            ++m_pos;
            NodePtr inner = parseUntil({QStringLiteral("}")});
            if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('}')) {
                ++m_pos;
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
        return mat;
    }

    NodePtr parseAtom() {
        skipWs();
        if (m_pos >= m_src.size()) {
            return nullptr;
        }
        const QChar ch = m_src.at(m_pos);

        if (ch == QLatin1Char('{')) {
            ++m_pos;
            NodePtr inner = parseUntil({QStringLiteral("}")});
            if (m_pos < m_src.size() && m_src.at(m_pos) == QLatin1Char('}')) {
                ++m_pos;
            }
            return inner;
        }

        if (ch == QLatin1Char('\\')) {
            ++m_pos;
            const QString cmd = readCommandName();

            if (cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) {
                auto fn = std::make_shared<Node>();
                fn->kind = Node::Kind::Fraction;
                fn->a = parseRequiredArg();
                fn->b = parseRequiredArg();
                return fn;
            }
            if (cmd == QStringLiteral("sqrt")) {
                auto sq = std::make_shared<Node>();
                sq->kind = Node::Kind::Sqrt;
                sq->b = parseOptionalBracketArg();
                sq->a = parseRequiredArg();
                return sq;
            }
            if (isBigOperator(cmd)) {
                auto bo = std::make_shared<Node>();
                bo->kind = Node::Kind::BigOp;
                bo->op = cmd;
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
                return ac;
            }
            if (cmd == QStringLiteral("left")) {
                const QString ld = readDelimToken();
                NodePtr inner = parseUntil({QStringLiteral("\\right")});
                QString rd = QStringLiteral(".");
                if (m_src.mid(m_pos).startsWith(QStringLiteral("\\right"))) {
                    m_pos += 6;
                    rd = readDelimToken();
                }
                auto del = std::make_shared<Node>();
                del->kind = Node::Kind::Delimited;
                del->leftDelim = ld;
                del->rightDelim = rd;
                del->a = inner;
                return del;
            }
            if (cmd == QStringLiteral("begin")) {
                const QString env = readRawGroup().trimmed();
                return parseMatrix(env);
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
                return tn;
            }
            if (cmd == QStringLiteral("text") || cmd == QStringLiteral("textrm") ||
                cmd == QStringLiteral("mathrm") || cmd == QStringLiteral("mathbf") ||
                cmd == QStringLiteral("mathit") || cmd == QStringLiteral("operatorname") ||
                cmd == QStringLiteral("mathcal")) {
                return parseRequiredArg();
            }
            if (cmd == QStringLiteral("limits") || cmd == QStringLiteral("nolimits") ||
                cmd == QStringLiteral(",") || cmd == QStringLiteral(";") ||
                cmd == QStringLiteral("!") || cmd == QStringLiteral("quad") ||
                cmd == QStringLiteral("qquad") || cmd == QStringLiteral(" ")) {
                auto sp = std::make_shared<Node>();
                sp->kind = Node::Kind::Text;
                sp->text = (cmd == QStringLiteral("quad") || cmd == QStringLiteral("qquad")) ? QStringLiteral("  ") : QString();
                return sp;
            }
            if (isNamedFunction(cmd)) {
                auto tn = std::make_shared<Node>();
                tn->kind = Node::Kind::Text;
                tn->text = cmd;
                tn->spacedOperator = true;
                return tn;
            }
            const auto& symTbl = symbolTable();
            auto tn = std::make_shared<Node>();
            tn->kind = Node::Kind::Text;
            tn->text = symTbl.contains(cmd) ? symTbl.value(cmd) : cmd;
            static const QSet<QString> spacedSym = {
                QStringLiteral("pm"), QStringLiteral("mp"), QStringLiteral("times"), QStringLiteral("div"),
                QStringLiteral("cdot"), QStringLiteral("le"), QStringLiteral("leq"), QStringLiteral("ge"),
                QStringLiteral("geq"), QStringLiteral("ne"), QStringLiteral("neq"), QStringLiteral("approx"),
                QStringLiteral("equiv"), QStringLiteral("sim"), QStringLiteral("in"), QStringLiteral("notin"),
                QStringLiteral("subset"), QStringLiteral("subseteq"), QStringLiteral("cup"), QStringLiteral("cap"),
                QStringLiteral("to"), QStringLiteral("rightarrow"), QStringLiteral("leftarrow"),
                QStringLiteral("leftrightarrow"), QStringLiteral("Rightarrow"), QStringLiteral("implies"),
                QStringLiteral("iff"), QStringLiteral("mapsto"),
            };
            tn->spacedOperator = spacedSym.contains(cmd);
            return tn;
        }

        // Plain characters / digits / variables / operators
        auto tn = std::make_shared<Node>();
        tn->kind = Node::Kind::Text;
        if (ch == QLatin1Char('+') || ch == QLatin1Char('-') || ch == QLatin1Char('=') ||
            ch == QLatin1Char('<') || ch == QLatin1Char('>') || ch == QLatin1Char(',')) {
            tn->text = QString(ch);
            tn->spacedOperator = true;
            ++m_pos;
            return tn;
        }
        // Group consecutive digits or letters only if not followed immediately by ^ or _ on single char?
        // Actually reading one character keeps x^2 vs xy^2 exact!
        tn->text = m_src.mid(m_pos++, 1);
        return tn;
    }

    NodePtr parseScriptAtom() {
        NodePtr base = parseAtom();
        if (!base) {
            return nullptr;
        }
        NodePtr sub;
        NodePtr sup;
        while (true) {
            skipWs();
            if (m_pos >= m_src.size()) {
                break;
            }
            if (m_src.at(m_pos) == QLatin1Char('_')) {
                ++m_pos;
                sub = parseRequiredArg();
            } else if (m_src.at(m_pos) == QLatin1Char('^')) {
                ++m_pos;
                sup = parseRequiredArg();
            } else {
                break;
            }
        }
        if (sub || sup) {
            if (base->kind == Node::Kind::BigOp) {
                base->b = sub;
                base->c = sup;
                return base;
            }
            auto sc = std::make_shared<Node>();
            sc->kind = Node::Kind::Script;
            sc->a = base;
            sc->b = sub;
            sc->c = sup;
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
            const double delimW = std::max(4.5, ptSize * 0.32);
            double w = node->a->width;
            if (node->leftDelim != QStringLiteral(".")) w += delimW;
            if (node->rightDelim != QStringLiteral(".")) w += delimW;
            node->width = w;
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
    } else if (d == QStringLiteral("⟨")) {
        p.drawLine(QPointF(x + w * 0.85, topY), QPointF(x + w * 0.15, midY));
        p.drawLine(QPointF(x + w * 0.15, midY), QPointF(x + w * 0.85, botY));
    } else if (d == QStringLiteral("⟩")) {
        p.drawLine(QPointF(x + w * 0.15, topY), QPointF(x + w * 0.85, midY));
        p.drawLine(QPointF(x + w * 0.85, midY), QPointF(x + w * 0.15, botY));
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

void drawNode(QPainter& p, const NodePtr& node, const QString& family, double ptSize, double leftX, double baselineY) {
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

        case Node::Kind::Row: {
            double x = leftX;
            for (int i = 0; i < node->children.size(); ++i) {
                const auto& ch = node->children[i];
                if (i > 0 && (ch->spacedOperator || node->children[i - 1]->spacedOperator)) {
                    x += ptSize * 0.12;
                }
                drawNode(p, ch, family, ptSize, x, baselineY);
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

            drawNode(p, node->a, family, childPt, numX, numBaseY);
            p.save();
            QPen barPen = p.pen();
            barPen.setWidthF(std::max(0.9, penW));
            barPen.setCapStyle(Qt::RoundCap);
            p.setPen(barPen);
            p.drawLine(QPointF(leftX + ptSize * 0.08, barY), QPointF(leftX + node->width - ptSize * 0.08, barY));
            p.restore();
            drawNode(p, node->b, family, childPt, denX, denBaseY);
            return;
        }

        case Node::Kind::Sqrt: {
            const double topY = baselineY - node->ascent;
            const double botY = baselineY + node->descent;
            double hookW = std::max(8.0, ptSize * 0.62);
            if (node->b) {
                hookW = std::max(hookW, node->b->width + ptSize * 0.35);
                const double idxPt = std::max(5.5, ptSize * 0.55);
                drawNode(p, node->b, family, idxPt, leftX + 1.0, baselineY - node->mathAxis * 1.15);
            }
            const double radStartX = leftX + hookW - ptSize * 0.12;
            p.save();
            QPen pen = p.pen();
            pen.setWidthF(penW);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            p.setPen(pen);
            QPainterPath path;
            path.moveTo(leftX + hookW * 0.15, baselineY - node->mathAxis * 0.5);
            path.lineTo(leftX + hookW * 0.42, botY - 1.5);
            path.lineTo(radStartX, topY + 1.0);
            path.lineTo(leftX + node->width - 1.0, topY + 1.0);
            p.drawPath(path);
            p.restore();
            drawNode(p, node->a, family, ptSize, radStartX + ptSize * 0.12, baselineY);
            return;
        }

        case Node::Kind::Script: {
            drawNode(p, node->a, family, ptSize, leftX, baselineY);
            const double scrPt = std::max(5.5, ptSize * 0.64);
            const double scrX = leftX + node->a->width + 1.0;
            if (node->b) {
                drawNode(p, node->b, family, scrPt, scrX, baselineY + ptSize * 0.24);
            }
            if (node->c) {
                const double lift = std::max(node->a->ascent * 0.55, ptSize * 0.42);
                drawNode(p, node->c, family, scrPt, scrX, baselineY - lift);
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
                    drawNode(p, node->c, family, limPt, symRight + 1.5, topY + node->c->ascent * 0.55);
                }
                if (node->b) {
                    drawNode(p, node->b, family, limPt, symRight - 1.5, botY + node->b->ascent * 0.45);
                }
            } else if (isLimText) {
                const double txtW = measureMixedTextWidth(QStringLiteral("lim"), family, ptSize);
                drawMixedText(p, QPointF(leftX + 0.5 * (node->width - txtW), baselineY),
                              QStringLiteral("lim"), family, ptSize);
                if (node->b) {
                    const double limX = leftX + 0.5 * (node->width - node->b->width);
                    const double limBase = baselineY + ptSize * 0.25 + node->b->ascent;
                    drawNode(p, node->b, family, limPt, limX, limBase);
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
                    drawNode(p, node->c, family, limPt, cx - node->c->width * 0.5, topY - node->c->descent - 2.0);
                }
                if (node->b) {
                    drawNode(p, node->b, family, limPt, cx - node->b->width * 0.5, botY + node->b->ascent + 2.0);
                }
            }
            return;
        }

        case Node::Kind::Accent: {
            const double bodyX = leftX + 0.5 * (node->width - node->a->width);
            drawNode(p, node->a, family, ptSize, bodyX, baselineY);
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
            const double delimW = std::max(4.5, ptSize * 0.32);
            const double topY = baselineY - node->ascent + 1.0;
            const double botY = baselineY + node->descent - 1.0;
            double curX = leftX;
            if (node->leftDelim != QStringLiteral(".")) {
                drawDelimiter(p, node->leftDelim, curX, topY, botY, ptSize);
                curX += delimW;
            }
            drawNode(p, node->a, family, ptSize, curX, baselineY);
            curX += node->a->width;
            if (node->rightDelim != QStringLiteral(".")) {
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
                    drawNode(p, cell, family, cellPt, cellX + 0.5 * (colW[c] - cell->width), rBaseY);
                    cellX += colW[c] + colGap;
                }
                curY += rowAsc[r] + rowDesc[r] + rowGap;
            }
            if (!node->rightDelim.isEmpty() && node->rightDelim != QStringLiteral(".")) {
                drawDelimiter(p, node->rightDelim, leftX + node->width - delimW, topY, botY, ptSize);
            }
            return;
        }
    }
}

}  // namespace

QString MathLayout::normalizeLatex(const QString& rawLatex) {
    QString s = rawLatex.trimmed();
    while (s.startsWith(QLatin1Char('$'))) s.remove(0, 1);
    while (s.endsWith(QLatin1Char('$'))) s.chop(1);
    s = s.trimmed();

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

    // Strip redundant font wrappers that conflict with user's selected font
    static const QRegularExpression reRmWrap(QStringLiteral("\\\\(?:mathrm|mathbf|mathit)\\{([^{}]+)\\}"));
    for (int pass = 0; pass < 3; ++pass) {
        s.replace(reRmWrap, QStringLiteral("\\1"));
    }

    // Clean spaces inside "\left (" / "\right )"
    s.replace(QStringLiteral("\\left ("), QStringLiteral("\\left("));
    s.replace(QStringLiteral("\\right )"), QStringLiteral("\\right)"));
    s.replace(QStringLiteral("\\left ["), QStringLiteral("\\left["));
    s.replace(QStringLiteral("\\right ]"), QStringLiteral("\\right]"));
    s.replace(QStringLiteral("\\left |"), QStringLiteral("\\left|"));
    s.replace(QStringLiteral("\\right |"), QStringLiteral("\\right|"));

    // Strip \limits and thin-space noise
    s.replace(QStringLiteral("\\limits"), QString());
    s.replace(QStringLiteral("\\,"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\;"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\!"), QString());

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
    const QString norm = normalizeLatex(item.latex);
    if (norm.isEmpty()) {
        return QRectF(item.pos.x(), item.pos.y(), 24.0, item.fontSize);
    }
    Parser parser(norm);
    const NodePtr root = parser.parseDocument();
    measureNode(root, item.fontFamily, item.fontSize);
    return QRectF(item.pos.x(), item.pos.y(), std::max(12.0, root->width), std::max(12.0, root->ascent + root->descent));
}

void MathLayout::render(QPainter& p, const MathItem& item) {
    const QString norm = normalizeLatex(item.latex);
    if (norm.isEmpty()) {
        return;
    }
    Parser parser(norm);
    const NodePtr root = parser.parseDocument();
    measureNode(root, item.fontFamily, item.fontSize);

    p.save();
    p.setPen(item.color);
    drawNode(p, root, item.fontFamily, item.fontSize, item.pos.x(), item.pos.y() + root->ascent);
    p.restore();
}

QString MathLayout::toSearchableText(const QString& latex) {
    QString s = normalizeLatex(latex);
    s.remove(QLatin1Char('{'));
    s.remove(QLatin1Char('}'));
    s.remove(QLatin1Char('\\'));
    return s.simplified();
}

}  // namespace judanotes
