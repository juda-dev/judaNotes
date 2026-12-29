#include "ui/MathBlockNav.h"

#include "model/MathLayout.h"

#include <QRegularExpression>
#include <QTextCursor>
#include <QVector>
#include <algorithm>

namespace judanotes::mathnav {

namespace {

int findMatchingBraceClose(const QString& txt, int openIdx) {
    if (openIdx < 0 || openIdx >= txt.size() || txt.at(openIdx) != QLatin1Char('{')) {
        return -1;
    }
    int depth = 0;
    for (int i = openIdx; i < txt.size(); ++i) {
        const QChar ch = txt.at(i);
        if (ch == QLatin1Char('\\')) {
            ++i;
            continue;
        }
        if (ch == QLatin1Char('{')) {
            ++depth;
        } else if (ch == QLatin1Char('}')) {
            --depth;
            if (depth == 0) {
                return i;
            }
        }
    }
    return -1;
}

int findMatchingBracketClose(const QString& txt, int openIdx) {
    if (openIdx < 0 || openIdx >= txt.size() || txt.at(openIdx) != QLatin1Char('[')) {
        return -1;
    }
    int depth = 0;
    for (int i = openIdx; i < txt.size(); ++i) {
        const QChar ch = txt.at(i);
        if (ch == QLatin1Char('\\')) {
            ++i;
            continue;
        }
        if (ch == QLatin1Char('[')) {
            ++depth;
        } else if (ch == QLatin1Char(']')) {
            --depth;
            if (depth == 0) {
                return i;
            }
        }
    }
    return -1;
}

int findMatchingOpenBraceBackward(const QString& s, int closeBracePos) {
    int depth = 0;
    for (int i = closeBracePos; i >= 0; --i) {
        if (s.at(i) == QLatin1Char('}') && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) ++depth;
        else if (s.at(i) == QLatin1Char('{') && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) {
            --depth;
            if (depth == 0) return i;
        }
    }
    return -1;
}

int expandPrefixBackwardPastCommand(const QString& s, int openBracePos) {
    int prefixPos = openBracePos;
    while (true) {
        while (prefixPos > 0 && s.at(prefixPos - 1).isSpace()) --prefixPos;
        if (prefixPos > 0 && s.at(prefixPos - 1) == QLatin1Char('}')) {
            const int prevOpen = findMatchingOpenBraceBackward(s, prefixPos - 1);
            if (prevOpen >= 0) {
                prefixPos = prevOpen;
                continue;
            }
        }
        if (prefixPos > 0 && s.at(prefixPos - 1) == QLatin1Char(']')) {
            const int optOpen = s.lastIndexOf(QLatin1Char('['), prefixPos - 1);
            if (optOpen >= 0) {
                prefixPos = optOpen;
                continue;
            }
        }
        break;
    }
    if (prefixPos > 0 && (s.at(prefixPos - 1) == QLatin1Char('^') || s.at(prefixPos - 1) == QLatin1Char('_'))) {
        --prefixPos;
        if (prefixPos > 0 && s.at(prefixPos - 1).isLetterOrNumber()) {
            int c = prefixPos - 1;
            while (c > 0 && s.at(c - 1).isLetter()) --c;
            if (c > 0 && s.at(c - 1) == QLatin1Char('\\')) prefixPos = c - 1;
        }
    } else if (prefixPos > 0 && s.at(prefixPos - 1).isLetter()) {
        int c = prefixPos - 1;
        while (c > 0 && s.at(c - 1).isLetter()) --c;
        if (c > 0 && s.at(c - 1) == QLatin1Char('\\')) prefixPos = c - 1;
    }
    return prefixPos;
}

int findMatchingRightDelim(const QString& txt, int leftPos, int& afterRightOut) {
    int depth = 0;
    for (int i = leftPos; i < txt.size(); ++i) {
        if (txt.at(i) != QLatin1Char('\\')) {
            continue;
        }
        if (txt.mid(i).startsWith(QStringLiteral("\\left"))) {
            const int end = i + 5;
            if (end < txt.size() && !txt.at(end).isLetter()) {
                ++depth;
                i += 4;
                continue;
            }
        }
        if (txt.mid(i).startsWith(QStringLiteral("\\right"))) {
            const int end = i + 6;
            if (end < txt.size() && !txt.at(end).isLetter()) {
                --depth;
                if (depth == 0) {
                    int after = end;
                    if (after < txt.size() && txt.at(after) == QLatin1Char('\\')) {
                        ++after;
                        if (after < txt.size() && txt.at(after).isLetter()) {
                            while (after < txt.size() && txt.at(after).isLetter()) ++after;
                        } else if (after < txt.size()) {
                            ++after;
                        }
                    } else if (after < txt.size()) {
                        ++after;
                    }
                    afterRightOut = after;
                    return i;
                }
                i += 5;
                continue;
            }
        }
    }
    afterRightOut = -1;
    return -1;
}

struct OpenMathBlock {
    enum class Kind { Brace, SqrtOptBracket, LeftRight };
    Kind kind = Kind::Brace;
    int openPos = -1;
    bool isColorWrapper = false;
};

bool findInnerSubBlock(const QString& txt, int pos, OpenMathBlock& outBlock, int& outClosePos, int& outAfterPos) {
    QVector<OpenMathBlock> stack;
    bool nextBraceIsColor = false;
    bool prevWasSqrt = false;

    for (int i = 0; i < pos && i < txt.size(); ++i) {
        const QChar ch = txt.at(i);
        if (ch == QLatin1Char('\\')) {
            if (txt.mid(i).startsWith(QStringLiteral("\\begin{"))) {
                const int endB = txt.indexOf(QLatin1Char('}'), i + 7);
                if (endB >= 0) {
                    prevWasSqrt = false;
                    nextBraceIsColor = false;
                    i = endB;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\end{"))) {
                const int endB = txt.indexOf(QLatin1Char('}'), i + 5);
                if (endB >= 0) {
                    prevWasSqrt = false;
                    nextBraceIsColor = false;
                    i = endB;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\color{"))) {
                const int endB = txt.indexOf(QLatin1Char('}'), i + 7);
                if (endB >= 0) {
                    nextBraceIsColor = true;
                    prevWasSqrt = false;
                    i = endB;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\sqrt"))) {
                const int end = i + 5;
                if (end >= txt.size() || !txt.at(end).isLetter()) {
                    prevWasSqrt = true;
                    nextBraceIsColor = false;
                    i += 4;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\left"))) {
                const int end = i + 5;
                if (end < txt.size() && !txt.at(end).isLetter()) {
                    stack.push_back({OpenMathBlock::Kind::LeftRight, i, false});
                    prevWasSqrt = false;
                    nextBraceIsColor = false;
                    i += 4;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\right"))) {
                const int end = i + 6;
                if (end < txt.size() && !txt.at(end).isLetter()) {
                    for (int k = stack.size() - 1; k >= 0; --k) {
                        if (stack[k].kind == OpenMathBlock::Kind::LeftRight) {
                            stack.resize(k);
                            break;
                        }
                    }
                    prevWasSqrt = false;
                    nextBraceIsColor = false;
                    i += 5;
                    continue;
                }
            }
            int endCmd = i + 1;
            if (endCmd < txt.size() && txt.at(endCmd).isLetter()) {
                while (endCmd < txt.size() && txt.at(endCmd).isLetter()) ++endCmd;
                i = endCmd - 1;
            } else {
                ++i;
            }
            prevWasSqrt = false;
            nextBraceIsColor = false;
            continue;
        }
        if (ch == QLatin1Char('[')) {
            if (prevWasSqrt) {
                stack.push_back({OpenMathBlock::Kind::SqrtOptBracket, i, false});
            }
            prevWasSqrt = false;
            nextBraceIsColor = false;
        } else if (ch == QLatin1Char(']')) {
            if (!stack.isEmpty() && stack.last().kind == OpenMathBlock::Kind::SqrtOptBracket) {
                stack.pop_back();
            }
            prevWasSqrt = false;
            nextBraceIsColor = false;
        } else if (ch == QLatin1Char('{')) {
            stack.push_back({OpenMathBlock::Kind::Brace, i, nextBraceIsColor});
            nextBraceIsColor = false;
            prevWasSqrt = false;
        } else if (ch == QLatin1Char('}')) {
            for (int k = stack.size() - 1; k >= 0; --k) {
                if (stack[k].kind == OpenMathBlock::Kind::Brace) {
                    stack.resize(k);
                    break;
                }
            }
            nextBraceIsColor = false;
            prevWasSqrt = false;
        } else if (!ch.isSpace()) {
            nextBraceIsColor = false;
            prevWasSqrt = false;
        }
    }

    for (int k = stack.size() - 1; k >= 0; --k) {
        const OpenMathBlock& b = stack[k];
        if (b.isColorWrapper) {
            continue;
        }
        int closePos = -1;
        int afterPos = -1;
        if (b.kind == OpenMathBlock::Kind::Brace) {
            closePos = findMatchingBraceClose(txt, b.openPos);
            afterPos = (closePos >= 0) ? (closePos + 1) : -1;
        } else if (b.kind == OpenMathBlock::Kind::SqrtOptBracket) {
            closePos = findMatchingBracketClose(txt, b.openPos);
            afterPos = (closePos >= 0) ? (closePos + 1) : -1;
        } else if (b.kind == OpenMathBlock::Kind::LeftRight) {
            closePos = findMatchingRightDelim(txt, b.openPos, afterPos);
        }
        if (closePos >= pos && afterPos >= 0) {
            outBlock = b;
            outClosePos = closePos;
            outAfterPos = afterPos;
            return true;
        }
    }
    return false;
}

}  // namespace

bool stripOuterColorWrapper(QString& text) {
    static const QRegularExpression reOuterColor(
        QStringLiteral("^\\\\(?:text)?color\\{[^{}]+\\}\\{([\\s\\S]*)\\}$"));
    const QRegularExpressionMatch m = reOuterColor.match(text.trimmed());
    if (!m.hasMatch()) {
        return false;
    }
    const QString t = text.trimmed();
    const int firstOpen = t.indexOf(QLatin1Char('{'));
    const int firstClose = t.indexOf(QLatin1Char('}'), firstOpen + 1);
    const int bodyOpen = t.indexOf(QLatin1Char('{'), firstClose + 1);
    if (firstOpen < 0 || firstClose < 0 || bodyOpen < 0) {
        return false;
    }
    int depth = 0;
    for (int i = bodyOpen; i < t.size(); ++i) {
        if (t.at(i) == QLatin1Char('{') && (i == 0 || t.at(i - 1) != QLatin1Char('\\'))) ++depth;
        else if (t.at(i) == QLatin1Char('}') && (i == 0 || t.at(i - 1) != QLatin1Char('\\'))) {
            --depth;
            if (depth == 0) {
                if (i == t.size() - 1) {
                    text = t.mid(bodyOpen + 1, i - bodyOpen - 1);
                    return true;
                }
                return false;
            }
        }
    }
    return false;
}

bool stripOuterBoldWrapper(QString& text) {
    static const QRegularExpression reOuterBold(
        QStringLiteral("^\\\\(?:boldsymbol|mathbf|textbf|bm)\\{([\\s\\S]*)\\}$"));
    const QString t = text.trimmed();
    if (!reOuterBold.match(t).hasMatch()) {
        return false;
    }
    const int bodyOpen = t.indexOf(QLatin1Char('{'));
    if (bodyOpen < 0) {
        return false;
    }
    int depth = 0;
    for (int i = bodyOpen; i < t.size(); ++i) {
        if (t.at(i) == QLatin1Char('{') && (i == 0 || t.at(i - 1) != QLatin1Char('\\'))) ++depth;
        else if (t.at(i) == QLatin1Char('}') && (i == 0 || t.at(i - 1) != QLatin1Char('\\'))) {
            --depth;
            if (depth == 0) {
                if (i == t.size() - 1) {
                    text = t.mid(bodyOpen + 1, i - bodyOpen - 1);
                    return true;
                }
                return false;
            }
        }
    }
    return false;
}

int safePreviewInsertionIndex(const QString& raw, int cursorPos) {
    int pos = std::clamp(cursorPos, 0, static_cast<int>(raw.size()));
    int back = pos;
    while (back > 0 && raw.at(back - 1).isLetter()) {
        --back;
    }
    if (back > 0 && raw.at(back - 1) == QLatin1Char('\\')) {
        while (pos < raw.size() && raw.at(pos).isLetter()) {
            ++pos;
        }
        const QString cmd = raw.mid(back, pos - back);
        static const QSet<QString> kPrefixArgCmds = {
            QStringLiteral("frac"), QStringLiteral("dfrac"), QStringLiteral("tfrac"),
            QStringLiteral("sqrt"), QStringLiteral("vec"), QStringLiteral("hat"),
            QStringLiteral("bar"), QStringLiteral("tilde"), QStringLiteral("dot"),
            QStringLiteral("ddot"), QStringLiteral("overline"), QStringLiteral("underline"),
            QStringLiteral("mathbf"), QStringLiteral("boldsymbol"), QStringLiteral("textbf"),
            QStringLiteral("bm"), QStringLiteral("mathrm"), QStringLiteral("text")
        };
        if (kPrefixArgCmds.contains(cmd)) {
            int nextNonWs = pos;
            while (nextNonWs < raw.size() && raw.at(nextNonWs).isSpace()) {
                ++nextNonWs;
            }
            if (nextNonWs < raw.size() &&
                (raw.at(nextNonWs) == QLatin1Char('{') ||
                 (cmd == QStringLiteral("sqrt") && raw.at(nextNonWs) == QLatin1Char('[')))) {
                pos = back - 1;
            }
        }
    }
    const int prevColor = raw.lastIndexOf(QStringLiteral("\\color{"), pos);
    if (prevColor >= 0) {
        const int closeCol = raw.indexOf(QLatin1Char('}'), prevColor);
        if (closeCol >= pos) {
            const int openBody = raw.indexOf(QLatin1Char('{'), closeCol + 1);
            if (openBody >= 0) {
                pos = openBody + 1;
            }
        }
    }
    return std::clamp(pos, 0, static_cast<int>(raw.size()));
}

QString buildPreviewWithVisualCursor(const QString& raw, int selStart, int selEnd) {
    QString s = raw;
    const int a = std::clamp(selStart, 0, static_cast<int>(s.size()));
    const int b = std::clamp(selEnd, a, static_cast<int>(s.size()));
    if (b > a && s.mid(a, b - a) == QStringLiteral("\\slot")) {
        s.replace(a, b - a, QStringLiteral("\\activeslot"));
        return s;
    }
    const int safePos = safePreviewInsertionIndex(s, a);
    s.insert(safePos, QStringLiteral("\\caret "));
    return s;
}

QString describeCursorLocation(const QString& raw, int selStart, int selEnd) {
    if (selEnd > selStart && raw.mid(selStart, selEnd - selStart) == QStringLiteral("\\slot")) {
        return QStringLiteral("📍 Editando hueco activo [ ]");
    }
    QVector<QString> stack;
    const int pos = std::clamp(selStart, 0, static_cast<int>(raw.size()));
    int i = 0;
    while (i < pos) {
        if (raw.at(i) == QLatin1Char('\\')) {
            int j = i + 1;
            while (j < raw.size() && raw.at(j).isLetter()) ++j;
            const QString cmd = raw.mid(i + 1, j - (i + 1));
            if (cmd == QStringLiteral("begin") && j < raw.size() && raw.at(j) == QLatin1Char('{')) {
                const int endB = raw.indexOf(QLatin1Char('}'), j + 1);
                if (endB >= 0) {
                    const QString env = raw.mid(j + 1, endB - (j + 1)).trimmed();
                    const QString lbl = (env == QStringLiteral("cases"))
                                            ? QStringLiteral("Dentro de sistema / casos {")
                                            : QStringLiteral("Dentro de matriz (%1)").arg(env);
                    stack.push_back(lbl);
                    i = std::min(pos, endB + 1);
                    continue;
                }
            }
            if (cmd == QStringLiteral("end") && j < raw.size() && raw.at(j) == QLatin1Char('{')) {
                const int endB = raw.indexOf(QLatin1Char('}'), j + 1);
                if (endB >= 0) {
                    if (!stack.isEmpty()) stack.pop_back();
                    i = std::min(pos, endB + 1);
                    continue;
                }
            }
            if (cmd == QStringLiteral("left") || cmd == QStringLiteral("right")) {
                int delEnd = j;
                QString tok;
                if (delEnd < raw.size() && raw.at(delEnd) == QLatin1Char('\\')) {
                    int tokStart = delEnd + 1;
                    int tokEnd = tokStart;
                    if (tokEnd < raw.size() && raw.at(tokEnd).isLetter()) {
                        while (tokEnd < raw.size() && raw.at(tokEnd).isLetter()) ++tokEnd;
                    } else if (tokEnd < raw.size()) {
                        ++tokEnd;
                    }
                    tok = raw.mid(tokStart, tokEnd - tokStart);
                    delEnd = tokEnd;
                } else if (delEnd < raw.size()) {
                    tok = raw.mid(delEnd, 1);
                    ++delEnd;
                }
                if (cmd == QStringLiteral("left")) {
                    const QString lbl = (tok == QStringLiteral("langle"))
                                            ? QStringLiteral("Dentro de llaves puntudas ⟨ … ⟩")
                                            : (tok == QStringLiteral("[")
                                                   ? QStringLiteral("Dentro de corchetes [ … ]")
                                                   : QStringLiteral("Dentro de paréntesis / bloque ( … )"));
                    stack.push_back(lbl);
                } else if (!stack.isEmpty()) {
                    stack.pop_back();
                }
                i = std::min(pos, delEnd);
                continue;
            }
            if ((cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) &&
                j < pos && raw.at(j) == QLatin1Char('{')) {
                int depth = 1;
                int k = j + 1;
                while (k < raw.size() && depth > 0) {
                    if (raw.at(k) == QLatin1Char('{')) ++depth;
                    else if (raw.at(k) == QLatin1Char('}')) --depth;
                    if (depth > 0) ++k;
                }
                if (pos <= k) {
                    stack.push_back(QStringLiteral("En numerador (arriba)"));
                    i = j + 1;
                    continue;
                }
                const int denOpen = (k + 1 < raw.size() && raw.at(k + 1) == QLatin1Char('{')) ? (k + 1) : -1;
                if (denOpen >= 0 && denOpen < pos) {
                    stack.push_back(QStringLiteral("En denominador (abajo)"));
                    i = denOpen + 1;
                    continue;
                }
            }
            if (cmd == QStringLiteral("sqrt") && j < pos) {
                int k = j;
                if (raw.at(k) == QLatin1Char('[')) {
                    const int cl = raw.indexOf(QLatin1Char(']'), k);
                    if (cl >= 0 && cl < pos) k = cl + 1;
                }
                if (k < pos && raw.at(k) == QLatin1Char('{')) {
                    stack.push_back(QStringLiteral("Dentro de raíz √(…)"));
                    i = k + 1;
                    continue;
                }
            }
            if ((cmd == QStringLiteral("boldsymbol") || cmd == QStringLiteral("mathbf") ||
                 cmd == QStringLiteral("textbf") || cmd == QStringLiteral("bm")) &&
                j < pos && raw.at(j) == QLatin1Char('{')) {
                stack.push_back(QStringLiteral("En negrilla"));
                i = j + 1;
                continue;
            }
            if ((cmd == QStringLiteral("color") || cmd == QStringLiteral("textcolor")) &&
                j < pos && raw.at(j) == QLatin1Char('{')) {
                const int c1 = raw.indexOf(QLatin1Char('}'), j);
                if (c1 >= 0 && c1 + 1 < pos && raw.at(c1 + 1) == QLatin1Char('{')) {
                    stack.push_back(QStringLiteral("Dentro de parte con color"));
                    i = c1 + 2;
                    continue;
                }
            }
            i = j;
            continue;
        }
        if (raw.at(i) == QLatin1Char('^') && i + 1 < pos && raw.at(i + 1) == QLatin1Char('{')) {
            stack.push_back(QStringLiteral("En exponente / límite superior"));
            i += 2;
            continue;
        }
        if (raw.at(i) == QLatin1Char('_') && i + 1 < pos && raw.at(i + 1) == QLatin1Char('{')) {
            stack.push_back(QStringLiteral("En subíndice / límite inferior"));
            i += 2;
            continue;
        }
        if (raw.at(i) == QLatin1Char('{')) {
            stack.push_back(QStringLiteral("Dentro de grupo {…}"));
        } else if (raw.at(i) == QLatin1Char('}')) {
            if (!stack.isEmpty()) stack.pop_back();
        }
        ++i;
    }
    if (stack.isEmpty()) {
        return QStringLiteral("📍 Nivel principal");
    }
    return QStringLiteral("📍 ") + stack.last();
}

int mapCleanPosToRawPos(const QString& raw, const QString& clean, int cleanIdx) {
    if (raw == clean) {
        return std::clamp(cleanIdx, 0, static_cast<int>(raw.size()));
    }
    int ri = 0;
    int ci = 0;
    const int targetC = std::clamp(cleanIdx, 0, static_cast<int>(clean.size()));
    while (ci < targetC && ri < raw.size()) {
        if (raw.at(ri) == clean.at(ci)) {
            ++ri;
            ++ci;
        } else if (raw.at(ri).isSpace()) {
            ++ri;
        } else if (clean.at(ci).isSpace()) {
            ++ci;
        } else {
            break;
        }
    }
    return std::clamp(ri, 0, static_cast<int>(raw.size()));
}

void snapSpanToBalancedLatex(const QString& s, int& startPos, int& endPos) {
    startPos = std::clamp(startPos, 0, static_cast<int>(s.size()));
    endPos = std::clamp(endPos, startPos, static_cast<int>(s.size()));

    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        int depth = 0;
        for (int i = startPos; i < endPos; ++i) {
            if (s.at(i) == QLatin1Char('{') && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) {
                ++depth;
            } else if (s.at(i) == QLatin1Char('}') && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) {
                if (depth == 0) {
                    const int openIdx = findMatchingOpenBraceBackward(s, i);
                    if (openIdx >= 0 && openIdx < startPos) {
                        const int pfx = expandPrefixBackwardPastCommand(s, openIdx);
                        const QString pfxSlice = (pfx >= 0 && pfx < openIdx) ? s.mid(pfx, openIdx - pfx) : QString();
                        const bool isColorWrap = pfxSlice.startsWith(QStringLiteral("\\color{")) ||
                                                 pfxSlice.startsWith(QStringLiteral("\\textcolor{")) ||
                                                 pfxSlice == QStringLiteral("\\boldsymbol") ||
                                                 pfxSlice == QStringLiteral("\\mathbf") ||
                                                 pfxSlice == QStringLiteral("\\textbf") ||
                                                 pfxSlice == QStringLiteral("\\bm");
                        // If user selected just the interior of \color{#hex}{...} plus its trailing '}', trim '}' instead of swallowing \color!
                        if (isColorWrap && endPos == i + 1) {
                            endPos = i;
                            changed = true;
                            break;
                        }
                        startPos = pfx;
                        changed = true;
                        break;
                    }
                } else {
                    --depth;
                }
            }
        }
        if (depth > 0) {
            int rem = depth;
            for (int i = endPos; i < s.size() && rem > 0; ++i) {
                if (s.at(i) == QLatin1Char('{') && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) ++rem;
                else if (s.at(i) == QLatin1Char('}') && (i == 0 || s.at(i - 1) != QLatin1Char('\\'))) {
                    --rem;
                    if (rem == 0) {
                        endPos = i + 1;
                        while (endPos < s.size() && s.at(endPos) == QLatin1Char('{')) {
                            const int sibClose = findMatchingBraceClose(s, endPos);
                            if (sibClose < 0) break;
                            endPos = sibClose + 1;
                        }
                        changed = true;
                        break;
                    }
                }
            }
        }
        // Balance \left ... \right pairs so selecting across an opening or closing paren never splits it!
        {
            int lrDepth = 0;
            QVector<int> openLefts;
            for (int i = startPos; i < endPos; ++i) {
                if (s.at(i) != QLatin1Char('\\')) continue;
                if (s.mid(i).startsWith(QStringLiteral("\\left"))) {
                    openLefts.push_back(i);
                    ++lrDepth;
                    i += 4;
                } else if (s.mid(i).startsWith(QStringLiteral("\\right"))) {
                    int after = i + 6;
                    if (after < s.size() && s.at(after) == QLatin1Char('\\')) {
                        ++after;
                        if (after < s.size() && s.at(after).isLetter()) {
                            while (after < s.size() && s.at(after).isLetter()) ++after;
                        } else if (after < s.size()) {
                            ++after;
                        }
                    } else if (after < s.size()) {
                        ++after;
                    }
                    if (lrDepth == 0) {
                        // Unmatched \right inside [startPos, endPos): expand startPos back to its matching \left!
                        int bal = 0;
                        int matchedLeft = -1;
                        for (int k = i - 1; k >= 0; --k) {
                            if (s.at(k) != QLatin1Char('\\')) continue;
                            if (s.mid(k).startsWith(QStringLiteral("\\right"))) {
                                ++bal;
                            } else if (s.mid(k).startsWith(QStringLiteral("\\left"))) {
                                if (bal == 0) {
                                    matchedLeft = k;
                                    break;
                                }
                                --bal;
                            }
                        }
                        if (matchedLeft >= 0 && matchedLeft < startPos) {
                            startPos = matchedLeft;
                            if (after > endPos) endPos = after;
                            changed = true;
                            break;
                        }
                    } else {
                        --lrDepth;
                        if (!openLefts.isEmpty()) openLefts.pop_back();
                        // If the closing \right token itself was cut mid-delimiter, include it fully.
                        if (after > endPos) {
                            endPos = after;
                            changed = true;
                        }
                    }
                    i = after - 1;
                }
            }
            if (!changed && !openLefts.isEmpty()) {
                int afterRight = -1;
                const int rPos = findMatchingRightDelim(s, openLefts.first(), afterRight);
                if (rPos >= 0 && afterRight > endPos) {
                    endPos = afterRight;
                    changed = true;
                }
            }
        }
        if (startPos > 0 && s.at(startPos - 1) == QLatin1Char('{') && endPos < s.size() && s.at(endPos) == QLatin1Char('}')) {
            const int pfx = expandPrefixBackwardPastCommand(s, startPos - 1);
            const QString pfxSlice = (pfx >= 0 && pfx < startPos - 1) ? s.mid(pfx, (startPos - 1) - pfx) : QString();
            const bool isColorWrap = pfxSlice.startsWith(QStringLiteral("\\color{")) ||
                                     pfxSlice.startsWith(QStringLiteral("\\textcolor{"));
            // Never swallow a \color{#hex}{...} wrapper when selecting its inner symbol/sign (e.g. '-' or 'i').
            if (!isColorWrap && pfx < startPos - 1) {
                startPos = pfx;
                ++endPos;
                changed = true;
            }
        }
        if (!changed) {
            break;
        }
    }
}

bool exitCurrentBlock(QPlainTextEdit* edit) {
    if (!edit) {
        return false;
    }
    const QString txt = edit->toPlainText();
    QTextCursor cur = edit->textCursor();
    const int pos = std::clamp(cur.selectionEnd(), 0, static_cast<int>(txt.size()));

    int braceBalance = 0;
    int targetPos = -1;
    for (int i = pos; i < txt.size(); ++i) {
        const QChar ch = txt.at(i);
        if (ch == QLatin1Char('\\')) {
            if (txt.mid(i).startsWith(QStringLiteral("\\begin{"))) {
                const int endB = txt.indexOf(QLatin1Char('}'), i + 7);
                if (endB >= 0) {
                    ++braceBalance;
                    i = endB;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\end{"))) {
                const int endB = txt.indexOf(QLatin1Char('}'), i + 5);
                if (endB >= 0) {
                    if (braceBalance == 0) {
                        targetPos = endB + 1;
                        break;
                    }
                    --braceBalance;
                    i = endB;
                    continue;
                }
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\left"))) {
                ++braceBalance;
                i += 5;
                continue;
            }
            if (txt.mid(i).startsWith(QStringLiteral("\\right"))) {
                if (braceBalance == 0) {
                    int after = i + 6;
                    if (after < txt.size() && txt.at(after) == QLatin1Char('\\')) {
                        ++after;
                        if (after < txt.size() && txt.at(after).isLetter()) {
                            while (after < txt.size() && txt.at(after).isLetter()) ++after;
                        } else if (after < txt.size()) {
                            ++after;
                        }
                    } else if (after < txt.size()) {
                        ++after;
                    }
                    targetPos = after;
                    break;
                }
                --braceBalance;
                i += 5;
                continue;
            }
        }
        if (ch == QLatin1Char('{') && (i == 0 || txt.at(i - 1) != QLatin1Char('\\'))) {
            ++braceBalance;
        } else if (ch == QLatin1Char('}') && (i == 0 || txt.at(i - 1) != QLatin1Char('\\'))) {
            if (braceBalance == 0) {
                targetPos = i + 1;
                if (targetPos < txt.size() && txt.at(targetPos) == QLatin1Char('{')) {
                    const int sibClose = findMatchingBraceClose(txt, targetPos);
                    if (sibClose > targetPos) {
                        targetPos = sibClose + 1;
                    }
                }
                break;
            }
            --braceBalance;
        }
    }

    if (targetPos < 0) {
        return false;
    }
    cur.setPosition(targetPos);
    edit->setTextCursor(cur);
    edit->setFocus();
    return true;
}

QVector<QPair<int, int>> findNavigableEditRanges(const QString& raw) {
    QVector<QPair<int, int>> out;
    auto pushTrimmed = [&](int a, int b) {
        while (a < b && raw.at(a).isSpace()) ++a;
        while (b > a && raw.at(b - 1).isSpace()) --b;
        if (b > a) {
            for (const auto& existing : out) {
                if (existing.first == a && existing.second == b) return;
            }
            out.push_back({a, b});
        }
    };

    const int n = raw.size();
    for (int i = 0; i < n; ) {
        const QChar ch = raw.at(i);
        if (ch == QLatin1Char('\\')) {
            int j = i + 1;
            while (j < n && raw.at(j).isLetter()) ++j;
            const QString cmd = raw.mid(i + 1, j - i - 1);
            if ((cmd == QStringLiteral("boldsymbol") || cmd == QStringLiteral("mathbf") ||
                 cmd == QStringLiteral("textbf") || cmd == QStringLiteral("bm")) &&
                j < n && raw.at(j) == QLatin1Char('{')) {
                i = j + 1;
                continue;
            }
            if ((cmd == QStringLiteral("color") || cmd == QStringLiteral("textcolor")) && j < n && raw.at(j) == QLatin1Char('{')) {
                const int c1 = findMatchingBraceClose(raw, j);
                if (c1 > j) {
                    i = c1 + 1;
                    continue;
                }
            }
            if (cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) {
                int k = j;
                while (k < n && raw.at(k).isSpace()) ++k;
                if (k < n && raw.at(k) == QLatin1Char('{')) {
                    const int c1 = findMatchingBraceClose(raw, k);
                    if (c1 > k) {
                        pushTrimmed(k + 1, c1);
                        int k2 = c1 + 1;
                        while (k2 < n && raw.at(k2).isSpace()) ++k2;
                        if (k2 < n && raw.at(k2) == QLatin1Char('{')) {
                            const int c2 = findMatchingBraceClose(raw, k2);
                            if (c2 > k2) {
                                pushTrimmed(k2 + 1, c2);
                            }
                        }
                    }
                }
                i = j;
                continue;
            }
            if (cmd == QStringLiteral("sqrt")) {
                int k = j;
                while (k < n && raw.at(k).isSpace()) ++k;
                if (k < n && raw.at(k) == QLatin1Char('[')) {
                    const int cl = findMatchingBracketClose(raw, k);
                    if (cl > k) {
                        pushTrimmed(k + 1, cl);
                        k = cl + 1;
                        while (k < n && raw.at(k).isSpace()) ++k;
                    }
                }
                if (k < n && raw.at(k) == QLatin1Char('{')) {
                    const int c1 = findMatchingBraceClose(raw, k);
                    if (c1 > k) pushTrimmed(k + 1, c1);
                }
                i = j;
                continue;
            }
            if (cmd == QStringLiteral("begin") && j < n && raw.at(j) == QLatin1Char('{')) {
                const int envEnd = findMatchingBraceClose(raw, j);
                if (envEnd > j) {
                    const QString envName = raw.mid(j + 1, envEnd - j - 1);
                    const QString endTag = QStringLiteral("\\end{%1}").arg(envName);
                    const int bodyStart = envEnd + 1;
                    const int bodyEnd = raw.indexOf(endTag, bodyStart);
                    if (bodyEnd > bodyStart) {
                        int cellStart = bodyStart;
                        int depth = 0;
                        for (int k = bodyStart; k < bodyEnd; ++k) {
                            if (raw.at(k) == QLatin1Char('{') && (k == 0 || raw.at(k - 1) != QLatin1Char('\\'))) ++depth;
                            else if (raw.at(k) == QLatin1Char('}') && (k == 0 || raw.at(k - 1) != QLatin1Char('\\'))) depth = std::max(0, depth - 1);
                            else if (depth == 0 && raw.at(k) == QLatin1Char('&')) {
                                pushTrimmed(cellStart, k);
                                cellStart = k + 1;
                            } else if (depth == 0 && raw.at(k) == QLatin1Char('\\') && k + 1 < bodyEnd && raw.at(k + 1) == QLatin1Char('\\')) {
                                pushTrimmed(cellStart, k);
                                ++k;
                                cellStart = k + 1;
                            }
                        }
                        pushTrimmed(cellStart, bodyEnd);
                        i = bodyEnd + endTag.size();
                        continue;
                    }
                }
            }
            if (cmd == QStringLiteral("left")) {
                int afterRight = -1;
                const int rPos = findMatchingRightDelim(raw, i, afterRight);
                if (rPos > i) {
                    int innerStart = j;
                    while (innerStart < rPos && raw.at(innerStart).isSpace()) ++innerStart;
                    if (innerStart < rPos && raw.at(innerStart) == QLatin1Char('\\')) {
                        ++innerStart;
                        if (innerStart < rPos && raw.at(innerStart).isLetter()) {
                            while (innerStart < rPos && raw.at(innerStart).isLetter()) ++innerStart;
                        } else if (innerStart < rPos) {
                            ++innerStart;
                        }
                    } else if (innerStart < rPos) {
                        ++innerStart;
                    }
                    pushTrimmed(innerStart, rPos);
                }
                i = j;
                continue;
            }
            i = (j > i + 1) ? j : (i + 2);
            continue;
        }
        if ((ch == QLatin1Char('^') || ch == QLatin1Char('_')) && i + 1 < n && raw.at(i + 1) == QLatin1Char('{')) {
            const int c1 = findMatchingBraceClose(raw, i + 1);
            if (c1 > i + 1) {
                pushTrimmed(i + 2, c1);
            }
            i += 2;
            continue;
        }
        ++i;
    }

    // If the formula is purely flat (no exponents/fractions/roots/parens/matrices), fall back to top-level terms.
    if (out.isEmpty()) {
        int segStart = 0;
        for (int i = 0; i < n; ++i) {
            const QChar c = raw.at(i);
            if (c == QLatin1Char('+') || c == QLatin1Char('-') || c == QLatin1Char('=') || c == QLatin1Char(',')) {
                pushTrimmed(segStart, i);
                segStart = i + 1;
            }
        }
        pushTrimmed(segStart, n);
    }

    std::sort(out.begin(), out.end(), [](const QPair<int, int>& a, const QPair<int, int>& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
    return out;
}

static bool isWrappedInMatchingDelimiters(const QString& trimmed) {
    if (trimmed.size() < 2) return false;
    // Check \left ... \right wrapping the entire string
    if (trimmed.startsWith(QStringLiteral("\\left"))) {
        int afterRight = -1;
        const int rPos = findMatchingRightDelim(trimmed, 0, afterRight);
        if (rPos > 0 && afterRight == trimmed.size()) return true;
    }
    // Check plain (...) / [...] / {...}
    const QChar first = trimmed.front();
    const QChar last = trimmed.back();
    if ((first == QLatin1Char('(') && last == QLatin1Char(')')) ||
        (first == QLatin1Char('[') && last == QLatin1Char(']')) ||
        (first == QLatin1Char('{') && last == QLatin1Char('}'))) {
        int depth = 0;
        for (int i = 0; i < trimmed.size(); ++i) {
            const QChar c = trimmed.at(i);
            if (c == first && (i == 0 || trimmed.at(i - 1) != QLatin1Char('\\'))) ++depth;
            else if (c == last && (i == 0 || trimmed.at(i - 1) != QLatin1Char('\\'))) {
                --depth;
                if (depth == 0) return i == trimmed.size() - 1;
            }
        }
    }
    return false;
}

bool needsAutoParensForPower(const QString& expr) {
    QString s = expr.trimmed();
    if (s.isEmpty()) return false;
    stripOuterColorWrapper(s);
    s = s.trimmed();
    if (s.isEmpty()) return false;
    if (isWrappedInMatchingDelimiters(s)) return false;

    // Single digit / single letter / single Greek/symbol command (optionally with a single subscript)
    static const QRegularExpression reSingleAtom(
        QStringLiteral("^(?:[A-Za-z0-9]|\\\\[A-Za-z]+)(?:_\\{[^{}]*\\}|_[A-Za-z0-9])?$"));
    if (reSingleAtom.match(s).hasMatch()) return false;

    // Everything else (e.g. -2\cos(2t), 2t + 1, a b, \frac{1}{x}, \cos\left(2t\right), 2x^2) benefits from auto-parens!
    return true;
}

static bool canAttachScriptDirectlyBefore(const QString& txt, int cursorPos) {
    int pos = std::min(cursorPos, static_cast<int>(txt.size()));
    while (pos > 0 && txt.at(pos - 1).isSpace()) --pos;
    if (pos <= 0) return false;

    // Right after closing \rightX delimiter
    const int rIdx = txt.lastIndexOf(QStringLiteral("\\right"), pos - 1);
    if (rIdx >= 0) {
        int after = rIdx + 6;
        if (after < txt.size() && txt.at(after) == QLatin1Char('\\')) {
            ++after;
            if (after < txt.size() && txt.at(after).isLetter()) {
                while (after < txt.size() && txt.at(after).isLetter()) ++after;
            } else if (after < txt.size()) {
                ++after;
            }
        } else if (after < txt.size()) {
            ++after;
        }
        if (after == pos) return true;
    }

    const QChar prev = txt.at(pos - 1);
    if (prev == QLatin1Char(')') || prev == QLatin1Char(']') || prev == QLatin1Char('}')) {
        // Avoid attaching right after \color{#hex} or empty opening brace
        if (prev == QLatin1Char('}')) {
            const int openPos = findMatchingOpenBraceBackward(txt, pos - 1);
            if (openPos >= 6 && txt.mid(openPos - 6, 6) == QStringLiteral("\\color")) {
                return false;
            }
        }
        return true;
    }
    if (prev.isLetterOrNumber()) {
        // Avoid attaching right after binary relation/operator commands like \times, \cdot, \div, \pm, \to, \le, \ge
        int cStart = pos - 1;
        while (cStart > 0 && txt.at(cStart - 1).isLetter()) --cStart;
        if (cStart > 0 && txt.at(cStart - 1) == QLatin1Char('\\')) {
            const QString cmd = txt.mid(cStart, pos - cStart);
            static const QSet<QString> kOps = {
                QStringLiteral("times"), QStringLiteral("cdot"), QStringLiteral("div"),
                QStringLiteral("pm"), QStringLiteral("mp"), QStringLiteral("to"),
                QStringLiteral("Rightarrow"), QStringLiteral("Leftrightarrow"),
                QStringLiteral("le"), QStringLiteral("leq"), QStringLiteral("ge"), QStringLiteral("geq"),
                QStringLiteral("ne"), QStringLiteral("neq"), QStringLiteral("approx"),
                QStringLiteral("equiv"), QStringLiteral("in"), QStringLiteral("notin"),
                QStringLiteral("left"), QStringLiteral("frac"), QStringLiteral("sqrt"),
                QStringLiteral("vec"), QStringLiteral("hat"), QStringLiteral("bar"),
                QStringLiteral("sum"), QStringLiteral("int"), QStringLiteral("iint"),
                QStringLiteral("iiint"), QStringLiteral("oint"), QStringLiteral("prod"),
                QStringLiteral("lim"), QStringLiteral("sin"), QStringLiteral("cos"),
                QStringLiteral("tan"), QStringLiteral("ln"), QStringLiteral("log"),
            };
            if (kOps.contains(cmd)) return false;
        }
        return true;
    }
    return false;
}

bool selectNextSlot(QPlainTextEdit* edit, bool backwards) {
    if (!edit) {
        return false;
    }
    const QString txt = edit->toPlainText();
    const QString token = QStringLiteral("\\slot");
    QTextCursor cur = edit->textCursor();
    auto selectSlotAt = [&](int slotPos) {
        cur.setPosition(slotPos);
        cur.setPosition(slotPos + token.size(), QTextCursor::KeepAnchor);
        edit->setTextCursor(cur);
        edit->setFocus();
    };

    int idx = -1;
    if (!backwards) {
        const int searchFrom = std::min(static_cast<int>(txt.size()), cur.selectionEnd());
        const bool onSlot = (cur.selectedText() == token);

        OpenMathBlock inner;
        int closePos = -1;
        int afterPos = -1;
        if (!onSlot && findInnerSubBlock(txt, searchFrom, inner, closePos, afterPos)) {
            const int innerSlot = txt.indexOf(token, searchFrom);
            if (innerSlot >= 0 && innerSlot < closePos) {
                selectSlotAt(innerSlot);
                return true;
            }
            // If user actively selected an editable sub-expression box (via click or Ant./Sig.), advance forward
            // strictly to the next box without ever wrapping back to the beginning of the formula.
            if (cur.hasSelection() && !txt.contains(token)) {
                const auto ranges = findNavigableEditRanges(txt);
                const int curS = cur.selectionStart();
                const int curE = cur.selectionEnd();
                for (const auto& r : ranges) {
                    if (r.first > curS || (r.first == curS && r.second > curE)) {
                        cur.setPosition(r.first);
                        cur.setPosition(r.second, QTextCursor::KeepAnchor);
                        edit->setTextCursor(cur);
                        edit->setFocus();
                        return true;
                    }
                }
            }
            int stepOutPos = afterPos;
            if (inner.kind == OpenMathBlock::Kind::Brace || inner.kind == OpenMathBlock::Kind::SqrtOptBracket) {
                if (afterPos < txt.size() && txt.at(afterPos) == QLatin1Char('{')) {
                    const int sibClose = findMatchingBraceClose(txt, afterPos);
                    if (sibClose > afterPos) {
                        if (innerSlot > afterPos && innerSlot < sibClose) {
                            selectSlotAt(innerSlot);
                            return true;
                        }
                        stepOutPos = sibClose + 1;
                    }
                } else if (inner.kind == OpenMathBlock::Kind::Brace &&
                           afterPos + 1 < txt.size() &&
                           (txt.at(afterPos) == QLatin1Char('_') || txt.at(afterPos) == QLatin1Char('^')) &&
                           txt.at(afterPos + 1) == QLatin1Char('{')) {
                    const int sibClose = findMatchingBraceClose(txt, afterPos + 1);
                    if (sibClose > afterPos + 1) {
                        if (innerSlot > afterPos + 1 && innerSlot < sibClose) {
                            selectSlotAt(innerSlot);
                            return true;
                        }
                        stepOutPos = sibClose + 1;
                    }
                }
            }
            cur.setPosition(std::min(static_cast<int>(txt.size()), stepOutPos));
            edit->setTextCursor(cur);
            edit->setFocus();
            return true;
        }

        idx = txt.indexOf(token, searchFrom);
        if (idx < 0) {
            if (!txt.contains(token) && cur.hasSelection()) {
                const auto ranges = findNavigableEditRanges(txt);
                const int curS = cur.selectionStart();
                const int curE = cur.selectionEnd();
                for (const auto& r : ranges) {
                    if (r.first > curS || (r.first == curS && r.second > curE)) {
                        cur.setPosition(r.first);
                        cur.setPosition(r.second, QTextCursor::KeepAnchor);
                        edit->setTextCursor(cur);
                        edit->setFocus();
                        return true;
                    }
                }
                // Past the final editable range: land cleanly on the central baseline at the end (no wrap-around).
                cur.setPosition(txt.size());
                edit->setTextCursor(cur);
                edit->setFocus();
                return true;
            }
            if (exitCurrentBlock(edit)) {
                return true;
            }
            // No remaining \slot ahead and not inside any block: stay at the end/baseline instead of wrapping back!
            return false;
        }
    } else {
        const int searchFrom = std::max(0, cur.selectionStart() - 1);
        idx = txt.lastIndexOf(token, searchFrom);
        if (idx < 0 && !txt.contains(token)) {
            const auto ranges = findNavigableEditRanges(txt);
            if (!ranges.isEmpty()) {
                const int curS = cur.selectionStart();
                const int curE = cur.selectionEnd();
                int prevIdx = static_cast<int>(ranges.size()) - 1;
                for (int k = static_cast<int>(ranges.size()) - 1; k >= 0; --k) {
                    if (ranges[k].first < curS || (ranges[k].first == curS && ranges[k].second < curE)) {
                        prevIdx = k;
                        break;
                    }
                }
                cur.setPosition(ranges[prevIdx].first);
                cur.setPosition(ranges[prevIdx].second, QTextCursor::KeepAnchor);
                edit->setTextCursor(cur);
                edit->setFocus();
                return true;
            }
        }
        if (idx < 0) {
            idx = txt.lastIndexOf(token);
        }
    }
    if (idx < 0) {
        return false;
    }
    selectSlotAt(idx);
    return true;
}

bool eraseBlockOrSelection(QPlainTextEdit* edit) {
    if (!edit) {
        return false;
    }
    const QString txt = edit->toPlainText();
    if (txt.isEmpty()) {
        return false;
    }
    QTextCursor cur = edit->textCursor();
    int delStart = -1;
    int delEnd = -1;
    bool replaceWithSlot = false;

    const QString sel = cur.selectedText();
    if (cur.hasSelection() && sel != QStringLiteral("\\slot")) {
        const int selS = cur.selectionStart();
        const int selE = cur.selectionEnd();
        const QString trimSel = sel.trimmed();

        // Case A: User selected ONLY an opening \leftX or closing \rightX delimiter ->
        // unwrap the matching pair cleanly while keeping its inner content intact!
        if (trimSel.startsWith(QStringLiteral("\\left")) && !trimSel.contains(QStringLiteral("\\right"))) {
            const int lPos = txt.indexOf(QStringLiteral("\\left"), selS);
            int afterRight = -1;
            const int rPos = (lPos >= 0 && lPos < selE) ? findMatchingRightDelim(txt, lPos, afterRight) : -1;
            if (lPos >= 0 && rPos > lPos && afterRight > rPos) {
                int afterLeft = lPos + 5;
                if (afterLeft < txt.size() && txt.at(afterLeft) == QLatin1Char('\\')) {
                    ++afterLeft;
                    if (afterLeft < txt.size() && txt.at(afterLeft).isLetter()) {
                        while (afterLeft < txt.size() && txt.at(afterLeft).isLetter()) ++afterLeft;
                    } else if (afterLeft < txt.size()) {
                        ++afterLeft;
                    }
                } else if (afterLeft < txt.size()) {
                    ++afterLeft;
                }
                const QString inner = txt.mid(afterLeft, rPos - afterLeft);
                cur.beginEditBlock();
                cur.setPosition(lPos);
                cur.setPosition(afterRight, QTextCursor::KeepAnchor);
                cur.insertText(inner);
                cur.endEditBlock();
                cur.setPosition(lPos);
                edit->setTextCursor(cur);
                edit->setFocus();
                return true;
            }
        }
        if (trimSel.startsWith(QStringLiteral("\\right")) && !trimSel.contains(QStringLiteral("\\left"))) {
            const int rPos = txt.indexOf(QStringLiteral("\\right"), selS);
            if (rPos >= 0 && rPos < selE) {
                int bal = 0;
                int lPos = -1;
                for (int k = rPos - 1; k >= 0; --k) {
                    if (txt.at(k) != QLatin1Char('\\')) continue;
                    if (txt.mid(k).startsWith(QStringLiteral("\\right"))) ++bal;
                    else if (txt.mid(k).startsWith(QStringLiteral("\\left"))) {
                        if (bal == 0) { lPos = k; break; }
                        --bal;
                    }
                }
                int afterRight = -1;
                if (lPos >= 0 && findMatchingRightDelim(txt, lPos, afterRight) == rPos) {
                    int afterLeft = lPos + 5;
                    if (afterLeft < txt.size() && txt.at(afterLeft) == QLatin1Char('\\')) {
                        ++afterLeft;
                        if (afterLeft < txt.size() && txt.at(afterLeft).isLetter()) {
                            while (afterLeft < txt.size() && txt.at(afterLeft).isLetter()) ++afterLeft;
                        } else if (afterLeft < txt.size()) {
                            ++afterLeft;
                        }
                    } else if (afterLeft < txt.size()) {
                        ++afterLeft;
                    }
                    const QString inner = txt.mid(afterLeft, rPos - afterLeft);
                    cur.beginEditBlock();
                    cur.setPosition(lPos);
                    cur.setPosition(afterRight, QTextCursor::KeepAnchor);
                    cur.insertText(inner);
                    cur.endEditBlock();
                    cur.setPosition(lPos + inner.size());
                    edit->setTextCursor(cur);
                    edit->setFocus();
                    return true;
                }
            }
        }

        delStart = selS;
        delEnd = selE;
        if (delStart > 0 && delEnd < txt.size() &&
            txt.at(delStart - 1) == QLatin1Char('{') && txt.at(delEnd) == QLatin1Char('}')) {
            const int openBrace = delStart - 1;
            const int pfx = expandPrefixBackwardPastCommand(txt, openBrace);
            const QString pfxSlice = (pfx >= 0 && pfx < openBrace) ? txt.mid(pfx, openBrace - pfx) : QString();
            const bool isColorWrap = pfxSlice.startsWith(QStringLiteral("\\color{")) ||
                                     pfxSlice.startsWith(QStringLiteral("\\textcolor{"));
            if (isColorWrap) {
                // Deleting the entire content of \color{#hex}{...} removes the wrapper cleanly (zero orphaned braces!).
                delStart = pfx;
                delEnd = delEnd + 1;
                replaceWithSlot = false;
            } else {
                replaceWithSlot = true;
            }
        }
    } else {
        // Case B: Cursor is inside an empty block or selecting \slot inside a wrapper ->
        // delete the entire enclosing empty wrapper cleanly (zero leftover {}, ^{}, \color{}{}, \left(\right))!
        const int probePos = cur.hasSelection() ? cur.selectionStart() : cur.position();
        // B1: Direct check for enclosing {...} including \color{#hex}{...} (which findInnerSubBlock skips).
        {
            int depth = 0;
            int openBrace = -1;
            for (int k = probePos - 1; k >= 0; --k) {
                if (txt.at(k) == QLatin1Char('}') && (k == 0 || txt.at(k - 1) != QLatin1Char('\\'))) {
                    ++depth;
                } else if (txt.at(k) == QLatin1Char('{') && (k == 0 || txt.at(k - 1) != QLatin1Char('\\'))) {
                    if (depth == 0) {
                        openBrace = k;
                        break;
                    }
                    --depth;
                }
            }
            if (openBrace >= 0) {
                const int closeBrace = findMatchingBraceClose(txt, openBrace);
                if (closeBrace >= probePos) {
                    const QString body = txt.mid(openBrace + 1, closeBrace - openBrace - 1).trimmed();
                    if (body.isEmpty() || body == QStringLiteral("\\slot")) {
                        int wrapStart = expandPrefixBackwardPastCommand(txt, openBrace);
                        int wrapEnd = closeBrace + 1;
                        bool canRemove = true;
                        // For \frac{\slot}{\slot}, only delete the whole \frac when BOTH args are empty.
                        if (wrapEnd < txt.size() && txt.at(wrapEnd) == QLatin1Char('{')) {
                            const int sibClose = findMatchingBraceClose(txt, wrapEnd);
                            if (sibClose > wrapEnd) {
                                const QString sibBody = txt.mid(wrapEnd + 1, sibClose - wrapEnd - 1).trimmed();
                                if (sibBody.isEmpty() || sibBody == QStringLiteral("\\slot")) {
                                    wrapEnd = sibClose + 1;
                                } else {
                                    canRemove = false;
                                }
                            }
                        }
                        if (canRemove && wrapStart >= 0 && wrapEnd > wrapStart) {
                            cur.beginEditBlock();
                            cur.setPosition(wrapStart);
                            cur.setPosition(wrapEnd, QTextCursor::KeepAnchor);
                            cur.removeSelectedText();
                            cur.endEditBlock();
                            cur.setPosition(wrapStart);
                            edit->setTextCursor(cur);
                            edit->setFocus();
                            return true;
                        }
                    }
                }
            }
        }
        OpenMathBlock inner;
        int closePos = -1;
        int afterPos = -1;
        if (findInnerSubBlock(txt, probePos, inner, closePos, afterPos) ||
            (cur.hasSelection() && findInnerSubBlock(txt, cur.selectionEnd(), inner, closePos, afterPos))) {
            bool isEffectivelyEmpty = false;
            int wrapStart = -1;
            int wrapEnd = -1;
            if (inner.kind == OpenMathBlock::Kind::Brace) {
                const QString body = txt.mid(inner.openPos + 1, closePos - inner.openPos - 1).trimmed();
                if (body.isEmpty() || body == QStringLiteral("\\slot")) {
                    isEffectivelyEmpty = true;
                    wrapStart = expandPrefixBackwardPastCommand(txt, inner.openPos);
                    wrapEnd = closePos + 1;
                    // For \frac{\slot}{\slot} or \frac{}{\slot}, only delete the whole \frac when BOTH args are empty.
                    if (wrapEnd < txt.size() && txt.at(wrapEnd) == QLatin1Char('{')) {
                        const int sibClose = findMatchingBraceClose(txt, wrapEnd);
                        if (sibClose > wrapEnd) {
                            const QString sibBody = txt.mid(wrapEnd + 1, sibClose - wrapEnd - 1).trimmed();
                            if (sibBody.isEmpty() || sibBody == QStringLiteral("\\slot")) {
                                wrapEnd = sibClose + 1;
                            } else {
                                isEffectivelyEmpty = false;
                            }
                        }
                    }
                }
            } else if (inner.kind == OpenMathBlock::Kind::LeftRight) {
                int afterLeft = inner.openPos + 5;
                if (afterLeft < txt.size() && txt.at(afterLeft) == QLatin1Char('\\')) {
                    ++afterLeft;
                    if (afterLeft < txt.size() && txt.at(afterLeft).isLetter()) {
                        while (afterLeft < txt.size() && txt.at(afterLeft).isLetter()) ++afterLeft;
                    } else if (afterLeft < txt.size()) {
                        ++afterLeft;
                    }
                } else if (afterLeft < txt.size()) {
                    ++afterLeft;
                }
                const QString body = txt.mid(afterLeft, closePos - afterLeft).trimmed();
                if (body.isEmpty() || body == QStringLiteral("\\slot")) {
                    isEffectivelyEmpty = true;
                    wrapStart = inner.openPos;
                    wrapEnd = afterPos;
                }
            }
            if (isEffectivelyEmpty && wrapStart >= 0 && wrapEnd > wrapStart) {
                cur.beginEditBlock();
                cur.setPosition(wrapStart);
                cur.setPosition(wrapEnd, QTextCursor::KeepAnchor);
                cur.removeSelectedText();
                cur.endEditBlock();
                cur.setPosition(wrapStart);
                edit->setTextCursor(cur);
                edit->setFocus();
                return true;
            }
        }

        int endPos = cur.hasSelection() ? cur.selectionEnd() : cur.position();
        while (endPos > 0 && txt.at(endPos - 1).isSpace()) {
            --endPos;
        }
        if (endPos <= 0) {
            return false;
        }
        delEnd = endPos;
        const int origEnd = cur.hasSelection() ? cur.selectionEnd() : cur.position();

        bool matchedDelimiter = false;
        static const QRegularExpression reEndEnv(QStringLiteral("\\\\end\\{([A-Za-z*]+)\\}$"));
        const QRegularExpressionMatch endM = reEndEnv.match(txt.left(endPos));
        if (endM.hasMatch()) {
            const int endStart = endM.capturedStart(0);
            int balance = 0;
            for (int k = endStart; k >= 0; --k) {
                if (txt.mid(k).startsWith(QStringLiteral("\\end{"))) ++balance;
                else if (txt.mid(k).startsWith(QStringLiteral("\\begin{"))) {
                    --balance;
                    if (balance == 0) {
                        delStart = k;
                        delEnd = origEnd;
                        matchedDelimiter = true;
                        break;
                    }
                }
            }
        }

        const int rIdx = matchedDelimiter ? -1 : txt.lastIndexOf(QStringLiteral("\\right"), endPos);
        if (rIdx >= 0) {
            int afterR = rIdx + 6;
            if (afterR < txt.size() && txt.at(afterR) == QLatin1Char('\\')) {
                ++afterR;
                if (afterR < txt.size() && txt.at(afterR).isLetter()) {
                    while (afterR < txt.size() && txt.at(afterR).isLetter()) ++afterR;
                } else if (afterR < txt.size()) {
                    ++afterR;
                }
            } else if (afterR < txt.size()) {
                ++afterR;
            }
            if (afterR == endPos) {
                int balance = 0;
                for (int k = rIdx; k >= 0; --k) {
                    if (txt.mid(k).startsWith(QStringLiteral("\\right"))) ++balance;
                    else if (txt.mid(k).startsWith(QStringLiteral("\\left"))) {
                        --balance;
                        if (balance == 0) {
                            delStart = k;
                            delEnd = origEnd;
                            matchedDelimiter = true;
                            break;
                        }
                    }
                }
            }
        }

        if (!matchedDelimiter) {
            if (txt.at(endPos - 1) == QLatin1Char('}') && (endPos < 2 || txt.at(endPos - 2) != QLatin1Char('\\'))) {
                const int openPos = findMatchingOpenBraceBackward(txt, endPos - 1);
                if (openPos >= 0) {
                    delStart = expandPrefixBackwardPastCommand(txt, openPos);
                    delEnd = origEnd;
                }
            } else if (endPos >= 5 && txt.mid(endPos - 5, 5) == QStringLiteral("\\slot")) {
                delStart = endPos - 5;
                delEnd = origEnd;
            } else {
                int k = endPos;
                if (k >= 1 && txt.at(k - 1).isLetter()) {
                    int c = k - 1;
                    while (c > 0 && txt.at(c - 1).isLetter()) --c;
                    delStart = (c > 0 && txt.at(c - 1) == QLatin1Char('\\')) ? (c - 1) : (endPos - 1);
                } else {
                    delStart = endPos - 1;
                }
                delEnd = origEnd;
            }
        }
    }

    if (delStart < 0 || delEnd <= delStart) {
        return false;
    }
    cur.beginEditBlock();
    cur.setPosition(delStart);
    cur.setPosition(delEnd, QTextCursor::KeepAnchor);
    if (replaceWithSlot) {
        cur.insertText(QStringLiteral("\\slot"));
        cur.endEditBlock();
        cur.setPosition(delStart);
        cur.setPosition(delStart + 5, QTextCursor::KeepAnchor);
    } else {
        cur.removeSelectedText();
        cur.endEditBlock();
    }
    edit->setTextCursor(cur);
    edit->setFocus();
    return true;
}

void insertSnippet(QPlainTextEdit* edit, const QString& snippet) {
    if (!edit) {
        return;
    }
    const QString fullTxt = edit->toPlainText();
    QTextCursor cur = edit->textCursor();
    const QString selected = cur.selectedText();
    QString toInsert = snippet;
    int firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));

    const bool isPowerSnippet = (snippet == QStringLiteral("{\\slot}^{\\slot}"));
    const bool isSubSnippet = (snippet == QStringLiteral("{\\slot}_{\\slot}"));

    if (isPowerSnippet || isSubSnippet) {
        const QChar scriptOp = isPowerSnippet ? QLatin1Char('^') : QLatin1Char('_');
        if (!selected.isEmpty() && selected != QStringLiteral("\\slot")) {
            const QString trimmedSel = selected.trimmed();
            if (isPowerSnippet && needsAutoParensForPower(trimmedSel)) {
                toInsert = QStringLiteral("\\left(%1\\right)^{\\slot}").arg(trimmedSel);
            } else if (trimmedSel.contains(QLatin1Char('^')) || trimmedSel.contains(QLatin1Char('_'))) {
                toInsert = QStringLiteral("{%1}%2{\\slot}").arg(trimmedSel, scriptOp);
            } else {
                toInsert = QStringLiteral("%1%2{\\slot}").arg(trimmedSel, scriptOp);
            }
            firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));
        } else if (selected.isEmpty() && canAttachScriptDirectlyBefore(fullTxt, cur.selectionStart())) {
            // Attach exponent/subscript directly to the preceding closing delimiter, digit, letter, or command!
            toInsert = QStringLiteral("%1{\\slot}").arg(scriptOp);
            firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));
        }
    } else if (!selected.isEmpty() && selected != QStringLiteral("\\slot") && firstSlotRel >= 0) {
        toInsert.replace(firstSlotRel, 5, selected);
        firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));
    }

    const int insertAt = cur.selectionStart();
    cur.insertText(toInsert);
    if (firstSlotRel >= 0) {
        QTextCursor nextCur = edit->textCursor();
        nextCur.setPosition(insertAt + firstSlotRel);
        nextCur.setPosition(insertAt + firstSlotRel + 5, QTextCursor::KeepAnchor);
        edit->setTextCursor(nextCur);
    } else {
        edit->setTextCursor(cur);
    }
    edit->setFocus();
}

void wrapSelectionOrAllInDelimiters(QPlainTextEdit* edit, const QString& openDelim, const QString& closeDelim) {
    if (!edit) {
        return;
    }
    const QString full = edit->toPlainText();
    QTextCursor cur = edit->textCursor();
    QString sel = cur.selectedText();
    if (!sel.isEmpty() && sel != QStringLiteral("\\slot")) {
        int rs = cur.selectionStart();
        int re = cur.selectionEnd();
        snapSpanToBalancedLatex(full, rs, re);
        // Never leave trailing spaces inside the new closing delimiter (keep 'i' / operators cleanly outside).
        while (re > rs && full.at(re - 1).isSpace()) --re;
        while (rs < re && full.at(rs).isSpace()) ++rs;
        const QString balancedSel = full.mid(rs, re - rs);
        const QString wrapped = openDelim + balancedSel + closeDelim;
        cur.beginEditBlock();
        cur.setPosition(rs);
        cur.setPosition(re, QTextCursor::KeepAnchor);
        cur.insertText(wrapped);
        cur.endEditBlock();
        // Keep the wrapped group selected so the user can immediately chain an exponent (xⁿ) or color!
        QTextCursor nextCur = edit->textCursor();
        nextCur.setPosition(rs);
        nextCur.setPosition(rs + wrapped.size(), QTextCursor::KeepAnchor);
        edit->setTextCursor(nextCur);
        edit->setFocus();
        return;
    }
    const QString raw = full.trimmed();
    if (raw.isEmpty()) {
        insertSnippet(edit, openDelim + QStringLiteral("\\slot") + closeDelim);
        return;
    }
    const QString wrapped = openDelim + raw + closeDelim;
    cur.beginEditBlock();
    cur.select(QTextCursor::Document);
    cur.insertText(wrapped);
    cur.endEditBlock();
    QTextCursor nextCur = edit->textCursor();
    nextCur.setPosition(0);
    nextCur.setPosition(wrapped.size(), QTextCursor::KeepAnchor);
    edit->setTextCursor(nextCur);
    edit->setFocus();
}

void applyPartColor(QPlainTextEdit* edit, const QColor& baseInkColor, const QColor& color) {
    if (!edit) {
        return;
    }
    const QColor blackInk(18, 22, 32);
    const bool matchesBase = !color.isValid() || (color == baseInkColor && baseInkColor == blackInk);

    QTextCursor cur = edit->textCursor();
    QString sel = cur.selectedText();
    if (!sel.isEmpty() && sel != QStringLiteral("\\slot")) {
        stripOuterColorWrapper(sel);
        if (matchesBase) {
            cur.insertText(sel);
        } else {
            cur.insertText(QStringLiteral("\\color{%1}{%2}").arg(color.name(), sel));
        }
        edit->setFocus();
        return;
    }
    if (describeCursorLocation(edit->toPlainText(), cur.selectionStart(), cur.selectionEnd())
            .contains(QStringLiteral("parte con color"))) {
        exitCurrentBlock(edit);
    }
    if (!color.isValid() || (color == baseInkColor && baseInkColor == blackInk)) {
        edit->setFocus();
        return;
    }
    insertSnippet(edit, QStringLiteral("\\color{%1}{\\slot} ").arg(color.name()));
}

void toggleBoldOnSelectionOrCursor(QPlainTextEdit* edit) {
    if (!edit) {
        return;
    }
    QTextCursor cur = edit->textCursor();
    QString sel = cur.selectedText();
    if (!sel.isEmpty() && sel != QStringLiteral("\\slot")) {
        if (stripOuterBoldWrapper(sel)) {
            cur.insertText(sel);
        } else {
            cur.insertText(QStringLiteral("\\boldsymbol{%1}").arg(sel));
        }
        edit->setFocus();
        return;
    }
    if (describeCursorLocation(edit->toPlainText(), cur.selectionStart(), cur.selectionEnd())
            .contains(QStringLiteral("En negrilla"))) {
        exitCurrentBlock(edit);
        edit->setFocus();
        return;
    }
    insertSnippet(edit, QStringLiteral("\\boldsymbol{\\slot} "));
}

void jumpCursorFromPreviewHit(QPlainTextEdit* edit, const QString& cleanLatex,
                              int cleanStart, int cleanEnd, bool isSlot, bool rightEdge) {
    if (!edit) {
        return;
    }
    const QString raw = edit->toPlainText();
    const int rs = mapCleanPosToRawPos(raw, cleanLatex, cleanStart);
    const int re = mapCleanPosToRawPos(raw, cleanLatex, cleanEnd);
    QTextCursor cur = edit->textCursor();
    if (isSlot) {
        const int slotPos = raw.indexOf(QStringLiteral("\\slot"), std::max(0, rs - 6));
        if (slotPos >= 0) {
            cur.setPosition(slotPos);
            cur.setPosition(slotPos + 5, QTextCursor::KeepAnchor);
            edit->setTextCursor(cur);
            edit->setFocus();
            return;
        }
    }
    cur.setPosition(rightEdge ? std::max(rs, re) : rs);
    edit->setTextCursor(cur);
    edit->setFocus();
}

void selectRangeInPreviewCoords(QPlainTextEdit* edit, const QString& cleanLatex,
                                int cleanStart, int cleanEnd) {
    if (!edit) {
        return;
    }
    const QString raw = edit->toPlainText();
    int rs = mapCleanPosToRawPos(raw, cleanLatex, cleanStart);
    int re = mapCleanPosToRawPos(raw, cleanLatex, cleanEnd);
    if (re < rs) std::swap(rs, re);
    snapSpanToBalancedLatex(raw, rs, re);
    QTextCursor cur = edit->textCursor();
    cur.setPosition(rs);
    cur.setPosition(re, QTextCursor::KeepAnchor);
    edit->setTextCursor(cur);
    edit->setFocus();
}

void selectEnclosingGroupAt(QPlainTextEdit* edit, const QString& cleanLatex,
                            int cleanStart, int cleanEnd) {
    if (!edit) {
        return;
    }
    const QString raw = edit->toPlainText();
    int rs = mapCleanPosToRawPos(raw, cleanLatex, cleanStart);
    int re = mapCleanPosToRawPos(raw, cleanLatex, cleanEnd);
    if (re < rs) std::swap(rs, re);

    // Pick the tightest navigable edit range strictly containing (or matching) the hit.
    int bestS = -1;
    int bestE = -1;
    int bestLen = INT_MAX;
    for (const auto& r : findNavigableEditRanges(raw)) {
        if (r.first <= rs && r.second >= re) {
            const int len = r.second - r.first;
            if (len < bestLen) {
                bestLen = len;
                bestS = r.first;
                bestE = r.second;
            }
        }
    }
    if (bestS >= 0 && bestE > bestS) {
        rs = bestS;
        re = bestE;
    } else {
        snapSpanToBalancedLatex(raw, rs, re);
    }
    QTextCursor cur = edit->textCursor();
    cur.setPosition(rs);
    cur.setPosition(re, QTextCursor::KeepAnchor);
    edit->setTextCursor(cur);
    edit->setFocus();
}

QString cleanResultLatex(const QPlainTextEdit* edit) {
    if (!edit) {
        return {};
    }
    QString s = edit->toPlainText();
    s.remove(QStringLiteral("\\activeslot"));
    s.remove(QStringLiteral("\\caret"));
    s.replace(QStringLiteral("\\slot"), QString());
    return MathLayout::normalizeLatex(s).trimmed();
}

}  // namespace judanotes::mathnav
