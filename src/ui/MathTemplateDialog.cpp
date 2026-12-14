#include "ui/MathTemplateDialog.h"

#include "ml/HandwritingRecognizer.h"
#include "model/MathLayout.h"
#include "ui/StylusPopupHelper.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSplitter>
#include <QTabletEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

QString replaceBalancedFunctionCall(QString src, const QString& fnName, const QString& latexPrefix,
                                    bool twoArgs = false, const QString& midGlue = QStringLiteral("}{")) {
    const QString marker = fnName + QLatin1Char('(');
    int searchFrom = 0;
    while (true) {
        const int idx = src.indexOf(marker, searchFrom, Qt::CaseSensitive);
        if (idx < 0) {
            break;
        }
        // Avoid matching inside another identifier or backslash command (e.g. \sqrt already).
        if (idx > 0) {
            const QChar prev = src.at(idx - 1);
            if (prev.isLetterOrNumber() || prev == QLatin1Char('\\')) {
                searchFrom = idx + marker.size();
                continue;
            }
        }
        int pos = idx + marker.size();
        int depth = 1;
        int commaPos = -1;
        while (pos < src.size() && depth > 0) {
            const QChar ch = src.at(pos);
            if (ch == QLatin1Char('(')) {
                ++depth;
            } else if (ch == QLatin1Char(')')) {
                --depth;
                if (depth == 0) {
                    break;
                }
            } else if (twoArgs && depth == 1 && commaPos < 0 && ch == QLatin1Char(',')) {
                commaPos = pos;
            }
            ++pos;
        }
        if (depth != 0) {
            break;
        }
        QString replacement;
        if (twoArgs && commaPos > 0) {
            const QString a1 = src.mid(idx + marker.size(), commaPos - (idx + marker.size())).trimmed();
            const QString a2 = src.mid(commaPos + 1, pos - (commaPos + 1)).trimmed();
            replacement = latexPrefix + QLatin1Char('{') + a1 + midGlue + a2 + QLatin1Char('}');
        } else if (!twoArgs) {
            const QString arg = src.mid(idx + marker.size(), pos - (idx + marker.size())).trimmed();
            replacement = latexPrefix + QLatin1Char('{') + arg + QLatin1Char('}');
        } else {
            searchFrom = pos + 1;
            continue;
        }
        src.replace(idx, pos - idx + 1, replacement);
        searchFrom = idx + replacement.size();
    }
    return src;
}

}  // namespace

const QVector<QString>& MathFormulaCatalog::categories() {
    static const QVector<QString> cats = {
        QStringLiteral("Álgebra, Raíces y Logaritmos"),
        QStringLiteral("Límites y Derivadas (Mate 1–3)"),
        QStringLiteral("Integrales y Series (Mate 2–4)"),
        QStringLiteral("Física 1–3 y Vectores"),
        QStringLiteral("Matrices, Determinantes y Sistemas"),
    };
    return cats;
}

const QVector<MathFormulaTemplate>& MathFormulaCatalog::templates() {
    static const QVector<MathFormulaTemplate> list = {
        // ─── 1. Álgebra, Raíces y Logaritmos ─────────────────────────────
        {
            QStringLiteral("fraccion"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Fracción  (a / b)"),
            QStringLiteral("Fracción algebraica o numérica con numerador y denominador."),
            QStringLiteral("\\frac{@0@}{@1@}"),
            {
                {QStringLiteral("num"), QStringLiteral("Numerador (arriba):"), QStringLiteral("ej. x^2 - 1"), QStringLiteral("x^{2} - 1")},
                {QStringLiteral("den"), QStringLiteral("Denominador (abajo):"), QStringLiteral("ej. x + 1"), QStringLiteral("x + 1")},
            },
            1,
        },
        {
            QStringLiteral("potencia"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Potencia / Exponente  (aⁿ)"),
            QStringLiteral("Expresión con base y exponente."),
            QStringLiteral("{@0@}^{@1@}"),
            {
                {QStringLiteral("base"), QStringLiteral("Base:"), QStringLiteral("ej. e, x, (x+1)"), QStringLiteral("e")},
                {QStringLiteral("exp"), QStringLiteral("Exponente:"), QStringLiteral("ej. -2t, n+1"), QStringLiteral("-2t")},
            },
            1,
        },
        {
            QStringLiteral("subindice"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Subíndice  (xᵢ)"),
            QStringLiteral("Variable o constante con subíndice."),
            QStringLiteral("{@0@}_{@1@}"),
            {
                {QStringLiteral("base"), QStringLiteral("Símbolo / Base:"), QStringLiteral("ej. v, x, q, R"), QStringLiteral("v")},
                {QStringLiteral("sub"), QStringLiteral("Subíndice:"), QStringLiteral("ej. 0, i, max, eq"), QStringLiteral("0")},
            },
            1,
        },
        {
            QStringLiteral("raiz_cuadrada"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Raíz cuadrada  (√x)"),
            QStringLiteral("Raíz cuadrada con barra superior ajustada al contenido."),
            QStringLiteral("\\sqrt{@0@}"),
            {
                {QStringLiteral("rad"), QStringLiteral("Contenido dentro de la raíz:"), QStringLiteral("ej. x^2 + y^2"), QStringLiteral("x^{2} + y^{2}")},
            },
            1,
        },
        {
            QStringLiteral("raiz_enesima"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Raíz n-ésima  (ⁿ√x)"),
            QStringLiteral("Raíz cúbica o de índice n cualquiera."),
            QStringLiteral("\\sqrt[@0@]{@1@}"),
            {
                {QStringLiteral("idx"), QStringLiteral("Índice (n):"), QStringLiteral("ej. 3, n"), QStringLiteral("3")},
                {QStringLiteral("rad"), QStringLiteral("Radicando (dentro):"), QStringLiteral("ej. x + 1"), QStringLiteral("x + 1")},
            },
            1,
        },
        {
            QStringLiteral("valor_absoluto"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Valor absoluto  (|x|)"),
            QStringLiteral("Barras de valor absoluto que se adaptan a la altura de la expresión."),
            QStringLiteral("\\left|@0@\\right|"),
            {
                {QStringLiteral("expr"), QStringLiteral("Expresión:"), QStringLiteral("ej. x - 3"), QStringLiteral("x - 3")},
            },
            1,
        },
        {
            QStringLiteral("logaritmo_base"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Logaritmo base b  (log_b(x))"),
            QStringLiteral("Logaritmo con base personalizada."),
            QStringLiteral("\\log_{@0@}\\left(@1@\\right)"),
            {
                {QStringLiteral("base"), QStringLiteral("Base:"), QStringLiteral("ej. 2, 10, b"), QStringLiteral("2")},
                {QStringLiteral("arg"), QStringLiteral("Argumento:"), QStringLiteral("ej. x + 4"), QStringLiteral("x + 4")},
            },
            1,
        },
        {
            QStringLiteral("formula_cuadratica"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Fórmula cuadrática  (-b ± √(b²-4ac) / 2a)"),
            QStringLiteral("Solución de ecuación cuadrática ax² + bx + c = 0."),
            QStringLiteral("x = \\frac{-@1@ \\pm \\sqrt{@1@^{2} - 4\\cdot@0@\\cdot@2@}}{2\\cdot@0@}"),
            {
                {QStringLiteral("a"), QStringLiteral("Coeficiente a:"), QStringLiteral("ej. 2"), QStringLiteral("a")},
                {QStringLiteral("b"), QStringLiteral("Coeficiente b:"), QStringLiteral("ej. 5"), QStringLiteral("b")},
                {QStringLiteral("c"), QStringLiteral("Coeficiente c:"), QStringLiteral("ej. -3"), QStringLiteral("c")},
            },
            3,
        },
        {
            QStringLiteral("parentesis_grandes"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Paréntesis grandes adaptables  (( … ))"),
            QStringLiteral("Envuelve una fórmula completa (fracción, integral, suma o vector) con paréntesis que se adaptan a su altura."),
            QStringLiteral("\\left(@0@\\right)"),
            {
                {QStringLiteral("contenido"), QStringLiteral("Contenido completo:"), QStringLiteral("ej. a/b, integral, etc."), QStringLiteral("\\frac{a \\cdot b}{\\|a\\| \\|b\\|}")},
            },
            1,
        },
        {
            QStringLiteral("corchetes_grandes"),
            QStringLiteral("Álgebra, Raíces y Logaritmos"),
            QStringLiteral("Corchetes grandes adaptables  ([ … ])"),
            QStringLiteral("Envuelve una fórmula completa con corchetes [ … ] que se adaptan automáticamente a su altura."),
            QStringLiteral("\\left[@0@\\right]"),
            {
                {QStringLiteral("contenido"), QStringLiteral("Contenido completo:"), QStringLiteral("ej. suma, matriz, fracción"), QStringLiteral("\\frac{a}{b} + c")},
            },
            1,
        },

        // ─── 2. Límites y Derivadas (Mate 1–3) ──────────────────────────
        {
            QStringLiteral("limite"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Límite  (lím x→a)"),
            QStringLiteral("Límite estándar de Cálculo 1 y 3 (admite inf, 0^+, (x,y)→(0,0))."),
            QStringLiteral("\\lim_{@0@ \\to @1@} @2@"),
            {
                {QStringLiteral("var"), QStringLiteral("Variable:"), QStringLiteral("ej. x, n, t"), QStringLiteral("x")},
                {QStringLiteral("to"), QStringLiteral("Tiende a:"), QStringLiteral("ej. 0, inf, 2^+"), QStringLiteral("0")},
                {QStringLiteral("fn"), QStringLiteral("Función f(x):"), QStringLiteral("ej. sin(x)/x"), QStringLiteral("\\frac{\\sin(x)}{x}")},
            },
            1,
        },
        {
            QStringLiteral("derivada_ord"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Derivada ordinaria  (dy / dx)"),
            QStringLiteral("Notación de Leibniz para primera derivada."),
            QStringLiteral("\\frac{d@0@}{d@1@}"),
            {
                {QStringLiteral("fn"), QStringLiteral("Función / Variable (ej. y, f, vacío para d/dx):"), QStringLiteral("ej. y (opcional)"), QStringLiteral("y"), true},
                {QStringLiteral("var"), QStringLiteral("Respecto a:"), QStringLiteral("ej. x, t"), QStringLiteral("x")},
            },
            1,
        },
        {
            QStringLiteral("derivada_orden"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Derivada de orden n  (dⁿy / dxⁿ)"),
            QStringLiteral("Derivada de segundo orden o superior para EDOs (Mate 4)."),
            QStringLiteral("\\frac{d^{@0@}@1@}{d@2@^{@0@}}"),
            {
                {QStringLiteral("ord"), QStringLiteral("Orden (n):"), QStringLiteral("ej. 2, 3, n"), QStringLiteral("2")},
                {QStringLiteral("fn"), QStringLiteral("Función:"), QStringLiteral("ej. y"), QStringLiteral("y")},
                {QStringLiteral("var"), QStringLiteral("Respecto a:"), QStringLiteral("ej. x, t"), QStringLiteral("t")},
            },
            1,
        },
        {
            QStringLiteral("derivada_parcial"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Derivada parcial  (∂f / ∂x)"),
            QStringLiteral("Derivada parcial de Cálculo Multivariable (Mate 3)."),
            QStringLiteral("\\frac{\\partial @0@}{\\partial @1@}"),
            {
                {QStringLiteral("fn"), QStringLiteral("Función:"), QStringLiteral("ej. f, z, V, E"), QStringLiteral("f")},
                {QStringLiteral("var"), QStringLiteral("Variable:"), QStringLiteral("ej. x, y, r, t"), QStringLiteral("x")},
            },
            1,
        },
        {
            QStringLiteral("derivada_parcial2"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Derivada parcial 2° orden  (∂²f / ∂x∂y)"),
            QStringLiteral("Derivada parcial mixta o pura de segundo orden."),
            QStringLiteral("\\frac{\\partial^{2} @0@}{\\partial @1@ \\partial @2@}"),
            {
                {QStringLiteral("fn"), QStringLiteral("Función:"), QStringLiteral("ej. f, u"), QStringLiteral("f")},
                {QStringLiteral("v1"), QStringLiteral("Primera variable:"), QStringLiteral("ej. x"), QStringLiteral("x")},
                {QStringLiteral("v2"), QStringLiteral("Segunda variable:"), QStringLiteral("ej. y"), QStringLiteral("y")},
            },
            1,
        },
        {
            QStringLiteral("gradiente_dir"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Gradiente / Divergencia / Rotacional  (∇)"),
            QStringLiteral("Operador nabla para campos escalares y vectoriales (Mate 3 y Física 3)."),
            QStringLiteral("\\nabla @0@"),
            {
                {QStringLiteral("op"), QStringLiteral("Expresión tras ∇:"), QStringLiteral("ej. f, · E, × B"), QStringLiteral("f(x,y,z)")},
            },
            1,
        },
        {
            QStringLiteral("evaluacion_limites"),
            QStringLiteral("Límites y Derivadas (Mate 1–3)"),
            QStringLiteral("Evaluación en límites  ([F(x)]ₐᵇ)"),
            QStringLiteral("Notación de corchete con límite inferior y superior tras integrar."),
            QStringLiteral("\\left[@0@\\right]_{@1@}^{@2@}"),
            {
                {QStringLiteral("expr"), QStringLiteral("Primitiva F(x):"), QStringLiteral("ej. x^3 / 3"), QStringLiteral("\\frac{x^{3}}{3}")},
                {QStringLiteral("low"), QStringLiteral("Límite inferior:"), QStringLiteral("ej. 0"), QStringLiteral("0")},
                {QStringLiteral("high"), QStringLiteral("Límite superior:"), QStringLiteral("ej. 2"), QStringLiteral("2")},
            },
            1,
        },

        // ─── 3. Integrales y Series (Mate 2–4) ───────────────────────────
        {
            QStringLiteral("integral_indef"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral indefinida  (∫ f(x) dx)"),
            QStringLiteral("Integral indefinida simple con integrando y diferencial."),
            QStringLiteral("\\int @0@ \\, @1@"),
            {
                {QStringLiteral("expr"), QStringLiteral("Integrando f(x):"), QStringLiteral("ej. x^2 + 3x"), QStringLiteral("x^{2}")},
                {QStringLiteral("diff"), QStringLiteral("Diferencial:"), QStringLiteral("ej. dx, dt, du"), QStringLiteral("dx")},
            },
            1,
        },
        {
            QStringLiteral("integral_def"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral definida  (∫ₐᵇ f(x) dx)"),
            QStringLiteral("Integral con límite inferior y superior claros."),
            QStringLiteral("\\int_{@0@}^{@1@} @2@ \\, @3@"),
            {
                {QStringLiteral("low"), QStringLiteral("Límite inferior (a):"), QStringLiteral("ej. 0, -inf"), QStringLiteral("0")},
                {QStringLiteral("high"), QStringLiteral("Límite superior (b):"), QStringLiteral("ej. pi, inf"), QStringLiteral("\\pi")},
                {QStringLiteral("expr"), QStringLiteral("Integrando f(x):"), QStringLiteral("ej. sin(x)"), QStringLiteral("\\sin(x)")},
                {QStringLiteral("diff"), QStringLiteral("Diferencial:"), QStringLiteral("ej. dx, dt"), QStringLiteral("dx")},
            },
            2,
        },
        {
            QStringLiteral("integral_doble"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral doble sobre región  (∬ᵣ f dA)"),
            QStringLiteral("Integral sobre región R o área dA (Mate 3)."),
            QStringLiteral("\\iint_{@0@} @1@ \\, @2@"),
            {
                {QStringLiteral("reg"), QStringLiteral("Región / Subíndice:"), QStringLiteral("ej. R, D (opcional)"), QStringLiteral("R"), true},
                {QStringLiteral("expr"), QStringLiteral("Integrando:"), QStringLiteral("ej. f(x,y)"), QStringLiteral("f(x,y)")},
                {QStringLiteral("diff"), QStringLiteral("Diferenciales:"), QStringLiteral("ej. dA, dx dy, r dr dθ"), QStringLiteral("dA")},
            },
            1,
        },
        {
            QStringLiteral("integral_doble_lim"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral doble con límites  (∫ₐᵇ ∫_c^d f dy dx)"),
            QStringLiteral("Integral doble iterada con límite inferior y superior en ambas integrales (Mate 3)."),
            QStringLiteral("\\int_{@0@}^{@1@} \\int_{@2@}^{@3@} @4@ \\, @5@"),
            {
                {QStringLiteral("a1"), QStringLiteral("∫₁ Inf (a):"), QStringLiteral("ej. 0"), QStringLiteral("0")},
                {QStringLiteral("b1"), QStringLiteral("∫₁ Sup (b):"), QStringLiteral("ej. 2"), QStringLiteral("2")},
                {QStringLiteral("a2"), QStringLiteral("∫₂ Inf (c):"), QStringLiteral("ej. 0, x^2"), QStringLiteral("0")},
                {QStringLiteral("b2"), QStringLiteral("∫₂ Sup (d):"), QStringLiteral("ej. x, 1"), QStringLiteral("x")},
                {QStringLiteral("expr"), QStringLiteral("Integrando f(x,y):"), QStringLiteral("ej. x y + 1"), QStringLiteral("x y"), false, 2},
                {QStringLiteral("diff"), QStringLiteral("Diferenciales:"), QStringLiteral("ej. dy dx, r dr dθ"), QStringLiteral("dy\\,dx"), false, 2},
            },
            4,
        },
        {
            QStringLiteral("integral_triple"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral triple sobre sólido  (∭ₑ f dV)"),
            QStringLiteral("Integral de volumen sobre sólido E o Ω (Mate 3)."),
            QStringLiteral("\\iiint_{@0@} @1@ \\, @2@"),
            {
                {QStringLiteral("reg"), QStringLiteral("Región / Sólido:"), QStringLiteral("ej. E, V, Ω (opcional)"), QStringLiteral("E"), true},
                {QStringLiteral("expr"), QStringLiteral("Integrando:"), QStringLiteral("ej. ρ(x,y,z)"), QStringLiteral("\\rho(x,y,z)")},
                {QStringLiteral("diff"), QStringLiteral("Diferenciales:"), QStringLiteral("ej. dV, dz dy dx"), QStringLiteral("dV")},
            },
            1,
        },
        {
            QStringLiteral("integral_triple_lim"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral triple con límites  (∫ₐᵇ ∫_c^d ∫_e^g f dz dy dx)"),
            QStringLiteral("Integral triple iterada con límites en sus tres integrales (Mate 3)."),
            QStringLiteral("\\int_{@0@}^{@1@} \\int_{@2@}^{@3@} \\int_{@4@}^{@5@} @6@ \\, @7@"),
            {
                {QStringLiteral("a1"), QStringLiteral("∫₁ Inf (a):"), QStringLiteral("ej. 0"), QStringLiteral("0")},
                {QStringLiteral("b1"), QStringLiteral("∫₁ Sup (b):"), QStringLiteral("ej. 1"), QStringLiteral("1")},
                {QStringLiteral("a2"), QStringLiteral("∫₂ Inf (c):"), QStringLiteral("ej. 0"), QStringLiteral("0")},
                {QStringLiteral("b2"), QStringLiteral("∫₂ Sup (d):"), QStringLiteral("ej. 1-x"), QStringLiteral("1-x")},
                {QStringLiteral("a3"), QStringLiteral("∫₃ Inf (e):"), QStringLiteral("ej. 0"), QStringLiteral("0")},
                {QStringLiteral("b3"), QStringLiteral("∫₃ Sup (g):"), QStringLiteral("ej. x+y"), QStringLiteral("x+y")},
                {QStringLiteral("expr"), QStringLiteral("Integrando f:"), QStringLiteral("ej. x y z"), QStringLiteral("x y z")},
                {QStringLiteral("diff"), QStringLiteral("Diferenciales:"), QStringLiteral("ej. dz dy dx"), QStringLiteral("dz\\,dy\\,dx")},
            },
            4,
        },
        {
            QStringLiteral("integral_cerrada"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Integral cerrada  (∮ F·dr / Gauss / Ampère)"),
            QStringLiteral("Integral de línea o superficie cerrada (Mate 3 y Física 3)."),
            QStringLiteral("\\oint_{@0@} @1@ \\, @2@"),
            {
                {QStringLiteral("curve"), QStringLiteral("Curva / Superficie:"), QStringLiteral("ej. C, S (opcional)"), QStringLiteral("C"), true},
                {QStringLiteral("expr"), QStringLiteral("Integrando:"), QStringLiteral("ej. \\vec{F}, \\vec{E}"), QStringLiteral("\\vec{F}")},
                {QStringLiteral("diff"), QStringLiteral("Diferencial:"), QStringLiteral("ej. · dr, · dA"), QStringLiteral("\\cdot d\\vec{r}")},
            },
            1,
        },
        {
            QStringLiteral("sumatoria"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Sumatoria  (∑ᵢ₌₁ⁿ aᵢ)"),
            QStringLiteral("Suma discreta o serie de potencias / Fourier (Mate 2 y 4)."),
            QStringLiteral("\\sum_{@0@}^{@1@} @2@"),
            {
                {QStringLiteral("start"), QStringLiteral("Desde (abajo):"), QStringLiteral("ej. i=1, n=0"), QStringLiteral("n=1")},
                {QStringLiteral("end"), QStringLiteral("Hasta (arriba):"), QStringLiteral("ej. n, inf"), QStringLiteral("\\infty")},
                {QStringLiteral("term"), QStringLiteral("Término general:"), QStringLiteral("ej. a_n x^n"), QStringLiteral("a_{n} x^{n}")},
            },
            1,
        },
        {
            QStringLiteral("productoria"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("Productoria  (∏ᵢ₌₁ⁿ aᵢ)"),
            QStringLiteral("Producto indexado de factores."),
            QStringLiteral("\\prod_{@0@}^{@1@} @2@"),
            {
                {QStringLiteral("start"), QStringLiteral("Desde (abajo):"), QStringLiteral("ej. k=1"), QStringLiteral("k=1")},
                {QStringLiteral("end"), QStringLiteral("Hasta (arriba):"), QStringLiteral("ej. n"), QStringLiteral("n")},
                {QStringLiteral("term"), QStringLiteral("Factor:"), QStringLiteral("ej. (1 + x_k)"), QStringLiteral("a_{k}")},
            },
            1,
        },
        {
            QStringLiteral("edo_lineal_1"),
            QStringLiteral("Integrales y Series (Mate 2–4)"),
            QStringLiteral("EDO lineal 1er orden  (y' + P(x)y = Q(x))"),
            QStringLiteral("Ecuación diferencial ordinaria lineal estándar (Mate 4)."),
            QStringLiteral("\\frac{dy}{dx} + @0@\\,y = @1@"),
            {
                {QStringLiteral("px"), QStringLiteral("Coeficiente P(x):"), QStringLiteral("ej. 2x"), QStringLiteral("P(x)")},
                {QStringLiteral("qx"), QStringLiteral("Término Q(x):"), QStringLiteral("ej. e^{-x^2}"), QStringLiteral("Q(x)")},
            },
            1,
        },

        // ─── 4. Física 1–3 y Vectores ────────────────────────────────────
        {
            QStringLiteral("vector"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Vector con flecha  (v⃗)"),
            QStringLiteral("Cantidad vectorial (Fuerza, Velocidad, Campo E, Campo B)."),
            QStringLiteral("\\vec{@0@}"),
            {
                {QStringLiteral("sym"), QStringLiteral("Símbolo del vector:"), QStringLiteral("ej. v, F, a, E, B"), QStringLiteral("v")},
            },
            1,
        },
        {
            QStringLiteral("vector_unitario"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Vector unitario  (î, ĵ, k̂, û)"),
            QStringLiteral("Vector unitario con acento circunflejo."),
            QStringLiteral("\\hat{@0@}"),
            {
                {QStringLiteral("sym"), QStringLiteral("Letra unitaria:"), QStringLiteral("ej. i, j, k, r, u, n"), QStringLiteral("r")},
            },
            1,
        },
        {
            QStringLiteral("magnitud_norma"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Magnitud / Norma  (‖v‖)"),
            QStringLiteral("Norma o magnitud de un vector con doble barra (ej. ‖b‖, ‖a + b‖). Vacío inserta [ ] editable."),
            QStringLiteral("\\left\\|@0@\\right\\|"),
            {
                {QStringLiteral("expr"), QStringLiteral("Contenido dentro de ‖  ‖:"), QStringLiteral("ej. b, a + b, v  (vacío = [ ])"), QStringLiteral("b")},
            },
            1,
        },
        {
            QStringLiteral("magnitud_cuadrada"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Magnitud al cuadrado  (‖v‖²)"),
            QStringLiteral("Norma al cuadrado para producto escalar y energía (‖b‖² = b · b)."),
            QStringLiteral("\\left\\|@0@\\right\\|^{2}"),
            {
                {QStringLiteral("expr"), QStringLiteral("Contenido dentro de ‖  ‖²:"), QStringLiteral("ej. b, v, F  (vacío = [ ])"), QStringLiteral("b")},
            },
            1,
        },
        {
            QStringLiteral("promedio_barra"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Valor medio / Promedio  (x̄)"),
            QStringLiteral("Media aritmética o velocidad/fuerza promedio."),
            QStringLiteral("\\bar{@0@}"),
            {
                {QStringLiteral("sym"), QStringLiteral("Variable:"), QStringLiteral("ej. x, v, F"), QStringLiteral("v")},
            },
            1,
        },
        {
            QStringLiteral("derivada_newton"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Derivada temporal punto  (ẋ)"),
            QStringLiteral("Notación de Newton para derivada respecto al tiempo."),
            QStringLiteral("\\dot{@0@}"),
            {
                {QStringLiteral("sym"), QStringLiteral("Coordenada:"), QStringLiteral("ej. x, r, theta"), QStringLiteral("x")},
            },
            1,
        },
        {
            QStringLiteral("segunda_derivada_newton"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("2ª derivada temporal  (ẍ)"),
            QStringLiteral("Aceleración en mecánica clásica u oscilaciones (Física 1–2)."),
            QStringLiteral("\\ddot{@0@}"),
            {
                {QStringLiteral("sym"), QStringLiteral("Coordenada:"), QStringLiteral("ej. x, theta"), QStringLiteral("x")},
            },
            1,
        },
        {
            QStringLiteral("producto_punto"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Producto punto  (A⃗ · B⃗)"),
            QStringLiteral("Producto escalar (Trabajo, Flujo eléctrico/magnético)."),
            QStringLiteral("\\vec{@0@} \\cdot \\vec{@1@}"),
            {
                {QStringLiteral("a"), QStringLiteral("Primer vector:"), QStringLiteral("ej. F, E, a"), QStringLiteral("F")},
                {QStringLiteral("b"), QStringLiteral("Segundo vector:"), QStringLiteral("ej. r, d, b"), QStringLiteral("r")},
            },
            2,
        },
        {
            QStringLiteral("producto_cruz"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Producto cruz  (A⃗ × B⃗)"),
            QStringLiteral("Producto vectorial (Torque, Fuerza de Lorentz, Momento angular)."),
            QStringLiteral("\\vec{@0@} \\times \\vec{@1@}"),
            {
                {QStringLiteral("a"), QStringLiteral("Primer vector:"), QStringLiteral("ej. r, v, qv"), QStringLiteral("r")},
                {QStringLiteral("b"), QStringLiteral("Segundo vector:"), QStringLiteral("ej. F, B"), QStringLiteral("F")},
            },
            2,
        },
        {
            QStringLiteral("newton_segunda_ley"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("2ª Ley de Newton  (∑F = m·a)"),
            QStringLiteral("Sumatoria de fuerzas en un eje o vectorial (Física 1)."),
            QStringLiteral("\\sum F_{@0@} = @1@\\,@2@"),
            {
                {QStringLiteral("axis"), QStringLiteral("Eje / Subíndice:"), QStringLiteral("ej. x, y, r, neta"), QStringLiteral("x")},
                {QStringLiteral("mass"), QStringLiteral("Masa (m):"), QStringLiteral("ej. m"), QStringLiteral("m")},
                {QStringLiteral("acc"), QStringLiteral("Aceleración:"), QStringLiteral("ej. a_x, g"), QStringLiteral("a_{x}")},
            },
            3,
        },
        {
            QStringLiteral("gauss_flujo"),
            QStringLiteral("Física 1–3 y Vectores"),
            QStringLiteral("Ley de Gauss / Flujo  (∮ E⃗·dA⃗ = q / ε₀)"),
            QStringLiteral("Flujo de campo eléctrico o magnético en superficie cerrada (Física 3)."),
            QStringLiteral("\\oint \\vec{@0@} \\cdot d\\vec{@1@} = \\frac{@2@}{@3@}"),
            {
                {QStringLiteral("field"), QStringLiteral("Campo:"), QStringLiteral("ej. E, B"), QStringLiteral("E")},
                {QStringLiteral("surf"), QStringLiteral("Superficie:"), QStringLiteral("ej. A, S"), QStringLiteral("A")},
                {QStringLiteral("num"), QStringLiteral("Numerador derecho:"), QStringLiteral("ej. q_{enc}, Q"), QStringLiteral("q_{enc}")},
                {QStringLiteral("den"), QStringLiteral("Denominador:"), QStringLiteral("ej. \\varepsilon_0"), QStringLiteral("\\varepsilon_{0}")},
            },
            2,
        },

        // ─── 5. Matrices, Determinantes y Sistemas ───────────────────────
        {
            QStringLiteral("vector_col_3"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Vector columna 3D  (x; y; z)"),
            QStringLiteral("Vector en R³ entre paréntesis."),
            QStringLiteral("\\begin{pmatrix} @0@ \\\\ @1@ \\\\ @2@ \\end{pmatrix}"),
            {
                {QStringLiteral("x"), QStringLiteral("Componente x:"), QStringLiteral("ej. x"), QStringLiteral("1")},
                {QStringLiteral("y"), QStringLiteral("Componente y:"), QStringLiteral("ej. y"), QStringLiteral("-2")},
                {QStringLiteral("z"), QStringLiteral("Componente z:"), QStringLiteral("ej. z"), QStringLiteral("4")},
            },
            1,
        },
        {
            QStringLiteral("matriz_2x2"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Matriz 2×2  [ ]"),
            QStringLiteral("Matriz cuadrada 2×2 entre corchetes."),
            QStringLiteral("\\begin{bmatrix} @0@ & @1@ \\\\ @2@ & @3@ \\end{bmatrix}"),
            {
                {QStringLiteral("a11"), QStringLiteral("a₁₁:"), QStringLiteral("f1 c1"), QStringLiteral("a")},
                {QStringLiteral("a12"), QStringLiteral("a₁₂:"), QStringLiteral("f1 c2"), QStringLiteral("b")},
                {QStringLiteral("a21"), QStringLiteral("a₂₁:"), QStringLiteral("f2 c1"), QStringLiteral("c")},
                {QStringLiteral("a22"), QStringLiteral("a₂₂:"), QStringLiteral("f2 c2"), QStringLiteral("d")},
            },
            2,
        },
        {
            QStringLiteral("matriz_3x3"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Matriz 3×3  [ ]"),
            QStringLiteral("Matriz cuadrada 3×3 para transformaciones y sistemas 3×3."),
            QStringLiteral("\\begin{bmatrix} @0@ & @1@ & @2@ \\\\ @3@ & @4@ & @5@ \\\\ @6@ & @7@ & @8@ \\end{bmatrix}"),
            {
                {QStringLiteral("a11"), QStringLiteral("a₁₁:"), QStringLiteral(""), QStringLiteral("1")},
                {QStringLiteral("a12"), QStringLiteral("a₁₂:"), QStringLiteral(""), QStringLiteral("0")},
                {QStringLiteral("a13"), QStringLiteral("a₁₃:"), QStringLiteral(""), QStringLiteral("0")},
                {QStringLiteral("a21"), QStringLiteral("a₂₁:"), QStringLiteral(""), QStringLiteral("0")},
                {QStringLiteral("a22"), QStringLiteral("a₂₂:"), QStringLiteral(""), QStringLiteral("1")},
                {QStringLiteral("a23"), QStringLiteral("a₂₃:"), QStringLiteral(""), QStringLiteral("0")},
                {QStringLiteral("a31"), QStringLiteral("a₃₁:"), QStringLiteral(""), QStringLiteral("0")},
                {QStringLiteral("a32"), QStringLiteral("a₃₂:"), QStringLiteral(""), QStringLiteral("0")},
                {QStringLiteral("a33"), QStringLiteral("a₃₃:"), QStringLiteral(""), QStringLiteral("1")},
            },
            3,
        },
        {
            QStringLiteral("det_2x2"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Determinante 2×2  | |"),
            QStringLiteral("Determinante de matriz 2×2."),
            QStringLiteral("\\begin{vmatrix} @0@ & @1@ \\\\ @2@ & @3@ \\end{vmatrix}"),
            {
                {QStringLiteral("a11"), QStringLiteral("a₁₁:"), QStringLiteral(""), QStringLiteral("a")},
                {QStringLiteral("a12"), QStringLiteral("a₁₂:"), QStringLiteral(""), QStringLiteral("b")},
                {QStringLiteral("a21"), QStringLiteral("a₂₁:"), QStringLiteral(""), QStringLiteral("c")},
                {QStringLiteral("a22"), QStringLiteral("a₂₂:"), QStringLiteral(""), QStringLiteral("d")},
            },
            2,
        },
        {
            QStringLiteral("det_3x3"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Determinante 3×3  | |  (Producto cruz)"),
            QStringLiteral("Determinante 3×3 ideal para producto vectorial (î, ĵ, k̂) o Jacobianos."),
            QStringLiteral("\\begin{vmatrix} @0@ & @1@ & @2@ \\\\ @3@ & @4@ & @5@ \\\\ @6@ & @7@ & @8@ \\end{vmatrix}"),
            {
                {QStringLiteral("a11"), QStringLiteral("f1 c1:"), QStringLiteral(""), QStringLiteral("\\hat{i}")},
                {QStringLiteral("a12"), QStringLiteral("f1 c2:"), QStringLiteral(""), QStringLiteral("\\hat{j}")},
                {QStringLiteral("a13"), QStringLiteral("f1 c3:"), QStringLiteral(""), QStringLiteral("\\hat{k}")},
                {QStringLiteral("a21"), QStringLiteral("f2 c1:"), QStringLiteral(""), QStringLiteral("A_{x}")},
                {QStringLiteral("a22"), QStringLiteral("f2 c2:"), QStringLiteral(""), QStringLiteral("A_{y}")},
                {QStringLiteral("a23"), QStringLiteral("f2 c3:"), QStringLiteral(""), QStringLiteral("A_{z}")},
                {QStringLiteral("a31"), QStringLiteral("f3 c1:"), QStringLiteral(""), QStringLiteral("B_{x}")},
                {QStringLiteral("a32"), QStringLiteral("f3 c2:"), QStringLiteral(""), QStringLiteral("B_{y}")},
                {QStringLiteral("a33"), QStringLiteral("f3 c3:"), QStringLiteral(""), QStringLiteral("B_{z}")},
            },
            3,
        },
        {
            QStringLiteral("funcion_trozos_2"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Función a trozos / Sistema  (2 casos { )"),
            QStringLiteral("Llave grande de dos ramas para funciones por partes o sistemas 2×2."),
            QStringLiteral("\\begin{cases} @0@, & @1@ \\\\ @2@, & @3@ \\end{cases}"),
            {
                {QStringLiteral("e1"), QStringLiteral("Caso 1 (expresión):"), QStringLiteral("ej. x^2"), QStringLiteral("x^{2}")},
                {QStringLiteral("c1"), QStringLiteral("Condición 1:"), QStringLiteral("ej. x >= 0"), QStringLiteral("x \\ge 0")},
                {QStringLiteral("e2"), QStringLiteral("Caso 2 (expresión):"), QStringLiteral("ej. -x"), QStringLiteral("-x")},
                {QStringLiteral("c2"), QStringLiteral("Condición 2:"), QStringLiteral("ej. x < 0"), QStringLiteral("x < 0")},
            },
            2,
        },
        {
            QStringLiteral("funcion_trozos_3"),
            QStringLiteral("Matrices, Determinantes y Sistemas"),
            QStringLiteral("Función a trozos  (3 casos { )"),
            QStringLiteral("Llave grande de tres ramas para funciones por partes."),
            QStringLiteral("\\begin{cases} @0@, & @1@ \\\\ @2@, & @3@ \\\\ @4@, & @5@ \\end{cases}"),
            {
                {QStringLiteral("e1"), QStringLiteral("Caso 1:"), QStringLiteral("ej. 0"), QStringLiteral("0")},
                {QStringLiteral("c1"), QStringLiteral("Condición 1:"), QStringLiteral("ej. x < 0"), QStringLiteral("x < 0")},
                {QStringLiteral("e2"), QStringLiteral("Caso 2:"), QStringLiteral("ej. x"), QStringLiteral("x")},
                {QStringLiteral("c2"), QStringLiteral("Condición 2:"), QStringLiteral("ej. 0 <= x <= 1"), QStringLiteral("0 \\le x \\le 1")},
                {QStringLiteral("e3"), QStringLiteral("Caso 3:"), QStringLiteral("ej. 1"), QStringLiteral("1")},
                {QStringLiteral("c3"), QStringLiteral("Condición 3:"), QStringLiteral("ej. x > 1"), QStringLiteral("x > 1")},
            },
            2,
        },
    };
    return list;
}

const MathFormulaTemplate* MathFormulaCatalog::findById(const QString& id) {
    for (const auto& t : templates()) {
        if (t.id == id) {
            return &t;
        }
    }
    return nullptr;
}

const QVector<MathSymbolItem>& MathFormulaCatalog::quickSymbols() {
    static const QVector<MathSymbolItem> quick = {
        {QStringLiteral("θ"), QStringLiteral("θ   Theta (ángulo)"), QStringLiteral("\\theta")},
        {QStringLiteral("α"), QStringLiteral("α   Alfa (ángulo)"), QStringLiteral("\\alpha")},
        {QStringLiteral("β"), QStringLiteral("β   Beta (ángulo)"), QStringLiteral("\\beta")},
        {QStringLiteral("°"), QStringLiteral("°   Grado sexagesimal"), QStringLiteral("\\degree")},
        {QStringLiteral("π"), QStringLiteral("π   Pi (3.1416…)"), QStringLiteral("\\pi")},
        {QStringLiteral("Δ"), QStringLiteral("Δ   Delta (cambio / incremento)"), QStringLiteral("\\Delta")},
        {QStringLiteral("∞"), QStringLiteral("∞   Infinito"), QStringLiteral("\\infty")},
        {QStringLiteral("·"), QStringLiteral("·   Producto punto (escalar)"), QStringLiteral("\\cdot")},
        {QStringLiteral("≈"), QStringLiteral("≈   Aproximadamente igual"), QStringLiteral("\\approx")},
    };
    return quick;
}

const QVector<MathSymbolCategory>& MathFormulaCatalog::symbolCategories() {
    static const QVector<MathSymbolCategory> cats = {
        {
            QStringLiteral("Ángulos y Letras griegas"),
            {
                {QStringLiteral("θ"), QStringLiteral("θ   Theta (ángulo principal)"), QStringLiteral("\\theta")},
                {QStringLiteral("α"), QStringLiteral("α   Alfa (ángulo / aceleración)"), QStringLiteral("\\alpha")},
                {QStringLiteral("β"), QStringLiteral("β   Beta (ángulo / plano)"), QStringLiteral("\\beta")},
                {QStringLiteral("γ"), QStringLiteral("γ   Gamma (ángulo / factor)"), QStringLiteral("\\gamma")},
                {QStringLiteral("δ"), QStringLiteral("δ   Delta minúscula (variación)"), QStringLiteral("\\delta")},
                {QStringLiteral("ε"), QStringLiteral("ε   Épsilon (límite / permitividad)"), QStringLiteral("\\varepsilon")},
                {QStringLiteral("λ"), QStringLiteral("λ   Lambda (autovalor / long. onda)"), QStringLiteral("\\lambda")},
                {QStringLiteral("μ"), QStringLiteral("μ   Mu (fricción / permeabilidad)"), QStringLiteral("\\mu")},
                {QStringLiteral("π"), QStringLiteral("π   Pi"), QStringLiteral("\\pi")},
                {QStringLiteral("ρ"), QStringLiteral("ρ   Rho (densidad / radio)"), QStringLiteral("\\rho")},
                {QStringLiteral("σ"), QStringLiteral("σ   Sigma minúscula (esfuerzo / desvío)"), QStringLiteral("\\sigma")},
                {QStringLiteral("φ"), QStringLiteral("φ   Phi (ángulo azimutal / potencial)"), QStringLiteral("\\phi")},
                {QStringLiteral("ω"), QStringLiteral("ω   Omega minúscula (vel. angular)"), QStringLiteral("\\omega")},
            },
        },
        {
            QStringLiteral("Mayúsculas griegas y Cálculo"),
            {
                {QStringLiteral("Δ"), QStringLiteral("Δ   Delta mayúscula (incremento)"), QStringLiteral("\\Delta")},
                {QStringLiteral("Σ"), QStringLiteral("Σ   Sigma mayúscula (sumatoria)"), QStringLiteral("\\Sigma")},
                {QStringLiteral("Ω"), QStringLiteral("Ω   Omega mayúscula (ohmios / región)"), QStringLiteral("\\Omega")},
                {QStringLiteral("Φ"), QStringLiteral("Φ   Phi mayúscula (flujo eléctrico/mag.)"), QStringLiteral("\\Phi")},
                {QStringLiteral("Θ"), QStringLiteral("Θ   Theta mayúscula"), QStringLiteral("\\Theta")},
                {QStringLiteral("∂"), QStringLiteral("∂   Derivada parcial"), QStringLiteral("\\partial")},
                {QStringLiteral("∇"), QStringLiteral("∇   Nabla (gradiente / rotacional)"), QStringLiteral("\\nabla")},
                {QStringLiteral("∞"), QStringLiteral("∞   Infinito"), QStringLiteral("\\infty")},
                {QStringLiteral("′"), QStringLiteral("′   Prima (derivada f′)"), QStringLiteral("\\prime")},
            },
        },
        {
            QStringLiteral("Geometría, Vectores y Operadores"),
            {
                {QStringLiteral("°"), QStringLiteral("°   Grado sexagesimal"), QStringLiteral("\\degree")},
                {QStringLiteral("∠"), QStringLiteral("∠   Símbolo de ángulo"), QStringLiteral("\\angle")},
                {QStringLiteral("⊥"), QStringLiteral("⊥   Perpendicular (ortogonal)"), QStringLiteral("\\perp")},
                {QStringLiteral("∥"), QStringLiteral("∥   Paralelo"), QStringLiteral("\\parallel")},
                {QStringLiteral("△"), QStringLiteral("△   Triángulo"), QStringLiteral("\\triangle")},
                {QStringLiteral("·"), QStringLiteral("·   Producto punto (escalar)"), QStringLiteral("\\cdot")},
                {QStringLiteral("×"), QStringLiteral("×   Producto cruz (vectorial)"), QStringLiteral("\\times")},
                {QStringLiteral("∘"), QStringLiteral("∘   Composición de funciones"), QStringLiteral("\\circ")},
                {QStringLiteral("±"), QStringLiteral("±   Más o menos"), QStringLiteral("\\pm")},
            },
        },
        {
            QStringLiteral("Relaciones y Desigualdades"),
            {
                {QStringLiteral("≈"), QStringLiteral("≈   Aproximadamente igual"), QStringLiteral("\\approx")},
                {QStringLiteral("≠"), QStringLiteral("≠   Distinto de (no igual)"), QStringLiteral("\\neq")},
                {QStringLiteral("≤"), QStringLiteral("≤   Menor o igual que"), QStringLiteral("\\le")},
                {QStringLiteral("≥"), QStringLiteral("≥   Mayor o igual que"), QStringLiteral("\\ge")},
                {QStringLiteral("≡"), QStringLiteral("≡   Idéntico / Congruente"), QStringLiteral("\\equiv")},
                {QStringLiteral("∝"), QStringLiteral("∝   Proporcional a"), QStringLiteral("\\propto")},
                {QStringLiteral("≪"), QStringLiteral("≪   Mucho menor que"), QStringLiteral("\\ll")},
                {QStringLiteral("≫"), QStringLiteral("≫   Mucho mayor que"), QStringLiteral("\\gg")},
            },
        },
        {
            QStringLiteral("Flechas, Lógica y Conjuntos"),
            {
                {QStringLiteral("→"), QStringLiteral("→   Tiende a / Flecha simple"), QStringLiteral("\\to")},
                {QStringLiteral("⇒"), QStringLiteral("⇒   Entonces / Implica"), QStringLiteral("\\Rightarrow")},
                {QStringLiteral("⇔"), QStringLiteral("⇔   Si y solo si (equivalencia)"), QStringLiteral("\\Leftrightarrow")},
                {QStringLiteral("∈"), QStringLiteral("∈   Pertenece a"), QStringLiteral("\\in")},
                {QStringLiteral("∉"), QStringLiteral("∉   No pertenece a"), QStringLiteral("\\notin")},
                {QStringLiteral("⊂"), QStringLiteral("⊂   Subconjunto propio"), QStringLiteral("\\subset")},
                {QStringLiteral("⊆"), QStringLiteral("⊆   Subconjunto o igual"), QStringLiteral("\\subseteq")},
                {QStringLiteral("∪"), QStringLiteral("∪   Unión de conjuntos"), QStringLiteral("\\cup")},
                {QStringLiteral("∩"), QStringLiteral("∩   Intersección de conjuntos"), QStringLiteral("\\cap")},
                {QStringLiteral("∅"), QStringLiteral("∅   Conjunto vacío"), QStringLiteral("\\emptyset")},
                {QStringLiteral("∀"), QStringLiteral("∀   Para todo (cuantificador)"), QStringLiteral("\\forall")},
                {QStringLiteral("∃"), QStringLiteral("∃   Existe"), QStringLiteral("\\exists")},
                {QStringLiteral("∴"), QStringLiteral("∴   Por lo tanto"), QStringLiteral("\\therefore")},
            },
        },
    };
    return cats;
}

QString MathFormulaCatalog::normalizeHumanFieldInput(const QString& raw) {
    QString s = raw.trimmed();
    if (s.isEmpty()) {
        return {};
    }

    // Unicode superscript digits & common shorthand -> LaTeX
    s.replace(QStringLiteral("²"), QStringLiteral("^{2}"));
    s.replace(QStringLiteral("³"), QStringLiteral("^{3}"));
    s.replace(QStringLiteral("−"), QStringLiteral("-"));
    s.replace(QStringLiteral("->"), QStringLiteral(" \\to "));
    s.replace(QStringLiteral("<="), QStringLiteral(" \\le "));
    s.replace(QStringLiteral(">="), QStringLiteral(" \\ge "));
    s.replace(QStringLiteral("!="), QStringLiteral(" \\ne "));
    s.replace(QStringLiteral("+-"), QStringLiteral(" \\pm "));
    s.replace(QStringLiteral("~="), QStringLiteral(" \\approx "));

    // Balanced helper macros like sqrt(expr), vec(v), hat(i), bar(x), frac(a,b), abs(x), norm(v)
    s = replaceBalancedFunctionCall(s, QStringLiteral("sqrt"), QStringLiteral("\\sqrt"));
    s = replaceBalancedFunctionCall(s, QStringLiteral("vec"), QStringLiteral("\\vec"));
    s = replaceBalancedFunctionCall(s, QStringLiteral("hat"), QStringLiteral("\\hat"));
    s = replaceBalancedFunctionCall(s, QStringLiteral("bar"), QStringLiteral("\\bar"));
    s = replaceBalancedFunctionCall(s, QStringLiteral("dot"), QStringLiteral("\\dot"));
    s = replaceBalancedFunctionCall(s, QStringLiteral("ddot"), QStringLiteral("\\ddot"));
    s = replaceBalancedFunctionCall(s, QStringLiteral("frac"), QStringLiteral("\\frac"), true);

    static const QRegularExpression reNormPipe(QStringLiteral("(?<!\\\\)\\|\\|([^|]+)\\|\\|"));
    s.replace(reNormPipe, QStringLiteral("\\left\\| \\1 \\right\\|"));
    static const QRegularExpression reNormFn(QStringLiteral("(?<![\\\\A-Za-z])(?:norm|mag)\\(([^()]+)\\)"));
    s.replace(reNormFn, QStringLiteral("\\left\\| \\1 \\right\\|"));
    static const QRegularExpression reAbsFn(QStringLiteral("(?<![\\\\A-Za-z])abs\\(([^()]+)\\)"));
    s.replace(reAbsFn, QStringLiteral("\\left| \\1 \\right|"));

    // Greek words & common symbols written in plain text (avoid matching already escaped \words).
    struct WordSub {
        const char* word;
        const char* latex;
    };
    static const WordSub kWords[] = {
        {"infinito", "\\infty"},
        {"infty", "\\infty"},
        {"inf", "\\infty"},
        {"alpha", "\\alpha"},
        {"beta", "\\beta"},
        {"gamma", "\\gamma"},
        {"delta", "\\delta"},
        {"Delta", "\\Delta"},
        {"epsilon", "\\epsilon"},
        {"varepsilon", "\\varepsilon"},
        {"theta", "\\theta"},
        {"Theta", "\\Theta"},
        {"lambda", "\\lambda"},
        {"Lambda", "\\Lambda"},
        {"sigma", "\\sigma"},
        {"Sigma", "\\Sigma"},
        {"omega", "\\omega"},
        {"Omega", "\\Omega"},
        {"phi", "\\phi"},
        {"Phi", "\\Phi"},
        {"psi", "\\psi"},
        {"rho", "\\rho"},
        {"tau", "\\tau"},
        {"mu", "\\mu"},
        {"pi", "\\pi"},
        {"nabla", "\\nabla"},
        {"partial", "\\partial"},
        {"cdot", "\\cdot"},
        {"times", "\\times"},
        {"sen", "\\sin"},
        {"sin", "\\sin"},
        {"cos", "\\cos"},
        {"tan", "\\tan"},
        {"ln", "\\ln"},
        {"log", "\\log"},
    };
    for (const auto& ws : kWords) {
        const QString pattern = QStringLiteral("(?<![\\\\A-Za-z])%1(?![A-Za-z])").arg(QLatin1String(ws.word));
        s.replace(QRegularExpression(pattern), QString::fromUtf8(ws.latex));
    }

    // Support x^(n+1) / x_(i+1) without forcing manual curly braces.
    static const QRegularExpression rePowParen(QStringLiteral("\\^\\(([^()]+)\\)"));
    s.replace(rePowParen, QStringLiteral("^{\\1}"));
    static const QRegularExpression reSubParen(QStringLiteral("_\\(([^()]+)\\)"));
    s.replace(reSubParen, QStringLiteral("_{\\1}"));

    return s.simplified();
}

QString MathFormulaCatalog::buildLatex(const MathFormulaTemplate& tmpl, const QStringList& rawFieldValues) {
    QStringList resolved;
    resolved.reserve(tmpl.fields.size());
    for (int i = 0; i < tmpl.fields.size(); ++i) {
        const QString rawVal = (i < rawFieldValues.size()) ? rawFieldValues.at(i) : QString();
        QString val = normalizeHumanFieldInput(rawVal);
        if (val.isEmpty()) {
            val = tmpl.fields.at(i).optionalSlotIfEmpty ? QString() : QStringLiteral("\\slot");
        }
        resolved.push_back(val);
    }

    // Single-pass left-to-right token substitution prevents user values (like \frac{1}{x} or x^{2})
    // from ever colliding with subsequent placeholder indices.
    static const QRegularExpression reFieldToken(QStringLiteral("@(\\d+)@"));
    QString out;
    out.reserve(tmpl.pattern.size() + 32);
    int lastPos = 0;
    QRegularExpressionMatchIterator it = reFieldToken.globalMatch(tmpl.pattern);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out.append(tmpl.pattern.mid(lastPos, m.capturedStart() - lastPos));
        const int idx = m.captured(1).toInt();
        if (idx >= 0 && idx < resolved.size()) {
            out.append(resolved.at(idx));
        }
        lastPos = m.capturedEnd();
    }
    out.append(tmpl.pattern.mid(lastPos));

    // Strip empty optional sub/sup groups such as \iint_{} or \oint_{} while keeping \slot groups intact.
    out.replace(QStringLiteral("_{}"), QString());
    out.replace(QStringLiteral("^{}"), QString());
    return MathLayout::normalizeLatex(out);
}

// ─── Embedded Stylus / Mouse Mini Handwriting Pad ─────────────────────────────

class MiniInkPadWidget : public QWidget {
public:
    explicit MiniInkPadWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(86);
        setAttribute(Qt::WA_TabletTracking, true);
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setToolTip(QStringLiteral("Dibuja aquí con el lápiz o ratón y pulsa 'Pasar al campo'."));
    }

    void clear() {
        m_strokes.clear();
        m_current = Stroke{};
        m_drawing = false;
        update();
    }

    bool hasInk() const { return !m_strokes.isEmpty(); }
    const QVector<Stroke>& strokes() const { return m_strokes; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = rect().adjusted(1, 1, -1, -1);
        p.setBrush(QColor(255, 255, 255));
        p.setPen(QPen(QColor(86, 98, 120), 1.2));
        p.drawRoundedRect(r, 6.0, 6.0);

        // Baseline & faint guide rule
        p.setPen(QPen(QColor(218, 226, 240), 1.0, Qt::DashLine));
        const double baseY = height() * 0.72;
        p.drawLine(QPointF(10.0, baseY), QPointF(width() - 10.0, baseY));

        if (m_strokes.isEmpty() && !m_drawing) {
            p.setPen(QColor(156, 165, 180));
            QFont f = font();
            f.setPointSize(9);
            p.setFont(f);
            p.drawText(rect().adjusted(8, 4, -8, -4), Qt::AlignCenter,
                       QStringLiteral("Área opcional de escritura a mano (lápiz o ratón)"));
            return;
        }

        auto drawOneStroke = [&p](const Stroke& st) {
            if (st.points.isEmpty()) {
                return;
            }
            p.setPen(QPen(QColor(25, 32, 48), 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (st.points.size() == 1) {
                p.drawPoint(QPointF(st.points[0].x, st.points[0].y));
                return;
            }
            QPainterPath path;
            path.moveTo(st.points[0].x, st.points[0].y);
            for (int i = 1; i < st.points.size(); ++i) {
                path.lineTo(st.points[i].x, st.points[i].y);
            }
            p.drawPath(path);
        };

        for (const auto& s : m_strokes) {
            drawOneStroke(s);
        }
        if (m_drawing) {
            drawOneStroke(m_current);
        }
    }

    void tabletEvent(QTabletEvent* ev) override {
        const QPointF pt = ev->position();
        switch (ev->type()) {
        case QEvent::TabletPress:
            m_tabletDown = true;
            beginStroke(pt, ev->pressure());
            ev->accept();
            break;
        case QEvent::TabletMove:
            if (m_drawing) {
                appendPoint(pt, ev->pressure());
                ev->accept();
            }
            break;
        case QEvent::TabletRelease:
            if (m_drawing) {
                endStroke();
                ev->accept();
            }
            m_tabletDown = false;
            break;
        default:
            ev->ignore();
            break;
        }
    }

    void mousePressEvent(QMouseEvent* ev) override {
        if (m_tabletDown || ev->button() != Qt::LeftButton) {
            return;
        }
        beginStroke(ev->position(), 1.0f);
        ev->accept();
    }

    void mouseMoveEvent(QMouseEvent* ev) override {
        if (m_tabletDown || !m_drawing) {
            return;
        }
        appendPoint(ev->position(), 1.0f);
        ev->accept();
    }

    void mouseReleaseEvent(QMouseEvent* ev) override {
        if (m_tabletDown || !m_drawing || ev->button() != Qt::LeftButton) {
            return;
        }
        endStroke();
        ev->accept();
    }

private:
    void beginStroke(const QPointF& pt, float pressure) {
        m_drawing = true;
        m_current = Stroke{};
        m_current.color = QColor(25, 32, 48);
        m_current.baseWidth = 2.2;
        m_current.points.push_back(StrokePoint{pt.x(), pt.y(), pressure > 0.0f ? pressure : 1.0f});
        update();
    }

    void appendPoint(const QPointF& pt, float pressure) {
        if (!m_current.points.isEmpty()) {
            const auto& last = m_current.points.last();
            if (std::hypot(pt.x() - last.x, pt.y() - last.y) < 1.2) {
                return;
            }
        }
        m_current.points.push_back(StrokePoint{pt.x(), pt.y(), pressure > 0.0f ? pressure : 1.0f});
        update();
    }

    void endStroke() {
        m_drawing = false;
        if (!m_current.points.isEmpty()) {
            m_strokes.push_back(std::move(m_current));
        }
        m_current = Stroke{};
        update();
    }

    QVector<Stroke> m_strokes;
    Stroke m_current;
    bool m_drawing = false;
    bool m_tabletDown = false;
};

// ─── Sheet Reference Snapshot Viewer ────────────────────────────────────────

class SheetReferenceWidget : public QWidget {
public:
    explicit SheetReferenceWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumHeight(130);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setCursor(Qt::OpenHandCursor);
        setToolTip(QStringLiteral("Arrastra para desplazarte por el fragmento de tu hoja · Rueda del ratón para hacer zoom · Doble clic para restablecer"));
    }

    void setSnapshot(const QPixmap& snapshot) {
        m_snapshot = snapshot;
        m_userZoom = 1.0;
        m_panOffset = QPointF(0.0, 0.0);
        m_inkCropRect = QRect();

        if (!m_snapshot.isNull()) {
            const QImage img = m_snapshot.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            const int w = img.width();
            const int h = img.height();
            int minX = w;
            int minY = h;
            int maxX = -1;
            int maxY = -1;
            const int margin = 2;
            for (int y = margin; y < h - margin; y += 2) {
                const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                for (int x = margin; x < w - margin; x += 2) {
                    const QRgb px = row[x];
                    const int r = qRed(px);
                    const int g = qGreen(px);
                    const int b = qBlue(px);
                    const int cmin = std::min({r, g, b});
                    const int cmax = std::max({r, g, b});
                    // Detect pen ink, colored markers, shapes, highlights, and images while ignoring paper/light grid lines.
                    if (cmin < 200 || (cmax - cmin) > 34) {
                        minX = std::min(minX, x);
                        minY = std::min(minY, y);
                        maxX = std::max(maxX, x);
                        maxY = std::max(maxY, y);
                    }
                }
            }
            if (maxX - minX >= 24 && maxY - minY >= 20) {
                const double dpr = std::max(1.0, m_snapshot.devicePixelRatio());
                const int padX = static_cast<int>(std::round(26.0 * dpr));
                const int padY = static_cast<int>(std::round(18.0 * dpr));
                m_inkCropRect = QRect(QPoint(std::max(0, minX - padX), std::max(0, minY - padY)),
                                      QPoint(std::min(w - 1, maxX + padX), std::min(h - 1, maxY + padY)));
            } else {
                m_inkCropRect = QRect(QPoint(0, 0), QSize(w, h));
            }
        }
        update();
    }

    bool hasSnapshot() const { return !m_snapshot.isNull(); }
    QRect inkCropRect() const { return m_inkCropRect; }

    void setAutoCropInk(bool enabled) {
        if (m_autoCropInk != enabled) {
            m_autoCropInk = enabled;
            m_userZoom = 1.0;
            m_panOffset = QPointF(0.0, 0.0);
            update();
        }
    }
    bool autoCropInk() const { return m_autoCropInk; }

    void adjustZoom(double factor) {
        m_userZoom = std::clamp(m_userZoom * factor, 0.75, 4.0);
        update();
    }

    void resetView() {
        m_userZoom = 1.0;
        m_panOffset = QPointF(0.0, 0.0);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRectF frame = rect().adjusted(2, 2, -2, -2);
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor(72, 85, 108), 1.3));
        p.drawRoundedRect(frame, 6.0, 6.0);

        if (m_snapshot.isNull()) {
            p.setPen(QColor(130, 140, 156));
            p.drawText(frame, Qt::AlignCenter, QStringLiteral("Sin captura previa de hoja."));
            return;
        }

        const QRect fullImgRect(QPoint(0, 0), m_snapshot.size());
        const QRectF srcRect = (m_autoCropInk && m_inkCropRect.isValid() && !m_inkCropRect.isEmpty())
                                   ? QRectF(m_inkCropRect)
                                   : QRectF(fullImgRect);
        const QRectF clipArea = frame.adjusted(3, 3, -3, -3);
        const double fitScale = std::min(clipArea.width() / std::max(1.0, srcRect.width()),
                                         clipArea.height() / std::max(1.0, srcRect.height()));
        const double scale = fitScale * m_userZoom;
        const double drawW = srcRect.width() * scale;
        const double drawH = srcRect.height() * scale;

        const QPointF center = clipArea.center() + m_panOffset;
        const QRectF dstRect(center.x() - drawW * 0.5, center.y() - drawH * 0.5, drawW, drawH);

        p.save();
        p.setClipRect(clipArea);
        p.drawPixmap(dstRect, m_snapshot, srcRect);
        p.restore();
    }

    void mousePressEvent(QMouseEvent* ev) override {
        if (ev->button() == Qt::LeftButton && !m_snapshot.isNull()) {
            m_panning = true;
            m_lastPos = ev->position();
            setCursor(Qt::ClosedHandCursor);
            ev->accept();
        }
    }

    void mouseMoveEvent(QMouseEvent* ev) override {
        if (m_panning) {
            m_panOffset += (ev->position() - m_lastPos);
            m_lastPos = ev->position();
            update();
            ev->accept();
        }
    }

    void mouseReleaseEvent(QMouseEvent* ev) override {
        if (ev->button() == Qt::LeftButton && m_panning) {
            m_panning = false;
            setCursor(Qt::OpenHandCursor);
            ev->accept();
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* ev) override {
        if (ev->button() == Qt::LeftButton) {
            resetView();
            ev->accept();
        }
    }

    void wheelEvent(QWheelEvent* ev) override {
        if (m_snapshot.isNull()) {
            return;
        }
        const int dy = ev->angleDelta().y();
        if (dy != 0) {
            adjustZoom(dy > 0 ? 1.15 : (1.0 / 1.15));
            ev->accept();
        }
    }

private:
    QPixmap m_snapshot;
    QRect m_inkCropRect;
    bool m_autoCropInk = true;
    double m_userZoom = 1.0;
    QPointF m_panOffset;
    bool m_panning = false;
    QPointF m_lastPos;
};

// ─── Large Live Preview Sheet Widget ────────────────────────────────────────

class MathPreviewWidget : public QWidget {
public:
    explicit MathPreviewWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumSize(300, 170);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setPreviewItem(const MathItem& item) {
        m_item = item;
        update();
    }

    double computeScaleForCurrentSize() const {
        if (m_item.latex.trimmed().isEmpty()) {
            return 1.0;
        }
        MathItem local = m_item;
        local.pos = QPointF(0.0, 0.0);
        const QRectF b = MathLayout::bounds(local);
        const double w = std::max(280.0, double(width()));
        const double h = std::max(165.0, double(height()));
        const double availW = std::max(40.0, w - 30.0);
        const double availH = std::max(40.0, h - 24.0);
        const double fitScale = std::min(availW / std::max(8.0, b.width()),
                                         availH / std::max(8.0, b.height()));
        // Auto-zoom formulas UP so small sheet sizes (10–15 pt) still fill the preview crisply!
        return std::clamp(fitScale * 0.86, 0.35, 4.6);
    }

    double lastScaleUsed() const { return m_lastScaleUsed; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const QRectF frame = rect().adjusted(2, 2, -2, -2);
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor(72, 85, 108), 1.4));
        p.drawRoundedRect(frame, 8.0, 8.0);

        p.save();
        p.setClipRect(frame.adjusted(2, 2, -2, -2));

        if (m_item.latex.trimmed().isEmpty()) {
            p.restore();
            return;
        }

        MathItem local = m_item;
        local.pos = QPointF(0.0, 0.0);
        const QRectF b = MathLayout::bounds(local);
        const double availW = std::max(40.0, frame.width() - 30.0);
        const double availH = std::max(40.0, frame.height() - 24.0);
        const double fitScale = std::min(availW / std::max(8.0, b.width()),
                                         availH / std::max(8.0, b.height()));
        const double scale = std::clamp(fitScale * 0.86, 0.35, 4.6);
        m_lastScaleUsed = scale;

        // Subtle proportional notebook grid lines matching the magnified preview
        p.setPen(QPen(QColor(238, 242, 248), 1.0));
        const double gridStep = 24.0 * std::clamp(scale * 0.55, 1.0, 2.2);
        for (double y = frame.top() + gridStep; y < frame.bottom(); y += gridStep) {
            p.drawLine(QPointF(frame.left(), y), QPointF(frame.right(), y));
        }
        for (double x = frame.left() + gridStep; x < frame.right(); x += gridStep) {
            p.drawLine(QPointF(x, frame.top()), QPointF(x, frame.bottom()));
        }

        p.translate(frame.center());
        p.scale(scale, scale);
        local.pos = QPointF(-b.center().x(), -b.center().y());
        MathLayout::render(p, local, true);
        p.restore();
    }

private:
    MathItem m_item;
    double m_lastScaleUsed = 1.0;
};

// ─── MathTemplateDialog Implementation ──────────────────────────────────────

MathTemplateDialog::MathTemplateDialog(const QString& initialTemplateId,
                                       const QString& fontFamily,
                                       const QColor& inkColor,
                                       double initialFontSizePt,
                                       HandwritingRecognizer* recognizer,
                                       QWidget* parent)
    : QDialog(parent),
      m_fontFamily(fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily),
      m_inkColor(inkColor.isValid() ? inkColor : QColor(20, 24, 34)),
      m_fontSizePt(initialFontSizePt > 0.0 ? std::clamp(initialFontSizePt, 8.0, 48.0) : 15.0),
      m_recognizer(recognizer) {
    setWindowTitle(QStringLiteral("Constructor de Fórmulas — JuDa Notes"));
    resize(940, 620);
    setMinimumSize(720, 480);

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(12, 10, 12, 10);
    rootLayout->setSpacing(8);

    // ── Header: Template selector + Font size selector + Sheet toggle ──
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);

    auto* lblTpl = new QLabel(QStringLiteral("Fórmula:"), this);
    QFont boldFont = lblTpl->font();
    boldFont.setBold(true);
    lblTpl->setFont(boldFont);
    topBar->addWidget(lblTpl);

    m_cmbTemplate = new QComboBox(this);
    m_cmbTemplate->setMinimumWidth(300);
    const auto& allTemplates = MathFormulaCatalog::templates();
    int initialIdx = 0;
    for (int i = 0; i < allTemplates.size(); ++i) {
        const auto& t = allTemplates[i];
        m_cmbTemplate->addItem(QStringLiteral("[%1]  %2").arg(t.category, t.name), t.id);
        if (t.id == initialTemplateId) {
            initialIdx = i;
        }
    }
    topBar->addWidget(m_cmbTemplate, 1);
    installStylusSafeComboBox(m_cmbTemplate);

    m_lblSize = new QLabel(QStringLiteral("Tamaño en hoja:"), this);
    m_lblSize->setFont(boldFont);
    topBar->addWidget(m_lblSize);

    m_cmbFontSize = new QComboBox(this);
    const QList<QPair<QString, double>> sizePresets = {
        {QStringLiteral("Mini (10 pt)"), 10.0},
        {QStringLiteral("Pequeño (12 pt)"), 12.0},
        {QStringLiteral("Normal (15 pt)"), 15.0},
        {QStringLiteral("Subtítulo (19 pt)"), 19.0},
        {QStringLiteral("Título (24 pt)"), 24.0},
        {QStringLiteral("Grande (30 pt)"), 30.0},
    };
    int bestSizeIdx = 2;
    double bestDiff = 1e9;
    for (int i = 0; i < sizePresets.size(); ++i) {
        m_cmbFontSize->addItem(sizePresets[i].first, sizePresets[i].second);
        const double d = std::abs(sizePresets[i].second - m_fontSizePt);
        if (d < bestDiff) {
            bestDiff = d;
            bestSizeIdx = i;
        }
    }
    m_cmbFontSize->setCurrentIndex(bestSizeIdx);
    m_fontSizePt = sizePresets[bestSizeIdx].second;
    topBar->addWidget(m_cmbFontSize);
    installStylusSafeComboBox(m_cmbFontSize);

    m_btnToggleSheet = new QToolButton(this);
    m_btnToggleSheet->setText(QStringLiteral("👁 Hoja"));
    m_btnToggleSheet->setCheckable(true);
    m_btnToggleSheet->setChecked(false);
    m_btnToggleSheet->setVisible(false);
    m_btnToggleSheet->setToolTip(QStringLiteral("Mostrar u ocultar el fragmento de tu hoja (modo Ancho) para consultar valores"));
    topBar->addWidget(m_btnToggleSheet);
    rootLayout->addLayout(topBar);

    m_lblDescription = new QLabel(this);
    m_lblDescription->setWordWrap(true);
    m_lblDescription->setStyleSheet(QStringLiteral("color: #9ba8bd; font-size: 11px;"));
    rootLayout->addWidget(m_lblDescription);

    const QString cardStyle = QStringLiteral(
        "QFrame#cardPanel { background: #20252f; border: 1px solid #353d4d; border-radius: 7px; }");
    const QString secTitleStyle = QStringLiteral("font-weight: bold; font-size: 12px; color: #dbe4f3; border: none;");

    // ── Vertical Splitter: Top (Sheet Reference Snapshot) | Bottom (Fields + Large Live Preview) ──
    auto* vSplitter = new QSplitter(Qt::Vertical, this);
    vSplitter->setChildrenCollapsible(false);

    m_grpSheet = new QFrame(vSplitter);
    m_grpSheet->setObjectName(QStringLiteral("cardPanel"));
    m_grpSheet->setStyleSheet(cardStyle);
    auto* sheetLay = new QVBoxLayout(m_grpSheet);
    sheetLay->setContentsMargins(10, 8, 10, 8);
    sheetLay->setSpacing(6);

    auto* sheetCtrlBar = new QHBoxLayout();
    sheetCtrlBar->setSpacing(6);
    auto* lblSheetTitle = new QLabel(QStringLiteral("Fragmento visible de tu hoja (arrastra para mover · rueda para zoom)"), m_grpSheet);
    lblSheetTitle->setStyleSheet(secTitleStyle);
    auto* btnSheetCrop = new QToolButton(m_grpSheet);
    btnSheetCrop->setText(QStringLiteral("Enfocar apuntes"));
    btnSheetCrop->setCheckable(true);
    btnSheetCrop->setChecked(true);
    btnSheetCrop->setFocusPolicy(Qt::NoFocus);
    auto* btnSheetZoomOut = new QToolButton(m_grpSheet);
    btnSheetZoomOut->setText(QStringLiteral("−"));
    btnSheetZoomOut->setFocusPolicy(Qt::NoFocus);
    auto* btnSheetZoomIn = new QToolButton(m_grpSheet);
    btnSheetZoomIn->setText(QStringLiteral("+"));
    btnSheetZoomIn->setFocusPolicy(Qt::NoFocus);
    auto* btnSheetReset = new QToolButton(m_grpSheet);
    btnSheetReset->setText(QStringLiteral("Restablecer"));
    btnSheetReset->setFocusPolicy(Qt::NoFocus);
    sheetCtrlBar->addWidget(lblSheetTitle);
    sheetCtrlBar->addStretch(1);
    sheetCtrlBar->addWidget(btnSheetCrop);
    sheetCtrlBar->addWidget(btnSheetZoomOut);
    sheetCtrlBar->addWidget(btnSheetZoomIn);
    sheetCtrlBar->addWidget(btnSheetReset);
    sheetLay->addLayout(sheetCtrlBar);

    m_sheetRefWidget = new SheetReferenceWidget(m_grpSheet);
    sheetLay->addWidget(m_sheetRefWidget, 1);
    m_grpSheet->setVisible(false);  // Revealed automatically when setSheetSnapshot(...) provides a snapshot
    vSplitter->addWidget(m_grpSheet);

    connect(btnSheetCrop, &QToolButton::toggled, this, [this](bool on) {
        m_sheetRefWidget->setAutoCropInk(on);
    });
    connect(btnSheetZoomIn, &QToolButton::clicked, this, [this]() { m_sheetRefWidget->adjustZoom(1.2); });
    connect(btnSheetZoomOut, &QToolButton::clicked, this, [this]() { m_sheetRefWidget->adjustZoom(1.0 / 1.2); });
    connect(btnSheetReset, &QToolButton::clicked, this, [this]() { m_sheetRefWidget->resetView(); });
    connect(m_btnToggleSheet, &QToolButton::toggled, this, [this](bool visible) {
        m_grpSheet->setVisible(visible);
    });

    // ── Bottom Container: Left (Clean Fields + Optional Collapsible InkPad) | Right (Large Live Preview) ──
    auto* editorPane = new QWidget(vSplitter);
    auto* mainSplit = new QHBoxLayout(editorPane);
    mainSplit->setContentsMargins(0, 6, 0, 0);
    mainSplit->setSpacing(12);

    // Left panel
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(8);

    auto* grpFields = new QFrame(editorPane);
    grpFields->setObjectName(QStringLiteral("cardPanel"));
    grpFields->setStyleSheet(cardStyle);
    auto* grpFieldsLay = new QVBoxLayout(grpFields);
    grpFieldsLay->setContentsMargins(10, 8, 10, 8);
    grpFieldsLay->setSpacing(6);

    auto* fieldsHeader = new QHBoxLayout();
    fieldsHeader->setSpacing(5);
    auto* lblFieldsTitle = new QLabel(QStringLiteral("Campos ([ ] si vacío):"), grpFields);
    lblFieldsTitle->setStyleSheet(secTitleStyle);

    const QString fieldActionBtnCss = QStringLiteral(
        "QToolButton { background: #273042; color: #dbeafe; border: 1px solid #3b4b68; "
        "border-radius: 4px; padding: 3px 8px; font-size: 11px; font-weight: 600; }"
        "QToolButton::menu-indicator { image: none; width: 0px; }"
        "QToolButton:hover { background: #313d54; border-color: #60a5fa; }"
        "QToolButton:checked { background: #26416b; border-color: #60a5fa; color: #ffffff; }");

    auto* btnNestFormula = new QToolButton(grpFields);
    btnNestFormula->setObjectName(QStringLiteral("btnNestFormula"));
    btnNestFormula->setText(QStringLiteral("+ Fórmula ▾"));
    btnNestFormula->setToolTip(QStringLiteral("Construir e insertar otra fórmula (ej. magnitud ‖a‖, raíz, fracción) dentro del campo activo"));
    btnNestFormula->setPopupMode(QToolButton::DelayedPopup);
    btnNestFormula->setFocusPolicy(Qt::NoFocus);
    btnNestFormula->setStyleSheet(fieldActionBtnCss);
    connect(btnNestFormula, &QToolButton::clicked, this, &MathTemplateDialog::openNestedFormulaPickerDialog);

    auto* mNestFormulas = new QMenu(btnNestFormula);
    const QList<QPair<QString, QString>> quickNested = {
        {QStringLiteral("‖x‖  Magnitud / Norma de vector"), QStringLiteral("magnitud_norma")},
        {QStringLiteral("‖x‖² Magnitud al cuadrado"), QStringLiteral("magnitud_cuadrada")},
        {QStringLiteral("v⃗    Vector con flecha"), QStringLiteral("vector")},
        {QStringLiteral("√x   Raíz cuadrada"), QStringLiteral("raiz_cuadrada")},
        {QStringLiteral("a/b  Fracción"), QStringLiteral("fraccion")},
        {QStringLiteral("( … ) Paréntesis grandes adaptables"), QStringLiteral("parentesis_grandes")},
        {QStringLiteral("[ … ] Corchetes grandes adaptables"), QStringLiteral("corchetes_grandes")},
        {QStringLiteral("xⁿ   Potencia / Exponente"), QStringLiteral("potencia")},
        {QStringLiteral("|x|  Valor absoluto"), QStringLiteral("valor_absoluto")},
    };
    for (const auto& qn : quickNested) {
        QAction* qa = mNestFormulas->addAction(qn.first);
        const QString tmplId = qn.second;
        connect(qa, &QAction::triggered, this, [this, tmplId]() {
            openNestedFormulaDialog(tmplId);
        });
    }
    mNestFormulas->addSeparator();
    for (const QString& cat : MathFormulaCatalog::categories()) {
        QMenu* sub = mNestFormulas->addMenu(cat);
        for (const auto& tmpl : MathFormulaCatalog::templates()) {
            if (tmpl.category != cat) {
                continue;
            }
            QAction* sa = sub->addAction(tmpl.name);
            const QString tmplId = tmpl.id;
            connect(sa, &QAction::triggered, this, [this, tmplId]() {
                openNestedFormulaDialog(tmplId);
            });
        }
    }
    btnNestFormula->setMenu(mNestFormulas);

    auto* btnFieldSymbol = new QToolButton(grpFields);
    btnFieldSymbol->setObjectName(QStringLiteral("btnFieldSymbol"));
    btnFieldSymbol->setText(QStringLiteral("θ Símbolo ▾"));
    btnFieldSymbol->setToolTip(QStringLiteral("Insertar símbolo matemático o letra griega con nombre en el campo activo"));
    btnFieldSymbol->setPopupMode(QToolButton::DelayedPopup);
    btnFieldSymbol->setFocusPolicy(Qt::NoFocus);
    btnFieldSymbol->setStyleSheet(fieldActionBtnCss);
    connect(btnFieldSymbol, &QToolButton::clicked, this, &MathTemplateDialog::openSymbolPickerDialog);

    auto* mFieldSymbols = new QMenu(btnFieldSymbol);
    auto addFieldSymAct = [&](QMenu* menu, const MathSymbolItem& sym) {
        QAction* act = menu->addAction(sym.label);
        act->setData(sym.glyph);
        connect(act, &QAction::triggered, this, [this, glyph = sym.glyph]() {
            insertSnippetIntoActiveField(glyph, 0);
        });
    };
    for (const auto& qs : MathFormulaCatalog::quickSymbols()) {
        addFieldSymAct(mFieldSymbols, qs);
    }
    mFieldSymbols->addSeparator();
    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        QMenu* sub = mFieldSymbols->addMenu(cat.title);
        for (const auto& sym : cat.items) {
            addFieldSymAct(sub, sym);
        }
    }
    btnFieldSymbol->setMenu(mFieldSymbols);

    m_btnToggleInk = new QToolButton(grpFields);
    m_btnToggleInk->setObjectName(QStringLiteral("btnToggleInk"));
    m_btnToggleInk->setText(QStringLiteral("✍ Lápiz"));
    m_btnToggleInk->setToolTip(QStringLiteral("Mostrar u ocultar bloc para escribir a mano en el campo activo"));
    m_btnToggleInk->setCheckable(true);
    m_btnToggleInk->setChecked(true);
    m_btnToggleInk->setFocusPolicy(Qt::NoFocus);
    m_btnToggleInk->setStyleSheet(fieldActionBtnCss);
    fieldsHeader->addWidget(lblFieldsTitle, 1);
    fieldsHeader->addWidget(btnNestFormula);
    fieldsHeader->addWidget(btnFieldSymbol);
    fieldsHeader->addWidget(m_btnToggleInk);
    grpFieldsLay->addLayout(fieldsHeader);

    m_fieldsScroll = new QScrollArea(grpFields);
    m_fieldsScroll->setWidgetResizable(true);
    m_fieldsScroll->setFrameShape(QFrame::NoFrame);
    m_fieldsScroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    grpFieldsLay->addWidget(m_fieldsScroll, 1);
    leftCol->addWidget(grpFields, 1);

    // Optional Stylus Handwriting Pad (collapsed by default, horizontal layout so buttons never overlap pad)
    m_grpInk = new QFrame(editorPane);
    m_grpInk->setObjectName(QStringLiteral("cardPanel"));
    m_grpInk->setStyleSheet(cardStyle);
    auto* inkOuterLay = new QHBoxLayout(m_grpInk);
    inkOuterLay->setSpacing(8);
    inkOuterLay->setContentsMargins(10, 8, 10, 8);

    m_inkPad = new MiniInkPadWidget(m_grpInk);
    inkOuterLay->addWidget(m_inkPad, 1);

    auto* inkSideCol = new QVBoxLayout();
    inkSideCol->setSpacing(5);
    auto* btnClearInk = new QPushButton(QStringLiteral("Limpiar"), m_grpInk);
    btnClearInk->setFocusPolicy(Qt::NoFocus);
    m_btnRecognizeInk = new QPushButton(QStringLiteral("Pasar al campo"), m_grpInk);
    m_btnRecognizeInk->setFocusPolicy(Qt::NoFocus);
    const bool recReady = (m_recognizer && m_recognizer->isReady());
    m_btnRecognizeInk->setEnabled(recReady);
    m_lblInkHint = new QLabel(recReady ? QStringLiteral("Escribe con lápiz.")
                                       : QStringLiteral("Solo teclado disponible."),
                              m_grpInk);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #9ba8bd; font-size: 10px; border: none;"));
    m_lblInkHint->setWordWrap(true);
    connect(btnClearInk, &QPushButton::clicked, this, [this]() { m_inkPad->clear(); });
    connect(m_btnRecognizeInk, &QPushButton::clicked, this, &MathTemplateDialog::onRecognizeInkClicked);
    inkSideCol->addWidget(m_btnRecognizeInk);
    inkSideCol->addWidget(btnClearInk);
    inkSideCol->addWidget(m_lblInkHint);
    inkSideCol->addStretch(1);
    inkOuterLay->addLayout(inkSideCol, 0);

    m_grpInk->setVisible(true);
    leftCol->addWidget(m_grpInk, 0);

    connect(m_btnToggleInk, &QToolButton::toggled, this, [this](bool visible) {
        m_grpInk->setVisible(visible);
    });

    mainSplit->addLayout(leftCol, 6);

    // Right panel: Enlarged Live Preview
    auto* grpPreview = new QFrame(editorPane);
    grpPreview->setObjectName(QStringLiteral("cardPanel"));
    grpPreview->setStyleSheet(cardStyle);
    auto* prevLay = new QVBoxLayout(grpPreview);
    prevLay->setSpacing(6);
    prevLay->setContentsMargins(10, 8, 10, 8);

    auto* lblPreviewTitle = new QLabel(QStringLiteral("Vista previa ampliada (cómo quedará en tu hoja)"), grpPreview);
    lblPreviewTitle->setStyleSheet(secTitleStyle);
    prevLay->addWidget(lblPreviewTitle);

    m_previewWidget = new MathPreviewWidget(grpPreview);
    prevLay->addWidget(m_previewWidget, 1);

    m_lblScaleInfo = new QLabel(grpPreview);
    m_lblScaleInfo->setStyleSheet(QStringLiteral("color: #9ba8bd; font-size: 11px; border: none;"));
    prevLay->addWidget(m_lblScaleInfo);

    mainSplit->addWidget(grpPreview, 6);
    vSplitter->addWidget(editorPane);
    vSplitter->setStretchFactor(0, 3);
    vSplitter->setStretchFactor(1, 5);
    vSplitter->setSizes({185, 355});
    rootLayout->addWidget(vSplitter, 1);

    // ── Bottom Action Bar ──
    auto* bottomBar = new QHBoxLayout();
    auto* btnSlots = new QPushButton(QStringLiteral("Solo huecos [ ]"), this);
    btnSlots->setToolTip(QStringLiteral("Vaciar campos para insertar la plantilla con cuadros [ ] y rellenarla a mano en la hoja"));
    auto* btnExample = new QPushButton(QStringLiteral("Rellenar ejemplo"), this);
    btnExample->setToolTip(QStringLiteral("Llenar con un ejemplo guía para ver cómo escribir"));

    m_btnWrapParens = new QToolButton(this);
    m_btnWrapParens->setObjectName(QStringLiteral("btnWrapParens"));
    m_btnWrapParens->setText(QStringLiteral("( … ) Envolver"));
    m_btnWrapParens->setToolTip(QStringLiteral("Envolver toda esta fórmula con paréntesis grandes adaptables \\left( … \\right)"));
    m_btnWrapParens->setCheckable(true);
    m_btnWrapParens->setChecked(false);
    m_btnWrapParens->setFocusPolicy(Qt::NoFocus);
    m_btnWrapParens->setStyleSheet(
        QStringLiteral("QToolButton { background: #262e3d; color: #dbe5f4; border: 1px solid #3c475d; "
                       "padding: 5px 11px; border-radius: 5px; font-weight: 500; }"
                       "QToolButton:hover { background: #313b4f; }"
                       "QToolButton:checked { background: #1f4f9c; color: #ffffff; border: 1px solid #4c8dff; font-weight: bold; }"));
    connect(m_btnWrapParens, &QToolButton::toggled, this, [this](bool) {
        updatePreview();
    });

    auto* btnCancel = new QPushButton(QStringLiteral("Cancelar"), this);
    m_btnAccept = new QPushButton(QStringLiteral("Insertar en la hoja"), this);
    m_btnAccept->setDefault(true);
    m_btnAccept->setStyleSheet(
        QStringLiteral("QPushButton { background: #2d6cdf; color: white; font-weight: bold; "
                       "padding: 7px 16px; border-radius: 5px; }"
                       "QPushButton:hover { background: #3b7cf2; }"));

    connect(btnSlots, &QPushButton::clicked, this, &MathTemplateDialog::onClearToSlots);
    connect(btnExample, &QPushButton::clicked, this, &MathTemplateDialog::onFillExample);
    connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_btnAccept, &QPushButton::clicked, this, [this]() {
        updatePreview();
        accept();
    });

    bottomBar->addWidget(btnSlots);
    bottomBar->addWidget(btnExample);
    bottomBar->addWidget(m_btnWrapParens);
    bottomBar->addStretch(1);
    bottomBar->addWidget(btnCancel);
    bottomBar->addWidget(m_btnAccept);
    rootLayout->addLayout(bottomBar);

    connect(m_cmbTemplate, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &MathTemplateDialog::onTemplateComboChanged);
    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &MathTemplateDialog::onSizeComboChanged);

    m_cmbTemplate->setCurrentIndex(initialIdx);
    onTemplateComboChanged(initialIdx);
}

QString MathTemplateDialog::selectedTemplateId() const {
    return m_cmbTemplate ? m_cmbTemplate->currentData().toString() : QString();
}

const MathFormulaTemplate* MathTemplateDialog::currentTemplate() const {
    return MathFormulaCatalog::findById(selectedTemplateId());
}

void MathTemplateDialog::setTemplateById(const QString& templateId) {
    if (!m_cmbTemplate) {
        return;
    }
    for (int i = 0; i < m_cmbTemplate->count(); ++i) {
        if (m_cmbTemplate->itemData(i).toString() == templateId) {
            m_cmbTemplate->setCurrentIndex(i);
            break;
        }
    }
}

void MathTemplateDialog::setSelectedFontSize(double ptSize) {
    if (!m_cmbFontSize) {
        return;
    }
    int bestIdx = 0;
    double bestDiff = 1e9;
    for (int i = 0; i < m_cmbFontSize->count(); ++i) {
        const double d = std::abs(m_cmbFontSize->itemData(i).toDouble() - ptSize);
        if (d < bestDiff) {
            bestDiff = d;
            bestIdx = i;
        }
    }
    m_cmbFontSize->setCurrentIndex(bestIdx);
}

void MathTemplateDialog::setFieldValues(const QStringList& values) {
    for (int i = 0; i < m_fieldEdits.size(); ++i) {
        m_fieldEdits[i]->setText(i < values.size() ? values[i] : QString());
    }
    updatePreview();
}

QStringList MathTemplateDialog::fieldValues() const {
    QStringList out;
    out.reserve(m_fieldEdits.size());
    for (const auto* ed : m_fieldEdits) {
        out.push_back(ed->text());
    }
    return out;
}

void MathTemplateDialog::onTemplateComboChanged(int) {
    const auto* tmpl = currentTemplate();
    if (!tmpl) {
        return;
    }
    m_lblDescription->setText(tmpl->description);
    rebuildFieldEditors(tmpl);
    updatePreview();
}

void MathTemplateDialog::onSizeComboChanged(int index) {
    const double sz = m_cmbFontSize->itemData(index).toDouble();
    if (sz > 0.0) {
        m_fontSizePt = sz;
    }
    updatePreview();
}

bool MathTemplateDialog::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::FocusIn) {
        for (int i = 0; i < m_fieldEdits.size(); ++i) {
            if (watched == m_fieldEdits[i]) {
                m_activeFieldIndex = i;
                break;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

void MathTemplateDialog::rebuildFieldEditors(const MathFormulaTemplate* tmpl) {
    m_fieldEdits.clear();
    m_fieldLabels.clear();
    m_activeFieldIndex = 0;
    auto* container = new QWidget(m_fieldsScroll);
    if (!tmpl) {
        m_fieldsScroll->setWidget(container);
        return;
    }

    const int cols = std::max(1, tmpl->gridColumns);
    const bool compactCols = (cols >= 3);

    auto* grid = new QGridLayout(container);
    grid->setContentsMargins(compactCols ? 2 : 4, compactCols ? 2 : 4, compactCols ? 2 : 4, compactCols ? 2 : 4);
    grid->setHorizontalSpacing(compactCols ? 5 : 6);
    grid->setVerticalSpacing(compactCols ? 4 : 6);

    int row = 0;
    int col = 0;
    for (int i = 0; i < tmpl->fields.size(); ++i) {
        const auto& f = tmpl->fields[i];
        const int span = std::clamp(f.colSpan, 1, cols);
        if (col + span > cols) {
            ++row;
            col = 0;
        }

        auto* cellLayout = new QVBoxLayout();
        cellLayout->setSpacing(2);

        auto* lbl = new QLabel(f.label, container);
        lbl->setStyleSheet(compactCols
                               ? QStringLiteral("font-size: 10.5px; color: #d5deed;")
                               : QStringLiteral("font-size: 11px; color: #d5deed;"));
        auto* edit = new QLineEdit(container);
        edit->setMinimumWidth(compactCols ? 52 : 80);
        edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        edit->setPlaceholderText(f.placeholder.isEmpty() ? QStringLiteral("vacío = [ ]") : f.placeholder);
        edit->setClearButtonEnabled(!compactCols);
        edit->installEventFilter(this);

        connect(edit, &QLineEdit::textChanged, this, &MathTemplateDialog::onFieldsEdited);
        connect(edit, &QLineEdit::textEdited, this, [this, i]() { m_activeFieldIndex = i; });
        connect(edit, &QLineEdit::cursorPositionChanged, this, [this, i](int, int) { m_activeFieldIndex = i; });

        m_fieldEdits.push_back(edit);
        QString cleanLabel = f.label.trimmed();
        if (cleanLabel.endsWith(QLatin1Char(':'))) {
            cleanLabel.chop(1);
        }
        m_fieldLabels.push_back(cleanLabel);
        cellLayout->addWidget(lbl);
        cellLayout->addWidget(edit);

        grid->addLayout(cellLayout, row, col, 1, span);
        col += span;
        if (col >= cols) {
            ++row;
            col = 0;
        }
    }
    for (int c = 0; c < cols; ++c) {
        grid->setColumnStretch(c, 1);
    }
    grid->setRowStretch(row + 1, 1);
    m_fieldsScroll->setWidget(container);
    const int idealH = container->sizeHint().height();
    m_fieldsScroll->setMinimumHeight(std::clamp(idealH + 2, 76, 155));

    if (!m_fieldEdits.isEmpty()) {
        m_fieldEdits.first()->setFocus();
    }
}

void MathTemplateDialog::onFieldsEdited() {
    updatePreview();
}

void MathTemplateDialog::onClearToSlots() {
    for (auto* ed : m_fieldEdits) {
        ed->clear();
    }
    updatePreview();
}

void MathTemplateDialog::onFillExample() {
    const auto* tmpl = currentTemplate();
    if (!tmpl) {
        return;
    }
    for (int i = 0; i < m_fieldEdits.size() && i < tmpl->fields.size(); ++i) {
        m_fieldEdits[i]->setText(tmpl->fields[i].exampleValue);
    }
    updatePreview();
}

void MathTemplateDialog::insertSnippetIntoActiveField(const QString& text, int cursorBackOffset) {
    if (m_fieldEdits.isEmpty()) {
        return;
    }
    if (auto* fw = qobject_cast<QLineEdit*>(QApplication::focusWidget())) {
        const int fi = m_fieldEdits.indexOf(fw);
        if (fi >= 0) {
            m_activeFieldIndex = fi;
        }
    }
    const int idx = std::clamp(m_activeFieldIndex, 0, int(m_fieldEdits.size()) - 1);
    QLineEdit* ed = m_fieldEdits[idx];
    const int cur = ed->cursorPosition();
    QString full = ed->text();
    full.insert(cur, text);
    ed->setText(full);
    ed->setFocus();
    ed->setCursorPosition(std::max(0, cur + int(text.size()) - cursorBackOffset));
}

void MathTemplateDialog::onRecognizeInkClicked() {
    if (!m_recognizer || !m_recognizer->isReady() || !m_inkPad || !m_inkPad->hasInk()) {
        return;
    }
    float conf = 0.0f;
    QString text = m_recognizer->recognizeSingleLine(m_inkPad->strokes(), &conf).trimmed();
    if (text.isEmpty()) {
        m_lblInkHint->setText(QStringLiteral("No se pudo leer el trazo. Intenta escribirlo un poco más grande."));
        return;
    }
    insertSnippetIntoActiveField(text, 0);
    m_inkPad->clear();
    m_lblInkHint->setText(QStringLiteral("Insertado: \"%1\". Puedes seguir escribiendo.").arg(text));
}

void MathTemplateDialog::setNestedInsertMode(bool nested, const QString& targetFieldLabel) {
    m_nestedMode = nested;
    if (nested) {
        const QString title = targetFieldLabel.isEmpty()
            ? QStringLiteral("Insertar sub-fórmula en el campo — JuDa Notes")
            : QStringLiteral("Insertar en «%1» — JuDa Notes").arg(targetFieldLabel);
        setWindowTitle(title);
        if (m_btnAccept) {
            m_btnAccept->setText(QStringLiteral("Insertar en el campo"));
        }
        if (m_lblSize) {
            m_lblSize->setVisible(false);
        }
        if (m_cmbFontSize) {
            m_cmbFontSize->setVisible(false);
        }
        if (m_btnToggleSheet) {
            m_btnToggleSheet->setVisible(false);
            m_btnToggleSheet->setChecked(false);
        }
        if (m_grpSheet) {
            m_grpSheet->setVisible(false);
        }
        setMinimumSize(640, 420);
        resize(760, 470);
    } else {
        setWindowTitle(QStringLiteral("Constructor de Fórmulas — JuDa Notes"));
        if (m_btnAccept) {
            m_btnAccept->setText(QStringLiteral("Insertar en la hoja"));
        }
        if (m_lblSize) {
            m_lblSize->setVisible(true);
        }
        if (m_cmbFontSize) {
            m_cmbFontSize->setVisible(true);
        }
    }
}

void MathTemplateDialog::openNestedFormulaPickerDialog() {
    if (m_fieldEdits.isEmpty()) {
        return;
    }
    const int targetIdx = std::clamp(m_activeFieldIndex, 0, int(m_fieldEdits.size()) - 1);
    QLineEdit* targetEdit = m_fieldEdits[targetIdx];
    const int savedCursor = targetEdit->cursorPosition();

    QDialog picker(this);
    picker.setObjectName(QStringLiteral("FormulaPickerDialog"));
    picker.setWindowTitle(QStringLiteral("Elegir fórmula — JuDa Notes"));
    picker.setStyleSheet(QStringLiteral("QDialog { background: #161b24; color: #f1f5f9; }"));
    const QRect parentGeo = geometry();
    const int dlgW = parentGeo.isValid() && !parentGeo.isEmpty() ? std::clamp(parentGeo.width() - 30, 780, 940) : 860;
    const int dlgH = parentGeo.isValid() && !parentGeo.isEmpty() ? std::clamp(parentGeo.height() - 24, 540, 620) : 580;
    picker.resize(dlgW, dlgH);

    auto* root = new QVBoxLayout(&picker);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(4);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(8);
    auto* lblTitle = new QLabel(QStringLiteral("Elige una fórmula (1 toque):"), &picker);
    lblTitle->setStyleSheet(QStringLiteral("font-size: 12.5px; font-weight: bold; color: #f8fafc;"));
    auto* editFilter = new QLineEdit(&picker);
    editFilter->setObjectName(QStringLiteral("editFormulaPickerFilter"));
    editFilter->setPlaceholderText(QStringLiteral("Buscar (magnitud, raíz, fracción, integral)..."));
    editFilter->setClearButtonEnabled(true);
    editFilter->setMinimumWidth(220);
    headerRow->addWidget(lblTitle, 1);
    headerRow->addWidget(editFilter);
    root->addLayout(headerRow);

    // Compact category pills so user can jump straight to a section without scrolling
    auto* catRow = new QHBoxLayout();
    catRow->setSpacing(4);
    const QString catPillCss = QStringLiteral(
        "QToolButton { background: #1f2633; color: #cbd5e1; border: 1px solid #323c4e; "
        "border-radius: 4px; padding: 3px 8px; font-size: 11px; }"
        "QToolButton:hover { background: #293346; border-color: #60a5fa; }"
        "QToolButton:checked { background: #1f4f9c; color: #ffffff; border-color: #60a5fa; font-weight: bold; }");
    QString selectedCat;
    QVector<QPair<QToolButton*, QString>> catPills;

    auto* scroll = new QScrollArea(&picker);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    auto* content = new QWidget(scroll);
    auto* contentLay = new QVBoxLayout(content);
    contentLay->setContentsMargins(0, 1, 2, 1);
    contentLay->setSpacing(4);

    QString chosenId;
    struct FormulaBtnEntry {
        QPushButton* btn = nullptr;
        QString searchKey;
        QString categoryKey;
        QWidget* sectionBox = nullptr;
    };
    QVector<FormulaBtnEntry> entries;

    const QString btnCss = QStringLiteral(
        "QPushButton { background: #202736; color: #e2e8f0; border: 1px solid #354157; "
        "border-radius: 4px; padding: 2px 6px; text-align: left; font-size: 11px; font-weight: 500; }"
        "QPushButton:hover { background: #29344a; border-color: #60a5fa; color: #ffffff; }"
        "QPushButton:pressed { background: #1e4280; }");

    auto compactFormulaText = [](QString name) {
        name.replace(QStringLiteral(" adaptables"), QString());
        name.replace(QStringLiteral(" de vector"), QString());
        name.replace(QStringLiteral(" con límites completos"), QStringLiteral(" c/ lím."));
        name.replace(QStringLiteral(" con límites"), QStringLiteral(" c/ lím."));
        name.replace(QStringLiteral("  (-b ± √(b²-4ac) / 2a)"), QString());
        return name.simplified();
    };

    const int cols = 4;
    auto addSection = [&](const QString& title, const QString& catKey, const QList<QPair<QString, QString>>& items, const QString& titleColor) {
        auto* secWidget = new QWidget(content);
        auto* secLay = new QVBoxLayout(secWidget);
        secLay->setContentsMargins(0, 0, 0, 0);
        secLay->setSpacing(2);
        auto* lblSec = new QLabel(title, secWidget);
        lblSec->setStyleSheet(QStringLiteral("font-size: 10px; font-weight: bold; color: %1;").arg(titleColor));
        secLay->addWidget(lblSec);

        auto* grid = new QGridLayout();
        grid->setHorizontalSpacing(4);
        grid->setVerticalSpacing(2);
        for (int c = 0; c < cols; ++c) {
            grid->setColumnStretch(c, 1);
        }
        int col = 0;
        int row = 0;
        for (const auto& pair : items) {
            const QString shortTxt = compactFormulaText(pair.first);
            auto* b = new QPushButton(shortTxt, secWidget);
            b->setObjectName(QStringLiteral("pickFormula_") + pair.second);
            b->setToolTip(pair.first);
            b->setCursor(Qt::PointingHandCursor);
            b->setMinimumSize(0, 21);
            b->setMaximumHeight(22);
            b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            b->setStyleSheet(btnCss);
            const QString id = pair.second;
            connect(b, &QPushButton::clicked, &picker, [&picker, &chosenId, id]() {
                chosenId = id;
                picker.accept();
            });
            grid->addWidget(b, row, col);
            entries.push_back({b, (pair.first + QLatin1Char(' ') + pair.second).toLower(), catKey, secWidget});
            if (++col >= cols) {
                col = 0;
                ++row;
            }
        }
        secLay->addLayout(grid);
        contentLay->addWidget(secWidget);
    };

    const QList<QPair<QString, QString>> quickNested = {
        {QStringLiteral("‖x‖  Magnitud / Norma de vector"), QStringLiteral("magnitud_norma")},
        {QStringLiteral("‖x‖² Magnitud al cuadrado"), QStringLiteral("magnitud_cuadrada")},
        {QStringLiteral("v⃗    Vector con flecha"), QStringLiteral("vector")},
        {QStringLiteral("√x   Raíz cuadrada"), QStringLiteral("raiz_cuadrada")},
        {QStringLiteral("a/b  Fracción"), QStringLiteral("fraccion")},
        {QStringLiteral("( … ) Paréntesis grandes adaptables"), QStringLiteral("parentesis_grandes")},
        {QStringLiteral("[ … ] Corchetes grandes adaptables"), QStringLiteral("corchetes_grandes")},
        {QStringLiteral("xⁿ   Potencia / Exponente"), QStringLiteral("potencia")},
        {QStringLiteral("|x|  Valor absoluto"), QStringLiteral("valor_absoluto")},
    };
    addSection(QStringLiteral("Acceso rápido"), QStringLiteral("__quick__"), quickNested, QStringLiteral("#93c5fd"));

    for (const QString& cat : MathFormulaCatalog::categories()) {
        QList<QPair<QString, QString>> catItems;
        for (const auto& tmpl : MathFormulaCatalog::templates()) {
            if (tmpl.category == cat) {
                catItems.push_back({tmpl.name, tmpl.id});
            }
        }
        if (!catItems.isEmpty()) {
            addSection(cat, cat, catItems, QStringLiteral("#cbd5e1"));
        }
    }
    contentLay->addStretch(1);
    scroll->setWidget(content);

    auto applyFilter = [&entries, &selectedCat, editFilter]() {
        const QString needle = editFilter->text().trimmed().toLower();
        QHash<QWidget*, bool> secVisible;
        for (const auto& e : entries) {
            const bool catMatch = selectedCat.isEmpty() || (e.categoryKey == selectedCat);
            const bool txtMatch = needle.isEmpty() || e.searchKey.contains(needle);
            const bool show = catMatch && txtMatch;
            e.btn->setVisible(show);
            if (show) {
                secVisible[e.sectionBox] = true;
            }
        }
        for (const auto& e : entries) {
            e.sectionBox->setVisible(secVisible.value(e.sectionBox, false));
        }
    };

    auto addCatPill = [&](const QString& label, const QString& key, bool checked) {
        auto* p = new QToolButton(&picker);
        p->setText(label);
        p->setCheckable(true);
        p->setChecked(checked);
        p->setFocusPolicy(Qt::NoFocus);
        p->setStyleSheet(catPillCss);
        catRow->addWidget(p);
        catPills.push_back({p, key});
        connect(p, &QToolButton::clicked, &picker, [p, key, &catPills, &selectedCat, &applyFilter]() {
            selectedCat = key;
            for (const auto& item : catPills) {
                item.first->blockSignals(true);
                item.first->setChecked(item.first == p);
                item.first->blockSignals(false);
            }
            applyFilter();
        });
    };
    addCatPill(QStringLiteral("Todas"), QString(), true);
    addCatPill(QStringLiteral("Rápidas"), QStringLiteral("__quick__"), false);
    for (const QString& cat : MathFormulaCatalog::categories()) {
        const QString shortCat = cat.section(QLatin1Char('('), 0, 0).section(QLatin1Char(','), 0, 0).trimmed();
        addCatPill(shortCat, cat, false);
    }
    catRow->addStretch(1);
    root->addLayout(catRow);
    root->addWidget(scroll, 1);

    connect(editFilter, &QLineEdit::textChanged, &picker, [&applyFilter](const QString&) {
        applyFilter();
    });

    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* btnClose = new QPushButton(QStringLiteral("Cancelar (Esc)"), &picker);
    connect(btnClose, &QPushButton::clicked, &picker, &QDialog::reject);
    footer->addWidget(btnClose);
    root->addLayout(footer);

    if (parentGeo.isValid() && !parentGeo.isEmpty()) {
        picker.move(parentGeo.center() - QPoint(picker.width() / 2, picker.height() / 2));
    }

    if (picker.exec() == QDialog::Accepted && !chosenId.isEmpty()) {
        m_activeFieldIndex = targetIdx;
        targetEdit->setFocus();
        targetEdit->setCursorPosition(savedCursor);
        openNestedFormulaDialog(chosenId);
    } else {
        m_activeFieldIndex = targetIdx;
        targetEdit->setFocus();
        targetEdit->setCursorPosition(savedCursor);
    }
}

void MathTemplateDialog::openSymbolPickerDialog() {
    if (m_fieldEdits.isEmpty()) {
        return;
    }
    const int targetIdx = std::clamp(m_activeFieldIndex, 0, int(m_fieldEdits.size()) - 1);
    QLineEdit* targetEdit = m_fieldEdits[targetIdx];
    const int savedCursor = targetEdit->cursorPosition();

    QDialog picker(this);
    picker.setObjectName(QStringLiteral("SymbolPickerDialog"));
    picker.setWindowTitle(QStringLiteral("Elegir símbolo — JuDa Notes"));
    picker.setStyleSheet(QStringLiteral("QDialog { background: #161b24; color: #f1f5f9; }"));
    const QRect parentGeo = geometry();
    const int dlgW = parentGeo.isValid() && !parentGeo.isEmpty() ? std::clamp(parentGeo.width() - 30, 780, 940) : 860;
    const int dlgH = parentGeo.isValid() && !parentGeo.isEmpty() ? std::clamp(parentGeo.height() - 24, 540, 620) : 580;
    picker.resize(dlgW, dlgH);

    auto* root = new QVBoxLayout(&picker);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(4);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(8);
    auto* lblTitle = new QLabel(QStringLiteral("Toca un símbolo para insertarlo:"), &picker);
    lblTitle->setStyleSheet(QStringLiteral("font-size: 12.5px; font-weight: bold; color: #f8fafc;"));
    auto* editFilter = new QLineEdit(&picker);
    editFilter->setObjectName(QStringLiteral("editSymbolPickerFilter"));
    editFilter->setPlaceholderText(QStringLiteral("Buscar (theta, ángulo, alfa, grados, perpendicular)..."));
    editFilter->setClearButtonEnabled(true);
    editFilter->setMinimumWidth(220);
    headerRow->addWidget(lblTitle, 1);
    headerRow->addWidget(editFilter);
    root->addLayout(headerRow);

    auto* catRow = new QHBoxLayout();
    catRow->setSpacing(4);
    const QString catPillCss = QStringLiteral(
        "QToolButton { background: #1f2633; color: #cbd5e1; border: 1px solid #323c4e; "
        "border-radius: 4px; padding: 3px 8px; font-size: 11px; }"
        "QToolButton:hover { background: #293346; border-color: #60a5fa; }"
        "QToolButton:checked { background: #1f4f9c; color: #ffffff; border-color: #60a5fa; font-weight: bold; }");
    QString selectedCat;
    QVector<QPair<QToolButton*, QString>> catPills;

    auto* scroll = new QScrollArea(&picker);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    auto* content = new QWidget(scroll);
    auto* contentLay = new QVBoxLayout(content);
    contentLay->setContentsMargins(0, 2, 4, 2);
    contentLay->setSpacing(6);

    QString chosenGlyph;
    struct SymBtnEntry {
        QPushButton* btn = nullptr;
        QString searchKey;
        QString categoryKey;
        QWidget* sectionBox = nullptr;
    };
    QVector<SymBtnEntry> entries;

    const QString symBtnCss = QStringLiteral(
        "QPushButton { background: #202736; color: #f1f5f9; border: 1px solid #354157; "
        "border-radius: 5px; padding: 3px 6px; text-align: left; font-size: 11px; }"
        "QPushButton:hover { background: #29344a; border-color: #60a5fa; color: #ffffff; }"
        "QPushButton:pressed { background: #1e4280; }");

    auto compactSymLabel = [](const QString& raw) {
        const int parenIdx = raw.indexOf(QLatin1Char('('));
        QString s = (parenIdx > 4) ? raw.left(parenIdx).trimmed() : raw;
        s.replace(QStringLiteral("minúscula"), QStringLiteral("min."));
        s.replace(QStringLiteral("mayúscula"), QStringLiteral("may."));
        return s.simplified();
    };

    auto addSymSection = [&](const QString& title, const QString& catKey, const QVector<MathSymbolItem>& items, const QString& titleColor, int cols) {
        auto* secWidget = new QWidget(content);
        auto* secLay = new QVBoxLayout(secWidget);
        secLay->setContentsMargins(0, 0, 0, 0);
        secLay->setSpacing(2);
        auto* lblSec = new QLabel(title, secWidget);
        lblSec->setStyleSheet(QStringLiteral("font-size: 10.5px; font-weight: bold; color: %1;").arg(titleColor));
        secLay->addWidget(lblSec);

        auto* grid = new QGridLayout();
        grid->setHorizontalSpacing(4);
        grid->setVerticalSpacing(3);
        for (int c = 0; c < cols; ++c) {
            grid->setColumnStretch(c, 1);
        }
        int col = 0;
        int row = 0;
        for (const auto& sym : items) {
            auto* b = new QPushButton(compactSymLabel(sym.label), secWidget);
            b->setObjectName(QStringLiteral("pickSym_") + sym.glyph);
            b->setProperty("symGlyph", sym.glyph);
            b->setToolTip(sym.label);
            b->setCursor(Qt::PointingHandCursor);
            b->setMinimumSize(0, 23);
            b->setMaximumHeight(24);
            b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            b->setStyleSheet(symBtnCss);
            const QString glyph = sym.glyph;
            connect(b, &QPushButton::clicked, &picker, [&picker, &chosenGlyph, glyph]() {
                chosenGlyph = glyph;
                picker.accept();
            });
            grid->addWidget(b, row, col);
            entries.push_back({b, (sym.label + QLatin1Char(' ') + sym.glyph).toLower(), catKey, secWidget});
            if (++col >= cols) {
                col = 0;
                ++row;
            }
        }
        secLay->addLayout(grid);
        contentLay->addWidget(secWidget);
    };

    addSymSection(QStringLiteral("Símbolos frecuentes"), QStringLiteral("__quick__"), MathFormulaCatalog::quickSymbols(), QStringLiteral("#93c5fd"), 5);
    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        addSymSection(cat.title, cat.title, cat.items, QStringLiteral("#cbd5e1"), 5);
    }
    contentLay->addStretch(1);
    scroll->setWidget(content);

    auto applyFilter = [&entries, &selectedCat, editFilter]() {
        const QString needle = editFilter->text().trimmed().toLower();
        QHash<QWidget*, bool> secVisible;
        for (const auto& e : entries) {
            const bool catMatch = selectedCat.isEmpty() || (e.categoryKey == selectedCat);
            const bool txtMatch = needle.isEmpty() || e.searchKey.contains(needle);
            const bool show = catMatch && txtMatch;
            e.btn->setVisible(show);
            if (show) {
                secVisible[e.sectionBox] = true;
            }
        }
        for (const auto& e : entries) {
            e.sectionBox->setVisible(secVisible.value(e.sectionBox, false));
        }
    };

    auto addCatPill = [&](const QString& label, const QString& key, bool checked) {
        auto* p = new QToolButton(&picker);
        p->setText(label);
        p->setCheckable(true);
        p->setChecked(checked);
        p->setFocusPolicy(Qt::NoFocus);
        p->setStyleSheet(catPillCss);
        catRow->addWidget(p);
        catPills.push_back({p, key});
        connect(p, &QToolButton::clicked, &picker, [p, key, &catPills, &selectedCat, &applyFilter]() {
            selectedCat = key;
            for (const auto& item : catPills) {
                item.first->blockSignals(true);
                item.first->setChecked(item.first == p);
                item.first->blockSignals(false);
            }
            applyFilter();
        });
    };
    addCatPill(QStringLiteral("Todos"), QString(), true);
    addCatPill(QStringLiteral("Frecuentes"), QStringLiteral("__quick__"), false);
    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        const QString shortCat = cat.title.section(QLatin1Char(' '), 0, 1);
        addCatPill(shortCat, cat.title, false);
    }
    catRow->addStretch(1);
    root->addLayout(catRow);
    root->addWidget(scroll, 1);

    connect(editFilter, &QLineEdit::textChanged, &picker, [&applyFilter](const QString&) {
        applyFilter();
    });

    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* btnClose = new QPushButton(QStringLiteral("Cerrar (Esc)"), &picker);
    connect(btnClose, &QPushButton::clicked, &picker, &QDialog::reject);
    footer->addWidget(btnClose);
    root->addLayout(footer);

    if (parentGeo.isValid() && !parentGeo.isEmpty()) {
        picker.move(parentGeo.center() - QPoint(picker.width() / 2, picker.height() / 2));
    }

    const int res = picker.exec();
    m_activeFieldIndex = targetIdx;
    targetEdit->setFocus();
    targetEdit->setCursorPosition(savedCursor);
    if (res == QDialog::Accepted && !chosenGlyph.isEmpty()) {
        insertSnippetIntoActiveField(chosenGlyph, 0);
    }
}

void MathTemplateDialog::openNestedFormulaDialog(const QString& initialSubTemplateId) {
    if (m_fieldEdits.isEmpty()) {
        return;
    }
    const int targetIdx = std::clamp(m_activeFieldIndex, 0, int(m_fieldEdits.size()) - 1);
    QLineEdit* targetEdit = m_fieldEdits[targetIdx];
    const int savedCursor = targetEdit->cursorPosition();
    const QString fieldLabel = (targetIdx < m_fieldLabels.size()) ? m_fieldLabels[targetIdx] : QString();

    MathTemplateDialog subDlg(initialSubTemplateId,
                              m_fontFamily,
                              m_inkColor,
                              m_fontSizePt,
                              m_recognizer,
                              this);
    subDlg.setObjectName(QStringLiteral("NestedMathTemplateDialog"));
    subDlg.setNestedInsertMode(true, fieldLabel);

    const QRect parentGeo = geometry();
    if (parentGeo.isValid() && !parentGeo.isEmpty()) {
        const int w = std::clamp(parentGeo.width() - 90, 640, 820);
        const int h = std::clamp(parentGeo.height() - 100, 420, 500);
        subDlg.resize(w, h);
        subDlg.move(parentGeo.center() - QPoint(w / 2, h / 2));
    }

    if (subDlg.exec() != QDialog::Accepted) {
        targetEdit->setFocus();
        targetEdit->setCursorPosition(savedCursor);
        return;
    }

    const QString subLatex = subDlg.resultLatex().trimmed();
    if (!subLatex.isEmpty()) {
        m_activeFieldIndex = targetIdx;
        targetEdit->setFocus();
        targetEdit->setCursorPosition(savedCursor);
        insertSnippetIntoActiveField(subLatex, 0);
    }
}

void MathTemplateDialog::setSheetSnapshot(const QPixmap& snapshot) {
    if (!m_sheetRefWidget || !m_grpSheet || !m_btnToggleSheet) {
        return;
    }
    m_sheetRefWidget->setSnapshot(snapshot);
    const bool hasSnap = m_sheetRefWidget->hasSnapshot();
    m_btnToggleSheet->setVisible(hasSnap);
    m_btnToggleSheet->setChecked(hasSnap);
    m_grpSheet->setVisible(hasSnap);
    if (hasSnap) {
        resize(std::max(width(), 940), std::max(height(), 640));
    }
}

bool MathTemplateDialog::hasSheetSnapshot() const {
    return m_sheetRefWidget && m_sheetRefWidget->hasSnapshot();
}

QRect MathTemplateDialog::sheetInkCropRect() const {
    return m_sheetRefWidget ? m_sheetRefWidget->inkCropRect() : QRect();
}

double MathTemplateDialog::previewScale() const {
    return m_previewWidget ? m_previewWidget->computeScaleForCurrentSize() : 1.0;
}

void MathTemplateDialog::updatePreview() {
    const auto* tmpl = currentTemplate();
    if (!tmpl) {
        m_resultLatex.clear();
        return;
    }
    m_resultLatex = MathFormulaCatalog::buildLatex(*tmpl, fieldValues());
    if (m_btnWrapParens && m_btnWrapParens->isChecked() && !m_resultLatex.isEmpty()) {
        m_resultLatex = MathLayout::wrapInScaledDelimiters(
            m_resultLatex, QStringLiteral("\\left("), QStringLiteral("\\right)"));
    }

    MathItem previewItem;
    previewItem.latex = m_resultLatex;
    previewItem.color = m_inkColor;
    previewItem.fontSize = m_fontSizePt;
    previewItem.fontFamily = m_fontFamily;
    m_previewWidget->setPreviewItem(previewItem);
    m_previewWidget->repaint();

    const double scale = m_previewWidget->computeScaleForCurrentSize();
    if (scale > 1.05) {
        m_lblScaleInfo->setText(
            QStringLiteral("Fuente: %1 · Tamaño en hoja: %2 pt (vista previa ampliada al %3%)")
                .arg(m_fontFamily)
                .arg(QString::number(m_fontSizePt, 'g', 3))
                .arg(qRound(scale * 100.0)));
    } else if (scale < 0.98) {
        m_lblScaleInfo->setText(
            QStringLiteral("Fuente: %1 · Tamaño en hoja: %2 pt (vista previa reducida al %3% para caber)")
                .arg(m_fontFamily)
                .arg(QString::number(m_fontSizePt, 'g', 3))
                .arg(qRound(scale * 100.0)));
    } else {
        m_lblScaleInfo->setText(
            QStringLiteral("Fuente: %1 · Tamaño exacto en hoja: %2 pt (escala 100%)")
                .arg(m_fontFamily)
                .arg(QString::number(m_fontSizePt, 'g', 3)));
    }
}

}  // namespace judanotes
