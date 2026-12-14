#include "ui/FreeformFormulaDialog.h"

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "model/MathLayout.h"
#include "ui/MathEditorWidgets.h"
#include "ui/MathTemplateDialog.h"
#include "ui/SheetReferenceWidget.h"
#include "ui/StylusPopupHelper.h"

#include <QColorDialog>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QSplitter>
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
    setMinimumSize(820, 560);
    resize(1020, 680);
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
        "border-radius: 5px; padding: 4px 8px; font-size: 11.5px; }"
        "QPushButton:hover, QToolButton:hover { background: #2d384d; border-color: #60a5fa; }"
        "QToolButton:checked { background: #1f4f9c; color: #ffffff; border-color: #60a5fa; }"
        "QTabWidget::pane { border: 1px solid #2e3748; border-radius: 6px; background: #1a202b; }"
        "QTabBar::tab { background: #141922; color: #94a3b8; padding: 4px 10px; border-radius: 4px; margin-right: 2px; font-size: 11.5px; }"
        "QTabBar::tab:selected { background: #23334d; color: #ffffff; font-weight: bold; }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    // ── Header Bar ──
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);
    auto* lblHeader = new QLabel(
        QStringLiteral("Combina fracciones, vectores de N componentes, funciones, símbolos y colores por partes sin salir de aquí."),
        this);
    lblHeader->setStyleSheet(QStringLiteral("color: #9fb0c8; font-size: 11.5px;"));

    auto* lblSize = new QLabel(QStringLiteral("Tamaño en hoja:"), this);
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

    topBar->addWidget(lblHeader, 1);
    topBar->addWidget(lblSize);
    topBar->addWidget(m_cmbFontSize);
    topBar->addWidget(m_btnToggleSheet);
    root->addLayout(topBar);

    // ── Vertical Splitter: Top (Document Fragment) | Bottom (Unlimited Builder + Live Preview + Pad) ──
    m_vSplitter = new QSplitter(Qt::Vertical, this);
    m_vSplitter->setChildrenCollapsible(false);

    m_sheetPanel = new SheetReferencePanel(m_vSplitter);
    m_sheetPanel->setVisible(false);
    m_vSplitter->addWidget(m_sheetPanel);

    auto* editorPane = new QWidget(m_vSplitter);
    auto* body = new QHBoxLayout(editorPane);
    body->setContentsMargins(0, 4, 0, 0);
    body->setSpacing(12);

    // ── Left Builder Column ──
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(7);

    // Card A: Per-part color strip
    auto* grpColor = new QFrame(editorPane);
    grpColor->setObjectName(QStringLiteral("cardPanel"));
    grpColor->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* colorLay = new QHBoxLayout(grpColor);
    colorLay->setContentsMargins(9, 6, 9, 6);
    colorLay->setSpacing(5);

    auto* lblColor = new QLabel(QStringLiteral("Color de parte:"), grpColor);
    lblColor->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11.5px; color: #dbe4f3;"));
    colorLay->addWidget(lblColor);

    struct Swatch {
        QString name;
        QColor color;
        bool isBase;
    };
    const QList<Swatch> swatches = {
        {QStringLiteral("Base"), m_baseInkColor, true},
        {QStringLiteral("Azul marino"), QColor(30, 58, 138), false},
        {QStringLiteral("Azul"), QColor(37, 99, 235), false},
        {QStringLiteral("Rojo"), QColor(220, 38, 38), false},
        {QStringLiteral("Verde"), QColor(21, 128, 61), false},
        {QStringLiteral("Naranja"), QColor(234, 88, 12), false},
        {QStringLiteral("Morado"), QColor(126, 34, 206), false},
    };
    for (int i = 0; i < swatches.size(); ++i) {
        const Swatch& sw = swatches[i];
        auto* btn = new QToolButton(grpColor);
        btn->setObjectName(sw.isBase ? QStringLiteral("btnPartColorBase")
                                     : QStringLiteral("btnPartColor_%1").arg(i));
        btn->setFixedSize(sw.isBase ? 44 : 22, 22);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(sw.isBase
                            ? QStringLiteral("Color base de la hoja (quita color de selección)")
                            : QStringLiteral("Colorear selección o nueva parte en %1").arg(sw.name));
        if (sw.isBase) {
            btn->setText(QStringLiteral("Base"));
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; color: #ffffff; border: 1.5px solid #cbd5e1; "
                "border-radius: 4px; font-size: 10.5px; padding: 1px 4px; }")
                                   .arg(sw.color.name()));
        } else {
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 1.5px solid #cbd5e1; border-radius: 4px; }"
                "QToolButton:hover { border-color: #ffffff; }")
                                   .arg(sw.color.name()));
        }
        const QColor targetCol = sw.isBase ? QColor() : sw.color;
        connect(btn, &QToolButton::clicked, this, [this, targetCol]() {
            applyPartColor(targetCol);
        });
        colorLay->addWidget(btn);
    }

    auto* btnCustomCol = new QToolButton(grpColor);
    btnCustomCol->setText(QStringLiteral("+ Color…"));
    btnCustomCol->setFocusPolicy(Qt::NoFocus);
    btnCustomCol->setToolTip(QStringLiteral("Elegir cualquier color para el texto seleccionado o nueva parte"));
    connect(btnCustomCol, &QToolButton::clicked, this, [this]() {
        const QColor picked = QColorDialog::getColor(m_baseInkColor, this, QStringLiteral("Color para esta parte"));
        if (picked.isValid()) {
            applyPartColor(picked);
        }
    });
    colorLay->addWidget(btnCustomCol);
    colorLay->addStretch(1);

    auto* lblColorHint = new QLabel(QStringLiteral("Selecciona texto o inserta bloque de color"), grpColor);
    lblColorHint->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px;"));
    colorLay->addWidget(lblColorHint);
    leftCol->addWidget(grpColor);

    // Card B: Categorized Inline Snippets (No extra dialogs)
    buildTemplatesTabs(editorPane, leftCol);

    // Card C: Equation Composition Box + Smart Slot Navigation
    auto* grpExpr = new QFrame(editorPane);
    grpExpr->setObjectName(QStringLiteral("cardPanel"));
    grpExpr->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* exprLay = new QVBoxLayout(grpExpr);
    exprLay->setContentsMargins(9, 7, 9, 7);
    exprLay->setSpacing(6);

    auto* exprTop = new QHBoxLayout();
    exprTop->setSpacing(6);
    auto* lblExpr = new QLabel(QStringLiteral("Expresión completa (Tab = ir al siguiente hueco [ ]):"), grpExpr);
    lblExpr->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11.5px; color: #dbe4f3;"));
    exprTop->addWidget(lblExpr);
    exprTop->addStretch(1);

    auto* btnNextSlot = new QPushButton(QStringLiteral("⏭ Siguiente [ ]"), grpExpr);
    btnNextSlot->setObjectName(QStringLiteral("btnFreeformNextSlot"));
    btnNextSlot->setFocusPolicy(Qt::NoFocus);
    auto* btnWrapAll = new QPushButton(QStringLiteral("( … ) Envolver todo"), grpExpr);
    btnWrapAll->setObjectName(QStringLiteral("btnFreeformWrapAll"));
    btnWrapAll->setFocusPolicy(Qt::NoFocus);
    auto* btnExample = new QPushButton(QStringLiteral("Ej. vector"), grpExpr);
    btnExample->setFocusPolicy(Qt::NoFocus);
    auto* btnClearExpr = new QPushButton(QStringLiteral("Limpiar"), grpExpr);
    btnClearExpr->setFocusPolicy(Qt::NoFocus);

    exprTop->addWidget(btnNextSlot);
    exprTop->addWidget(btnWrapAll);
    exprTop->addWidget(btnExample);
    exprTop->addWidget(btnClearExpr);
    exprLay->addLayout(exprTop);

    m_latexEdit = new QPlainTextEdit(grpExpr);
    m_latexEdit->setObjectName(QStringLiteral("freeformLatexEdit"));
    m_latexEdit->setFixedHeight(78);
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

    // ── Right Column: Live Sheet Preview + Integrated Stylus Ink Pad ──
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(6);

    auto* lblPrev = new QLabel(QStringLiteral("Vista previa en tiempo real (como quedará en tu hoja)"), editorPane);
    lblPrev->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11.5px; color: #dbe4f3;"));
    m_preview = new MathPreviewWidget(editorPane);
    m_preview->setMinimumSize(270, 185);
    m_lblScaleInfo = new QLabel(editorPane);
    m_lblScaleInfo->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px;"));

    rightCol->addWidget(lblPrev);
    rightCol->addWidget(m_preview, 1);
    rightCol->addWidget(m_lblScaleInfo);

    auto* grpInk = new QFrame(editorPane);
    grpInk->setObjectName(QStringLiteral("cardPanel"));
    grpInk->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* inkLay = new QVBoxLayout(grpInk);
    inkLay->setContentsMargins(8, 6, 8, 7);
    inkLay->setSpacing(5);

    auto* inkHeader = new QHBoxLayout();
    auto* lblInkTitle = new QLabel(QStringLiteral("Escribir término a mano (lápiz o ratón):"), grpInk);
    lblInkTitle->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11px; color: #dbe4f3;"));
    auto* btnRecInk = new QPushButton(QStringLiteral("Pasar al cursor"), grpInk);
    btnRecInk->setObjectName(QStringLiteral("btnFreeformRecognizeInk"));
    btnRecInk->setFocusPolicy(Qt::NoFocus);
    btnRecInk->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e3a5f; border: 1px solid #4e7fb8; font-weight: bold; padding: 3px 9px; }"
        "QPushButton:hover { background: #264c7d; }"));
    auto* btnClrInk = new QPushButton(QStringLiteral("Borrar"), grpInk);
    btnClrInk->setFocusPolicy(Qt::NoFocus);
    inkHeader->addWidget(lblInkTitle);
    inkHeader->addStretch(1);
    inkHeader->addWidget(btnRecInk);
    inkHeader->addWidget(btnClrInk);
    inkLay->addLayout(inkHeader);

    m_inkPad = new MiniInkPadWidget(grpInk);
    inkLay->addWidget(m_inkPad);
    m_lblInkHint = new QLabel(QStringLiteral("Dibuja un número, raíz, letra o igualdad y pulsa 'Pasar al cursor'."), grpInk);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px;"));
    inkLay->addWidget(m_lblInkHint);

    rightCol->addWidget(grpInk);
    body->addLayout(rightCol, 5);

    m_vSplitter->addWidget(editorPane);
    m_vSplitter->setSizes({145, 455});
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
    connect(m_latexEdit, &QPlainTextEdit::textChanged, this, &FreeformFormulaDialog::updatePreview);
    connect(btnNextSlot, &QPushButton::clicked, this, [this]() { selectNextSlot(false); });
    connect(btnWrapAll, &QPushButton::clicked, this, &FreeformFormulaDialog::wrapSelectionOrAllInParens);
    connect(btnExample, &QPushButton::clicked, this, [this]() {
        setLatexText(QStringLiteral(
            "\\color{#1e3a8a}{u_a =} \\left(\\frac{1}{\\sqrt{6}}, \\frac{2}{\\sqrt{6}}, \\frac{-1}{\\sqrt{6}}\\right)"));
    });
    connect(btnClearExpr, &QPushButton::clicked, this, [this]() {
        m_latexEdit->clear();
        m_latexEdit->setFocus();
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

    auto makeSnippetBtn = [this](QWidget* p, const QString& label, const QString& latex, const QString& objName = QString()) {
        auto* b = new QToolButton(p);
        b->setText(label);
        if (!objName.isEmpty()) {
            b->setObjectName(objName);
        }
        b->setFocusPolicy(Qt::NoFocus);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, [this, latex]() {
            insertSnippet(latex);
        });
        return b;
    };

    // Tab 1: Basic, Fractions, Delimiters, Operators, and N-component Vectors
    auto* tabBasic = new QWidget(tabs);
    auto* bLay = new QVBoxLayout(tabBasic);
    bLay->setContentsMargins(8, 8, 8, 8);
    bLay->setSpacing(7);

    auto* gStruct = new QGridLayout();
    gStruct->setSpacing(5);
    const QList<QPair<QString, QString>> basicPieces = {
        {QStringLiteral("a/b Fracción"), QStringLiteral("\\frac{\\slot}{\\slot}")},
        {QStringLiteral("√x Raíz"), QStringLiteral("\\sqrt{\\slot}")},
        {QStringLiteral("ⁿ√x Raíz n"), QStringLiteral("\\sqrt[\\slot]{\\slot}")},
        {QStringLiteral("xⁿ Potencia"), QStringLiteral("{\\slot}^{\\slot}")},
        {QStringLiteral("xₙ Subíndice"), QStringLiteral("{\\slot}_{\\slot}")},
        {QStringLiteral("( … ) Parént."), QStringLiteral("\\left(\\slot\\right)")},
        {QStringLiteral("[ … ] Corch."), QStringLiteral("\\left[\\slot\\right]")},
        {QStringLiteral("{ … } Llaves"), QStringLiteral("\\left\\{\\slot\\right\\}")},
        {QStringLiteral("|x| Abs."), QStringLiteral("\\left|\\slot\\right|")},
        {QStringLiteral("‖x‖ Norma"), QStringLiteral("\\left\\|\\slot\\right\\|")},
        {QStringLiteral("‖x‖² Norma²"), QStringLiteral("\\left\\|\\slot\\right\\|^{2}")},
        {QStringLiteral("v⃗ Vector"), QStringLiteral("\\vec{\\slot}")},
        {QStringLiteral("x̂ Unitario"), QStringLiteral("\\hat{\\slot}")},
        {QStringLiteral("x̄ Media"), QStringLiteral("\\bar{\\slot}")},
        {QStringLiteral("a = b Igualdad"), QStringLiteral("\\slot = \\slot")},
    };
    for (int i = 0; i < basicPieces.size(); ++i) {
        gStruct->addWidget(makeSnippetBtn(tabBasic, basicPieces[i].first, basicPieces[i].second), i / 5, i % 5);
    }
    bLay->addLayout(gStruct);

    // Quick Punctuation / Comas / Operators Row (vital for separating terms & vector components)
    auto* opRow = new QHBoxLayout();
    opRow->setSpacing(4);
    opRow->addWidget(new QLabel(QStringLiteral("Separar/Operar:"), tabBasic));
    const QList<QPair<QString, QString>> quickOps = {
        {QStringLiteral(", (coma)"), QStringLiteral(", ")},
        {QStringLiteral("="), QStringLiteral(" = ")},
        {QStringLiteral("+"), QStringLiteral(" + ")},
        {QStringLiteral("−"), QStringLiteral(" - ")},
        {QStringLiteral("·"), QStringLiteral(" \\cdot ")},
        {QStringLiteral("×"), QStringLiteral(" \\times ")},
        {QStringLiteral("÷"), QStringLiteral(" \\div ")},
        {QStringLiteral("±"), QStringLiteral(" \\pm ")},
        {QStringLiteral("≠"), QStringLiteral(" \\neq ")},
        {QStringLiteral("≈"), QStringLiteral(" \\approx ")},
        {QStringLiteral("≤"), QStringLiteral(" \\leq ")},
        {QStringLiteral("≥"), QStringLiteral(" \\geq ")},
        {QStringLiteral("→"), QStringLiteral(" \\to ")},
        {QStringLiteral("⇒"), QStringLiteral(" \\Rightarrow ")},
    };
    for (const auto& op : quickOps) {
        auto* btn = makeSnippetBtn(tabBasic, op.first, op.second,
                                   op.second == QStringLiteral(", ") ? QStringLiteral("btnFreeformComma") : QString());
        btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        btn->setMinimumWidth(op.first.size() > 2 ? 58 : 26);
        opRow->addWidget(btn);
    }
    opRow->addStretch(1);
    bLay->addLayout(opRow);

    // Unlimited N-Component Vector / Fraction Tuple Builder
    auto* vecRow = new QHBoxLayout();
    vecRow->setSpacing(6);
    vecRow->addWidget(new QLabel(QStringLiteral("Vector/Lista de:"), tabBasic));
    m_spinVecCount = new QSpinBox(tabBasic);
    m_spinVecCount->setObjectName(QStringLiteral("spinVectorMembers"));
    m_spinVecCount->setRange(2, 12);
    m_spinVecCount->setValue(3);
    m_spinVecCount->setSuffix(QStringLiteral(" partes"));
    m_spinVecCount->setFixedWidth(84);

    auto* btnVecSlots = new QPushButton(QStringLiteral("(□, …, □) Vector"), tabBasic);
    btnVecSlots->setObjectName(QStringLiteral("btnInsertVectorSlots"));
    btnVecSlots->setFocusPolicy(Qt::NoFocus);
    auto* btnVecFracs = new QPushButton(QStringLiteral("(□/□, …, □/□) Vector fracc."), tabBasic);
    btnVecFracs->setObjectName(QStringLiteral("btnInsertVectorFractions"));
    btnVecFracs->setFocusPolicy(Qt::NoFocus);
    auto* btnVecBrk = new QPushButton(QStringLiteral("[□, …, □] Vector [ ]"), tabBasic);
    btnVecBrk->setFocusPolicy(Qt::NoFocus);

    vecRow->addWidget(m_spinVecCount);
    vecRow->addWidget(btnVecSlots);
    vecRow->addWidget(btnVecFracs);
    vecRow->addWidget(btnVecBrk);
    vecRow->addStretch(1);
    bLay->addLayout(vecRow);
    bLay->addStretch(1);

    connect(btnVecSlots, &QPushButton::clicked, this, [this]() { insertVectorOfSlots(m_spinVecCount->value(), false); });
    connect(btnVecFracs, &QPushButton::clicked, this, [this]() { insertVectorOfFractions(m_spinVecCount->value(), false); });
    connect(btnVecBrk, &QPushButton::clicked, this, [this]() { insertVectorOfSlots(m_spinVecCount->value(), true); });

    tabs->addTab(tabBasic, QStringLiteral("Vector, Fracciones y Básico"));

    // Tab 2: Calculus, Trig, Matrices & Piecewise Functions
    auto* tabCalc = new QWidget(tabs);
    auto* cLay = new QVBoxLayout(tabCalc);
    cLay->setContentsMargins(8, 8, 8, 8);
    cLay->setSpacing(7);

    auto* gCalc = new QGridLayout();
    gCalc->setSpacing(5);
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
        gCalc->addWidget(makeSnippetBtn(tabCalc, calcPieces[i].first, calcPieces[i].second), i / 5, i % 5);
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
    auto* btnCases = new QPushButton(QStringLiteral("{ A trozos / Sistema"), tabCalc);
    btnCases->setFocusPolicy(Qt::NoFocus);

    matRow->addWidget(m_spinMatRows);
    matRow->addWidget(m_spinMatCols);
    matRow->addWidget(btnPMat);
    matRow->addWidget(btnBMat);
    matRow->addWidget(btnCases);
    matRow->addStretch(1);
    cLay->addLayout(matRow);
    cLay->addStretch(1);

    connect(btnPMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("pmatrix")); });
    connect(btnBMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("bmatrix")); });
    connect(btnCases, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(true, QStringLiteral("cases")); });

    tabs->addTab(tabCalc, QStringLiteral("Cálculo, Matrices y Funciones"));

    // Tab 3: Complete Inline Symbols Grid
    auto* tabSym = new QWidget(tabs);
    auto* sLay = new QVBoxLayout(tabSym);
    sLay->setContentsMargins(8, 8, 8, 8);
    sLay->setSpacing(5);

    auto* gSym = new QGridLayout();
    gSym->setSpacing(4);
    int col = 0;
    int row = 0;
    const int maxCols = 8;
    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        for (const auto& item : cat.items) {
            auto* b = new QToolButton(tabSym);
            const QString shortTxt = item.glyph.isEmpty() ? item.latex : item.glyph;
            b->setText(shortTxt);
            b->setToolTip(item.label);
            b->setFocusPolicy(Qt::NoFocus);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            const QString tok = item.latex + QLatin1Char(' ');
            connect(b, &QToolButton::clicked, this, [this, tok]() { insertSnippet(tok); });
            gSym->addWidget(b, row, col);
            if (++col >= maxCols) {
                col = 0;
                ++row;
            }
            if (row >= 5) {
                break;
            }
        }
        if (row >= 5) {
            break;
        }
    }
    sLay->addLayout(gSym);
    sLay->addStretch(1);
    tabs->addTab(tabSym, QStringLiteral("θ Símbolos (Griegos, Conjuntos…)"));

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
    const int n = std::clamp(count, 2, 16);
    QStringList elems;
    elems.reserve(n);
    for (int i = 0; i < n; ++i) {
        elems << QStringLiteral("\\slot");
    }
    const QString openD = squareBrackets ? QStringLiteral("\\left[") : QStringLiteral("\\left(");
    const QString closeD = squareBrackets ? QStringLiteral("\\right]") : QStringLiteral("\\right)");
    insertSnippet(openD + elems.join(QStringLiteral(", ")) + closeD);
}

void FreeformFormulaDialog::insertVectorOfFractions(int count, bool squareBrackets) {
    const int n = std::clamp(count, 2, 16);
    QStringList elems;
    elems.reserve(n);
    for (int i = 0; i < n; ++i) {
        elems << QStringLiteral("\\frac{\\slot}{\\slot}");
    }
    const QString openD = squareBrackets ? QStringLiteral("\\left[") : QStringLiteral("\\left(");
    const QString closeD = squareBrackets ? QStringLiteral("\\right]") : QStringLiteral("\\right)");
    insertSnippet(openD + elems.join(QStringLiteral(", ")) + closeD);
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
    QTextCursor cur = m_latexEdit->textCursor();
    QString sel = cur.selectedText();
    if (!sel.isEmpty() && sel != QStringLiteral("\\slot")) {
        stripOuterColorWrapper(sel);
        if (!color.isValid()) {
            cur.insertText(sel);
        } else {
            cur.insertText(QStringLiteral("\\color{%1}{%2}").arg(color.name(), sel));
        }
        m_latexEdit->setFocus();
        return;
    }
    if (!color.isValid()) {
        // Move out of current brace if editing inside a colored group, or do nothing extra.
        m_latexEdit->setFocus();
        return;
    }
    insertSnippet(QStringLiteral("\\color{%1}{\\slot} ").arg(color.name()));
}

bool FreeformFormulaDialog::selectNextSlot(bool backwards) {
    if (!m_latexEdit) {
        return false;
    }
    const QString txt = m_latexEdit->toPlainText();
    const QString token = QStringLiteral("\\slot");
    QTextCursor cur = m_latexEdit->textCursor();
    int idx = -1;
    if (!backwards) {
        const int searchFrom = std::min(static_cast<int>(txt.size()), cur.selectionEnd());
        idx = txt.indexOf(token, searchFrom);
        if (idx < 0) {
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
    cur.setPosition(idx);
    cur.setPosition(idx + token.size(), QTextCursor::KeepAnchor);
    m_latexEdit->setTextCursor(cur);
    m_latexEdit->setFocus();
    return true;
}

void FreeformFormulaDialog::wrapSelectionOrAllInParens() {
    if (!m_latexEdit) {
        return;
    }
    QTextCursor cur = m_latexEdit->textCursor();
    const QString sel = cur.selectedText();
    if (!sel.isEmpty()) {
        const QString wrapped = MathLayout::wrapInScaledDelimiters(sel);
        if (!wrapped.isEmpty()) {
            cur.insertText(wrapped);
        }
        m_latexEdit->setFocus();
        return;
    }
    const QString full = m_latexEdit->toPlainText().trimmed();
    if (full.isEmpty()) {
        insertSnippet(QStringLiteral("\\left(\\slot\\right)"));
        return;
    }
    const QString wrapped = MathLayout::wrapInScaledDelimiters(full);
    if (!wrapped.isEmpty()) {
        m_latexEdit->setPlainText(wrapped);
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
    return m_latexEdit ? MathLayout::normalizeLatex(m_latexEdit->toPlainText()) : QString();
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
        resize(std::max(width(), 1000), std::max(height(), 700));
        if (m_vSplitter) {
            m_vSplitter->setSizes({148, std::max(450, height() - 210)});
        }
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
    QString expr = MathLayout::normalizeLatex(m_latexEdit->toPlainText());
    if (expr.isEmpty()) {
        expr = QStringLiteral("\\slot");
    }
    MathItem item;
    item.latex = expr;
    item.fontFamily = m_fontFamily;
    item.color = m_baseInkColor;
    item.fontSize = m_fontSizePt;
    m_preview->setPreviewItem(item);

    if (m_lblScaleInfo) {
        const double scalePct = m_preview->computeScaleForCurrentSize() * 100.0;
        m_lblScaleInfo->setText(
            QStringLiteral("Fuente: %1 · Tamaño en hoja: %2 pt (vista previa %3%)")
                .arg(m_fontFamily)
                .arg(QString::number(m_fontSizePt, 'g', 3))
                .arg(qRound(scalePct)));
    }
}

}  // namespace judanotes
