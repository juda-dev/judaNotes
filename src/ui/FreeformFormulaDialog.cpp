#include "ui/FreeformFormulaDialog.h"

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "model/MathLayout.h"
#include "ui/ColorPaletteDialog.h"
#include "ui/MathEditorWidgets.h"
#include "ui/MathTemplateDialog.h"
#include "ui/SheetReferenceWidget.h"
#include "ui/StylusPopupHelper.h"

#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

bool stripOuterColorWrapper(QString& text) {
    static const QRegularExpression reOuterColor(
        QStringLiteral("^\\\\(?:text)?color\\{[^{}]+\\}\\{([\\s\\S]*)\\}$"));
    const QRegularExpressionMatch m = reOuterColor.match(text.trimmed());
    if (!m.hasMatch()) {
        return false;
    }
    // Verify the closing '}' actually matches the opening '{' of the body rather than an inner group.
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
    // If cursor is inside a \commandName, step to the end of the command identifier so we never split it.
    int back = pos;
    while (back > 0 && raw.at(back - 1).isLetter()) {
        --back;
    }
    if (back > 0 && raw.at(back - 1) == QLatin1Char('\\')) {
        while (pos < raw.size() && raw.at(pos).isLetter()) {
            ++pos;
        }
    }
    // If cursor is inside the first argument of \color{#hex}, move safely into its body '{...}'.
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
    struct FrameTag {
        QString label;
    };
    QVector<FrameTag> stack;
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
                    stack.push_back({lbl});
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
                    stack.push_back({lbl});
                } else if (!stack.isEmpty()) {
                    stack.pop_back();
                }
                i = std::min(pos, delEnd);
                continue;
            }
            if ((cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) && j < pos && raw.at(j) == QLatin1Char('{')) {
                // Find numerator close brace to tell numerator vs denominator cleanly
                int depth = 1;
                int k = j + 1;
                while (k < raw.size() && depth > 0) {
                    if (raw.at(k) == QLatin1Char('{')) ++depth;
                    else if (raw.at(k) == QLatin1Char('}')) --depth;
                    if (depth > 0) ++k;
                }
                if (pos <= k) {
                    stack.push_back({QStringLiteral("En numerador (arriba)")});
                    i = j + 1;
                    continue;
                }
                const int denOpen = (k + 1 < raw.size() && raw.at(k + 1) == QLatin1Char('{')) ? (k + 1) : -1;
                if (denOpen >= 0 && denOpen < pos) {
                    stack.push_back({QStringLiteral("En denominador (abajo)")});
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
                    stack.push_back({QStringLiteral("Dentro de raíz √(…)")});
                    i = k + 1;
                    continue;
                }
            }
            if ((cmd == QStringLiteral("color") || cmd == QStringLiteral("textcolor")) && j < pos && raw.at(j) == QLatin1Char('{')) {
                const int c1 = raw.indexOf(QLatin1Char('}'), j);
                if (c1 >= 0 && c1 + 1 < pos && raw.at(c1 + 1) == QLatin1Char('{')) {
                    stack.push_back({QStringLiteral("Dentro de parte con color")});
                    i = c1 + 2;
                    continue;
                }
            }
            i = j;
            continue;
        }
        if (raw.at(i) == QLatin1Char('^') && i + 1 < pos && raw.at(i + 1) == QLatin1Char('{')) {
            stack.push_back({QStringLiteral("En exponente / límite superior")});
            i += 2;
            continue;
        }
        if (raw.at(i) == QLatin1Char('_') && i + 1 < pos && raw.at(i + 1) == QLatin1Char('{')) {
            stack.push_back({QStringLiteral("En subíndice / límite inferior")});
            i += 2;
            continue;
        }
        if (raw.at(i) == QLatin1Char('{')) {
            stack.push_back({QStringLiteral("Dentro de grupo {…}")});
        } else if (raw.at(i) == QLatin1Char('}')) {
            if (!stack.isEmpty()) stack.pop_back();
        }
        ++i;
    }
    if (stack.isEmpty()) {
        return QStringLiteral("📍 Nivel principal (fuera de raíces/fracciones)");
    }
    return QStringLiteral("📍 ") + stack.last().label;
}

int mapCleanPosToRawPos(const QString& raw, const QString& clean, int cleanIdx) {
    if (raw == clean) {
        return std::clamp(cleanIdx, 0, static_cast<int>(raw.size()));
    }
    // Advance raw & clean together, skipping pure whitespace differences cleanly.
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
            // Fallback: find remaining clean snippet proportionally
            break;
        }
    }
    return std::clamp(ri, 0, static_cast<int>(raw.size()));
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

void snapSpanToBalancedLatex(const QString& s, int& startPos, int& endPos) {
    startPos = std::clamp(startPos, 0, static_cast<int>(s.size()));
    endPos = std::clamp(endPos, startPos, static_cast<int>(s.size()));

    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        // Expand backward across unmatched closing '}' or forward across unmatched opening '{'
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
                        // Also include immediately following chained {arg} of same command (e.g. denominator of \frac)
                        while (endPos < s.size() && s.at(endPos) == QLatin1Char('{')) {
                            int d2 = 0;
                            for (int j = endPos; j < s.size(); ++j) {
                                if (s.at(j) == QLatin1Char('{') && (j == 0 || s.at(j - 1) != QLatin1Char('\\'))) ++d2;
                                else if (s.at(j) == QLatin1Char('}') && (j == 0 || s.at(j - 1) != QLatin1Char('\\'))) {
                                    --d2;
                                    if (d2 == 0) { endPos = j + 1; break; }
                                }
                            }
                            if (d2 != 0) break;
                        }
                        changed = true;
                        break;
                    }
                }
            }
        }
        // Check if startPos landed inside '{...}' whose command prefix sits right before (e.g. '1' of '\frac{1}{\sqrt{6}}')
        if (startPos > 0 && s.at(startPos - 1) == QLatin1Char('{') && endPos < s.size() && s.at(endPos) == QLatin1Char('}')) {
            int pfx = expandPrefixBackwardPastCommand(s, startPos - 1);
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

}  // namespace

FreeformFormulaDialog::FreeformFormulaDialog(const QString& fontFamily,
                                             const QColor& baseInkColor,
                                             double initialFontSizePt,
                                             HandwritingRecognizer* handwritingRecognizer,
                                             MathRecognizer* mathRecognizer,
                                             const QString& initialLatex,
                                             QWidget* parent)
    : QDialog(parent),
      m_fontFamily(fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily),
      m_baseInkColor(baseInkColor.isValid() ? baseInkColor : QColor(18, 22, 32)),
      m_fontSizePt(initialFontSizePt > 0.0 ? initialFontSizePt : 15.0),
      m_hwRecognizer(handwritingRecognizer),
      m_mathRecognizer(mathRecognizer) {
    setObjectName(QStringLiteral("FreeformFormulaDialog"));
    setWindowTitle(QStringLiteral("Constructor Libre de Ecuaciones (sin límites) — JuDa Notes"));
    setWindowModality(Qt::WindowModal);
    setMinimumSize(920, 620);
    resize(1080, 730);
    setupUi(initialLatex);
    updatePreview();
}

void FreeformFormulaDialog::setupUi(const QString& initialLatex) {
    setStyleSheet(QStringLiteral(
        "QDialog { background: #161b24; color: #f1f5f9; }"
        "QLabel { color: #dce4f0; }"
        "QComboBox, QSpinBox, QPlainTextEdit { background: #10141c; color: #f8fafc; "
        "border: 1px solid #323c4e; border-radius: 5px; padding: 3px 6px; }"
        "QPushButton, QToolButton { background: #232c3d; color: #e2e8f0; border: 1px solid #3a475f; "
        "border-radius: 5px; padding: 3px 7px; font-size: 11px; }"
        "QPushButton:hover, QToolButton:hover { background: #2d384d; border-color: #60a5fa; }"
        "QToolButton:checked { background: #1f4f9c; color: #ffffff; border-color: #60a5fa; }"
        "QTabWidget::pane { border: 1px solid #2e3748; border-radius: 6px; background: #1a202b; }"
        "QTabBar::tab { background: #141922; color: #94a3b8; padding: 4px 10px; border-radius: 4px; margin-right: 2px; font-size: 11.5px; }"
        "QTabBar::tab:selected { background: #23334d; color: #ffffff; font-weight: bold; }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 4, 8, 4);
    root->setSpacing(3);

    // ── Compact Header Bar (Per-part colors + Size preset + Sheet toggle) ──
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(5);

    auto* lblColor = new QLabel(QStringLiteral("Color:"), this);
    lblColor->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11px; color: #dbe4f3;"));
    lblColor->setToolTip(QStringLiteral(
        "Combina fracciones, vectores de N componentes, funciones, símbolos y colores por partes sin salir de aquí."));
    topBar->addWidget(lblColor);

    const auto& palette = studyColorPalette();
    int inkIdx = 0;
    for (const auto& sp : palette) {
        if (sp.category != StudyColorCategory::Ink) {
            continue;
        }
        auto* btn = new QToolButton(this);
        btn->setObjectName(inkIdx == 0 ? QStringLiteral("btnPartColorBase")
                                       : QStringLiteral("btnPartColor_%1").arg(inkIdx));
        btn->setFixedSize(inkIdx == 0 ? 48 : 24, 24);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(QStringLiteral("%1\nUso recomendado: %2").arg(sp.name, sp.roleHint));
        if (inkIdx == 0) {
            btn->setText(QStringLiteral("Negro"));
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; color: #f8fafc; border: 1.5px solid #cbd5e1; "
                "border-radius: 4px; font-size: 10.5px; padding: 1px 4px; }")
                                   .arg(sp.color.name()));
        } else {
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 1.5px solid #cbd5e1; border-radius: 4px; }"
                "QToolButton:hover { border: 2px solid #ffffff; }")
                                   .arg(sp.color.name()));
        }
        const QColor targetCol = sp.color;
        connect(btn, &QToolButton::clicked, this, [this, targetCol]() {
            applyPartColor(targetCol);
        });
        topBar->addWidget(btn);
        ++inkIdx;
    }

    auto* btnGuideCol = new QPushButton(QStringLiteral("🎨 Guía / Paleta (Botón 5)"), this);
    btnGuideCol->setObjectName(QStringLiteral("btnFreeformColorGuide"));
    btnGuideCol->setFocusPolicy(Qt::NoFocus);
    btnGuideCol->setMinimumHeight(24);
    btnGuideCol->setStyleSheet(QStringLiteral(
        "QPushButton { background: #263145; color: #93c5fd; border: 1px solid #3b82f6; "
        "border-radius: 4px; padding: 2px 8px; font-weight: 600; font-size: 11px; }"
        "QPushButton:hover { background: #31405a; }"));
    btnGuideCol->setToolTip(QStringLiteral("Abre el mismo selector armónico con guía de colores del Botón 5 Huion"));
    connect(btnGuideCol, &QPushButton::clicked, this, &FreeformFormulaDialog::openColorGuideDialog);
    topBar->addWidget(btnGuideCol);
    topBar->addStretch(1);

    auto* lblSize = new QLabel(QStringLiteral("Tamaño:"), this);
    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setObjectName(QStringLiteral("cmbFreeformFontSize"));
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
    installStylusSafeComboBox(m_cmbFontSize);

    m_btnToggleSheet = new QToolButton(this);
    m_btnToggleSheet->setObjectName(QStringLiteral("btnFreeformToggleSheet"));
    m_btnToggleSheet->setText(QStringLiteral("👁 Hoja"));
    m_btnToggleSheet->setCheckable(true);
    m_btnToggleSheet->setChecked(false);
    m_btnToggleSheet->setVisible(false);
    m_btnToggleSheet->setToolTip(QStringLiteral("Mostrar u ocultar el fragmento visible de tu hoja"));

    topBar->addWidget(lblSize);
    topBar->addWidget(m_cmbFontSize);
    topBar->addWidget(m_btnToggleSheet);
    root->addLayout(topBar);

    // ── Vertical Splitter: Top (Document Fragment) | Bottom (Unlimited Builder + Live Preview + Pad) ──
    m_vSplitter = new QSplitter(Qt::Vertical, this);
    m_vSplitter->setChildrenCollapsible(false);

    m_sheetPanel = new SheetReferencePanel(m_vSplitter);
    m_sheetPanel->setComposeMode(true);
    if (m_sheetPanel->commitButton()) {
        m_sheetPanel->commitButton()->setObjectName(QStringLiteral("btnFreeformCommitPiece"));
    }
    if (m_sheetPanel->clearPiecesButton()) {
        m_sheetPanel->clearPiecesButton()->setObjectName(QStringLiteral("btnFreeformClearComposer"));
    }
    m_sheetPanel->setVisible(false);
    m_vSplitter->addWidget(m_sheetPanel);

    auto* editorPane = new QWidget(m_vSplitter);
    auto* editorVBox = new QVBoxLayout(editorPane);
    editorVBox->setContentsMargins(0, 1, 0, 0);
    editorVBox->setSpacing(3);
    auto* body = new QHBoxLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(8);

    // ── Left Builder Column ──
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(3);

    // Card A: Categorized Inline Snippets (No extra dialogs)
    buildTemplatesTabs(editorPane, leftCol);

    // Card B: Equation Composition Box + Undo / Erase Block / Visual Block Navigation
    auto* grpExpr = new QFrame(editorPane);
    grpExpr->setObjectName(QStringLiteral("cardPanel"));
    grpExpr->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* exprLay = new QVBoxLayout(grpExpr);
    exprLay->setContentsMargins(6, 3, 6, 3);
    exprLay->setSpacing(3);

    auto* exprTop = new QHBoxLayout();
    exprTop->setSpacing(4);

    auto* btnUndoExpr = new QPushButton(QStringLiteral("↩ Deshacer"), grpExpr);
    btnUndoExpr->setObjectName(QStringLiteral("btnFreeformUndo"));
    btnUndoExpr->setFocusPolicy(Qt::NoFocus);
    btnUndoExpr->setEnabled(false);
    btnUndoExpr->setToolTip(QStringLiteral("Deshacer el último cambio (Ctrl+Z)"));

    auto* btnEraseBlock = new QPushButton(QStringLiteral("⌫ Bloque"), grpExpr);
    btnEraseBlock->setObjectName(QStringLiteral("btnFreeformEraseBlock"));
    btnEraseBlock->setFocusPolicy(Qt::NoFocus);
    btnEraseBlock->setToolTip(QStringLiteral("Borrar la parte seleccionada o el bloque anterior completo (fracción, raíz, paréntesis…)"));
    btnEraseBlock->setStyleSheet(QStringLiteral(
        "QPushButton { background: #3b232a; color: #fecaca; border: 1px solid #ef4444; padding: 3px 7px; }"
        "QPushButton:hover { background: #502b36; }"));

    auto* btnExitBlock = new QPushButton(QStringLiteral("↪ Salir"), grpExpr);
    btnExitBlock->setObjectName(QStringLiteral("btnFreeformExitBlock"));
    btnExitBlock->setFocusPolicy(Qt::NoFocus);
    btnExitBlock->setToolTip(QStringLiteral("Salir de la raíz, fracción o paréntesis actual para escribir después (Alt+→)"));
    btnExitBlock->setStyleSheet(QStringLiteral(
        "QPushButton { background: #24344d; color: #bae6fd; border: 1px solid #38bdf8; font-weight: 600; padding: 3px 7px; }"
        "QPushButton:hover { background: #2d4466; }"));

    auto* btnNextSlot = new QPushButton(QStringLiteral("⏭ Sig. [ ]"), grpExpr);
    btnNextSlot->setObjectName(QStringLiteral("btnFreeformNextSlot"));
    btnNextSlot->setFocusPolicy(Qt::NoFocus);
    btnNextSlot->setToolTip(QStringLiteral("Ir al siguiente hueco [ ] o salir del bloque si ya no quedan huecos (Tab)"));

    auto* btnWrapAll = new QPushButton(QStringLiteral("( … ) Envol."), grpExpr);
    btnWrapAll->setObjectName(QStringLiteral("btnFreeformWrapAll"));
    btnWrapAll->setFocusPolicy(Qt::NoFocus);
    btnWrapAll->setToolTip(QStringLiteral("Envolver la selección o toda la fórmula en paréntesis ( … )"));

    auto* btnWrapAngles = new QPushButton(QStringLiteral("⟨ … ⟩"), grpExpr);
    btnWrapAngles->setObjectName(QStringLiteral("btnFreeformWrapAngles"));
    btnWrapAngles->setFocusPolicy(Qt::NoFocus);
    btnWrapAngles->setToolTip(QStringLiteral("Envolver la selección o toda la fórmula en llaves puntudas ⟨ … ⟩"));

    auto* btnClearExpr = new QPushButton(QStringLiteral("Limpiar"), grpExpr);
    btnClearExpr->setFocusPolicy(Qt::NoFocus);

    for (QPushButton* eb : {btnUndoExpr, btnEraseBlock, btnExitBlock, btnNextSlot, btnWrapAll, btnWrapAngles, btnClearExpr}) {
        eb->setMinimumHeight(24);
        eb->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    }

    exprTop->addWidget(btnUndoExpr);
    exprTop->addWidget(btnEraseBlock);
    exprTop->addWidget(btnExitBlock);
    exprTop->addWidget(btnNextSlot);
    exprTop->addWidget(btnWrapAll);
    exprTop->addWidget(btnWrapAngles);
    exprTop->addStretch(1);
    exprTop->addWidget(btnClearExpr);
    exprLay->addLayout(exprTop);

    m_latexEdit = new QPlainTextEdit(grpExpr);
    m_latexEdit->setObjectName(QStringLiteral("freeformLatexEdit"));
    m_latexEdit->setFixedHeight(30);
    m_latexEdit->setPlaceholderText(
        QStringLiteral("Construye aquí libremente: ej. u_a = \\left(\\frac{1}{\\sqrt{6}}, \\frac{2}{\\sqrt{6}}, \\frac{-1}{\\sqrt{6}}\\right)"));
    QFont mono(QStringLiteral("DejaVu Sans Mono"));
    mono.setPointSize(10);
    m_latexEdit->setFont(mono);
    m_latexEdit->installEventFilter(this);
    if (!initialLatex.trimmed().isEmpty()) {
        m_latexEdit->setPlainText(initialLatex);
    }
    exprLay->addWidget(m_latexEdit);
    leftCol->addWidget(grpExpr);

    body->addLayout(leftCol, 7);

    // ── Right Column: Live Sheet Preview ──
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(3);

    auto* prevHeadRow = new QHBoxLayout();
    prevHeadRow->setSpacing(6);
    auto* lblPrev = new QLabel(QStringLiteral("Vista previa visual (cursor azul = dónde estás):"), editorPane);
    lblPrev->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11px; color: #dbe4f3;"));
    m_lblCursorContext = new QLabel(editorPane);
    m_lblCursorContext->setObjectName(QStringLiteral("lblFreeformCursorContext"));
    m_lblCursorContext->setStyleSheet(QStringLiteral(
        "color: #93c5fd; background: #1e293b; border: 1px solid #334155; border-radius: 4px; "
        "padding: 1px 6px; font-size: 10.5px; font-weight: 600;"));
    prevHeadRow->addWidget(lblPrev);
    prevHeadRow->addStretch(1);
    prevHeadRow->addWidget(m_lblCursorContext);

    m_preview = new MathPreviewWidget(editorPane);
    m_preview->setMinimumSize(260, 170);
    m_lblScaleInfo = new QLabel(editorPane);
    m_lblScaleInfo->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px;"));

    rightCol->addLayout(prevHeadRow);
    rightCol->addWidget(m_preview, 1);
    rightCol->addWidget(m_lblScaleInfo);
    body->addLayout(rightCol, 5);
    editorVBox->addLayout(body, 1);

    // Full-width horizontal ink pad spanning the entire dialog width for writing long equations comfortably
    auto* grpInk = new QFrame(editorPane);
    grpInk->setObjectName(QStringLiteral("cardPanel"));
    grpInk->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* inkLay = new QVBoxLayout(grpInk);
    inkLay->setContentsMargins(6, 3, 6, 4);
    inkLay->setSpacing(2);

    auto* inkHeader = new QHBoxLayout();
    auto* lblInkTitle = new QLabel(QStringLiteral("Escribir término o ecuación a mano (lápiz o ratón):"), grpInk);
    lblInkTitle->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11px; color: #dbe4f3;"));
    auto* btnRecInk = new QPushButton(QStringLiteral("Pasar al cursor"), grpInk);
    btnRecInk->setObjectName(QStringLiteral("btnFreeformRecognizeInk"));
    btnRecInk->setFocusPolicy(Qt::NoFocus);
    btnRecInk->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e3a5f; border: 1px solid #4e7fb8; font-weight: bold; padding: 3px 9px; }"
        "QPushButton:hover { background: #264c7d; }"));
    auto* btnEraseInk = new QToolButton(grpInk);
    btnEraseInk->setText(QStringLiteral("Borrador"));
    btnEraseInk->setCheckable(true);
    btnEraseInk->setFocusPolicy(Qt::NoFocus);
    btnEraseInk->setToolTip(QStringLiteral("Activar borrador (o mantén el botón borrador del lápiz Huion / clic derecho)."));
    btnEraseInk->setStyleSheet(QStringLiteral(
        "QToolButton:checked { background: #7f1d1d; color: #fecaca; border: 1px solid #ef4444; font-weight: bold; }"));
    auto* btnClrInk = new QPushButton(QStringLiteral("Limpiar"), grpInk);
    btnClrInk->setFocusPolicy(Qt::NoFocus);
    btnClrInk->setToolTip(QStringLiteral("Limpiar todo el trazo de esta área"));
    inkHeader->addWidget(lblInkTitle);
    m_lblInkHint = new QLabel(QStringLiteral("Dibuja a lo ancho y pulsa 'Pasar al cursor'."), grpInk);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px; margin-left: 8px;"));
    inkHeader->addWidget(m_lblInkHint, 1);
    inkHeader->addWidget(btnRecInk);
    inkHeader->addWidget(btnEraseInk);
    inkHeader->addWidget(btnClrInk);
    inkLay->addLayout(inkHeader);

    m_inkPad = new MiniInkPadWidget(grpInk);
    m_inkPad->setMinimumHeight(112);
    m_inkPad->setMaximumHeight(158);
    m_inkPad->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(btnEraseInk, &QToolButton::toggled, m_inkPad, &MiniInkPadWidget::setEraserMode);
    connect(m_inkPad, &MiniInkPadWidget::eraserModeChanged, btnEraseInk, &QToolButton::setChecked);
    inkLay->addWidget(m_inkPad);
    editorVBox->addWidget(grpInk);

    m_vSplitter->addWidget(editorPane);
    m_vSplitter->setStretchFactor(0, 1);
    m_vSplitter->setStretchFactor(1, 0);
    m_vSplitter->setSizes({245, 455});
    root->addWidget(m_vSplitter, 1);

    // ── Footer ──
    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* btnCancel = new QPushButton(QStringLiteral("Cancelar"), this);
    auto* btnAccept = new QPushButton(QStringLiteral("Insertar en la hoja"), this);
    btnAccept->setObjectName(QStringLiteral("btnAcceptFreeformFormula"));
    btnAccept->setDefault(true);
    btnAccept->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2d6cdf; color: white; font-weight: bold; padding: 7px 16px; border: none; }"
        "QPushButton:hover { background: #3b7cf2; }"));
    footer->addWidget(btnCancel);
    footer->addWidget(btnAccept);
    root->addLayout(footer);

    // Wiring
    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= 0) {
            m_fontSizePt = m_cmbFontSize->itemData(idx).toDouble();
            updatePreview();
        }
    });
    connect(m_btnToggleSheet, &QToolButton::toggled, this, [this](bool visible) {
        if (m_sheetPanel) {
            m_sheetPanel->setVisible(visible);
        }
    });
    if (m_sheetPanel) {
        connect(m_sheetPanel, &SheetReferencePanel::commitRequested,
                this, &FreeformFormulaDialog::commitActivePieceAndStartNew);
        connect(m_sheetPanel, &SheetReferencePanel::clearPiecesRequested, this, [this]() {
            if (m_sheetPanel && m_sheetPanel->viewer()) {
                m_sheetPanel->viewer()->clearCommittedPieces();
                syncComposerFromActive();
            }
        });
        if (SheetReferenceWidget* sv = m_sheetPanel->viewer()) {
            connect(sv, &SheetReferenceWidget::committedPieceClicked,
                    this, &FreeformFormulaDialog::swapActiveWithCommitted);
            connect(sv, &SheetReferenceWidget::doubleClickedEmptySpace, this, [this](QPointF pagePos) {
                if (!m_sheetPanel || !m_sheetPanel->viewer() || !m_latexEdit) {
                    return;
                }
                SheetReferenceWidget* viewer = m_sheetPanel->viewer();
                const QString activeClean = resultLatex();
                if (!activeClean.trimmed().isEmpty()) {
                    SheetComposePiece piece;
                    piece.kind = SheetComposePiece::Kind::Math;
                    piece.mathItem.latex = MathLayout::normalizeLatex(activeClean);
                    piece.mathItem.color = m_baseInkColor;
                    piece.mathItem.fontSize = m_fontSizePt;
                    piece.mathItem.fontFamily = m_fontFamily;
                    piece.mathItem.pos = viewer->activeAnchorPos();
                    viewer->addCommittedPiece(piece);
                    m_latexEdit->clear();
                }
                viewer->setActiveAnchorPos(pagePos);
                updatePreview();
                m_latexEdit->setFocus();
            });
        }
    }
    connect(m_latexEdit, &QPlainTextEdit::textChanged, this, &FreeformFormulaDialog::updatePreview);
    connect(m_latexEdit, &QPlainTextEdit::cursorPositionChanged, this, &FreeformFormulaDialog::updatePreview);
    connect(m_latexEdit, &QPlainTextEdit::selectionChanged, this, &FreeformFormulaDialog::updatePreview);
    connect(m_latexEdit, &QPlainTextEdit::undoAvailable, btnUndoExpr, &QPushButton::setEnabled);
    connect(m_preview, &MathPreviewWidget::targetClicked, this,
            [this](int startC, int endC, bool isSlot, bool rightEdge) {
                jumpCursorFromPreviewHit(startC, endC, isSlot, rightEdge);
            });
    connect(m_preview, &MathPreviewWidget::rangeSelected, this,
            [this](int startC, int endC) {
                selectRangeInPreviewCoords(startC, endC);
            });
    connect(btnUndoExpr, &QPushButton::clicked, this, &FreeformFormulaDialog::undoLastEdit);
    connect(btnEraseBlock, &QPushButton::clicked, this, &FreeformFormulaDialog::eraseBlockOrSelection);
    connect(btnExitBlock, &QPushButton::clicked, this, [this]() { exitCurrentBlock(); });
    connect(btnNextSlot, &QPushButton::clicked, this, [this]() { selectNextSlot(false); });
    connect(btnWrapAll, &QPushButton::clicked, this, &FreeformFormulaDialog::wrapSelectionOrAllInParens);
    connect(btnWrapAngles, &QPushButton::clicked, this, [this]() {
        wrapSelectionOrAllInDelimiters(QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle"));
    });
    connect(btnClearExpr, &QPushButton::clicked, this, [this]() {
        QTextCursor c = m_latexEdit->textCursor();
        c.beginEditBlock();
        c.select(QTextCursor::Document);
        c.removeSelectedText();
        c.endEditBlock();
        m_latexEdit->setFocus();
    });

    // Huion H640P Buttons 1–6 (Size presets 24/19/30, 15, 10/12, Paste, Palette Guide, Black Ink)
    installBuilderHuionShortcuts(
        this,
        m_cmbFontSize,
        [this]() { openColorGuideDialog(); },
        [this]() { applyPartColor(QColor(18, 22, 32)); },
        [this]() {
            if (m_latexEdit) {
                m_latexEdit->paste();
            }
        });
    connect(btnRecInk, &QPushButton::clicked, this, &FreeformFormulaDialog::onRecognizeInkClicked);
    connect(btnClrInk, &QPushButton::clicked, this, [this]() {
        if (m_inkPad) {
            m_inkPad->clear();
        }
    });
    connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(btnAccept, &QPushButton::clicked, this, [this]() {
        updatePreview();
        accept();
    });
}

void FreeformFormulaDialog::buildTemplatesTabs(QWidget* parent, QVBoxLayout* leftCol) {
    auto* tabs = new QTabWidget(parent);
    tabs->setObjectName(QStringLiteral("freeformPaletteTabs"));
    tabs->setUsesScrollButtons(false);
    tabs->tabBar()->setExpanding(false);

    auto makeSnippetBtn = [this](QWidget* p, const QString& label, const QString& latex, const QString& objName = QString()) {
        auto* b = new QToolButton(p);
        b->setText(label);
        if (!objName.isEmpty()) {
            b->setObjectName(objName);
        }
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumHeight(24);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, [this, latex]() {
            insertSnippet(latex);
        });
        return b;
    };

    // Tab 1: Basic, Fractions, Delimiters, Operators, and N-component Vectors
    auto* tabBasic = new QWidget(tabs);
    auto* bLay = new QVBoxLayout(tabBasic);
    bLay->setContentsMargins(4, 3, 4, 3);
    bLay->setSpacing(2);

    auto* gStruct = new QGridLayout();
    gStruct->setSpacing(3);
    struct BasicPieceDef {
        QString label;
        QString latex;
        QString tip;
    };
    const QList<BasicPieceDef> basicPieces = {
        {QStringLiteral("a/b Frac."), QStringLiteral("\\frac{\\slot}{\\slot}"), QStringLiteral("Fracción")},
        {QStringLiteral("√x Raíz"), QStringLiteral("\\sqrt{\\slot}"), QStringLiteral("Raíz cuadrada")},
        {QStringLiteral("ⁿ√x"), QStringLiteral("\\sqrt[\\slot]{\\slot}"), QStringLiteral("Raíz enésima")},
        {QStringLiteral("xⁿ Pot."), QStringLiteral("{\\slot}^{\\slot}"), QStringLiteral("Potencia / exponente")},
        {QStringLiteral("xₙ Sub."), QStringLiteral("{\\slot}_{\\slot}"), QStringLiteral("Subíndice")},
        {QStringLiteral("a = b"), QStringLiteral("\\slot = \\slot"), QStringLiteral("Igualdad")},
        {QStringLiteral("(…) Par."), QStringLiteral("\\left(\\slot\\right)"), QStringLiteral("Paréntesis escalables")},
        {QStringLiteral("[…] Cor."), QStringLiteral("\\left[\\slot\\right]"), QStringLiteral("Corchetes escalables")},
        {QStringLiteral("⟨…⟩ Pnt."), QStringLiteral("\\left\\langle\\slot\\right\\rangle"), QStringLiteral("Llaves puntudas (vectores)")},
        {QStringLiteral("{…} Lla."), QStringLiteral("\\left\\{\\slot\\right\\}"), QStringLiteral("Llaves escalables")},
        {QStringLiteral("|x| Abs."), QStringLiteral("\\left|\\slot\\right|"), QStringLiteral("Valor absoluto")},
        {QStringLiteral("‖x‖ Nor."), QStringLiteral("\\left\\|\\slot\\right\\|"), QStringLiteral("Norma / magnitud")},
        {QStringLiteral("‖x‖²"), QStringLiteral("\\left\\|\\slot\\right\\|^{2}"), QStringLiteral("Norma al cuadrado")},
        {QStringLiteral("v⃗ Vec."), QStringLiteral("\\vec{\\slot}"), QStringLiteral("Vector con flecha")},
        {QStringLiteral("x̂ Unit."), QStringLiteral("\\hat{\\slot}"), QStringLiteral("Vector unitario")},
        {QStringLiteral("x̄ Med."), QStringLiteral("\\bar{\\slot}"), QStringLiteral("Media / barra superior")},
    };
    for (int i = 0; i < basicPieces.size(); ++i) {
        auto* btn = makeSnippetBtn(tabBasic, basicPieces[i].label, basicPieces[i].latex);
        btn->setToolTip(basicPieces[i].tip);
        gStruct->addWidget(btn, i / 8, i % 8);
    }
    bLay->addLayout(gStruct);

    // Quick Punctuation / Comas / Operators Grid (1 compact row)
    auto* gOps = new QGridLayout();
    gOps->setSpacing(2);
    const QList<QPair<QString, QString>> quickOps = {
        {QStringLiteral(","), QStringLiteral(", ")},
        {QStringLiteral("="), QStringLiteral(" = ")},
        {QStringLiteral("+"), QStringLiteral(" + ")},
        {QStringLiteral("−"), QStringLiteral(" - ")},
        {QStringLiteral("·"), QStringLiteral(" \\cdot ")},
        {QStringLiteral("×"), QStringLiteral(" \\times ")},
        {QStringLiteral("÷"), QStringLiteral(" \\div ")},
        {QStringLiteral("±"), QStringLiteral(" \\pm ")},
        {QStringLiteral("≠"), QStringLiteral(" \\neq ")},
        {QStringLiteral("≈"), QStringLiteral(" \\approx ")},
        {QStringLiteral("<"), QStringLiteral(" < ")},
        {QStringLiteral(">"), QStringLiteral(" > ")},
        {QStringLiteral("≤"), QStringLiteral(" \\leq ")},
        {QStringLiteral("≥"), QStringLiteral(" \\geq ")},
        {QStringLiteral("→"), QStringLiteral(" \\to ")},
        {QStringLiteral("⇒"), QStringLiteral(" \\Rightarrow ")},
    };
    for (int i = 0; i < quickOps.size(); ++i) {
        const auto& op = quickOps[i];
        auto* btn = makeSnippetBtn(tabBasic, op.first, op.second,
                                   op.second == QStringLiteral(", ") ? QStringLiteral("btnFreeformComma") : QString());
        if (op.second == QStringLiteral(", ")) {
            btn->setToolTip(QStringLiteral(", (coma)"));
        } else if (op.first == QStringLiteral("<")) {
            btn->setToolTip(QStringLiteral("< (menor que)"));
        } else if (op.first == QStringLiteral(">")) {
            btn->setToolTip(QStringLiteral("> (mayor que)"));
        }
        gOps->addWidget(btn, 0, i);
    }
    bLay->addLayout(gOps);

    // Unlimited N-Component Vector / Fraction Tuple Builder
    auto* vecRow = new QHBoxLayout();
    vecRow->setSpacing(4);
    vecRow->addWidget(new QLabel(QStringLiteral("Vector:"), tabBasic));
    m_spinVecCount = new QSpinBox(tabBasic);
    m_spinVecCount->setObjectName(QStringLiteral("spinVectorMembers"));
    m_spinVecCount->setRange(2, 12);
    m_spinVecCount->setValue(3);
    m_spinVecCount->setSuffix(QStringLiteral(" p."));
    m_spinVecCount->setToolTip(QStringLiteral("Número de componentes / partes del vector"));
    m_spinVecCount->setFixedWidth(68);

    auto* btnVecSlots = new QPushButton(QStringLiteral("(□, …)"), tabBasic);
    btnVecSlots->setObjectName(QStringLiteral("btnInsertVectorSlots"));
    btnVecSlots->setToolTip(QStringLiteral("Vector con paréntesis (□, …, □)"));
    btnVecSlots->setFocusPolicy(Qt::NoFocus);
    auto* btnVecFracs = new QPushButton(QStringLiteral("(□/□, …)"), tabBasic);
    btnVecFracs->setObjectName(QStringLiteral("btnInsertVectorFractions"));
    btnVecFracs->setToolTip(QStringLiteral("Vector de fracciones con paréntesis (□/□, …, □/□)"));
    btnVecFracs->setFocusPolicy(Qt::NoFocus);
    auto* btnVecBrk = new QPushButton(QStringLiteral("[□, …]"), tabBasic);
    btnVecBrk->setToolTip(QStringLiteral("Vector con corchetes [□, …, □]"));
    btnVecBrk->setFocusPolicy(Qt::NoFocus);
    auto* btnVecAngSlots = new QPushButton(QStringLiteral("⟨□, …⟩"), tabBasic);
    btnVecAngSlots->setObjectName(QStringLiteral("btnInsertVectorAngles"));
    btnVecAngSlots->setToolTip(QStringLiteral("Vector con llaves puntudas ⟨□, …, □⟩"));
    btnVecAngSlots->setFocusPolicy(Qt::NoFocus);
    auto* btnVecAngFracs = new QPushButton(QStringLiteral("⟨□/□, …⟩"), tabBasic);
    btnVecAngFracs->setObjectName(QStringLiteral("btnInsertVectorAngleFractions"));
    btnVecAngFracs->setToolTip(QStringLiteral("Vector de fracciones con llaves puntudas ⟨□/□, …, □/□⟩"));
    btnVecAngFracs->setFocusPolicy(Qt::NoFocus);

    for (QPushButton* vb : {btnVecSlots, btnVecFracs, btnVecBrk, btnVecAngSlots, btnVecAngFracs}) {
        vb->setMinimumHeight(24);
    }

    vecRow->addWidget(m_spinVecCount);
    vecRow->addWidget(btnVecSlots);
    vecRow->addWidget(btnVecFracs);
    vecRow->addWidget(btnVecBrk);
    vecRow->addWidget(btnVecAngSlots);
    vecRow->addWidget(btnVecAngFracs);
    vecRow->addStretch(1);
    bLay->addLayout(vecRow);
    bLay->addStretch(1);

    connect(btnVecSlots, &QPushButton::clicked, this, [this]() {
        insertVectorOfSlots(m_spinVecCount->value(), QStringLiteral("\\left("), QStringLiteral("\\right)"));
    });
    connect(btnVecFracs, &QPushButton::clicked, this, [this]() {
        insertVectorOfFractions(m_spinVecCount->value(), QStringLiteral("\\left("), QStringLiteral("\\right)"));
    });
    connect(btnVecBrk, &QPushButton::clicked, this, [this]() {
        insertVectorOfSlots(m_spinVecCount->value(), QStringLiteral("\\left["), QStringLiteral("\\right]"));
    });
    connect(btnVecAngSlots, &QPushButton::clicked, this, [this]() {
        insertVectorOfSlots(m_spinVecCount->value(), QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle"));
    });
    connect(btnVecAngFracs, &QPushButton::clicked, this, [this]() {
        insertVectorOfFractions(m_spinVecCount->value(), QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle"));
    });

    tabs->addTab(tabBasic, QStringLiteral("Básico / Vectores"));

    // Tab 2: Calculus, Trig, Matrices & Piecewise Functions (3 compact rows so tab height stays small)
    auto* tabCalc = new QWidget(tabs);
    auto* cLay = new QVBoxLayout(tabCalc);
    cLay->setContentsMargins(4, 3, 4, 3);
    cLay->setSpacing(3);

    auto* gCalc = new QGridLayout();
    gCalc->setSpacing(3);
    const QList<QPair<QString, QString>> calcPieces = {
        {QStringLiteral("∫ f(x) dx"), QStringLiteral("\\int \\slot\\, d\\slot")},
        {QStringLiteral("∫ₐᵇ f(x) dx"), QStringLiteral("\\int_{\\slot}^{\\slot} \\slot\\, d\\slot")},
        {QStringLiteral("∬ₐᵇ f"), QStringLiteral("\\iint_{\\slot}^{\\slot} \\slot\\, d\\slot")},
        {QStringLiteral("∭ₐᵇ f"), QStringLiteral("\\iiint_{\\slot}^{\\slot} \\slot\\, d\\slot")},
        {QStringLiteral("∮ C"), QStringLiteral("\\oint_{\\slot}^{\\slot} \\slot\\, d\\slot")},
        {QStringLiteral("límₓ→ₐ"), QStringLiteral("\\lim_{\\slot \\to \\slot} \\slot")},
        {QStringLiteral("∑ᵢ₌₁ⁿ"), QStringLiteral("\\sum_{\\slot}^{\\slot} \\slot")},
        {QStringLiteral("∏ᵢ₌₁ⁿ"), QStringLiteral("\\prod_{\\slot}^{\\slot} \\slot")},
        {QStringLiteral("dy/dx"), QStringLiteral("\\frac{d\\slot}{d\\slot}")},
        {QStringLiteral("∂f/∂x"), QStringLiteral("\\frac{\\partial \\slot}{\\partial \\slot}")},
        {QStringLiteral("∇"), QStringLiteral("\\nabla ")},
        {QStringLiteral("eˣ"), QStringLiteral("e^{\\slot}")},
        {QStringLiteral("ln(x)"), QStringLiteral("\\ln\\left(\\slot\\right)")},
        {QStringLiteral("logₐ(x)"), QStringLiteral("\\log_{\\slot}\\left(\\slot\\right)")},
        {QStringLiteral("sen(x)"), QStringLiteral("\\sin\\left(\\slot\\right)")},
        {QStringLiteral("cos(x)"), QStringLiteral("\\cos\\left(\\slot\\right)")},
        {QStringLiteral("tan(x)"), QStringLiteral("\\tan\\left(\\slot\\right)")},
        {QStringLiteral("arcsen"), QStringLiteral("\\arcsin\\left(\\slot\\right)")},
        {QStringLiteral("arccos"), QStringLiteral("\\arccos\\left(\\slot\\right)")},
        {QStringLiteral("arctan"), QStringLiteral("\\arctan\\left(\\slot\\right)")},
    };
    for (int i = 0; i < calcPieces.size(); ++i) {
        gCalc->addWidget(makeSnippetBtn(tabCalc, calcPieces[i].first, calcPieces[i].second), i / 7, i % 7);
    }
    cLay->addLayout(gCalc);

    // Configurable Matrix & Piecewise Builder
    auto* matRow = new QHBoxLayout();
    matRow->setSpacing(6);
    matRow->addWidget(new QLabel(QStringLiteral("Matriz / Sistema:"), tabCalc));
    m_spinMatRows = new QSpinBox(tabCalc);
    m_spinMatRows->setRange(2, 8);
    m_spinMatRows->setValue(2);
    m_spinMatRows->setPrefix(QStringLiteral("F:"));
    m_spinMatRows->setFixedWidth(56);
    m_spinMatCols = new QSpinBox(tabCalc);
    m_spinMatCols->setRange(1, 6);
    m_spinMatCols->setValue(2);
    m_spinMatCols->setPrefix(QStringLiteral("C:"));
    m_spinMatCols->setFixedWidth(56);

    auto* btnPMat = new QPushButton(QStringLiteral("( ) Matriz"), tabCalc);
    btnPMat->setFocusPolicy(Qt::NoFocus);
    auto* btnBMat = new QPushButton(QStringLiteral("[ ] Matriz"), tabCalc);
    btnBMat->setFocusPolicy(Qt::NoFocus);
    auto* btnVMat = new QPushButton(QStringLiteral("| | Det."), tabCalc);
    btnVMat->setFocusPolicy(Qt::NoFocus);
    auto* btnCases = new QPushButton(QStringLiteral("{ A trozos / Sistema"), tabCalc);
    btnCases->setFocusPolicy(Qt::NoFocus);

    matRow->addWidget(m_spinMatRows);
    matRow->addWidget(m_spinMatCols);
    matRow->addWidget(btnPMat);
    matRow->addWidget(btnBMat);
    matRow->addWidget(btnVMat);
    matRow->addWidget(btnCases);
    matRow->addStretch(1);
    cLay->addLayout(matRow);
    cLay->addStretch(1);

    connect(btnPMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("pmatrix")); });
    connect(btnBMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("bmatrix")); });
    connect(btnVMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("vmatrix")); });
    connect(btnCases, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(true, QStringLiteral("cases")); });

    tabs->addTab(tabCalc, QStringLiteral("Cálculo / Matrices"));

    // Tab 3: Complete Searchable Symbols Palette (All categories, zero truncation, no horizontal scroll)
    auto* tabSym = new QWidget(tabs);
    auto* sLay = new QVBoxLayout(tabSym);
    sLay->setContentsMargins(6, 6, 6, 6);
    sLay->setSpacing(5);

    auto* filterEdit = new QLineEdit(tabSym);
    filterEdit->setObjectName(QStringLiteral("editFreeformSymbolFilter"));
    filterEdit->setPlaceholderText(QStringLiteral("Filtrar símbolo (ej. theta, ángulo, ±, forall, pi…)"));
    filterEdit->setClearButtonEnabled(true);
    filterEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: #10141c; color: #f8fafc; border: 1px solid #323c4e; "
        "border-radius: 5px; padding: 3px 8px; font-size: 11px; }"));
    sLay->addWidget(filterEdit);

    auto* symScroll = new QScrollArea(tabSym);
    symScroll->setObjectName(QStringLiteral("scrollFreeformSymbols"));
    symScroll->setWidgetResizable(true);
    symScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    symScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    symScroll->setFrameShape(QFrame::NoFrame);
    symScroll->setMinimumHeight(70);

    auto* symContainer = new QWidget();
    auto* symContainerLay = new QVBoxLayout(symContainer);
    symContainerLay->setContentsMargins(2, 2, 4, 2);
    symContainerLay->setSpacing(6);

    struct SymEntryUi {
        QToolButton* btn = nullptr;
        QString searchBlob;
    };
    struct SymCatUi {
        QLabel* header = nullptr;
        QVector<SymEntryUi> entries;
    };
    auto catUis = std::make_shared<QVector<SymCatUi>>();

    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        auto* catLbl = new QLabel(cat.title, symContainer);
        catLbl->setStyleSheet(QStringLiteral("color: #93c5fd; font-weight: bold; font-size: 10.5px; margin-top: 2px;"));
        symContainerLay->addWidget(catLbl);

        auto* grid = new QGridLayout();
        grid->setSpacing(4);
        SymCatUi cui;
        cui.header = catLbl;
        int col = 0;
        int row = 0;
        constexpr int kCols = 4;
        for (const auto& item : cat.items) {
            auto* b = new QToolButton(symContainer);
            b->setFocusPolicy(Qt::NoFocus);
            b->setMinimumHeight(24);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            const QString glyphTxt = item.glyph.isEmpty() ? item.latex : item.glyph;
            QString shortDesc = item.label.trimmed();
            const int parenPos = shortDesc.indexOf(QLatin1Char('('));
            if (parenPos > 1) {
                shortDesc = shortDesc.left(parenPos).trimmed();
            }
            QString btnTxt = (!glyphTxt.isEmpty() && !shortDesc.startsWith(glyphTxt))
                                 ? QStringLiteral("%1 %2").arg(glyphTxt, shortDesc)
                                 : shortDesc;
            if (btnTxt.size() > 18) {
                btnTxt = btnTxt.left(17) + QStringLiteral("…");
            }
            b->setText(btnTxt);
            b->setToolTip(QStringLiteral("%1\nLaTeX: %2").arg(item.label, item.latex));
            const QString tok = item.latex + QLatin1Char(' ');
            connect(b, &QToolButton::clicked, this, [this, tok]() { insertSnippet(tok); });
            grid->addWidget(b, row, col);
            cui.entries.push_back({b, (item.label + QLatin1Char(' ') + item.latex + QLatin1Char(' ') + item.glyph).toLower()});
            if (++col >= kCols) {
                col = 0;
                ++row;
            }
        }
        symContainerLay->addLayout(grid);
        catUis->push_back(std::move(cui));
    }
    symContainerLay->addStretch(1);
    symScroll->setWidget(symContainer);
    sLay->addWidget(symScroll, 1);

    connect(filterEdit, &QLineEdit::textChanged, this, [catUis](const QString& q) {
        const QString needle = q.trimmed().toLower();
        for (const auto& cui : *catUis) {
            int visibleCount = 0;
            for (const auto& entry : cui.entries) {
                const bool match = needle.isEmpty() || entry.searchBlob.contains(needle);
                entry.btn->setVisible(match);
                if (match) {
                    ++visibleCount;
                }
            }
            cui.header->setVisible(visibleCount > 0);
        }
    });

    tabs->addTab(tabSym, QStringLiteral("θ Símbolos"));

    leftCol->addWidget(tabs);
}

void FreeformFormulaDialog::insertSnippet(const QString& snippet) {
    if (!m_latexEdit) {
        return;
    }
    QTextCursor cur = m_latexEdit->textCursor();
    QString selected = cur.selectedText();
    QString toInsert = snippet;
    int firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));

    if (!selected.isEmpty() && selected != QStringLiteral("\\slot") && firstSlotRel >= 0) {
        // Wrap the selected expression cleanly inside the first \slot of the snippet!
        toInsert.replace(firstSlotRel, 5, selected);
        firstSlotRel = toInsert.indexOf(QStringLiteral("\\slot"));
    }

    const int insertAt = cur.selectionStart();
    cur.insertText(toInsert);
    if (firstSlotRel >= 0) {
        QTextCursor nextCur = m_latexEdit->textCursor();
        nextCur.setPosition(insertAt + firstSlotRel);
        nextCur.setPosition(insertAt + firstSlotRel + 5, QTextCursor::KeepAnchor);
        m_latexEdit->setTextCursor(nextCur);
    } else {
        m_latexEdit->setTextCursor(cur);
    }
    m_latexEdit->setFocus();
}

void FreeformFormulaDialog::insertVectorOfSlots(int count, bool squareBrackets) {
    insertVectorOfSlots(count,
                        squareBrackets ? QStringLiteral("\\left[") : QStringLiteral("\\left("),
                        squareBrackets ? QStringLiteral("\\right]") : QStringLiteral("\\right)"));
}

void FreeformFormulaDialog::insertVectorOfSlots(int count, const QString& openDelim, const QString& closeDelim) {
    const int n = std::clamp(count, 2, 16);
    QStringList elems;
    elems.reserve(n);
    for (int i = 0; i < n; ++i) {
        elems << QStringLiteral("\\slot");
    }
    insertSnippet(openDelim + elems.join(QStringLiteral(", ")) + closeDelim);
}

void FreeformFormulaDialog::insertVectorOfFractions(int count, bool squareBrackets) {
    insertVectorOfFractions(count,
                            squareBrackets ? QStringLiteral("\\left[") : QStringLiteral("\\left("),
                            squareBrackets ? QStringLiteral("\\right]") : QStringLiteral("\\right)"));
}

void FreeformFormulaDialog::insertVectorOfFractions(int count, const QString& openDelim, const QString& closeDelim) {
    const int n = std::clamp(count, 2, 16);
    QStringList elems;
    elems.reserve(n);
    for (int i = 0; i < n; ++i) {
        elems << QStringLiteral("\\frac{\\slot}{\\slot}");
    }
    insertSnippet(openDelim + elems.join(QStringLiteral(", ")) + closeDelim);
}

void FreeformFormulaDialog::insertMatrixOrCases(bool isPiecewise, const QString& envName) {
    const int rows = std::clamp(m_spinMatRows ? m_spinMatRows->value() : 2, 2, 8);
    const int cols = isPiecewise ? 2 : std::clamp(m_spinMatCols ? m_spinMatCols->value() : 2, 1, 6);
    QStringList rowStrs;
    for (int r = 0; r < rows; ++r) {
        QStringList cells;
        for (int c = 0; c < cols; ++c) {
            cells << QStringLiteral("\\slot");
        }
        rowStrs << cells.join(QStringLiteral(" & "));
    }
    insertSnippet(QStringLiteral("\\begin{%1}%2\\end{%1}").arg(envName, rowStrs.join(QStringLiteral(" \\\\ "))));
}

void FreeformFormulaDialog::applyPartColor(const QColor& color) {
    if (!m_latexEdit) {
        return;
    }
    const QColor blackInk(18, 22, 32);
    const bool matchesBase = !color.isValid() || (color == m_baseInkColor && m_baseInkColor == blackInk);

    QTextCursor cur = m_latexEdit->textCursor();
    QString sel = cur.selectedText();
    if (!sel.isEmpty() && sel != QStringLiteral("\\slot")) {
        stripOuterColorWrapper(sel);
        if (matchesBase) {
            cur.insertText(sel);
        } else {
            cur.insertText(QStringLiteral("\\color{%1}{%2}").arg(color.name(), sel));
        }
        m_latexEdit->setFocus();
        return;
    }
    if (currentCursorContextLabel().contains(QStringLiteral("parte con color"))) {
        exitCurrentBlock();
    }
    if (!color.isValid() || (color == m_baseInkColor && m_baseInkColor == blackInk)) {
        m_latexEdit->setFocus();
        return;
    }
    insertSnippet(QStringLiteral("\\color{%1}{\\slot} ").arg(color.name()));
}

void FreeformFormulaDialog::openColorGuideDialog() {
    QColor picked;
    if (execHarmonicColorPaletteDialog(this, m_baseInkColor, picked, nullptr, nullptr, &m_activeColorDlg)) {
        applyPartColor(picked);
    }
}

bool FreeformFormulaDialog::exitCurrentBlock() {
    if (!m_latexEdit) {
        return false;
    }
    const QString txt = m_latexEdit->toPlainText();
    QTextCursor cur = m_latexEdit->textCursor();
    int pos = std::clamp(cur.selectionEnd(), 0, static_cast<int>(txt.size()));

    // Walk forward until closing '}' of the current enclosing block, '\right<delim>', or '\end{...}'.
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
                // If we just exited the first argument (numerator) of a 2-arg command like \frac{num}{den},
                // skip past the sibling {den} group too so we land cleanly AFTER the whole fraction!
                if (targetPos < txt.size() && txt.at(targetPos) == QLatin1Char('{')) {
                    int b2 = 0;
                    for (int j = targetPos; j < txt.size(); ++j) {
                        const QChar cj = txt.at(j);
                        if (cj == QLatin1Char('{') && (j == 0 || txt.at(j - 1) != QLatin1Char('\\'))) {
                            ++b2;
                        } else if (cj == QLatin1Char('}') && (j == 0 || txt.at(j - 1) != QLatin1Char('\\'))) {
                            --b2;
                            if (b2 == 0) {
                                targetPos = j + 1;
                                break;
                            }
                        }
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
    m_latexEdit->setTextCursor(cur);
    m_latexEdit->setFocus();
    updatePreview();
    return true;
}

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

// Returns true if pos lies inside a sub-block (_{...}, ^{...}, \sqrt{...}, \frac{...}{...}, \vec{...}, \left...\right, etc.),
// ignoring \begin{...}/\end{...} environment wrappers and transparent \color{#rrggbb}{...} baseline wrappers.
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
            // Skip escaped single char or command word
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

bool FreeformFormulaDialog::selectNextSlot(bool backwards) {
    if (!m_latexEdit) {
        return false;
    }
    const QString txt = m_latexEdit->toPlainText();
    const QString token = QStringLiteral("\\slot");
    QTextCursor cur = m_latexEdit->textCursor();
    auto selectSlotAt = [&](int slotPos) {
        cur.setPosition(slotPos);
        cur.setPosition(slotPos + token.size(), QTextCursor::KeepAnchor);
        m_latexEdit->setTextCursor(cur);
        m_latexEdit->setFocus();
    };

    int idx = -1;
    if (!backwards) {
        const int searchFrom = std::min(static_cast<int>(txt.size()), cur.selectionEnd());
        const bool onSlot = (cur.selectedText() == token);

        // Inside a sub-block (_{1|}, ^{2|}, \sqrt{x|}, \frac{1}{2|}, \vec{v|}, \left...\right),
        // stay inside the block for remaining \slot's (and sibling arg groups like \frac{1|}{\slot}),
        // otherwise step out cleanly to the central baseline right after '}' before advancing to the next matrix cell!
        OpenMathBlock inner;
        int closePos = -1;
        int afterPos = -1;
        if (!onSlot && findInnerSubBlock(txt, searchFrom, inner, closePos, afterPos)) {
            const int innerSlot = txt.indexOf(token, searchFrom);
            if (innerSlot >= 0 && innerSlot < closePos) {
                selectSlotAt(innerSlot);
                return true;
            }
            // Check immediately following sibling brace group (e.g., \frac{1|}{\slot}, \sqrt[n|]{\slot})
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
                    // Base group {I|}_{1} or {x|}^{2}: jump to sibling \slot if empty, else exit past sibling to baseline.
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
            m_latexEdit->setTextCursor(cur);
            m_latexEdit->setFocus();
            updatePreview();
            return true;
        }

        idx = txt.indexOf(token, searchFrom);
        if (idx < 0) {
            // If cursor is inside a block (like \begin{pmatrix}...\end{pmatrix}) and no slot exists ahead, step cleanly out!
            if (exitCurrentBlock()) {
                return true;
            }
            return false;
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

QString FreeformFormulaDialog::currentCursorContextLabel() const {
    if (!m_latexEdit) {
        return {};
    }
    const QTextCursor cur = m_latexEdit->textCursor();
    return describeCursorLocation(m_latexEdit->toPlainText(), cur.selectionStart(), cur.selectionEnd());
}

void FreeformFormulaDialog::undoLastEdit() {
    if (!m_latexEdit) {
        return;
    }
    m_latexEdit->undo();
    m_latexEdit->setFocus();
}

bool FreeformFormulaDialog::eraseBlockOrSelection() {
    if (!m_latexEdit) {
        return false;
    }
    QString txt = m_latexEdit->toPlainText();
    if (txt.isEmpty()) {
        return false;
    }
    QTextCursor cur = m_latexEdit->textCursor();
    int delStart = -1;
    int delEnd = -1;
    bool replaceWithSlot = false;

    const QString sel = cur.selectedText();
    if (cur.hasSelection() && sel != QStringLiteral("\\slot")) {
        delStart = cur.selectionStart();
        delEnd = cur.selectionEnd();
        // If user selected ONLY the body of \color{#...}{body}, include the \color{#...}{...} wrapper cleanly if trailing/leading matches, OR check structural {}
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

        // Check closing \end{env} -> erase matching \begin{env}...\end{env} matrix/cases block
        bool matchedDelimiter = false;
        static const QRegularExpression reEndEnv(QStringLiteral("\\\\end\\{([A-Za-z*]+)\\}$"));
        const QRegularExpressionMatch endM = reEndEnv.match(txt.left(endPos));
        if (endM.hasMatch()) {
            const int endStart = endM.capturedStart(0);
            int balance = 0;
            for (int k = endStart; k >= 0; --k) {
                if (txt.mid(k).startsWith(QStringLiteral("\\end{"))) {
                    ++balance;
                } else if (txt.mid(k).startsWith(QStringLiteral("\\begin{"))) {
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

        // Check closing \right<delim> (including multi-letter like \right\rangle) -> erase matching \left<delim>...\right<delim>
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
                int openPos = findMatchingOpenBraceBackward(txt, endPos - 1);
                if (openPos >= 0) {
                    int prefixPos = openPos;
                    // Walk across chained arguments of the same command: e.g. \frac{a}{b}, \color{#...}{b}, \sqrt[n]{a}, x_{a}^{b}, \int_{a}^{b}
                    while (true) {
                        while (prefixPos > 0 && txt.at(prefixPos - 1).isSpace()) --prefixPos;
                        if (prefixPos > 0 && txt.at(prefixPos - 1) == QLatin1Char('}')) {
                            const int prevOpen = findMatchingOpenBraceBackward(txt, prefixPos - 1);
                            if (prevOpen >= 0) {
                                prefixPos = prevOpen;
                                continue;
                            }
                        }
                        if (prefixPos > 0 && txt.at(prefixPos - 1) == QLatin1Char(']')) {
                            const int optOpen = txt.lastIndexOf(QLatin1Char('['), prefixPos - 1);
                            if (optOpen >= 0) {
                                prefixPos = optOpen;
                                continue;
                            }
                        }
                        break;
                    }
                    // Include leading command/script marker (^, _, \frac, \sqrt, \color, \left, \vec, \int, etc.)
                    int pStart = prefixPos;
                    if (pStart > 0 && (txt.at(pStart - 1) == QLatin1Char('^') || txt.at(pStart - 1) == QLatin1Char('_'))) {
                        --pStart;
                        // If subscript/superscript attached to base command/char (e.g. x^{2} or \int_{a}^{b})
                        if (pStart > 0 && txt.at(pStart - 1).isLetterOrNumber()) {
                            int cmdCheck = pStart - 1;
                            while (cmdCheck > 0 && txt.at(cmdCheck - 1).isLetter()) --cmdCheck;
                            if (cmdCheck > 0 && txt.at(cmdCheck - 1) == QLatin1Char('\\')) {
                                pStart = cmdCheck - 1;
                            }
                        }
                    } else if (pStart > 0 && txt.at(pStart - 1).isLetter()) {
                        int k = pStart - 1;
                        while (k > 0 && txt.at(k - 1).isLetter()) --k;
                        if (k > 0 && txt.at(k - 1) == QLatin1Char('\\')) {
                            pStart = k - 1;
                            // If this was \left( ... \right) ending inside?, we only land here for {} commands.
                        }
                    }
                    delStart = pStart;
                    delEnd = origEnd;
                }
            } else if (endPos >= 5 && txt.mid(endPos - 5, 5) == QStringLiteral("\\slot")) {
                delStart = endPos - 5;
                delEnd = origEnd;
            } else if (endPos >= 2) {
                // Single LaTeX command (\theta, \cdot, \infty) or character
                int k = endPos;
                if (txt.at(k - 1).isLetter()) {
                    int c = k - 1;
                    while (c > 0 && txt.at(c - 1).isLetter()) --c;
                    if (c > 0 && txt.at(c - 1) == QLatin1Char('\\')) {
                        delStart = c - 1;
                    } else {
                        delStart = endPos - 1;
                    }
                } else {
                    delStart = endPos - 1;
                }
                delEnd = origEnd;
            } else {
                delStart = 0;
                delEnd = origEnd;
            }
        }
        if (delStart > 0 && delEnd < txt.size() &&
            txt.at(delStart - 1) == QLatin1Char('{') && txt.at(delEnd) == QLatin1Char('}')) {
            replaceWithSlot = true;
        }
    }

    if (delStart < 0 || delEnd <= delStart) {
        return false;
    }

    QTextCursor editCur = m_latexEdit->textCursor();
    editCur.beginEditBlock();
    editCur.setPosition(delStart);
    editCur.setPosition(delEnd, QTextCursor::KeepAnchor);
    if (replaceWithSlot) {
        editCur.insertText(QStringLiteral("\\slot"));
        editCur.setPosition(delStart);
        editCur.setPosition(delStart + 5, QTextCursor::KeepAnchor);
    } else {
        editCur.removeSelectedText();
    }
    editCur.endEditBlock();
    m_latexEdit->setTextCursor(editCur);
    m_latexEdit->setFocus();
    return true;
}

void FreeformFormulaDialog::jumpCursorFromPreviewHit(int cleanStart, int cleanEnd, bool isSlot, bool rightEdge) {
    if (!m_latexEdit) {
        return;
    }
    const QString raw = m_latexEdit->toPlainText();
    const QString clean = MathLayout::stripPreviewMarkers(raw);
    const int rawStart = mapCleanPosToRawPos(raw, clean, cleanStart);
    const int rawEnd = mapCleanPosToRawPos(raw, clean, cleanEnd);

    QTextCursor cur = m_latexEdit->textCursor();
    if (isSlot && rawEnd > rawStart) {
        cur.setPosition(rawStart);
        cur.setPosition(rawEnd, QTextCursor::KeepAnchor);
    } else {
        cur.setPosition(rightEdge ? rawEnd : rawStart);
    }
    m_latexEdit->setTextCursor(cur);
    m_latexEdit->setFocus();
}

void FreeformFormulaDialog::selectRangeInPreviewCoords(int cleanStart, int cleanEnd) {
    if (!m_latexEdit || cleanEnd <= cleanStart) {
        return;
    }
    const QString raw = m_latexEdit->toPlainText();
    const QString clean = MathLayout::stripPreviewMarkers(raw);
    int rawStart = mapCleanPosToRawPos(raw, clean, cleanStart);
    int rawEnd = mapCleanPosToRawPos(raw, clean, cleanEnd);
    if (rawEnd < rawStart) {
        std::swap(rawStart, rawEnd);
    }
    snapSpanToBalancedLatex(raw, rawStart, rawEnd);

    QTextCursor cur = m_latexEdit->textCursor();
    cur.setPosition(rawStart);
    cur.setPosition(rawEnd, QTextCursor::KeepAnchor);
    m_latexEdit->setTextCursor(cur);
    m_latexEdit->setFocus();
}

void FreeformFormulaDialog::wrapSelectionOrAllInParens() {
    wrapSelectionOrAllInDelimiters(QStringLiteral("\\left("), QStringLiteral("\\right)"));
}

void FreeformFormulaDialog::wrapSelectionOrAllInDelimiters(const QString& openDelim, const QString& closeDelim) {
    if (!m_latexEdit) {
        return;
    }
    QTextCursor cur = m_latexEdit->textCursor();
    const QString sel = cur.selectedText();
    if (!sel.isEmpty()) {
        const QString wrapped = MathLayout::wrapInScaledDelimiters(sel, openDelim, closeDelim);
        if (!wrapped.isEmpty()) {
            cur.beginEditBlock();
            cur.insertText(wrapped);
            cur.endEditBlock();
        }
        m_latexEdit->setFocus();
        return;
    }
    const QString full = m_latexEdit->toPlainText().trimmed();
    if (full.isEmpty()) {
        insertSnippet(openDelim + QStringLiteral("\\slot") + closeDelim);
        return;
    }
    const QString wrapped = MathLayout::wrapInScaledDelimiters(full, openDelim, closeDelim);
    if (!wrapped.isEmpty()) {
        cur.beginEditBlock();
        cur.select(QTextCursor::Document);
        cur.insertText(wrapped);
        cur.endEditBlock();
    }
    m_latexEdit->setFocus();
}

void FreeformFormulaDialog::setLatexText(const QString& latex) {
    if (!m_latexEdit) {
        return;
    }
    m_latexEdit->setPlainText(latex);
    selectNextSlot(false);
    updatePreview();
}

QString FreeformFormulaDialog::resultLatex() const {
    return m_latexEdit ? MathLayout::stripPreviewMarkers(m_latexEdit->toPlainText()) : QString();
}

QVector<MathItem> FreeformFormulaDialog::resultMathItems() const {
    QVector<MathItem> out;
    SheetReferenceWidget* sv = m_sheetPanel ? m_sheetPanel->viewer() : nullptr;
    if (sv) {
        for (const auto& piece : sv->committedPieces()) {
            if (piece.kind == SheetComposePiece::Kind::Math && !piece.mathItem.latex.trimmed().isEmpty()) {
                out.push_back(piece.mathItem);
            }
        }
    }
    const QString activeClean = resultLatex();
    if (!activeClean.trimmed().isEmpty()) {
        MathItem item;
        item.latex = MathLayout::normalizeLatex(activeClean);
        item.fontFamily = m_fontFamily;
        item.color = m_baseInkColor;
        item.fontSize = m_fontSizePt;
        item.pos = sv ? sv->activeAnchorPos() : QPointF(36.0, 80.0);
        out.push_back(std::move(item));
    }
    return out;
}

bool FreeformFormulaDialog::usedHorizontalComposerLayout() const {
    SheetReferenceWidget* sv = m_sheetPanel ? m_sheetPanel->viewer() : nullptr;
    if (!sv) {
        return false;
    }
    return !sv->committedPieces().isEmpty() || sv->userPositionedActive();
}

void FreeformFormulaDialog::commitActivePieceAndStartNew() {
    SheetReferenceWidget* sv = m_sheetPanel ? m_sheetPanel->viewer() : nullptr;
    if (!sv || !m_latexEdit) {
        return;
    }
    if (!m_sheetPanel->isVisible()) {
        m_sheetPanel->setComposeMode(true);
        m_sheetPanel->setVisible(true);
        if (m_btnToggleSheet) {
            m_btnToggleSheet->setVisible(true);
            m_btnToggleSheet->setChecked(true);
        }
    }
    const QString activeClean = resultLatex();
    if (activeClean.trimmed().isEmpty()) {
        m_latexEdit->setFocus();
        return;
    }
    SheetComposePiece piece;
    piece.kind = SheetComposePiece::Kind::Math;
    piece.mathItem.latex = MathLayout::normalizeLatex(activeClean);
    piece.mathItem.fontFamily = m_fontFamily;
    piece.mathItem.color = m_baseInkColor;
    piece.mathItem.fontSize = m_fontSizePt;
    piece.mathItem.pos = sv->activeAnchorPos();
    sv->addCommittedPiece(piece);

    const QPointF nextPt = sv->suggestedNextAnchorAfter(piece);
    sv->setActiveAnchorPos(nextPt);
    m_latexEdit->clear();
    updatePreview();
    m_latexEdit->setFocus();
}

void FreeformFormulaDialog::swapActiveWithCommitted(int committedIdx) {
    SheetReferenceWidget* sv = m_sheetPanel ? m_sheetPanel->viewer() : nullptr;
    if (!sv || !m_latexEdit) {
        return;
    }
    QVector<SheetComposePiece> pieces = sv->committedPieces();
    if (committedIdx < 0 || committedIdx >= pieces.size()) {
        return;
    }
    const SheetComposePiece picked = pieces[committedIdx];
    pieces.removeAt(committedIdx);

    const QString activeClean = resultLatex();
    if (!activeClean.trimmed().isEmpty()) {
        SheetComposePiece curPiece;
        curPiece.kind = SheetComposePiece::Kind::Math;
        curPiece.mathItem.latex = MathLayout::normalizeLatex(activeClean);
        curPiece.mathItem.fontFamily = m_fontFamily;
        curPiece.mathItem.color = m_baseInkColor;
        curPiece.mathItem.fontSize = m_fontSizePt;
        curPiece.mathItem.pos = sv->activeAnchorPos();
        pieces.push_back(curPiece);
    }

    sv->setCommittedPieces(pieces);
    if (picked.mathItem.fontSize > 0.0) {
        m_fontSizePt = picked.mathItem.fontSize;
        if (m_cmbFontSize) {
            int bestIdx = m_cmbFontSize->currentIndex();
            double bestDiff = 1e9;
            for (int i = 0; i < m_cmbFontSize->count(); ++i) {
                const double d = std::abs(m_cmbFontSize->itemData(i).toDouble() - m_fontSizePt);
                if (d < bestDiff) {
                    bestDiff = d;
                    bestIdx = i;
                }
            }
            const QSignalBlocker b(m_cmbFontSize);
            m_cmbFontSize->setCurrentIndex(bestIdx);
        }
    }
    sv->setActiveAnchorPos(picked.mathItem.pos);
    m_latexEdit->setPlainText(picked.mathItem.latex);
    QTextCursor c = m_latexEdit->textCursor();
    c.movePosition(QTextCursor::End);
    m_latexEdit->setTextCursor(c);
    m_latexEdit->setFocus();
    updatePreview();
}

void FreeformFormulaDialog::syncComposerFromActive() {
    SheetReferenceWidget* sv = m_sheetPanel ? m_sheetPanel->viewer() : nullptr;
    if (!sv) {
        return;
    }
    sv->setFontStyle(m_fontFamily, m_fontSizePt);
    SheetComposePiece active;
    active.kind = SheetComposePiece::Kind::Math;
    const QString clean = resultLatex();
    active.mathItem.latex = MathLayout::normalizeLatex(clean);
    active.mathItem.fontFamily = m_fontFamily;
    active.mathItem.color = m_baseInkColor;
    active.mathItem.fontSize = m_fontSizePt;
    sv->setActivePiece(active, !clean.trimmed().isEmpty());
}

void FreeformFormulaDialog::setSheetSnapshot(const QPixmap& snapshot) {
    if (!m_sheetPanel || !m_btnToggleSheet) {
        return;
    }
    m_sheetPanel->setSnapshot(snapshot);
    const bool hasSnap = m_sheetPanel->hasSnapshot();
    m_btnToggleSheet->setVisible(hasSnap);
    m_btnToggleSheet->setChecked(hasSnap);
    m_sheetPanel->setVisible(hasSnap);
    if (hasSnap) {
        resize(std::max(width(), 1040), std::max(height(), 700));
        if (m_vSplitter) {
            m_vSplitter->setSizes({1000, 1});
        }
    }
}

void FreeformFormulaDialog::setSheetPageContext(const QPixmap& fullPageSnapshot,
                                                const QSizeF& pageSizePt,
                                                const QPointF& initialAnchorPt,
                                                bool editSingleMode) {
    if (!m_sheetPanel || !m_btnToggleSheet) {
        return;
    }
    m_sheetPanel->setEditSingleMode(editSingleMode);
    m_sheetPanel->setPageComposeContext(fullPageSnapshot, pageSizePt, initialAnchorPt);
    m_btnToggleSheet->setVisible(true);
    m_btnToggleSheet->setChecked(true);
    m_sheetPanel->setVisible(true);
    resize(std::max(width(), 1140), std::max(height(), 785));
    if (m_vSplitter) {
        m_vSplitter->setSizes({1000, 1});
    }
    syncComposerFromActive();
}

void FreeformFormulaDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_initialSplitterApplied && m_vSplitter && m_sheetPanel && m_sheetPanel->isVisible()) {
        m_initialSplitterApplied = true;
        m_vSplitter->setSizes({1000, 1});
    }
}

bool FreeformFormulaDialog::hasSheetSnapshot() const {
    return m_sheetPanel && m_sheetPanel->hasSnapshot();
}

QRect FreeformFormulaDialog::sheetInkCropRect() const {
    return m_sheetPanel ? m_sheetPanel->inkCropRect() : QRect();
}

bool FreeformFormulaDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_latexEdit && event->type() == QEvent::KeyPress) {
        auto* kev = static_cast<QKeyEvent*>(event);
        if (kev->key() == Qt::Key_Tab || kev->key() == Qt::Key_Backtab) {
            if (selectNextSlot(kev->key() == Qt::Key_Backtab)) {
                return true;
            }
        }
        if (kev->key() == Qt::Key_Right && (kev->modifiers() & Qt::AltModifier)) {
            if (exitCurrentBlock()) {
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

void FreeformFormulaDialog::onRecognizeInkClicked() {
    if (!m_inkPad || !m_inkPad->hasInk()) {
        return;
    }
    QString recognized;
    if (m_mathRecognizer && m_mathRecognizer->isReady()) {
        const auto maths = m_mathRecognizer->recognizeStrokes(m_inkPad->strokes(), m_hwRecognizer);
        if (!maths.isEmpty()) {
            QStringList chunks;
            for (const auto& rm : maths) {
                const QString n = MathLayout::normalizeLatex(rm.latex).trimmed();
                if (!n.isEmpty()) {
                    chunks << n;
                }
            }
            recognized = chunks.join(QLatin1Char(' '));
        }
    }
    if (recognized.isEmpty() && m_hwRecognizer && m_hwRecognizer->isReady()) {
        float conf = 0.0f;
        recognized = m_hwRecognizer->recognizeSingleLine(m_inkPad->strokes(), &conf).trimmed();
    }
    if (recognized.isEmpty()) {
        if (m_lblInkHint) {
            m_lblInkHint->setText(QStringLiteral("No se pudo leer el trazo. Intenta escribirlo más grande."));
        }
        return;
    }
    insertSnippet(recognized);
    m_inkPad->clear();
    if (m_lblInkHint) {
        m_lblInkHint->setText(QStringLiteral("Insertado: \"%1\". Puedes seguir escribiendo.").arg(recognized));
    }
}

void FreeformFormulaDialog::updatePreview() {
    if (!m_preview || !m_latexEdit) {
        return;
    }
    const QString raw = m_latexEdit->toPlainText();
    const QTextCursor cur = m_latexEdit->textCursor();
    QString expr;
    if (raw.trimmed().isEmpty()) {
        expr = QStringLiteral("\\activeslot");
    } else {
        expr = MathLayout::normalizeLatex(
            buildPreviewWithVisualCursor(raw, cur.selectionStart(), cur.selectionEnd()));
        if (expr.isEmpty()) {
            expr = QStringLiteral("\\caret");
        }
    }
    if (m_lblCursorContext) {
        m_lblCursorContext->setText(describeCursorLocation(raw, cur.selectionStart(), cur.selectionEnd()));
    }
    MathItem item;
    item.latex = expr;
    item.fontFamily = m_fontFamily;
    item.color = m_baseInkColor;
    item.fontSize = m_fontSizePt;
    m_preview->setPreviewItem(item);

    MathItem cleanItem = item;
    cleanItem.latex = MathLayout::stripPreviewMarkers(raw);
    int selStartClean = -1;
    int selEndClean = -1;
    if (cur.hasSelection() && cur.selectedText() != QStringLiteral("\\slot")) {
        // Compute approximate corresponding span inside normalized clean string
        const QString& clean = cleanItem.latex;
        const int a = cur.selectionStart();
        const int b = cur.selectionEnd();
        selStartClean = std::clamp(a - static_cast<int>(raw.left(a).count(QLatin1Char(' ')) - clean.left(std::min<int>(a, clean.size())).count(QLatin1Char(' '))),
                                   0, static_cast<int>(clean.size()));
        const QString selText = MathLayout::stripPreviewMarkers(raw.mid(a, b - a));
        const int exactPos = clean.indexOf(selText, std::max(0, a - 12));
        if (exactPos >= 0) {
            selStartClean = exactPos;
            selEndClean = exactPos + selText.size();
        } else {
            selStartClean = std::clamp(a, 0, static_cast<int>(clean.size()));
            selEndClean = std::clamp(b, selStartClean, static_cast<int>(clean.size()));
        }
    }
    m_preview->setInteractiveSelectionState(true, cleanItem, selStartClean, selEndClean);

    if (m_lblScaleInfo) {
        const double scalePct = m_preview->computeScaleForCurrentSize() * 100.0;
        m_lblScaleInfo->setText(
            QStringLiteral("Fuente: %1 · Tamaño en hoja: %2 pt (vista previa %3%)")
                .arg(m_fontFamily)
                .arg(QString::number(m_fontSizePt, 'g', 3))
                .arg(qRound(scalePct)));
    }
    syncComposerFromActive();
}

}  // namespace judanotes
