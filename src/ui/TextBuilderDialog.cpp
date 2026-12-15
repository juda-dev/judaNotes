#include "ui/TextBuilderDialog.h"

#include "ml/HandwritingRecognizer.h"
#include "ui/ColorPaletteDialog.h"
#include "ui/MathEditorWidgets.h"
#include "ui/MathTemplateDialog.h"
#include "ui/SheetComposerWidget.h"
#include "ui/SheetReferenceWidget.h"
#include "ui/StylusPopupHelper.h"

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextFragment>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

void appendColorRun(QVector<TextColorSpan>& spans, int start, int length, const QColor& col) {
    if (length <= 0 || !col.isValid()) {
        return;
    }
    if (!spans.isEmpty() && spans.last().start + spans.last().length == start &&
        spans.last().color.rgb() == col.rgb()) {
        spans.last().length += length;
    } else {
        spans.push_back({start, length, col});
    }
}

}  // namespace

TextItem TextBuilderDialog::combineTextItemsSeed(const QVector<TextItem>& items,
                                                 const QString& fallbackFontFamily,
                                                 const QColor& fallbackColor,
                                                 double fallbackFontSize) {
    TextItem out;
    out.fontFamily = fallbackFontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fallbackFontFamily;
    out.color = fallbackColor.isValid() ? fallbackColor : QColor(18, 22, 32);
    out.fontSize = fallbackFontSize > 0.0 ? fallbackFontSize : 15.0;
    if (items.isEmpty()) {
        return out;
    }

    QVector<TextItem> sorted = items;
    std::sort(sorted.begin(), sorted.end(), [](const TextItem& a, const TextItem& b) {
        const double lineTol = std::max(a.fontSize, b.fontSize) * 0.65;
        if (std::abs(a.pos.y() - b.pos.y()) > lineTol) {
            return a.pos.y() < b.pos.y();
        }
        return a.pos.x() < b.pos.x();
    });

    out.pos = sorted.first().pos;
    out.color = sorted.first().color.isValid() ? sorted.first().color : out.color;
    out.fontSize = sorted.first().fontSize > 0.0 ? sorted.first().fontSize : out.fontSize;
    if (!sorted.first().fontFamily.isEmpty()) {
        out.fontFamily = sorted.first().fontFamily;
    }

    QVector<TextColorSpan> mergedSpans;
    QString mergedText;
    double prevLineY = sorted.first().pos.y();

    for (int i = 0; i < sorted.size(); ++i) {
        const TextItem& item = sorted[i];
        if (i > 0) {
            const double lineTol = std::max(out.fontSize, item.fontSize) * 0.65;
            if (std::abs(item.pos.y() - prevLineY) > lineTol) {
                mergedText += QLatin1Char('\n');
                prevLineY = item.pos.y();
            } else if (!mergedText.isEmpty() && !mergedText.endsWith(QLatin1Char(' ')) &&
                       !item.text.startsWith(QLatin1Char(' '))) {
                mergedText += QLatin1Char(' ');
            }
        }
        const int baseOffset = mergedText.size();
        mergedText += item.text;
        if (item.colorSpans.isEmpty()) {
            appendColorRun(mergedSpans, baseOffset, item.text.size(), item.color);
        } else {
            int covered = 0;
            for (const auto& sp : item.colorSpans) {
                if (sp.start > covered) {
                    appendColorRun(mergedSpans, baseOffset + covered, sp.start - covered, item.color);
                }
                appendColorRun(mergedSpans, baseOffset + sp.start, sp.length, sp.color);
                covered = std::max(covered, sp.start + sp.length);
            }
            if (covered < item.text.size()) {
                appendColorRun(mergedSpans, baseOffset + covered, item.text.size() - covered, item.color);
            }
        }
    }

    out.text = mergedText;
    // Only keep explicit spans if multiple distinct colors exist.
    bool multiColor = false;
    for (const auto& sp : mergedSpans) {
        if (sp.color.rgb() != out.color.rgb()) {
            multiColor = true;
            break;
        }
    }
    if (multiColor) {
        out.colorSpans = mergedSpans;
    }
    return out;
}

TextBuilderDialog::TextBuilderDialog(const QString& fontFamily,
                                     const QColor& baseInkColor,
                                     double initialFontSizePt,
                                     HandwritingRecognizer* handwritingRecognizer,
                                     const TextItem& initialItem,
                                     bool editExistingMode,
                                     QWidget* parent)
    : QDialog(parent),
      m_fontFamily(fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily),
      m_baseInkColor(baseInkColor.isValid() ? baseInkColor : QColor(18, 22, 32)),
      m_activeColor(m_baseInkColor),
      m_fontSizePt(initialFontSizePt > 0.0 ? initialFontSizePt : 15.0),
      m_hwRecognizer(handwritingRecognizer) {
    setObjectName(QStringLiteral("TextBuilderDialog"));
    setWindowTitle(editExistingMode
                       ? QStringLiteral("Editar Texto Seleccionado — JuDa Notes")
                       : QStringLiteral("Constructor de Texto — JuDa Notes"));
    setMinimumSize(880, 560);
    resize(1020, 680);
    setupUi(initialItem, editExistingMode);
    if (!initialItem.text.isEmpty()) {
        populateEditorFromItem(initialItem);
    }
    syncComposerFromActive();
}

void TextBuilderDialog::setupUi(const TextItem& initialItem, bool editExistingMode) {
    setStyleSheet(QStringLiteral(
        "QDialog { background: #161b24; color: #f1f5f9; }"
        "QLabel { color: #dce4f0; }"
        "QComboBox { background: #10141c; color: #f8fafc; border: 1px solid #323c4e; border-radius: 5px; padding: 3px 6px; }"
        "QPushButton, QToolButton { background: #232c3d; color: #e2e8f0; border: 1px solid #3a475f; "
        "border-radius: 5px; padding: 3px 7px; font-size: 11px; }"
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
        QStringLiteral("Edita libremente tus apuntes de texto, selecciona palabras para cambiar color y agrega símbolos o signos."),
        this);
    lblHeader->setStyleSheet(QStringLiteral("color: #9fb0c8; font-size: 11.5px;"));

    auto* lblSize = new QLabel(QStringLiteral("Tamaño en hoja:"), this);
    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setObjectName(QStringLiteral("cmbTextBuilderFontSize"));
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
    const double seedSize = (initialItem.fontSize > 0.0) ? initialItem.fontSize : m_fontSizePt;
    for (int i = 0; i < sizePresets.size(); ++i) {
        m_cmbFontSize->addItem(sizePresets[i].first, sizePresets[i].second);
        const double d = std::abs(sizePresets[i].second - seedSize);
        if (d < bestDiff) {
            bestDiff = d;
            bestSizeIdx = i;
        }
    }
    m_cmbFontSize->setCurrentIndex(bestSizeIdx);
    m_fontSizePt = sizePresets[bestSizeIdx].second;
    installStylusSafeComboBox(m_cmbFontSize);

    m_btnToggleSheet = new QToolButton(this);
    m_btnToggleSheet->setObjectName(QStringLiteral("btnTextBuilderToggleSheet"));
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

    // ── Vertical Splitter: Sheet Reference | Text Editor + Ink Pad ──
    m_vSplitter = new QSplitter(Qt::Vertical, this);
    m_vSplitter->setChildrenCollapsible(false);

    m_sheetPanel = new SheetReferencePanel(m_vSplitter);
    m_sheetPanel->setVisible(false);
    m_vSplitter->addWidget(m_sheetPanel);

    auto* editorPane = new QWidget(m_vSplitter);
    auto* editorLay = new QVBoxLayout(editorPane);
    editorLay->setContentsMargins(0, 2, 0, 0);
    editorLay->setSpacing(6);

    // ── Full-Width 1-Line Expandable Sheet Preview Composer ──
    auto* grpComposer = new QFrame(editorPane);
    grpComposer->setObjectName(QStringLiteral("cardPanel"));
    grpComposer->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* compLay = new QVBoxLayout(grpComposer);
    compLay->setContentsMargins(8, 5, 8, 6);
    compLay->setSpacing(4);

    auto* compHeader = new QHBoxLayout();
    compHeader->setSpacing(5);
    auto* lblComp = new QLabel(
        QStringLiteral("Vista previa en renglón completo (arrastra para acomodar · doble clic fija y mueve):"),
        grpComposer);
    lblComp->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px; font-weight: 600;"));

    m_btnComposerAddLine = new QToolButton(grpComposer);
    m_btnComposerAddLine->setObjectName(QStringLiteral("btnTextBuilderAddLine"));
    m_btnComposerAddLine->setText(QStringLiteral("+ Línea"));
    m_btnComposerAddLine->setFocusPolicy(Qt::NoFocus);
    m_btnComposerAddLine->setMinimumHeight(24);
    m_btnComposerAddLine->setToolTip(QStringLiteral("Añadir una línea más a la vista previa del renglón"));

    m_btnComposerRemLine = new QToolButton(grpComposer);
    m_btnComposerRemLine->setObjectName(QStringLiteral("btnTextBuilderRemoveLine"));
    m_btnComposerRemLine->setText(QStringLiteral("− Línea"));
    m_btnComposerRemLine->setFocusPolicy(Qt::NoFocus);
    m_btnComposerRemLine->setMinimumHeight(24);
    m_btnComposerRemLine->setEnabled(false);

    m_btnComposerCommit = new QPushButton(QStringLiteral("✓ Fijar y nueva"), grpComposer);
    m_btnComposerCommit->setObjectName(QStringLiteral("btnTextBuilderCommitPiece"));
    m_btnComposerCommit->setFocusPolicy(Qt::NoFocus);
    m_btnComposerCommit->setMinimumHeight(24);
    m_btnComposerCommit->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e463a; color: #bbf7d0; border: 1px solid #22c55e; "
        "font-weight: 600; padding: 2px 9px; border-radius: 5px; }"
        "QPushButton:hover { background: #26594a; }"));
    m_btnComposerCommit->setToolTip(QStringLiteral("Soltar este texto en su posición y empezar uno nuevo al lado o en otra línea"));

    m_btnComposerClear = new QToolButton(grpComposer);
    m_btnComposerClear->setObjectName(QStringLiteral("btnTextBuilderClearComposer"));
    m_btnComposerClear->setText(QStringLiteral("↺ Limpiar vista"));
    m_btnComposerClear->setFocusPolicy(Qt::NoFocus);
    m_btnComposerClear->setMinimumHeight(24);
    m_btnComposerClear->setEnabled(false);

    compHeader->addWidget(lblComp, 1);
    compHeader->addWidget(m_btnComposerAddLine);
    compHeader->addWidget(m_btnComposerRemLine);
    compHeader->addWidget(m_btnComposerCommit);
    compHeader->addWidget(m_btnComposerClear);
    compLay->addLayout(compHeader);

    m_composer = new SheetComposerWidget();
    m_composer->setObjectName(QStringLiteral("textBuilderSheetComposer"));
    m_composer->setFontStyle(m_fontFamily, m_fontSizePt);

    m_composerScroll = new QScrollArea(grpComposer);
    m_composerScroll->setObjectName(QStringLiteral("textBuilderSheetComposerScroll"));
    m_composerScroll->setWidgetResizable(true);
    m_composerScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_composerScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_composerScroll->setFrameShape(QFrame::NoFrame);
    m_composerScroll->setWidget(m_composer);
    m_composerScroll->setFixedHeight(m_composer->preferredMaxViewportHeight());
    compLay->addWidget(m_composerScroll);
    editorLay->addWidget(grpComposer);

    auto* body = new QHBoxLayout();
    body->setContentsMargins(0, 2, 0, 0);
    body->setSpacing(10);
    editorLay->addLayout(body, 1);

    // ── Left Column: Colors + Tabbed Text Tools & Full Symbols + Rich Text Editor ──
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(6);

    // Card A: Color strip (same cohesive harmony + Botón 5/6)
    auto* grpColor = new QFrame(editorPane);
    grpColor->setObjectName(QStringLiteral("cardPanel"));
    grpColor->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* colorLay = new QHBoxLayout(grpColor);
    colorLay->setContentsMargins(9, 6, 9, 6);
    colorLay->setSpacing(5);

    auto* lblColor = new QLabel(QStringLiteral("Color:"), grpColor);
    lblColor->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11.5px; color: #dbe4f3;"));
    colorLay->addWidget(lblColor);

    const auto& palette = studyColorPalette();
    int inkIdx = 0;
    for (const auto& sp : palette) {
        if (sp.isHighlighter) {
            continue;
        }
        auto* btn = new QToolButton(grpColor);
        btn->setObjectName(inkIdx == 0 ? QStringLiteral("btnTextPartColorBase")
                                       : QStringLiteral("btnTextPartColor_%1").arg(inkIdx));
        btn->setFixedSize(inkIdx == 0 ? 52 : 24, 24);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(QStringLiteral("%1\nUso recomendado: %2").arg(sp.name, sp.roleHint));
        if (inkIdx == 0) {
            btn->setText(QStringLiteral("Negro"));
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; color: #f8fafc; border: 1.5px solid #cbd5e1; "
                "border-radius: 4px; font-size: 10.5px; padding: 1px 5px; }")
                                   .arg(sp.color.name()));
        } else {
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 1.5px solid #cbd5e1; border-radius: 4px; }"
                "QToolButton:hover { border: 2px solid #ffffff; }")
                                   .arg(sp.color.name()));
        }
        const QColor targetCol = sp.color;
        connect(btn, &QToolButton::clicked, this, [this, targetCol]() {
            applySelectionOrCursorColor(targetCol);
        });
        colorLay->addWidget(btn);
        ++inkIdx;
    }

    auto* btnGuideCol = new QPushButton(QStringLiteral("🎨 Guía / Paleta (Botón 5)"), grpColor);
    btnGuideCol->setObjectName(QStringLiteral("btnTextBuilderColorGuide"));
    btnGuideCol->setFocusPolicy(Qt::NoFocus);
    btnGuideCol->setStyleSheet(QStringLiteral(
        "QPushButton { background: #263145; color: #93c5fd; border: 1px solid #3b82f6; "
        "border-radius: 4px; padding: 3px 9px; font-weight: 600; font-size: 11px; }"
        "QPushButton:hover { background: #31405a; }"));
    connect(btnGuideCol, &QPushButton::clicked, this, &TextBuilderDialog::openColorGuideDialog);
    colorLay->addWidget(btnGuideCol);

    colorLay->addStretch(1);
    m_lblActiveColorChip = new QLabel(grpColor);
    m_lblActiveColorChip->setObjectName(QStringLiteral("lblTextActiveColor"));
    m_lblActiveColorChip->setFixedHeight(22);
    colorLay->addWidget(m_lblActiveColorChip);
    leftCol->addWidget(grpColor);

    // Card B: Tabbed Text Punctuation/Signs + Complete Searchable Symbols
    auto* toolsTabs = new QTabWidget(editorPane);
    toolsTabs->setObjectName(QStringLiteral("textBuilderToolsTabs"));
    toolsTabs->setUsesScrollButtons(false);
    toolsTabs->tabBar()->setExpanding(false);

    auto* tabSigns = new QWidget(toolsTabs);
    auto* toolsLay = new QVBoxLayout(tabSigns);
    toolsLay->setContentsMargins(7, 6, 7, 6);
    toolsLay->setSpacing(5);

    auto* actionRow = new QHBoxLayout();
    actionRow->setSpacing(5);
    auto* btnUndo = new QPushButton(QStringLiteral("↩ Deshacer"), tabSigns);
    btnUndo->setObjectName(QStringLiteral("btnTextBuilderUndo"));
    btnUndo->setFocusPolicy(Qt::NoFocus);
    btnUndo->setEnabled(false);

    auto* btnRedo = new QPushButton(QStringLiteral("↪ Rehacer"), tabSigns);
    btnRedo->setObjectName(QStringLiteral("btnTextBuilderRedo"));
    btnRedo->setFocusPolicy(Qt::NoFocus);
    btnRedo->setEnabled(false);

    auto* btnBullet = new QPushButton(QStringLiteral("• Viñeta"), tabSigns);
    btnBullet->setFocusPolicy(Qt::NoFocus);
    connect(btnBullet, &QPushButton::clicked, this, [this]() { insertTextToken(QStringLiteral("• ")); });

    auto* btnClear = new QPushButton(QStringLiteral("Limpiar"), tabSigns);
    btnClear->setFocusPolicy(Qt::NoFocus);

    for (QPushButton* b : {btnUndo, btnRedo, btnBullet, btnClear}) {
        b->setMinimumHeight(24);
        b->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    }
    actionRow->addWidget(btnUndo);
    actionRow->addWidget(btnRedo);
    actionRow->addWidget(btnBullet);
    actionRow->addStretch(1);
    actionRow->addWidget(btnClear);
    toolsLay->addLayout(actionRow);

    // Row 1: Wrapping pairs (wrap selection or insert pair)
    auto* pairGrid = new QGridLayout();
    pairGrid->setSpacing(4);
    const QList<QPair<QString, QPair<QString, QString>>> wrapPairs = {
        {QStringLiteral("( … )"), {QStringLiteral("("), QStringLiteral(")")}},
        {QStringLiteral("[ … ]"), {QStringLiteral("["), QStringLiteral("]")}},
        {QStringLiteral("{ … }"), {QStringLiteral("{"), QStringLiteral("}")}},
        {QStringLiteral("« … »"), {QStringLiteral("«"), QStringLiteral("»")}},
        {QStringLiteral("“ … ”"), {QStringLiteral("\""), QStringLiteral("\"")}},
        {QStringLiteral("¿ … ?"), {QStringLiteral("¿"), QStringLiteral("?")}},
        {QStringLiteral("¡ … !"), {QStringLiteral("¡"), QStringLiteral("!")}},
    };
    for (int i = 0; i < wrapPairs.size(); ++i) {
        const auto& wp = wrapPairs[i];
        auto* b = new QToolButton(tabSigns);
        b->setText(wp.first);
        b->setToolTip(QStringLiteral("Envuelve el texto seleccionado con %1%2 o inserta el par")
                          .arg(wp.second.first, wp.second.second));
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumHeight(24);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, [this, op = wp.second.first, cl = wp.second.second]() {
            insertPairOrWrap(op, cl);
        });
        pairGrid->addWidget(b, 0, i);
    }
    toolsLay->addLayout(pairGrid);

    // Row 2: Common text symbols, connectors & inline science chars
    auto* symGrid = new QGridLayout();
    symGrid->setSpacing(4);
    const QStringList commonSymbols = {
        QStringLiteral(":"), QStringLiteral(";"), QStringLiteral("—"), QStringLiteral("…"),
        QStringLiteral("→"), QStringLiteral("⇒"), QStringLiteral("✓"), QStringLiteral("★"),
        QStringLiteral("°"), QStringLiteral("±"), QStringLiteral("×"), QStringLiteral("÷"),
        QStringLiteral("="), QStringLiteral("≠"), QStringLiteral("≈"), QStringLiteral("≤"),
        QStringLiteral("≥"), QStringLiteral("²"), QStringLiteral("³"), QStringLiteral("α"),
        QStringLiteral("θ"), QStringLiteral("π"), QStringLiteral("Δ"), QStringLiteral("∞"),
    };
    for (int i = 0; i < commonSymbols.size(); ++i) {
        const QString sym = commonSymbols[i];
        auto* b = new QToolButton(tabSigns);
        b->setText(sym);
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumHeight(24);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, [this, sym]() { insertTextToken(sym); });
        symGrid->addWidget(b, i / 12, i % 12);
    }
    toolsLay->addLayout(symGrid);
    toolsTabs->addTab(tabSigns, QStringLiteral("Texto y Signos"));

    // Tab 2: All Symbols (searchable, no truncation)
    auto* tabAllSym = new QWidget(toolsTabs);
    auto* allSymLay = new QVBoxLayout(tabAllSym);
    allSymLay->setContentsMargins(6, 5, 6, 5);
    allSymLay->setSpacing(4);

    auto* filterEdit = new QLineEdit(tabAllSym);
    filterEdit->setObjectName(QStringLiteral("editTextBuilderSymbolFilter"));
    filterEdit->setPlaceholderText(QStringLiteral("Filtrar símbolo (ej. theta, grado, flecha, ±…)"));
    filterEdit->setClearButtonEnabled(true);
    filterEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: #10141c; color: #f8fafc; border: 1px solid #323c4e; "
        "border-radius: 5px; padding: 3px 8px; font-size: 11px; }"));
    allSymLay->addWidget(filterEdit);

    auto* symScroll = new QScrollArea(tabAllSym);
    symScroll->setObjectName(QStringLiteral("scrollTextBuilderSymbols"));
    symScroll->setWidgetResizable(true);
    symScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    symScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    symScroll->setFrameShape(QFrame::NoFrame);
    symScroll->setMinimumHeight(105);

    auto* symContainer = new QWidget();
    auto* symContainerLay = new QVBoxLayout(symContainer);
    symContainerLay->setContentsMargins(2, 2, 4, 2);
    symContainerLay->setSpacing(5);

    struct TextSymEntry {
        QToolButton* btn = nullptr;
        QString blob;
    };
    struct TextSymCat {
        QLabel* header = nullptr;
        QVector<TextSymEntry> entries;
    };
    auto textCatUis = std::make_shared<QVector<TextSymCat>>();
    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        auto* catHdr = new QLabel(cat.title, symContainer);
        catHdr->setStyleSheet(QStringLiteral("color: #93c5fd; font-weight: bold; font-size: 10.5px; margin-top: 2px;"));
        symContainerLay->addWidget(catHdr);

        auto* grid = new QGridLayout();
        grid->setSpacing(4);
        TextSymCat tc;
        tc.header = catHdr;
        int col = 0;
        int row = 0;
        constexpr int kCols = 4;
        for (const auto& item : cat.items) {
            const QString insertSym = item.glyph.isEmpty() ? item.latex : item.glyph;
            auto* b = new QToolButton(symContainer);
            b->setFocusPolicy(Qt::NoFocus);
            b->setMinimumHeight(24);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            QString shortDesc = item.label;
            const int p = shortDesc.indexOf(QLatin1Char('('));
            if (p > 1) {
                shortDesc = shortDesc.left(p).trimmed();
            }
            if (shortDesc.size() > 13) {
                shortDesc = shortDesc.left(12) + QStringLiteral("…");
            }
            b->setText(QStringLiteral("%1 %2").arg(insertSym, shortDesc));
            b->setToolTip(item.label);
            connect(b, &QToolButton::clicked, this, [this, insertSym]() { insertTextToken(insertSym); });
            grid->addWidget(b, row, col);
            tc.entries.push_back({b, (item.label + QLatin1Char(' ') + insertSym + QLatin1Char(' ') + item.latex).toLower()});
            if (++col >= kCols) {
                col = 0;
                ++row;
            }
        }
        symContainerLay->addLayout(grid);
        textCatUis->push_back(std::move(tc));
    }
    symContainerLay->addStretch(1);
    symScroll->setWidget(symContainer);
    allSymLay->addWidget(symScroll, 1);

    connect(filterEdit, &QLineEdit::textChanged, this, [textCatUis](const QString& q) {
        const QString needle = q.trimmed().toLower();
        for (const auto& tc : *textCatUis) {
            int vis = 0;
            for (const auto& e : tc.entries) {
                const bool m = needle.isEmpty() || e.blob.contains(needle);
                e.btn->setVisible(m);
                if (m) {
                    ++vis;
                }
            }
            tc.header->setVisible(vis > 0);
        }
    });

    toolsTabs->addTab(tabAllSym, QStringLiteral("θ Símbolos (Todos)"));
    leftCol->addWidget(toolsTabs);

    // Card C: Rich WYSIWYG text editor on white sheet background
    auto* grpEdit = new QFrame(editorPane);
    grpEdit->setObjectName(QStringLiteral("cardPanel"));
    grpEdit->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* editLay = new QVBoxLayout(grpEdit);
    editLay->setContentsMargins(9, 7, 9, 7);
    editLay->setSpacing(5);

    auto* lblTip = new QLabel(
        QStringLiteral("Texto en tu letra (selecciona palabras para cambiarles el color, envolver en ( ) o editar sin borrar):"),
        grpEdit);
    lblTip->setStyleSheet(QStringLiteral("font-size: 11px; color: #cbd5e1;"));
    editLay->addWidget(lblTip);

    m_textEdit = new QTextEdit(grpEdit);
    m_textEdit->setObjectName(QStringLiteral("textBuilderEditor"));
    m_textEdit->setAcceptRichText(false);
    m_textEdit->setMinimumHeight(110);
    m_textEdit->setStyleSheet(QStringLiteral(
        "QTextEdit { background: #ffffff; color: #121620; border: 1px solid #475569; "
        "border-radius: 6px; padding: 8px; selection-background-color: #bfdbfe; selection-color: #1e293b; }"));
    m_textEdit->setPlaceholderText(QStringLiteral("Escribe aquí tus apuntes o usa el bloc de lápiz a la derecha…"));
    editLay->addWidget(m_textEdit, 1);

    m_lblCharInfo = new QLabel(grpEdit);
    m_lblCharInfo->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px;"));
    editLay->addWidget(m_lblCharInfo);
    leftCol->addWidget(grpEdit, 1);

    body->addLayout(leftCol, 7);

    // ── Right Column: Optional Handwriting Ink Pad ──
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(6);

    auto* grpInk = new QFrame(editorPane);
    grpInk->setObjectName(QStringLiteral("cardPanel"));
    grpInk->setStyleSheet(QStringLiteral("QFrame#cardPanel { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* inkLay = new QVBoxLayout(grpInk);
    inkLay->setContentsMargins(9, 8, 9, 8);
    inkLay->setSpacing(6);

    auto* lblInkTitle = new QLabel(QStringLiteral("Escribir palabra a mano (lápiz):"), grpInk);
    lblInkTitle->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11.5px; color: #dbe4f3;"));
    inkLay->addWidget(lblInkTitle);

    m_inkPad = new MiniInkPadWidget(grpInk);
    m_inkPad->setMinimumHeight(130);
    inkLay->addWidget(m_inkPad, 1);

    auto* inkBtns = new QHBoxLayout();
    auto* btnRecInk = new QPushButton(QStringLiteral("Pasar al texto"), grpInk);
    btnRecInk->setObjectName(QStringLiteral("btnTextBuilderRecognizeInk"));
    btnRecInk->setFocusPolicy(Qt::NoFocus);
    btnRecInk->setEnabled(m_hwRecognizer && m_hwRecognizer->isReady());
    btnRecInk->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e3a5f; border: 1px solid #4e7fb8; font-weight: bold; padding: 5px 10px; }"
        "QPushButton:hover { background: #264c7d; }"));
    auto* btnClrInk = new QPushButton(QStringLiteral("Borrar trazo"), grpInk);
    btnClrInk->setFocusPolicy(Qt::NoFocus);
    inkBtns->addWidget(btnRecInk);
    inkBtns->addWidget(btnClrInk);
    inkLay->addLayout(inkBtns);

    m_lblInkHint = new QLabel(
        (m_hwRecognizer && m_hwRecognizer->isReady())
            ? QStringLiteral("Escribe con tu lápiz y pulsa 'Pasar al texto' para insertarlo en el cursor con el color activo.")
            : QStringLiteral("Reconocimiento manuscrito no disponible; usa el teclado y símbolos."),
        grpInk);
    m_lblInkHint->setWordWrap(true);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px;"));
    inkLay->addWidget(m_lblInkHint);

    rightCol->addWidget(grpInk, 1);
    body->addLayout(rightCol, 3);

    m_vSplitter->addWidget(editorPane);
    m_vSplitter->setSizes({112, 480});
    root->addWidget(m_vSplitter, 1);

    // ── Footer ──
    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* btnCancel = new QPushButton(QStringLiteral("Cancelar"), this);
    auto* btnAccept = new QPushButton(
        editExistingMode ? QStringLiteral("Guardar cambios") : QStringLiteral("Insertar en la hoja"), this);
    btnAccept->setObjectName(QStringLiteral("btnAcceptTextBuilder"));
    btnAccept->setDefault(true);
    btnAccept->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2d6cdf; color: white; font-weight: bold; padding: 7px 16px; border: none; }"
        "QPushButton:hover { background: #3b7cf2; }"));
    footer->addWidget(btnCancel);
    footer->addWidget(btnAccept);
    root->addLayout(footer);

    // Wiring
    refreshEditorFont();
    updateActiveColorBadge();

    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= 0) {
            m_fontSizePt = m_cmbFontSize->itemData(idx).toDouble();
            refreshEditorFont();
        }
    });
    connect(m_btnToggleSheet, &QToolButton::toggled, this, [this](bool visible) {
        if (m_sheetPanel) {
            m_sheetPanel->setVisible(visible);
        }
    });
    if (m_btnComposerAddLine) {
        connect(m_btnComposerAddLine, &QToolButton::clicked, this, &TextBuilderDialog::addComposerLine);
    }
    if (m_btnComposerRemLine) {
        connect(m_btnComposerRemLine, &QToolButton::clicked, this, &TextBuilderDialog::removeComposerLine);
    }
    if (m_btnComposerCommit) {
        connect(m_btnComposerCommit, &QPushButton::clicked, this, &TextBuilderDialog::commitActivePieceAndStartNew);
    }
    if (m_btnComposerClear) {
        connect(m_btnComposerClear, &QToolButton::clicked, this, [this]() {
            if (m_composer) {
                m_composer->clearAllPieces();
                syncComposerFromActive();
            }
        });
    }
    if (m_composer) {
        connect(m_composer, &SheetComposerWidget::layoutHeightChanged, this, [this]() {
            refreshComposerBarControls();
        });
        connect(m_composer, &SheetComposerWidget::committedPieceClicked, this,
                &TextBuilderDialog::swapActiveWithCommitted);
        connect(m_composer, &SheetComposerWidget::doubleClickedEmptySpace, this, [this](QPointF pagePos) {
            if (!m_composer || !m_textEdit) {
                return;
            }
            const TextItem activeItem = resultTextItem();
            if (!activeItem.text.trimmed().isEmpty()) {
                ComposerPiece piece;
                piece.kind = ComposerPiece::Kind::Text;
                piece.textItem = activeItem;
                piece.textItem.pos = m_composer->activeAnchorPos();
                m_composer->addCommittedPiece(piece);
                m_textEdit->clear();
            }
            m_composer->setActiveAnchorPos(pagePos);
            syncComposerFromActive();
            m_textEdit->setFocus();
        });
    }
    connect(m_textEdit, &QTextEdit::textChanged, this, &TextBuilderDialog::syncComposerFromActive);
    connect(m_textEdit, &QTextEdit::undoAvailable, btnUndo, &QPushButton::setEnabled);
    connect(m_textEdit, &QTextEdit::redoAvailable, btnRedo, &QPushButton::setEnabled);
    connect(m_textEdit, &QTextEdit::cursorPositionChanged, this, [this]() {
        const QTextCharFormat cf = m_textEdit->currentCharFormat();
        const QColor c = cf.foreground().color();
        if (c.isValid() && cf.hasProperty(QTextFormat::ForegroundBrush)) {
            m_activeColor = c;
            updateActiveColorBadge();
        }
    });
    connect(btnUndo, &QPushButton::clicked, m_textEdit, &QTextEdit::undo);
    connect(btnRedo, &QPushButton::clicked, m_textEdit, &QTextEdit::redo);
    connect(btnClear, &QPushButton::clicked, this, [this]() {
        QTextCursor c = m_textEdit->textCursor();
        c.beginEditBlock();
        c.select(QTextCursor::Document);
        c.removeSelectedText();
        c.endEditBlock();
        m_textEdit->setFocus();
    });
    connect(btnRecInk, &QPushButton::clicked, this, &TextBuilderDialog::onRecognizeInkClicked);
    connect(btnClrInk, &QPushButton::clicked, this, [this]() {
        if (m_inkPad) {
            m_inkPad->clear();
        }
    });
    connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(btnAccept, &QPushButton::clicked, this, &QDialog::accept);

    // Huion Button 5 & Button 6 inside dialog
    for (const QKeySequence& seq : {QKeySequence(Qt::Key_F17), QKeySequence(Qt::Key_Launch8), QKeySequence(QStringLiteral("Ctrl+Shift+C"))}) {
        auto* sc = new QShortcut(seq, this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, &TextBuilderDialog::openColorGuideDialog);
    }
    for (const QKeySequence& seq : {QKeySequence(Qt::Key_F18), QKeySequence(Qt::Key_Launch9), QKeySequence(QStringLiteral("Ctrl+0"))}) {
        auto* sc = new QShortcut(seq, this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, [this]() {
            applySelectionOrCursorColor(QColor(18, 22, 32));
        });
    }
}

void TextBuilderDialog::populateEditorFromItem(const TextItem& item) {
    if (!m_textEdit) {
        return;
    }
    const QSignalBlocker blocker(m_textEdit);
    m_textEdit->clear();
    QTextCursor cur(m_textEdit->document());
    QTextCharFormat baseFmt;
    baseFmt.setForeground(item.color.isValid() ? item.color : m_baseInkColor);
    cur.setCharFormat(baseFmt);
    cur.insertText(item.text);

    for (const auto& sp : item.colorSpans) {
        if (!sp.color.isValid() || sp.length <= 0 || sp.start < 0 || sp.start >= item.text.size()) {
            continue;
        }
        const int end = std::min(static_cast<int>(item.text.size()), sp.start + sp.length);
        QTextCursor sc(m_textEdit->document());
        sc.setPosition(sp.start);
        sc.setPosition(end, QTextCursor::KeepAnchor);
        QTextCharFormat fmt;
        fmt.setForeground(sp.color);
        sc.mergeCharFormat(fmt);
    }
    QTextCursor endCur = m_textEdit->textCursor();
    endCur.movePosition(QTextCursor::End);
    m_textEdit->setTextCursor(endCur);
    m_textEdit->setFocus();
}

void TextBuilderDialog::refreshEditorFont() {
    if (!m_textEdit) {
        return;
    }
    QFont f(m_fontFamily);
    f.setPointSizeF(std::clamp(m_fontSizePt * 1.15, 11.0, 32.0));
    f.setWeight(QFont::Light);
    m_textEdit->setFont(f);
    if (m_lblCharInfo) {
        m_lblCharInfo->setText(
            QStringLiteral("Fuente: %1 · Tamaño en hoja: %2 pt")
                .arg(m_fontFamily)
                .arg(QString::number(m_fontSizePt, 'g', 3)));
    }
    syncComposerFromActive();
}

void TextBuilderDialog::updateActiveColorBadge() {
    if (!m_lblActiveColorChip) {
        return;
    }
    m_lblActiveColorChip->setText(QStringLiteral("Activo"));
    m_lblActiveColorChip->setStyleSheet(QStringLiteral(
        "QLabel { background: %1; color: %2; border: 1.5px solid #cbd5e1; "
        "border-radius: 4px; padding: 2px 8px; font-size: 10.5px; font-weight: bold; }")
        .arg(m_activeColor.name(), m_activeColor.lightness() < 120 ? QStringLiteral("#ffffff") : QStringLiteral("#111827")));
}

void TextBuilderDialog::applySelectionOrCursorColor(const QColor& color) {
    if (!m_textEdit || !color.isValid()) {
        return;
    }
    m_activeColor = color;
    updateActiveColorBadge();

    QTextCursor cur = m_textEdit->textCursor();
    QTextCharFormat fmt;
    fmt.setForeground(color);
    if (cur.hasSelection()) {
        cur.beginEditBlock();
        cur.mergeCharFormat(fmt);
        cur.endEditBlock();
    } else {
        m_textEdit->mergeCurrentCharFormat(fmt);
    }
    syncComposerFromActive();
    m_textEdit->setFocus();
}

void TextBuilderDialog::openColorGuideDialog() {
    QColor picked;
    if (execHarmonicColorPaletteDialog(this, m_activeColor, picked, nullptr, nullptr, &m_activeColorDlg)) {
        applySelectionOrCursorColor(picked);
    }
}

void TextBuilderDialog::insertPairOrWrap(const QString& openStr, const QString& closeStr) {
    if (!m_textEdit) {
        return;
    }
    QTextCursor cur = m_textEdit->textCursor();
    QTextCharFormat fmt;
    fmt.setForeground(m_activeColor);

    cur.beginEditBlock();
    if (cur.hasSelection()) {
        const QString sel = cur.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        cur.insertText(openStr + sel + closeStr, fmt);
    } else {
        const int posBefore = cur.position();
        cur.insertText(openStr + closeStr, fmt);
        cur.setPosition(posBefore + openStr.size());
        m_textEdit->setTextCursor(cur);
    }
    cur.endEditBlock();
    m_textEdit->setFocus();
}

void TextBuilderDialog::insertTextToken(const QString& token) {
    if (!m_textEdit) {
        return;
    }
    QTextCursor cur = m_textEdit->textCursor();
    QTextCharFormat fmt;
    fmt.setForeground(m_activeColor);
    cur.beginEditBlock();
    cur.insertText(token, fmt);
    cur.endEditBlock();
    m_textEdit->setFocus();
}

void TextBuilderDialog::onRecognizeInkClicked() {
    if (!m_inkPad || !m_inkPad->hasInk() || !m_hwRecognizer || !m_hwRecognizer->isReady()) {
        return;
    }
    const QVector<RecognizedLine> lines = m_hwRecognizer->recognizeStrokes(m_inkPad->strokes());
    QStringList parts;
    for (const auto& ln : lines) {
        const QString t = ln.text.trimmed();
        if (!t.isEmpty()) {
            parts << t;
        }
    }
    const QString rec = parts.join(QLatin1Char(' ')).trimmed();
    if (rec.isEmpty()) {
        if (m_lblInkHint) {
            m_lblInkHint->setText(QStringLiteral("No se pudo reconocer el trazo; escribe más claro."));
        }
        return;
    }
    const QString existing = m_textEdit ? m_textEdit->toPlainText() : QString();
    const bool needSpace = !existing.isEmpty() && m_textEdit &&
                           m_textEdit->textCursor().position() > 0 &&
                           !existing.at(m_textEdit->textCursor().position() - 1).isSpace();
    insertTextToken((needSpace ? QStringLiteral(" ") : QString()) + rec);
    m_inkPad->clear();
    if (m_lblInkHint) {
        m_lblInkHint->setText(QStringLiteral("Insertado: «%1».").arg(rec));
    }
}

void TextBuilderDialog::setSheetSnapshot(const QPixmap& snapshot) {
    if (!m_sheetPanel || !m_btnToggleSheet) {
        return;
    }
    m_sheetPanel->setSnapshot(snapshot);
    const bool hasSnap = m_sheetPanel->hasSnapshot();
    m_btnToggleSheet->setVisible(hasSnap);
    m_btnToggleSheet->setChecked(hasSnap);
    m_sheetPanel->setVisible(hasSnap);
    if (hasSnap) {
        resize(std::max(width(), 1020), std::max(height(), 680));
    }
    if (m_vSplitter) {
        m_vSplitter->setSizes(hasSnap ? QList<int>{124, std::max(460, height() - 190)} : QList<int>{0, 560});
    }
}

void TextBuilderDialog::refreshComposerBarControls() {
    if (!m_composer) {
        return;
    }
    if (m_btnComposerRemLine) {
        m_btnComposerRemLine->setEnabled(m_composer->lineCount() > 1);
    }
    if (m_btnComposerClear) {
        m_btnComposerClear->setEnabled(!m_composer->committedPieces().isEmpty() || m_composer->lineCount() > 1);
    }
    if (m_composerScroll) {
        const int targetH = m_composer->preferredMaxViewportHeight();
        if (m_composerScroll->minimumHeight() != targetH || m_composerScroll->maximumHeight() != targetH) {
            m_composerScroll->setFixedHeight(targetH);
        }
    }
}

void TextBuilderDialog::syncComposerFromActive() {
    if (!m_composer) {
        return;
    }
    m_composer->setFontStyle(m_fontFamily, m_fontSizePt);
    const TextItem activeItem = resultTextItem();
    ComposerPiece active;
    active.kind = ComposerPiece::Kind::Text;
    active.textItem = activeItem;
    m_composer->setActivePiece(active, !activeItem.text.trimmed().isEmpty());
    refreshComposerBarControls();
}

void TextBuilderDialog::commitActivePieceAndStartNew() {
    if (!m_composer || !m_textEdit) {
        return;
    }
    const TextItem activeItem = resultTextItem();
    if (activeItem.text.trimmed().isEmpty()) {
        m_textEdit->setFocus();
        return;
    }
    ComposerPiece piece;
    piece.kind = ComposerPiece::Kind::Text;
    piece.textItem = activeItem;
    piece.textItem.pos = m_composer->activeAnchorPos();
    m_composer->addCommittedPiece(piece);

    const QPointF nextPt = m_composer->suggestedNextAnchorAfter(piece);
    const int neededLine = static_cast<int>(
        std::floor((nextPt.y() - SheetComposerWidget::kTopPadPt + 1.0) / m_composer->lineStepPt())) + 1;
    if (neededLine > m_composer->lineCount()) {
        m_composer->setLineCount(neededLine);
    }
    m_composer->setActiveAnchorPos(nextPt);
    m_textEdit->clear();
    syncComposerFromActive();
    m_textEdit->setFocus();
}

void TextBuilderDialog::addComposerLine() {
    if (!m_composer) {
        return;
    }
    m_composer->setLineCount(m_composer->lineCount() + 1);
    if (resultTextItem().text.trimmed().isEmpty()) {
        m_composer->setActiveAnchorPos(m_composer->suggestedNewLineAnchor(m_composer->lineCount() - 1));
    }
    refreshComposerBarControls();
}

void TextBuilderDialog::removeComposerLine() {
    if (!m_composer || m_composer->lineCount() <= 1) {
        return;
    }
    m_composer->setLineCount(m_composer->lineCount() - 1);
    const double maxTop = m_composer->lineBaselineTopY(m_composer->lineCount() - 1);
    const QPointF cur = m_composer->activeAnchorPos();
    if (cur.y() > maxTop) {
        m_composer->setActiveAnchorPos(QPointF(cur.x(), maxTop));
    }
    refreshComposerBarControls();
}

void TextBuilderDialog::swapActiveWithCommitted(int committedIdx) {
    if (!m_composer || !m_textEdit) {
        return;
    }
    QVector<ComposerPiece> pieces = m_composer->committedPieces();
    if (committedIdx < 0 || committedIdx >= pieces.size()) {
        return;
    }
    const ComposerPiece picked = pieces[committedIdx];
    pieces.removeAt(committedIdx);

    const TextItem activeItem = resultTextItem();
    if (!activeItem.text.trimmed().isEmpty()) {
        ComposerPiece curPiece;
        curPiece.kind = ComposerPiece::Kind::Text;
        curPiece.textItem = activeItem;
        curPiece.textItem.pos = m_composer->activeAnchorPos();
        pieces.push_back(curPiece);
    }

    m_composer->setCommittedPieces(pieces);
    if (picked.textItem.fontSize > 0.0) {
        m_fontSizePt = picked.textItem.fontSize;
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
        refreshEditorFont();
    }
    m_composer->setActiveAnchorPos(picked.textItem.pos);
    populateEditorFromItem(picked.textItem);
    syncComposerFromActive();
}

QVector<TextItem> TextBuilderDialog::resultTextItems() const {
    QVector<TextItem> out;
    if (m_composer) {
        for (const auto& piece : m_composer->committedPieces()) {
            if (piece.kind == ComposerPiece::Kind::Text && !piece.textItem.text.trimmed().isEmpty()) {
                out.push_back(piece.textItem);
            }
        }
    }
    TextItem active = resultTextItem();
    if (!active.text.trimmed().isEmpty()) {
        active.pos = m_composer ? m_composer->activeAnchorPos()
                                : QPointF(SheetComposerWidget::kLeftMarginPt, SheetComposerWidget::kTopPadPt);
        out.push_back(std::move(active));
    }
    return out;
}

bool TextBuilderDialog::usedHorizontalComposerLayout() const {
    if (!m_composer) {
        return false;
    }
    return !m_composer->committedPieces().isEmpty()
           || m_composer->userPositionedActiveHorizontally()
           || m_composer->lineCount() > 1;
}

bool TextBuilderDialog::hasSheetSnapshot() const {
    return m_sheetPanel && m_sheetPanel->hasSnapshot();
}

TextItem TextBuilderDialog::resultTextItem() const {
    TextItem item;
    item.fontFamily = m_fontFamily;
    item.fontSize = m_fontSizePt;
    item.color = m_baseInkColor;
    if (!m_textEdit) {
        return item;
    }

    QVector<TextColorSpan> spans;
    QString fullText;
    const QTextDocument* doc = m_textEdit->document();
    for (QTextBlock blk = doc->begin(); blk.isValid(); blk = blk.next()) {
        if (blk != doc->begin()) {
            fullText += QLatin1Char('\n');
        }
        const int blockStart = fullText.size();
        const QString bText = blk.text();
        fullText += bText;

        for (auto it = blk.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid() || frag.length() <= 0) {
                continue;
            }
            const int fragStartInBlock = frag.position() - blk.position();
            const QColor col = frag.charFormat().hasProperty(QTextFormat::ForegroundBrush)
                                   ? frag.charFormat().foreground().color()
                                   : m_baseInkColor;
            appendColorRun(spans, blockStart + fragStartInBlock, frag.length(), col);
        }
    }

    // Trim trailing/leading whitespace carefully while shifting span offsets.
    int leadTrim = 0;
    while (leadTrim < fullText.size() && fullText.at(leadTrim).isSpace()) {
        ++leadTrim;
    }
    int tailTrim = fullText.size();
    while (tailTrim > leadTrim && fullText.at(tailTrim - 1).isSpace()) {
        --tailTrim;
    }
    item.text = fullText.mid(leadTrim, tailTrim - leadTrim);
    if (item.text.isEmpty()) {
        return item;
    }

    QVector<TextColorSpan> trimmedSpans;
    for (const auto& sp : spans) {
        const int s0 = std::max(leadTrim, sp.start);
        const int s1 = std::min(tailTrim, sp.start + sp.length);
        if (s1 > s0 && sp.color.isValid()) {
            appendColorRun(trimmedSpans, s0 - leadTrim, s1 - s0, sp.color);
        }
    }

    if (!trimmedSpans.isEmpty()) {
        item.color = trimmedSpans.first().color;
        bool multiColor = false;
        for (const auto& sp : trimmedSpans) {
            if (sp.color.rgb() != item.color.rgb()) {
                multiColor = true;
                break;
            }
        }
        if (multiColor) {
            item.colorSpans = std::move(trimmedSpans);
        }
    }
    return item;
}

}  // namespace judanotes
