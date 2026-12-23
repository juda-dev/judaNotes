#include "ml/MathRecognizer.h"

#include "model/MathLayout.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <vector>

namespace judanotes {

namespace {

struct StrokeGeom {
    int index = -1;
    QRectF box;      // Tight raw point bounds (no stroke-padding inflation)
    double endDist = 0.0;
    double pathLen = 0.0;
};

StrokeGeom measureStroke(const Stroke& s, int idx) {
    StrokeGeom g;
    g.index = idx;
    if (s.points.isEmpty()) {
        return g;
    }
    double minX = s.points[0].x, maxX = minX;
    double minY = s.points[0].y, maxY = minY;
    for (int i = 0; i < s.points.size(); ++i) {
        const auto& p = s.points[i];
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
        if (i > 0) {
            g.pathLen += std::hypot(p.x - s.points[i - 1].x, p.y - s.points[i - 1].y);
        }
    }
    g.box = QRectF(minX, minY, std::max(0.5, maxX - minX), std::max(0.5, maxY - minY));
    g.endDist = std::hypot(s.points.last().x - s.points.first().x, s.points.last().y - s.points.first().y);
    return g;
}

bool isHorizontalBar(const StrokeGeom& g, double minWidth = 10.0) {
    return g.box.width() >= minWidth &&
           g.box.height() <= std::max(6.8, g.box.width() * 0.30) &&
           g.endDist >= g.box.width() * 0.78;
}

bool isVerticalBar(const StrokeGeom& g, double minHeight = 10.0) {
    return g.box.height() >= minHeight &&
           g.box.width() <= std::max(3.0, g.box.height() * 0.22) &&
           g.endDist >= g.box.height() * 0.85;
}

bool isPureVerticalNormBar(const Stroke& s, const StrokeGeom& g) {
    if (s.points.size() < 2 || g.box.height() < 10.0) {
        return false;
    }
    if (g.box.width() > std::max(3.2, g.box.height() * 0.18)) {
        return false;
    }
    if (g.endDist < g.box.height() * 0.92 || g.pathLen > g.endDist * 1.10) {
        return false;
    }
    return std::abs(s.points.last().y - s.points.first().y) >= g.box.height() * 0.88;
}

bool isLoneOperatorLatex(const QString& s) {
    const QString t = s.trimmed();
    return t.isEmpty() || t == QStringLiteral("+") || t == QStringLiteral("-") ||
           t == QStringLiteral("=") || t == QStringLiteral("*") || t == QStringLiteral("/") ||
           t == QStringLiteral(",") || t == QStringLiteral("\\cdot") ||
           t == QStringLiteral("\\times") || t == QStringLiteral("\\div");
}

QString tryRecognizeSingleSimpleStroke(const Stroke& stroke) {
    if (stroke.points.size() < 2) {
        return {};
    }
    const StrokeGeom g = measureStroke(stroke, 0);
    const auto& pts = stroke.points;
    const QPointF firstPt(pts.first().x, pts.first().y);
    const QPointF lastPt(pts.last().x, pts.last().y);

    // Horizontal minus / bar
    if (isHorizontalBar(g, 7.0)) {
        return QStringLiteral("-");
    }

    // Isolated genuinely straight vertical bar -> '1'
    if (g.box.height() >= 10.0 && g.box.width() <= 2.4 && g.endDist >= g.box.height() * 0.92) {
        return QStringLiteral("1");
    }

    // Smooth monotonic unimodal C-arc -> '(' or ')'.
    // Strictly rejects digits/letters with loops, double lobes, or middle indents (notably '3' and '9')
    // via path-length/chord ratio, relative vertical monotonicity, and horizontal unimodality checks
    // so they fall through cleanly to PP-OCRv5 ONNX.
    if (g.box.height() >= 10.0 && g.box.width() >= std::max(2.0, g.box.height() * 0.11) &&
        g.box.height() >= g.box.width() * 1.85 && pts.size() >= 3 &&
        g.endDist >= g.box.height() * 0.65 && g.pathLen <= g.endDist * 1.38 &&
        std::abs(firstPt.y() - lastPt.y()) >= g.box.height() * 0.70) {
        const bool goingDown = (lastPt.y() >= firstPt.y());
        const double dyTol = std::max(0.8, g.box.height() * 0.035);
        for (int i = 1; i < pts.size(); ++i) {
            const double dyStep = pts[i].y - pts[i - 1].y;
            if (goingDown ? (dyStep < -dyTol) : (dyStep > dyTol)) {
                return {};
            }
        }
        const QPointF topPt = (firstPt.y() < lastPt.y()) ? firstPt : lastPt;
        const QPointF botPt = (firstPt.y() < lastPt.y()) ? lastPt : firstPt;
        const double dySpan = std::max(1.0, botPt.y() - topPt.y());

        double minMidDev = 0.0, maxMidDev = 0.0;
        double minAnyDev = 0.0, maxAnyDev = 0.0;
        double minMidX = 1e18, maxMidX = -1e18;
        int minMidIdx = -1, maxMidIdx = -1;
        for (int i = 0; i < pts.size(); ++i) {
            const auto& pt = pts[i];
            const double t = (pt.y - topPt.y()) / dySpan;
            const double chordX = topPt.x() + t * (botPt.x() - topPt.x());
            const double dev = pt.x - chordX;
            minAnyDev = std::min(minAnyDev, dev);
            maxAnyDev = std::max(maxAnyDev, dev);
            if (t >= 0.22 && t <= 0.78) {
                if (dev < minMidDev) {
                    minMidDev = dev;
                    minMidIdx = i;
                }
                if (dev > maxMidDev) {
                    maxMidDev = dev;
                    maxMidIdx = i;
                }
                minMidX = std::min(minMidX, pt.x);
                maxMidX = std::max(maxMidX, pt.x);
            }
        }

        // Verify horizontal unimodality (a real '(' or ')' has one bulge and NEVER indents back then bulges again).
        const double revTol = std::max(0.9, g.box.width() * 0.14);
        auto isUnimodalLeft = [&]() {
            if (minMidIdx < 0) return false;
            double runMin = pts[0].x;
            for (int i = 1; i <= minMidIdx; ++i) {
                if (pts[i].x > runMin + revTol) return false;
                runMin = std::min(runMin, pts[i].x);
            }
            double runMax = pts[minMidIdx].x;
            for (int i = minMidIdx + 1; i < pts.size(); ++i) {
                if (pts[i].x < runMax - revTol) return false;
                runMax = std::max(runMax, pts[i].x);
            }
            return true;
        };
        auto isUnimodalRight = [&]() {
            if (maxMidIdx < 0) return false;
            double runMax = pts[0].x;
            for (int i = 1; i <= maxMidIdx; ++i) {
                if (pts[i].x < runMax - revTol) return false;
                runMax = std::max(runMax, pts[i].x);
            }
            double runMin = pts[maxMidIdx].x;
            for (int i = maxMidIdx + 1; i < pts.size(); ++i) {
                if (pts[i].x > runMin + revTol) return false;
                runMin = std::min(runMin, pts[i].x);
            }
            return true;
        };

        const double bowThresh = std::max(1.5, g.box.width() * 0.28);
        const double oppositeTol = std::max(1.3, g.box.width() * 0.22);
        const double endBendMin = std::max(1.4, g.box.width() * 0.28);
        if (-minMidDev >= bowThresh && maxAnyDev <= oppositeTol &&
            (topPt.x() - minMidX) >= endBendMin && (botPt.x() - minMidX) >= endBendMin &&
            isUnimodalLeft()) {
            return QStringLiteral("(");
        }
        if (maxMidDev >= bowThresh && -minAnyDev <= oppositeTol &&
            (maxMidX - topPt.x()) >= endBendMin && (maxMidX - botPt.x()) >= endBendMin &&
            isUnimodalRight()) {
            return QStringLiteral(")");
        }
    }
    return {};
}

QString tryRecognizeGeometricSymbol(const QVector<Stroke>& strokes) {
    if (strokes.size() == 1) {
        return tryRecognizeSingleSimpleStroke(strokes[0]);
    }
    if (strokes.size() == 2) {
        const StrokeGeom g0 = measureStroke(strokes[0], 0);
        const StrokeGeom g1 = measureStroke(strokes[1], 1);

        // Paired parentheses "( )"
        const bool firstLeft = g0.box.center().x() <= g1.box.center().x();
        const Stroke& leftSt = firstLeft ? strokes[0] : strokes[1];
        const Stroke& rightSt = firstLeft ? strokes[1] : strokes[0];
        const QRectF& lBox = firstLeft ? g0.box : g1.box;
        const QRectF& rBox = firstLeft ? g1.box : g0.box;
        const double gap = rBox.left() - lBox.right();
        const double vOv = std::min(lBox.bottom(), rBox.bottom()) - std::max(lBox.top(), rBox.top());
        const double minH = std::max(1.0, std::min(lBox.height(), rBox.height()));
        if (gap >= 3.0 && vOv >= minH * 0.45 &&
            tryRecognizeSingleSimpleStroke(leftSt) == QStringLiteral("(") &&
            tryRecognizeSingleSimpleStroke(rightSt) == QStringLiteral(")")) {
            return QStringLiteral("()");
        }

        // Parallel horizontal bars -> '='
        if (isHorizontalBar(g0, 5.5) && isHorizontalBar(g1, 5.5)) {
            const double hOv = std::min(g0.box.right(), g1.box.right()) - std::max(g0.box.left(), g1.box.left());
            const double minW = std::min(g0.box.width(), g1.box.width());
            const double dy = std::abs(g0.box.center().y() - g1.box.center().y());
            if (hOv >= minW * 0.42 && dy >= 2.0 && dy <= 16.0) {
                return QStringLiteral("=");
            }
        }

        // Crossing vertical + horizontal bar -> '+'
        const StrokeGeom* hBar = isHorizontalBar(g0, 6.0) ? &g0 : (isHorizontalBar(g1, 6.0) ? &g1 : nullptr);
        const StrokeGeom* vBar = isVerticalBar(g0, 6.0) ? &g0 : (isVerticalBar(g1, 6.0) ? &g1 : nullptr);
        if (hBar && vBar && hBar->index != vBar->index &&
            hBar->box.adjusted(-2.5, -4.0, 2.5, 4.0).intersects(vBar->box)) {
            return QStringLiteral("+");
        }
    }
    return {};
}

QVector<QVector<int>> clusterEquationBlocks(const QVector<Stroke>& strokes) {
    const int n = static_cast<int>(strokes.size());
    if (n <= 0) {
        return {};
    }
    QVector<StrokeGeom> geoms(n);
    QVector<QRectF> boxes(n);
    for (int i = 0; i < n; ++i) {
        geoms[i] = measureStroke(strokes[i], i);
        boxes[i] = strokes[i].boundingBox();
    }

    std::vector<int> parent(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) parent[i] = i;
    auto findRoot = [&](int x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto unite = [&](int a, int b) {
        a = findRoot(a);
        b = findRoot(b);
        if (a != b) parent[b] = a;
    };

    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const QRectF& a = boxes[i];
            const QRectF& b = boxes[j];
            const double dx = std::max(0.0, std::max(a.left() - b.right(), b.left() - a.right()));
            const double dy = std::max(0.0, std::max(a.top() - b.bottom(), b.top() - a.bottom()));
            const double hOverlap = std::min(a.right(), b.right()) - std::max(a.left(), b.left());
            const double vOverlap = std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top());

            const double rowGap = std::clamp(std::max(a.height(), b.height()) * 1.35, 20.0, 36.0);
            const bool closeSameRow = (vOverlap >= -3.5) && (dx <= rowGap);
            const bool nearbySuperOrSub = (vOverlap >= -5.5) && (dx <= 11.0);
            const bool intraGlyphVertical = (hOverlap >= -3.0) && (dy <= 6.0);
            // Only bridge vertically across larger gaps via genuine fraction bars (>= 12 px) that are not part of '='.
            const bool iIsFracCandidate = isHorizontalBar(geoms[i], 12.0) &&
                                          geoms[i].box.width() > 9.0;
            const bool jIsFracCandidate = isHorizontalBar(geoms[j], 12.0) &&
                                          geoms[j].box.width() > 9.0;
            const bool barBridge = (hOverlap >= 1.0) && (dy <= 20.0) && (iIsFracCandidate || jIsFracCandidate);
            if (closeSameRow || nearbySuperOrSub || intraGlyphVertical || barBridge) {
                unite(i, j);
            }
        }
    }

    QHash<int, QVector<int>> groups;
    for (int i = 0; i < n; ++i) {
        groups[findRoot(i)].push_back(i);
    }

    QVector<QVector<int>> out;
    out.reserve(groups.size());
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        out.push_back(it.value());
    }
    std::sort(out.begin(), out.end(), [&](const QVector<int>& ga, const QVector<int>& gb) {
        return boxes[ga.first()].top() < boxes[gb.first()].top();
    });
    return out;
}

QString unicodeMathToLatex(QString s) {
    s = s.trimmed();
    if (s.isEmpty()) {
        return {};
    }
    // Normalize Unicode minus/dashes and common math operators/symbols from PaddleOCR dict
    s.replace(QChar(0x2212), QLatin1Char('-'));
    s.replace(QChar(0x2013), QLatin1Char('-'));
    s.replace(QChar(0x2014), QLatin1Char('-'));
    s.replace(QChar(0x2032), QLatin1Char('\''));
    s.replace(QString(QChar(0x2033)), QStringLiteral("''"));

    static const QList<QPair<QString, QString>> kMap = {
        {QStringLiteral("·"), QStringLiteral(" \\cdot ")},
        {QStringLiteral("•"), QStringLiteral(" \\cdot ")},
        {QStringLiteral("×"), QStringLiteral(" \\times ")},
        {QStringLiteral("÷"), QStringLiteral(" \\div ")},
        {QStringLiteral("±"), QStringLiteral(" \\pm ")},
        {QStringLiteral("∞"), QStringLiteral("\\infty ")},
        {QStringLiteral("∂"), QStringLiteral("\\partial ")},
        {QStringLiteral("∇"), QStringLiteral("\\nabla ")},
        {QStringLiteral("∬"), QStringLiteral("\\iint ")},
        {QStringLiteral("∮"), QStringLiteral("\\oint ")},
        {QStringLiteral("∫"), QStringLiteral("\\int ")},
        {QStringLiteral("∑"), QStringLiteral("\\sum ")},
        {QStringLiteral("∏"), QStringLiteral("\\prod ")},
        {QStringLiteral("√"), QStringLiteral("\\sqrt")},
        {QStringLiteral("≤"), QStringLiteral(" \\le ")},
        {QStringLiteral("≥"), QStringLiteral(" \\ge ")},
        {QStringLiteral("≠"), QStringLiteral(" \\neq ")},
        {QStringLiteral("≈"), QStringLiteral(" \\approx ")},
        {QStringLiteral("≡"), QStringLiteral(" \\equiv ")},
        {QStringLiteral("→"), QStringLiteral(" \\to ")},
        {QStringLiteral("⇒"), QStringLiteral(" \\Rightarrow ")},
        {QStringLiteral("Δ"), QStringLiteral("\\Delta ")},
        {QStringLiteral("Θ"), QStringLiteral("\\Theta ")},
        {QStringLiteral("Π"), QStringLiteral("\\Pi ")},
        {QStringLiteral("Σ"), QStringLiteral("\\Sigma ")},
        {QStringLiteral("Φ"), QStringLiteral("\\Phi ")},
        {QStringLiteral("Ω"), QStringLiteral("\\Omega ")},
        {QStringLiteral("α"), QStringLiteral("\\alpha ")},
        {QStringLiteral("β"), QStringLiteral("\\beta ")},
        {QStringLiteral("γ"), QStringLiteral("\\gamma ")},
        {QStringLiteral("δ"), QStringLiteral("\\delta ")},
        {QStringLiteral("ε"), QStringLiteral("\\varepsilon ")},
        {QStringLiteral("θ"), QStringLiteral("\\theta ")},
        {QStringLiteral("λ"), QStringLiteral("\\lambda ")},
        {QStringLiteral("μ"), QStringLiteral("\\mu ")},
        {QStringLiteral("π"), QStringLiteral("\\pi ")},
        {QStringLiteral("ρ"), QStringLiteral("\\rho ")},
        {QStringLiteral("σ"), QStringLiteral("\\sigma ")},
        {QStringLiteral("τ"), QStringLiteral("\\tau ")},
        {QStringLiteral("φ"), QStringLiteral("\\varphi ")},
        {QStringLiteral("ω"), QStringLiteral("\\omega ")},
    };
    for (const auto& kv : kMap) {
        s.replace(kv.first, kv.second);
    }

    // Multiplication dot written as '.' between algebraic letters/parens/terms (never decimals like 3.14)
    static const QRegularExpression reAlgDot(QStringLiteral("([a-zA-Z\\)\\]])\\s*\\.\\s*([0-9a-zA-Z\\(\\[])"));
    s.replace(reAlgDot, QStringLiteral("\\1 \\cdot \\2"));
    static const QRegularExpression reSpacedDot(QStringLiteral("([0-9])\\s+\\.\\s+([0-9a-zA-Z\\(\\[])"));
    s.replace(reSpacedDot, QStringLiteral("\\1 \\cdot \\2"));

    // Format standard math function names cleanly (sin, cos, tan, log, ln, lim, exp)
    static const QRegularExpression reFuncName(
        QStringLiteral("(?<![\\\\a-zA-Z])(arcsin|arccos|arctan|sinh|cosh|tanh|sin|cos|tan|csc|sec|cot|log|ln|lim|exp)(?![a-zA-Z])"));
    {
        QString withFuncs;
        int lastIdx = 0;
        auto it = reFuncName.globalMatch(s);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            withFuncs += s.mid(lastIdx, m.capturedStart() - lastIdx);
            withFuncs += QLatin1Char('\\') + m.captured(1);
            lastIdx = m.capturedEnd();
        }
        withFuncs += s.mid(lastIdx);
        s = std::move(withFuncs);
    }

    // Clean binary operator spacing around +, =, and binary - (while preserving unary '-x' / 'a = -2i')
    static const QRegularExpression reBinOpSpace(QStringLiteral("\\s*([+=])\\s*"));
    s.replace(reBinOpSpace, QStringLiteral(" \\1 "));
    static const QRegularExpression reCommaSign(QStringLiteral(",([+-])"));
    s.replace(reCommaSign, QStringLiteral(", \\1"));
    QString spaced;
    spaced.reserve(s.size() + 8);
    for (int i = 0; i < s.size(); ++i) {
        const QChar ch = s.at(i);
        if (ch == QLatin1Char('-')) {
            QChar prev;
            for (int p = spaced.size() - 1; p >= 0; --p) {
                if (!spaced.at(p).isSpace()) {
                    prev = spaced.at(p);
                    break;
                }
            }
            const bool unary = prev.isNull() || prev == QLatin1Char('(') || prev == QLatin1Char('[') ||
                               prev == QLatin1Char('{') || prev == QLatin1Char('=') || prev == QLatin1Char('+') ||
                               prev == QLatin1Char('-') || prev == QLatin1Char(',');
            if (unary) {
                spaced += ch;
                while (i + 1 < s.size() && s.at(i + 1).isSpace()) {
                    ++i;
                }
            } else {
                if (!spaced.isEmpty() && !spaced.endsWith(QLatin1Char(' '))) spaced += QLatin1Char(' ');
                spaced += QStringLiteral("- ");
                while (i + 1 < s.size() && s.at(i + 1).isSpace()) {
                    ++i;
                }
            }
        } else {
            spaced += ch;
        }
    }
    return MathLayout::normalizeLatex(spaced);
}

QString recognize1DRun(const QVector<Stroke>& run, const HandwritingRecognizer* htr) {
    if (run.isEmpty()) {
        return {};
    }
    const QString fast = tryRecognizeGeometricSymbol(run);
    if (!fast.isEmpty()) {
        return fast;
    }
    QString raw;
    float conf = 0.0f;
    if (htr && htr->isReady()) {
        raw = htr->recognizeSingleLine(run, &conf);
    }
    QString res = unicodeMathToLatex(raw);
    // Any unmatched '|' returned by HTR inside a 1D chunk (paired |...| / ||...|| were already parsed structurally)
    // is a straight handwritten '1' (e.g. "| + |" -> "1 + 1", "12|" -> "121", "(|, -|)" -> "(1, -1)").
    static const QRegularExpression reStrayPipeOne(QStringLiteral("(^|[0-9+\\-*/=\\(\\[,\\s])\\|(?=$|[0-9+\\-*/=\\)\\],\\s])"));
    for (int pass = 0; pass < 2; ++pass) {
        res.replace(reStrayPipeOne, QStringLiteral("\\11"));
    }
    if ((res.isEmpty() || res == QStringLiteral("|") || res == QStringLiteral("I") || res == QStringLiteral("l")) &&
        run.size() == 1) {
        const StrokeGeom g = measureStroke(run[0], 0);
        if (g.box.height() >= 10.0 && g.box.width() <= std::max(4.0, g.box.height() * 0.28) &&
            g.endDist >= g.box.height() * 0.78) {
            return QStringLiteral("1");
        }
    }
    if (run.size() == 2 &&
        (res.isEmpty() || res == QStringLiteral("II") || res == QStringLiteral("ll") ||
         res == QStringLiteral("1l") || res == QStringLiteral("l1") || res == QStringLiteral("||"))) {
        const StrokeGeom g0 = measureStroke(run[0], 0);
        const StrokeGeom g1 = measureStroke(run[1], 1);
        if (isPureVerticalNormBar(run[0], g0) && isPureVerticalNormBar(run[1], g1)) {
            return QStringLiteral("11");
        }
    }
    // Recover a trailing closing ')' dropped by CTC right-edge blank decoding when geometry clearly bowed ')'
    if (run.size() >= 3 && res.count(QLatin1Char('(')) > res.count(QLatin1Char(')')) &&
        !res.trimmed().endsWith(QLatin1Char(')'))) {
        if (tryRecognizeSingleSimpleStroke(run.last()) == QStringLiteral(")")) {
            res = res.trimmed() + QLatin1Char(')');
        }
    }
    return res;
}

struct GlyphUnit {
    QVector<Stroke> strokes;
    QRectF box;
};

QVector<GlyphUnit> groupIntoGlyphUnits(const QVector<Stroke>& strokes) {
    const int n = strokes.size();
    QVector<StrokeGeom> geoms;
    geoms.reserve(n);
    for (int i = 0; i < n; ++i) {
        geoms.push_back(measureStroke(strokes[i], i));
    }

    std::vector<int> parent(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) parent[i] = i;
    auto findRoot = [&](int x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto unite = [&](int a, int b) {
        a = findRoot(a);
        b = findRoot(b);
        if (a != b) parent[b] = a;
    };

    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const QRectF& a = geoms[i].box;
            const QRectF& b = geoms[j].box;
            const double hOv = std::min(a.right(), b.right()) - std::max(a.left(), b.left());
            const double vOv = std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top());
            const double minW = std::max(0.5, std::min(a.width(), b.width()));
            const double dy = std::max(0.0, std::max(a.top() - b.bottom(), b.top() - a.bottom()));

            const bool intersectsDirectly = a.adjusted(-1.5, -1.5, 1.5, 1.5).intersects(b);
            const bool stackedSameSymbol = (hOv >= minW * 0.35 || (hOv >= -1.5 && minW <= 3.5)) && dy <= 10.0;
            const bool sameEqualBars = isHorizontalBar(geoms[i], 4.5) && isHorizontalBar(geoms[j], 4.5) &&
                                       hOv >= minW * 0.40 && dy <= 12.0;
            if (intersectsDirectly || sameEqualBars || (stackedSameSymbol && vOv >= -10.0)) {
                unite(i, j);
            }
        }
    }

    QHash<int, GlyphUnit> map;
    for (int i = 0; i < n; ++i) {
        auto& u = map[findRoot(i)];
        u.strokes.push_back(strokes[i]);
        u.box = u.box.isNull() ? geoms[i].box : u.box.united(geoms[i].box);
    }

    QVector<GlyphUnit> units;
    units.reserve(map.size());
    for (auto it = map.begin(); it != map.end(); ++it) {
        units.push_back(std::move(it.value()));
    }
    std::sort(units.begin(), units.end(), [](const GlyphUnit& a, const GlyphUnit& b) {
        if (std::abs(a.box.center().x() - b.box.center().x()) > 2.5) {
            return a.box.center().x() < b.box.center().x();
        }
        return a.box.top() < b.box.top();
    });
    return units;
}

QString recognizeFlatWithScripts(const QVector<Stroke>& strokes, const HandwritingRecognizer* htr) {
    if (strokes.isEmpty()) {
        return {};
    }
    const QString fastWhole = tryRecognizeGeometricSymbol(strokes);
    if (!fastWhole.isEmpty()) {
        return fastWhole;
    }

    const QVector<GlyphUnit> units = groupIntoGlyphUnits(strokes);
    if (units.size() <= 1) {
        return recognize1DRun(strokes, htr);
    }

    // Estimate true baseline from lower-72% bottoms (superscripts never lift the baseline upward)
    QVector<double> nonDotBots;
    for (const auto& u : units) {
        if (u.box.height() >= 5.5) {
            nonDotBots.push_back(u.box.bottom());
        }
    }
    if (nonDotBots.isEmpty()) {
        return recognize1DRun(strokes, htr);
    }
    std::sort(nonDotBots.begin(), nonDotBots.end());
    const double baseBot = nonDotBots[std::min<int>(nonDotBots.size() - 1, static_cast<int>(nonDotBots.size() * 0.68))];

    QVector<double> baseTops;
    QVector<double> baseHeights;
    for (const auto& u : units) {
        if (u.box.height() >= 5.5 && std::abs(u.box.bottom() - baseBot) <= 6.5) {
            baseTops.push_back(u.box.top());
            baseHeights.push_back(u.box.height());
        }
    }
    if (baseHeights.isEmpty()) {
        return recognize1DRun(strokes, htr);
    }
    std::sort(baseTops.begin(), baseTops.end());
    std::sort(baseHeights.begin(), baseHeights.end());
    const double baseTop = baseTops[baseTops.size() / 2];
    const double baseH = baseHeights[baseHeights.size() / 2];
    const double maxBaseH = baseHeights.back();
    const double baseMidY = 0.5 * (baseTop + baseBot);

    enum class Role { Base, Sup, Sub, Comma };
    QVector<Role> roles(units.size(), Role::Base);
    bool anyScript = false;

    auto isBaselineCommaUnit = [&](int i, const QRectF& prevAnchorBox) -> bool {
        if (i <= 0 || units[i].strokes.size() != 1) {
            return false;
        }
        const QRectF& ub = units[i].box;
        const Stroke& st = units[i].strokes[0];
        if (st.points.size() < 2) {
            return false;
        }
        const StrokeGeom ug = measureStroke(st, 0);
        if (isHorizontalBar(ug, 4.0) || ub.height() < ub.width() * 0.72) {
            return false;
        }
        // Real digits '1' and slashes '/' reach up near baseTop; a comma stays in the lower half/baseline foot.
        if (ub.height() < 2.8 || ub.height() > std::min(12.0, std::max(8.5, maxBaseH * 0.56)) ||
            ub.width() > std::max(8.5, maxBaseH * 0.48)) {
            return false;
        }
        if (ub.top() < baseBot - maxBaseH * 0.56 || ub.bottom() < baseBot - maxBaseH * 0.16) {
            return false;
        }
        // Must trace downward monotonically (rules out closed oval '0'/'o' or flat loops 'c'/'e').
        const double dySpan = st.points.last().y - st.points.first().y;
        if (dySpan < ub.height() * 0.58) {
            return false;
        }
        if (prevAnchorBox.height() < ub.height() * 1.25) {
            return false;
        }

        // Distinguish commas (e.g. -9,-7 or (3, 1) or 9,39) from tight numeric subscripts on bare letters (x_1 = 5):
        const bool leansLeftComma = (st.points.last().x <= st.points.first().x + 0.5) &&
                                    (ub.height() <= std::max(8.2, maxBaseH * 0.48));
        const bool nextIsSignOrClose = [&]() {
            if (i + 1 >= units.size()) return false;
            if (units[i + 1].strokes.size() == 1 && isHorizontalBar(measureStroke(units[i + 1].strokes[0], 0), 4.0)) {
                return true;
            }
            const QString ng = (units[i + 1].strokes.size() <= 2) ? tryRecognizeGeometricSymbol(units[i + 1].strokes) : QString();
            return ng == QStringLiteral("-") || ng == QStringLiteral("+") || ng == QStringLiteral(")");
        }();
        const bool spacedAfter = (i + 1 < units.size()) &&
                                 (units[i + 1].box.left() - ub.right() >= std::max(2.5, maxBaseH * 0.18));
        const bool compactLowTail = (ub.height() <= std::max(7.2, maxBaseH * 0.44)) || (ub.bottom() > baseBot + 1.0);
        return leansLeftComma || nextIsSignOrClose || spacedAfter || compactLowTail;
    };

    auto isPunctOrBarUnit = [&](const GlyphUnit& u, QString& geoOut) -> bool {
        if (u.strokes.size() <= 2) {
            geoOut = tryRecognizeGeometricSymbol(u.strokes);
            if (!geoOut.isEmpty() && geoOut != QStringLiteral("1")) {
                return true;
            }
        }
        const QRectF& ub = u.box;
        if (u.strokes.size() == 1) {
            const StrokeGeom ug = measureStroke(u.strokes[0], 0);
            if (isHorizontalBar(ug, 4.5)) {
                geoOut = QStringLiteral("-");
                return true;
            }
            // Small single-stroke dot or comma near baseline is punctuation, never a subscript!
            if (ub.width() <= std::max(7.5, baseH * 0.42) &&
                ub.height() <= std::max(9.5, baseH * 0.52) &&
                ub.top() >= baseBot - baseH * 0.54) {
                geoOut = QStringLiteral(",");
                return true;
            }
        }
        return false;
    };

    auto blocksFollowingScript = [](const QString& geo) -> bool {
        return geo == QStringLiteral("-") || geo == QStringLiteral("+") ||
               geo == QStringLiteral("=") || geo == QStringLiteral("(") ||
               geo == QStringLiteral(",");
    };

    QString prevGeo;
    isPunctOrBarUnit(units[0], prevGeo);
    QRectF prevBaseBox = units[0].box;
    bool prevAllowsScript = !blocksFollowingScript(prevGeo);

    for (int i = 1; i < units.size(); ++i) {
        const QRectF& ub = units[i].box;
        QString geoOp;
        const bool isPunctOrOp = isPunctOrBarUnit(units[i], geoOp);
        const bool isCommaOrDot = (geoOp == QStringLiteral(",")) ||
                                  (ub.width() <= 4.5 && ub.height() <= 4.5);
        const bool isOpOrParen = (geoOp == QStringLiteral("-") || geoOp == QStringLiteral("+") ||
                                  geoOp == QStringLiteral("=") || geoOp == QStringLiteral("(") ||
                                  geoOp == QStringLiteral(")"));

        if (roles[i - 1] == Role::Sup) {
            const bool allowOpInSup = !isOpOrParen ||
                                      ((geoOp == QStringLiteral("+") || geoOp == QStringLiteral("-")) &&
                                       ub.bottom() <= baseBot - baseH * 0.40);
            if (allowOpInSup && !isCommaOrDot && ub.bottom() <= baseMidY + 1.0 && ub.height() <= baseH * 0.85) {
                roles[i] = Role::Sup;
                continue;
            }
        } else if (roles[i - 1] == Role::Sub) {
            const bool allowOpInSub = !isOpOrParen ||
                                      ((geoOp == QStringLiteral("+") || geoOp == QStringLiteral("-")) &&
                                       ub.top() >= baseMidY + baseH * 0.12);
            if (allowOpInSub && !isCommaOrDot && ub.top() >= baseMidY - 1.5 && ub.height() <= baseH * 0.80) {
                roles[i] = Role::Sub;
                continue;
            }
        }

        const double gapFromBase = ub.left() - prevBaseBox.right();
        if (!isOpOrParen && prevAllowsScript && isBaselineCommaUnit(i, prevBaseBox)) {
            roles[i] = Role::Comma;
            anyScript = true;
            prevBaseBox = ub;
            prevAllowsScript = false;
            continue;
        }
        if (prevAllowsScript && !isCommaOrDot && !isPunctOrOp && gapFromBase <= std::max(16.0, baseH * 0.90)) {
            // Superscript may match x-height when base has no ascender (e.g. x^2, r^2), provided it sits clearly raised above baseline & base center.
            const bool smallForSup = ub.height() <= std::max(baseH * 1.05, prevBaseBox.height() * 1.05);
            const bool raisedAboveBase = (ub.bottom() <= prevBaseBox.center().y() + 1.5) &&
                                         (ub.bottom() <= baseBot - baseH * 0.34) &&
                                         (ub.top() <= prevBaseBox.top() + std::max(2.0, prevBaseBox.height() * 0.16));
            if (smallForSup && raisedAboveBase) {
                roles[i] = Role::Sup;
                anyScript = true;
                continue;
            }

            // Subscript must be compact AND tucked clearly into the bottom foot (never commas/periods or descenders like y/j/q).
            const bool smallForSub = ub.height() >= std::max(6.0, baseH * 0.30) &&
                                     ub.height() <= std::min(maxBaseH * 0.78, std::max(baseH * 0.88, prevBaseBox.height() * 0.90));
            const bool belowBase = (ub.bottom() > std::min(baseBot, prevBaseBox.bottom()) + 1.5 &&
                                    ub.top() >= prevBaseBox.top() + std::max(2.0, prevBaseBox.height() * 0.30));
            const bool tuckedFoot = (ub.height() <= prevBaseBox.height() * 0.65 &&
                                     ub.top() >= prevBaseBox.bottom() - prevBaseBox.height() * 0.38);
            if (smallForSub && (belowBase || tuckedFoot) && ub.center().y() >= prevBaseBox.center().y() + 1.0) {
                roles[i] = Role::Sub;
                anyScript = true;
                continue;
            }
        }

        // Update baseline anchor for subsequent units
        prevBaseBox = ub;
        prevAllowsScript = !blocksFollowingScript(geoOp);
    }

    if (!anyScript) {
        return recognize1DRun(strokes, htr);
    }

    // Group contiguous units with same role and stitch cleanly.
    QString out;
    int idx = 0;
    while (idx < units.size()) {
        const Role r = roles[idx];
        if (r == Role::Comma) {
            const QRectF& cb = units[idx].box;
            bool addSpaceAfter = false;
            if (idx + 1 < units.size()) {
                const bool gap = (units[idx + 1].box.left() - cb.right()) >= std::max(7.5, maxBaseH * 0.45);
                const bool nextSign = (units[idx + 1].strokes.size() == 1 &&
                                       isHorizontalBar(measureStroke(units[idx + 1].strokes[0], 0), 4.0));
                addSpaceAfter = gap || nextSign;
            }
            out += addSpaceAfter ? QStringLiteral(", ") : QStringLiteral(",");
            ++idx;
            continue;
        }
        QVector<Stroke> seg;
        while (idx < units.size() && roles[idx] == r) {
            seg += units[idx].strokes;
            ++idx;
        }
        QString part = recognize1DRun(seg, htr);
        if (part.isEmpty()) {
            continue;
        }
        if (r == Role::Sub && (part == QStringLiteral("o") || part == QStringLiteral("O"))) {
            part = QStringLiteral("0");
        }
        if (r == Role::Sup) {
            out += QStringLiteral("^{") + part + QStringLiteral("}");
        } else if (r == Role::Sub) {
            out += QStringLiteral("_{") + part + QStringLiteral("}");
        } else {
            if (!out.isEmpty() && !out.endsWith(QLatin1Char(' ')) && !out.endsWith(QLatin1Char(','))) {
                out += QLatin1Char(' ');
            }
            out += part;
        }
    }
    return MathLayout::normalizeLatex(out);
}

bool isPartOfEqualsPair(int barIdx, const QVector<StrokeGeom>& geoms) {
    const QRectF& a = geoms[barIdx].box;
    for (int j = 0; j < geoms.size(); ++j) {
        if (j == barIdx || !isHorizontalBar(geoms[j], 6.0)) {
            continue;
        }
        const QRectF& b = geoms[j].box;
        const double hOv = std::min(a.right(), b.right()) - std::max(a.left(), b.left());
        const double minW = std::min(a.width(), b.width());
        const double dy = std::abs(a.center().y() - b.center().y());
        if (hOv >= minW * 0.45 && dy >= 2.0 && dy <= 11.0) {
            // Check no strokes sit strictly between a and b horizontally inside their X span
            const double yTop = std::min(a.bottom(), b.bottom());
            const double yBot = std::max(a.top(), b.top());
            bool between = false;
            for (int k = 0; k < geoms.size(); ++k) {
                if (k == barIdx || k == j) continue;
                if (geoms[k].box.center().y() > yTop && geoms[k].box.center().y() < yBot &&
                    geoms[k].box.center().x() >= std::min(a.left(), b.left()) - 3.0 &&
                    geoms[k].box.center().x() <= std::max(a.right(), b.right()) + 3.0) {
                    between = true;
                    break;
                }
            }
            if (!between) {
                return true;
            }
        }
    }
    return false;
}

bool looksLikeRadicalStroke(const Stroke& s, const StrokeGeom& g) {
    if (s.points.size() < 3 || g.box.width() < 14.0 || g.box.height() < 11.0) {
        return false;
    }
    const auto& pts = s.points;
    if (pts.first().x > g.box.left() + g.box.width() * 0.35 ||
        pts.first().y < g.box.top() + g.box.height() * 0.22) {
        return false;
    }
    int valleyIdx = -1;
    double maxY = -1e18;
    for (int i = 0; i < pts.size(); ++i) {
        if (pts[i].x <= g.box.left() + g.box.width() * 0.48 && pts[i].y > maxY) {
            maxY = pts[i].y;
            valleyIdx = i;
        }
    }
    if (valleyIdx <= 0 || valleyIdx >= pts.size() - 1 || maxY < g.box.bottom() - g.box.height() * 0.25) {
        return false;
    }
    // After valley, rises to top roof and extends rightwards near top
    int roofStartIdx = -1;
    for (int i = valleyIdx + 1; i < pts.size(); ++i) {
        if (pts[i].y <= g.box.top() + g.box.height() * 0.28) {
            roofStartIdx = i;
            break;
        }
    }
    if (roofStartIdx < 0) {
        return false;
    }
    const double roofSpanX = g.box.right() - pts[roofStartIdx].x;
    return roofSpanX >= g.box.width() * 0.40 && pts.last().x >= g.box.right() - g.box.width() * 0.15;
}

bool looksLikeIntegralStroke(const Stroke& s, const StrokeGeom& g, double medianBodyH) {
    if (s.points.size() < 4 || g.box.height() < std::max(22.0, medianBodyH * 1.38)) {
        return false;
    }
    if (g.box.height() < g.box.width() * 1.55) {
        return false;
    }
    if (!tryRecognizeSingleSimpleStroke(s).isEmpty()) {
        return false;
    }
    // Straight diagonal strokes (like division '/') must not hallucinate an integral sign.
    if (g.endDist >= g.pathLen * 0.93) {
        return false;
    }
    // Tall stroke whose top hooks right relative to its upper chord and bottom hooks left (or vice versa)
    const double topY = g.box.top();
    const double botY = g.box.bottom();
    const double h = g.box.height();
    double topXSum = 0.0, botXSum = 0.0;
    int topN = 0, botN = 0;
    for (const auto& pt : s.points) {
        if (pt.y <= topY + h * 0.22) { topXSum += pt.x; ++topN; }
        if (pt.y >= botY - h * 0.22) { botXSum += pt.x; ++botN; }
    }
    if (topN == 0 || botN == 0) {
        return false;
    }
    return (topXSum / topN) - (botXSum / botN) >= std::max(2.5, g.box.width() * 0.25);
}

QString recognizeMathTree(const QVector<Stroke>& strokes, const HandwritingRecognizer* htr, int depth = 0) {
    if (strokes.isEmpty() || depth > 5) {
        return {};
    }
    if (const QString fast = tryRecognizeGeometricSymbol(strokes); !fast.isEmpty()) {
        return fast;
    }

    QVector<StrokeGeom> geoms;
    geoms.reserve(strokes.size());
    for (int i = 0; i < strokes.size(); ++i) {
        geoms.push_back(measureStroke(strokes[i], i));
    }

    // 1) Horizontal fraction bar splitting (\frac{top}{bottom})
    int bestBar = -1;
    double bestBarW = 0.0;
    for (int i = 0; i < strokes.size(); ++i) {
        if (!isHorizontalBar(geoms[i], 12.0) || isPartOfEqualsPair(i, geoms)) {
            continue;
        }
        const QRectF& bar = geoms[i].box;
        const double pad = std::max(6.0, bar.width() * 0.14);
        const double xL = bar.left() - pad;
        const double xR = bar.right() + pad;
        const double yMid = bar.center().y();
        bool hasTop = false;
        bool hasBot = false;
        for (int j = 0; j < strokes.size(); ++j) {
            if (j == i) continue;
            const QRectF& sb = geoms[j].box;
            const double cx = sb.center().x();
            if (cx < xL || cx > xR) continue;
            if (sb.bottom() <= yMid + 2.5) hasTop = true;
            else if (sb.top() >= yMid - 2.5) hasBot = true;
        }
        if (hasTop && hasBot && bar.width() > bestBarW) {
            bestBarW = bar.width();
            bestBar = i;
        }
    }
    if (bestBar >= 0) {
        const QRectF& bar = geoms[bestBar].box;
        const double pad = std::max(6.0, bar.width() * 0.14);
        const double xL = bar.left() - pad;
        const double xR = bar.right() + pad;
        const double yMid = bar.center().y();
        QVector<Stroke> left, top, bot, right;
        for (int j = 0; j < strokes.size(); ++j) {
            if (j == bestBar) continue;
            const double cx = geoms[j].box.center().x();
            if (cx < xL) {
                left.push_back(strokes[j]);
            } else if (cx > xR) {
                right.push_back(strokes[j]);
            } else if (geoms[j].box.bottom() <= yMid + 2.5) {
                top.push_back(strokes[j]);
            } else {
                bot.push_back(strokes[j]);
            }
        }
        const QString lStr = recognizeMathTree(left, htr, depth + 1);
        const QString tStr = recognizeMathTree(top, htr, depth + 1);
        const QString bStr = recognizeMathTree(bot, htr, depth + 1);
        const QString rStr = recognizeMathTree(right, htr, depth + 1);
        QString combined;
        if (!lStr.isEmpty()) combined += lStr + QLatin1Char(' ');
        combined += QStringLiteral("\\frac{%1}{%2}")
                        .arg(tStr.isEmpty() ? QStringLiteral("\\slot") : tStr)
                        .arg(bStr.isEmpty() ? QStringLiteral("\\slot") : bStr);
        if (!rStr.isEmpty()) combined += QLatin1Char(' ') + rStr;
        return MathLayout::normalizeLatex(combined);
    }

    // 2) Square root radical (\sqrt{inside})
    for (int i = 0; i < strokes.size(); ++i) {
        if (!looksLikeRadicalStroke(strokes[i], geoms[i])) {
            continue;
        }
        const QRectF& rad = geoms[i].box;
        QVector<Stroke> left, inside, right;
        for (int j = 0; j < strokes.size(); ++j) {
            if (j == i) continue;
            const QRectF& sb = geoms[j].box;
            if (sb.center().x() < rad.left() - 2.0) {
                left.push_back(strokes[j]);
            } else if (sb.center().x() > rad.right() + 5.0) {
                right.push_back(strokes[j]);
            } else if (sb.center().x() >= rad.left() + rad.width() * 0.12 &&
                       sb.top() >= rad.top() - 3.0 &&
                       sb.bottom() <= rad.bottom() + 6.0) {
                inside.push_back(strokes[j]);
            } else if (sb.center().x() < rad.center().x()) {
                left.push_back(strokes[j]);
            } else {
                right.push_back(strokes[j]);
            }
        }
        if (!inside.isEmpty()) {
            const QString lStr = recognizeMathTree(left, htr, depth + 1);
            const QString inStr = recognizeMathTree(inside, htr, depth + 1);
            const QString rStr = recognizeMathTree(right, htr, depth + 1);
            QString combined;
            if (!lStr.isEmpty()) combined += lStr + QLatin1Char(' ');
            combined += QStringLiteral("\\sqrt{%1}").arg(inStr);
            if (!rStr.isEmpty()) combined += QLatin1Char(' ') + rStr;
            return MathLayout::normalizeLatex(combined);
        }
    }

    // 3) Tall integral (\int_{lower}^{upper} body)
    QVector<double> bodyHs;
    for (const auto& g : geoms) {
        if (g.box.height() >= 6.0) bodyHs.push_back(g.box.height());
    }
    std::sort(bodyHs.begin(), bodyHs.end());
    const double medH = bodyHs.isEmpty() ? 14.0 : bodyHs[bodyHs.size() / 2];

    for (int i = 0; i < strokes.size(); ++i) {
        if (!looksLikeIntegralStroke(strokes[i], geoms[i], medH)) {
            continue;
        }
        const QRectF& ib = geoms[i].box;
        double limitMaxX = ib.right() + std::max(14.0, ib.height() * 0.45);
        for (int j = 0; j < strokes.size(); ++j) {
            if (j == i) continue;
            const QRectF& sb = geoms[j].box;
            // First full body stroke crossing the vertical center of the integral marks the start of the integrand.
            if (sb.left() > ib.right() + 2.0 &&
                sb.top() <= ib.center().y() - 1.5 &&
                sb.bottom() >= ib.center().y() + 1.5) {
                limitMaxX = std::min(limitMaxX, sb.left());
            }
        }
        QVector<Stroke> left, lower, upper, body;
        for (int j = 0; j < strokes.size(); ++j) {
            if (j == i) continue;
            const QRectF& sb = geoms[j].box;
            if (sb.center().x() < ib.left() - 2.0) {
                left.push_back(strokes[j]);
            } else if (sb.center().x() <= limitMaxX && sb.height() <= ib.height() * 0.48 &&
                       sb.bottom() <= ib.center().y() - ib.height() * 0.06) {
                upper.push_back(strokes[j]);
            } else if (sb.center().x() <= limitMaxX && sb.height() <= ib.height() * 0.48 &&
                       sb.top() >= ib.center().y() + ib.height() * 0.06) {
                lower.push_back(strokes[j]);
            } else {
                body.push_back(strokes[j]);
            }
        }
        if (!upper.isEmpty() || !lower.isEmpty() || !body.isEmpty()) {
            const QString lStr = recognizeMathTree(left, htr, depth + 1);
            QString loStr = recognizeMathTree(lower, htr, depth + 1);
            QString upStr = recognizeMathTree(upper, htr, depth + 1);
            const QString bStr = recognizeMathTree(body, htr, depth + 1);
            // Disambiguate isolated 'o'/'O' in numeric integral limits (e.g. \int_{0}^{5})
            static const QRegularExpression reDigitsOnly(QStringLiteral("^[+-]?[0-9]+$"));
            if ((loStr == QStringLiteral("o") || loStr == QStringLiteral("O")) && reDigitsOnly.match(upStr).hasMatch()) {
                loStr = QStringLiteral("0");
            } else if ((upStr == QStringLiteral("o") || upStr == QStringLiteral("O")) && reDigitsOnly.match(loStr).hasMatch()) {
                upStr = QStringLiteral("0");
            }
            QString combined;
            if (!lStr.isEmpty()) combined += lStr + QLatin1Char(' ');
            combined += QStringLiteral("\\int");
            if (!loStr.isEmpty()) combined += QStringLiteral("_{%1}").arg(loStr);
            if (!upStr.isEmpty()) combined += QStringLiteral("^{%1}").arg(upStr);
            if (!bStr.isEmpty()) combined += QLatin1Char(' ') + bStr;
            return MathLayout::normalizeLatex(combined);
        }
    }

    // 3.5) Paired vector magnitude ||...|| and absolute value |...| delimiters (strictly guarded against digit '1')
    QVector<int> vBars;
    for (int i = 0; i < strokes.size(); ++i) {
        if (isPureVerticalNormBar(strokes[i], geoms[i])) {
            vBars.push_back(i);
        }
    }
    if (vBars.size() >= 2) {
        std::sort(vBars.begin(), vBars.end(), [&](int a, int b) {
            return geoms[a].box.center().x() < geoms[b].box.center().x();
        });

        auto checkSideOverlap = [&](int idxA, int idxB) {
            const QRectF& a = geoms[idxA].box;
            const QRectF& b = geoms[idxB].box;
            const double maxH = std::max(a.height(), b.height());
            const double minH = std::min(a.height(), b.height());
            return minH >= maxH * 0.72 &&
                   std::abs(a.top() - b.top()) <= maxH * 0.28 &&
                   std::abs(a.bottom() - b.bottom()) <= maxH * 0.28;
        };

        // Helper to run recursive parse across [left | delim(inner) | right] with optional trailing superscript on delim
        auto buildDelimitedResult = [&](double outerL, double outerR, const QRectF& rightBarBox,
                                        const QString& openDelim, const QString& closeDelim,
                                        const QVector<Stroke>& innerStrokes, const QString& innerStr) -> QString {
            Q_UNUSED(innerStrokes);
            QVector<Stroke> left, right;
            for (int j = 0; j < strokes.size(); ++j) {
                const double cx = geoms[j].box.center().x();
                if (cx < outerL) {
                    left.push_back(strokes[j]);
                } else if (cx > outerR) {
                    right.push_back(strokes[j]);
                }
            }
            // Check if all trailing right strokes form a compact superscript (e.g. ||b||^{2})
            QVector<Stroke> rightSup, rightRest;
            bool inRightSup = !right.isEmpty();
            for (const auto& rs : right) {
                const QRectF sb = measureStroke(rs, 0).box;
                if (inRightSup && sb.height() <= rightBarBox.height() * 0.72 &&
                    sb.bottom() <= rightBarBox.center().y() + 2.0 &&
                    sb.top() <= rightBarBox.top() + rightBarBox.height() * 0.24 &&
                    sb.left() <= rightBarBox.right() + std::max(16.0, rightBarBox.height() * 0.75)) {
                    rightSup.push_back(rs);
                } else {
                    inRightSup = false;
                    rightRest.push_back(rs);
                }
            }
            const QString lStr = recognizeMathTree(left, htr, depth + 1);
            const QString rSupStr = rightSup.isEmpty() ? QString() : recognizeMathTree(rightSup, htr, depth + 1);
            const QString rStr = rightRest.isEmpty() ? QString() : recognizeMathTree(rightRest, htr, depth + 1);

            QString combined;
            if (!lStr.isEmpty()) combined += lStr + QLatin1Char(' ');
            combined += openDelim + QLatin1Char(' ') + innerStr + QLatin1Char(' ') + closeDelim;
            if (!rSupStr.isEmpty()) combined += QStringLiteral("^{%1}").arg(rSupStr);
            if (!rStr.isEmpty()) combined += QLatin1Char(' ') + rStr;
            return MathLayout::normalizeLatex(combined);
        };

        // 3.5a) Double-bar vector norm \left\| ... \right\|
        if (vBars.size() >= 4) {
            struct BarPair {
                int i0 = -1;
                int i1 = -1;
                QRectF box;
                double gap = 0.0;
            };
            QVector<BarPair> pairs;
            for (int k = 0; k + 1 < vBars.size(); ++k) {
                const int b0 = vBars[k];
                const int b1 = vBars[k + 1];
                if (!checkSideOverlap(b0, b1)) continue;
                const QRectF& r0 = geoms[b0].box;
                const QRectF& r1 = geoms[b1].box;
                const double maxH = std::max(r0.height(), r1.height());
                const double gap = r1.left() - r0.right();
                if (gap < 0.2 || gap > std::max(9.0, maxH * 0.45)) continue;
                bool blocked = false;
                for (int j = 0; j < strokes.size(); ++j) {
                    if (j == b0 || j == b1) continue;
                    const QRectF& sb = geoms[j].box;
                    if (sb.center().x() > r0.right() && sb.center().x() < r1.left() &&
                        sb.bottom() >= std::min(r0.top(), r1.top()) - 2.0 &&
                        sb.top() <= std::max(r0.bottom(), r1.bottom()) + 2.0) {
                        blocked = true;
                        break;
                    }
                }
                if (!blocked) {
                    pairs.push_back({b0, b1, r0.united(r1), gap});
                }
            }
            for (int li = 0; li < pairs.size(); ++li) {
                for (int ri = pairs.size() - 1; ri > li; --ri) {
                    const auto& lp = pairs[li];
                    const auto& rp = pairs[ri];
                    if (lp.i1 >= rp.i0 || rp.box.left() <= lp.box.right() + 2.0) continue;
                    const double maxH = std::max(lp.box.height(), rp.box.height());
                    const double minH = std::min(lp.box.height(), rp.box.height());
                    if (minH < maxH * 0.72 || std::abs(lp.box.center().y() - rp.box.center().y()) > maxH * 0.30) {
                        continue;
                    }
                    const double bandTop = std::min(lp.box.top(), rp.box.top()) - 4.0;
                    const double bandBot = std::max(lp.box.bottom(), rp.box.bottom()) + 4.0;
                    QVector<Stroke> inner;
                    QRectF innerBox;
                    for (int j = 0; j < strokes.size(); ++j) {
                        if (j == lp.i0 || j == lp.i1 || j == rp.i0 || j == rp.i1) continue;
                        const QRectF& sb = geoms[j].box;
                        if (sb.center().x() > lp.box.right() && sb.center().x() < rp.box.left() &&
                            sb.bottom() >= bandTop && sb.top() <= bandBot) {
                            inner.push_back(strokes[j]);
                            innerBox = innerBox.isNull() ? sb : innerBox.united(sb);
                        }
                    }
                    if (inner.isEmpty() || minH < innerBox.height() * 0.85 ||
                        std::max(lp.box.top(), rp.box.top()) > innerBox.top() + 4.0 ||
                        std::min(lp.box.bottom(), rp.box.bottom()) < innerBox.bottom() - 4.0) {
                        continue;
                    }
                    const QString innerStr = recognizeMathTree(inner, htr, depth + 1);
                    if (isLoneOperatorLatex(innerStr)) {
                        continue;
                    }
                    // Disambiguate pure-number digit sequences like "11611" or "11011" vs genuine norm delimiters "||6||"
                    static const QRegularExpression reUnsignedDigits(QStringLiteral("^([0-9.]+|[oO])$"));
                    if (reUnsignedDigits.match(innerStr).hasMatch()) {
                        const double innerGapL = innerBox.left() - lp.box.right();
                        const double innerGapR = rp.box.left() - innerBox.right();
                        const double maxPairGap = std::max(lp.gap, rp.gap);
                        const bool barsDominateHeight = (minH >= innerBox.height() * 1.18);
                        const bool pairsTighterThanInner = (maxPairGap <= std::min(innerGapL, innerGapR) * 0.62);
                        if (!barsDominateHeight && !pairsTighterThanInner) {
                            continue;
                        }
                    }
                    return buildDelimitedResult(lp.box.left() - 0.5, rp.box.right() + 0.5, rp.box,
                                                QStringLiteral("\\left\\|"), QStringLiteral("\\right\\|"),
                                                inner, innerStr);
                }
            }
        }

        // 3.5b) Single-bar absolute value \left| ... \right|
        for (int li = 0; li < vBars.size(); ++li) {
            for (int ri = vBars.size() - 1; ri > li; --ri) {
                const int bL = vBars[li];
                const int bR = vBars[ri];
                if (!checkSideOverlap(bL, bR)) continue;
                const QRectF& rL = geoms[bL].box;
                const QRectF& rR = geoms[bR].box;
                if (rR.left() <= rL.right() + 2.0) continue;
                const double minH = std::min(rL.height(), rR.height());
                const double bandTop = std::min(rL.top(), rR.top()) - 3.5;
                const double bandBot = std::max(rL.bottom(), rR.bottom()) + 3.5;
                QVector<Stroke> inner;
                QRectF innerBox;
                for (int j = 0; j < strokes.size(); ++j) {
                    if (j == bL || j == bR) continue;
                    const QRectF& sb = geoms[j].box;
                    if (sb.center().x() > rL.right() && sb.center().x() < rR.left() &&
                        sb.bottom() >= bandTop && sb.top() <= bandBot) {
                        inner.push_back(strokes[j]);
                        innerBox = innerBox.isNull() ? sb : innerBox.united(sb);
                    }
                }
                if (inner.isEmpty() ||
                    std::max(rL.top(), rR.top()) > innerBox.top() + 3.0 ||
                    std::min(rL.bottom(), rR.bottom()) < innerBox.bottom() - 3.0) {
                    continue;
                }
                const QString innerStr = recognizeMathTree(inner, htr, depth + 1);
                if (isLoneOperatorLatex(innerStr)) {
                    continue;
                }
                // Protect numbers like 121, 101, 161: require bars taller than enclosed digits when inner is plain unsigned digits or 'O'/'o'
                static const QRegularExpression reUnsignedNum(QStringLiteral("^([0-9.,]+|[oO])$"));
                if (reUnsignedNum.match(innerStr).hasMatch()) {
                    if (minH < innerBox.height() * 1.22 || std::max(rL.top(), rR.top()) > innerBox.top() - 2.0) {
                        continue;
                    }
                }
                return buildDelimitedResult(rL.left() - 0.5, rR.right() + 0.5, rR,
                                            QStringLiteral("\\left|"), QStringLiteral("\\right|"),
                                            inner, innerStr);
            }
        }
    }

    // 4) 1D baseline + superscripts/subscripts
    return recognizeFlatWithScripts(strokes, htr);
}

double estimateMathFontSize(const QString& latex, const QRectF& box) {
    const bool tall2D = latex.contains(QStringLiteral("\\frac")) ||
                        latex.contains(QStringLiteral("\\sum")) ||
                        latex.contains(QStringLiteral("\\int"));
    const double divisor = tall2D ? 2.50 : 1.40;
    return std::clamp(box.height() / divisor, 6.5, 34.0);
}

}  // namespace

struct MathRecognizer::Impl {
    HandwritingRecognizer internalHtr;
    bool ready = false;
};

MathRecognizer::MathRecognizer() : m_impl(std::make_unique<Impl>()) {}
MathRecognizer::~MathRecognizer() = default;

bool MathRecognizer::isReady() const {
    return m_impl && m_impl->ready;
}

bool MathRecognizer::initialize(const QString& modelDir, QString* errorOut) {
    // Load the compact handwriting neural model stored alongside `math/` so MathRecognizer works standalone as well.
    const QDir parentDir = QFileInfo(modelDir).dir();
    const QString recPath = parentDir.filePath(QStringLiteral("latin_ppocrv5_rec.onnx"));
    const QString dictPath = parentDir.filePath(QStringLiteral("latin_ppocrv5_dict.txt"));
    if (QFileInfo::exists(recPath) && QFileInfo::exists(dictPath)) {
        if (m_impl->internalHtr.initialize(recPath, dictPath, errorOut)) {
            m_impl->ready = true;
            return true;
        }
    }
    if (errorOut && errorOut->isEmpty()) {
        *errorOut = QStringLiteral("No se encontró el modelo de escritura para pluma matemática en: %1").arg(parentDir.absolutePath());
    }
    m_impl->ready = false;
    return false;
}

QVector<RecognizedMath> MathRecognizer::recognizeStrokes(const QVector<Stroke>& strokes,
                                                         const HandwritingRecognizer* htr) {
    QVector<RecognizedMath> results;
    if (!isReady() || strokes.isEmpty()) {
        return results;
    }

    const HandwritingRecognizer* activeHtr = (htr && htr->isReady()) ? htr : &m_impl->internalHtr;
    if (!activeHtr || !activeHtr->isReady()) {
        return results;
    }

    QVector<Stroke> ink;
    for (const auto& s : strokes) {
        if (s.layer != 0 && !s.isHighlighter && !s.isHighlightRect && !s.isFillWhite &&
            !s.isShape && !s.points.isEmpty()) {
            ink.push_back(s);
        }
    }
    if (ink.isEmpty()) {
        return results;
    }

    const auto clusters = clusterEquationBlocks(ink);
    for (const QVector<int>& idxs : clusters) {
        QVector<Stroke> blockStrokes;
        QVector<uint64_t> ids;
        QRectF box;
        for (int idx : idxs) {
            blockStrokes.push_back(ink[idx]);
            ids.push_back(ink[idx].id);
            const QRectF sb = ink[idx].boundingBox();
            box = box.isEmpty() ? sb : box.united(sb);
        }

        const QString cleanLatex = recognizeMathTree(blockStrokes, activeHtr, 0);
        if (!cleanLatex.isEmpty()) {
            RecognizedMath rm;
            rm.latex = cleanLatex;
            rm.bounds = box;
            rm.estimatedFontSize = estimateMathFontSize(cleanLatex, box);
            rm.strokeIds = std::move(ids);
            results.push_back(std::move(rm));
        }
    }
    return results;
}

}  // namespace judanotes
