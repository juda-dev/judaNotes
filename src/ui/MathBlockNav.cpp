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
                        startPos = expandPrefixBackwardPastCommand(s, openIdx);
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
        if (startPos > 0 && s.at(startPos - 1) == QLatin1Char('{') && endPos < s.size() && s.at(endPos) == QLatin1Char('}')) {
            const int pfx = expandPrefixBackwardPastCommand(s, startPos - 1);
            if (pfx < startPos - 1) {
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
            if (exitCurrentBlock(edit)) {
                return true;
            }
            idx = txt.indexOf(token, 0);
        }
    } else {
        const int searchFrom = std::max(0, cur.selectionStart() - 1);
        idx = txt.lastIndexOf(token, searchFrom);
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
        delStart = cur.selectionStart();
        delEnd = cur.selectionEnd();
        if (delStart > 0 && delEnd < txt.size() &&
            txt.at(delStart - 1) == QLatin1Char('{') && txt.at(delEnd) == QLatin1Char('}')) {
            replaceWithSlot = true;
        }
    } else {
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
    QTextCursor cur = edit->textCursor();
    const QString selected = cur.selectedText();
    QString toInsert = snippet;
    int firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));

    if (!selected.isEmpty() && selected != QStringLiteral("\\slot") && firstSlotRel >= 0) {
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
    QTextCursor cur = edit->textCursor();
    QString sel = cur.selectedText();
    if (!sel.isEmpty() && sel != QStringLiteral("\\slot")) {
        cur.beginEditBlock();
        cur.insertText(openDelim + sel + closeDelim);
        cur.endEditBlock();
        edit->setFocus();
        return;
    }
    const QString raw = edit->toPlainText().trimmed();
    if (raw.isEmpty()) {
        insertSnippet(edit, openDelim + QStringLiteral("\\slot") + closeDelim);
        return;
    }
    cur.beginEditBlock();
    cur.select(QTextCursor::Document);
    cur.insertText(openDelim + raw + closeDelim);
    cur.endEditBlock();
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
