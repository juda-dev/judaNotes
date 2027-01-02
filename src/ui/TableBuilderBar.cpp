#include "ui/TableBuilderBar.h"

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "ml/SpellCorrector.h"
#include "model/MathLayout.h"
#include "model/TableRenderer.h"
#include "ui/ColorPaletteDialog.h"
#include "ui/IconHelper.h"
#include "ui/MathBlockNav.h"
#include "ui/MathEditorWidgets.h"
#include "ui/StylusPopupHelper.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextFragment>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace judanotes {

namespace {

const QList<QPair<QString, double>>& tableSizePresets() {
    static const QList<QPair<QString, double>> kPresets = {
        {QStringLiteral("Mini (10 pt)"), 10.0},
        {QStringLiteral("Pequeño (12 pt)"), 12.0},
        {QStringLiteral("Normal (15 pt)"), 15.0},
        {QStringLiteral("Subtítulo (19 pt)"), 19.0},
        {QStringLiteral("Título (24 pt)"), 24.0},
        {QStringLiteral("Grande (30 pt)"), 30.0},
    };
    return kPresets;
}

void populateTableSizeCombo(QComboBox* cmb, double initialPt) {
    cmb->clear();
    int sel = 1;
    double best = 1e9;
    const auto& presets = tableSizePresets();
    for (int i = 0; i < presets.size(); ++i) {
        cmb->addItem(presets[i].first, presets[i].second);
        const double d = std::abs(presets[i].second - initialPt);
        if (d < best) {
            best = d;
            sel = i;
        }
    }
    cmb->setCurrentIndex(sel);
}

constexpr int kPropInkColor = QTextFormat::UserProperty + 10;

const QColor kEditorDisplayWhite(248, 250, 252);

void appendColorRunTable(QVector<TextColorSpan>& spans, int start, int length, const QColor& color) {
    if (length <= 0 || !color.isValid()) return;
    if (!spans.isEmpty() && spans.last().start + spans.last().length == start &&
        spans.last().color.rgb() == color.rgb()) {
        spans.last().length += length;
        return;
    }
    spans.push_back({start, length, color});
}

void appendRangeRunTable(QVector<TextRange>& ranges, int start, int length) {
    if (length <= 0) return;
    if (!ranges.isEmpty() && ranges.last().start + ranges.last().length == start) {
        ranges.last().length += length;
        return;
    }
    ranges.push_back({start, length});
}

QColor readInkColorFromFormat(const QTextCharFormat& fmt, const QColor& fallback) {
    const QVariant v = fmt.property(kPropInkColor);
    if (v.isValid() && v.canConvert<QColor>()) {
        const QColor c = v.value<QColor>();
        if (c.isValid()) return c;
    }
    return fallback.isValid() ? fallback : QColor(18, 22, 32);
}

QVector<TextColorSpan> clampHighlightSpans(const QVector<TextColorSpan>& orig, int newLen) {
    QVector<TextColorSpan> out;
    if (newLen <= 0) return out;
    for (const auto& hp : orig) {
        if (!hp.color.isValid() || hp.length <= 0 || hp.start >= newLen) continue;
        const int s = std::max(0, hp.start);
        const int len = std::min(newLen - s, hp.length);
        if (len > 0) {
            out.push_back({s, len, hp.color});
        }
    }
    return out;
}

QString tableBarStyleSheet() {
    return QStringLiteral(
        "QWidget#tableBuilderBar { background: #141923; border-top: 2px solid #2d6cdf; color: #f1f5f9; }"
        "QLabel { color: #e2e8f0; background: transparent; border: none; font-size: 11px; }"
        "QCheckBox { color: #e2e8f0; font-size: 10.5px; spacing: 3px; }"
        "QComboBox, QTextEdit, QPlainTextEdit {"
        "  background: #0f141c; color: #f8fafc; border: 1px solid #323c4e; border-radius: 4px; padding: 2px 5px; font-size: 11px;"
        "}"
        "QPushButton, QToolButton {"
        "  background: #222b3c; color: #e2e8f0; border: 1px solid #38455c; border-radius: 4px; padding: 1px 6px; font-size: 10.5px; min-height: 22px;"
        "}"
        "QPushButton:hover, QToolButton:hover { background: #2d394f; border-color: #60a5fa; }"
        "QToolButton:checked { background: #1e40af; color: #ffffff; border-color: #60a5fa; }"
        "QPushButton#btnBuilderAccept { background: #2d6cdf; color: #ffffff; font-weight: bold; border: none; padding: 2px 11px; }"
        "QPushButton#btnBuilderAccept:hover { background: #3b7cf2; }"
        "QPushButton#btnBuilderCommit { background: #1e463a; color: #bbf7d0; border: 1px solid #22c55e; font-weight: 600; padding: 2px 8px; }"
        "QPushButton#btnBuilderCommit:hover { background: #26594a; }"
        "QPushButton#btnBuilderCancel { background: #2a2430; color: #fecaca; border: 1px solid #7f3a46; }"
        "QPushButton#btnBuilderCancel:hover { background: #3f2830; }");
}

}  // namespace

TableBuilderBar::TableBuilderBar(HandwritingRecognizer* hwRec,
                                 MathRecognizer* mathRec,
                                 QWidget* templatesDrawer,
                                 QWidget* mathSymbolsDrawer,
                                 QWidget* textSymbolsDrawer,
                                 QWidget* parent)
    : QWidget(parent),
      m_hwRec(hwRec),
      m_mathRec(mathRec),
      m_templatesDrawer(templatesDrawer),
      m_mathSymbolsDrawer(mathSymbolsDrawer),
      m_textSymbolsDrawer(textSymbolsDrawer) {
    setObjectName(QStringLiteral("tableBuilderBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(tableBarStyleSheet());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 4, 8, 5);
    root->setSpacing(3);

    // ------------------------------------------------------------------------
    // Row 1: Table structure (rows/cols +/-), style toggles, actions
    // ------------------------------------------------------------------------
    auto* structRow = new QHBoxLayout();
    structRow->setSpacing(4);

    auto* badge = new QToolButton(this);
    badge->setIcon(loadToolbarIcon(QStringLiteral("mode-table"), 15));
    badge->setIconSize(QSize(14, 14));
    badge->setText(QStringLiteral("Tabla"));
    badge->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    badge->setFocusPolicy(Qt::NoFocus);
    badge->setStyleSheet(QStringLiteral(
        "QToolButton { background: #1e3a8a; color: #dbeafe; border: 1px solid #3b82f6; border-radius: 4px; "
        "padding: 1px 6px; font-weight: bold; font-size: 10.5px; }"));
    structRow->addWidget(badge);

    auto makeMiniStep = [&](const QString& txt, const QString& objName, const QString& tip) {
        auto* b = new QPushButton(txt, this);
        b->setObjectName(objName);
        b->setFixedWidth(22);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        return b;
    };

    auto* lblF = new QLabel(QStringLiteral("Filas:"), this);
    lblF->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 10.5px;"));
    auto* btnRowMinus = makeMiniStep(QStringLiteral("−"), QStringLiteral("btnTbRowMinus"), QStringLiteral("Quitar última fila"));
    m_lblRowCount = new QLabel(QStringLiteral("2"), this);
    m_lblRowCount->setMinimumWidth(16);
    m_lblRowCount->setAlignment(Qt::AlignCenter);
    m_lblRowCount->setStyleSheet(QStringLiteral("color: #f8fafc; font-weight: bold;"));
    auto* btnRowPlus = makeMiniStep(QStringLiteral("+"), QStringLiteral("btnTbRowPlus"), QStringLiteral("Añadir fila completa al final"));
    structRow->addWidget(lblF);
    structRow->addWidget(btnRowMinus);
    structRow->addWidget(m_lblRowCount);
    structRow->addWidget(btnRowPlus);

    structRow->addSpacing(4);
    auto* lblC = new QLabel(QStringLiteral("Cols:"), this);
    lblC->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 10.5px;"));
    auto* btnColMinus = makeMiniStep(QStringLiteral("−"), QStringLiteral("btnTbColMinus"), QStringLiteral("Quitar última columna"));
    m_lblColCount = new QLabel(QStringLiteral("2"), this);
    m_lblColCount->setMinimumWidth(16);
    m_lblColCount->setAlignment(Qt::AlignCenter);
    m_lblColCount->setStyleSheet(QStringLiteral("color: #f8fafc; font-weight: bold;"));
    auto* btnColPlus = makeMiniStep(QStringLiteral("+"), QStringLiteral("btnTbColPlus"), QStringLiteral("Añadir columna completa (llena todas las filas)"));
    structRow->addWidget(lblC);
    structRow->addWidget(btnColMinus);
    structRow->addWidget(m_lblColCount);
    structRow->addWidget(btnColPlus);

    // Extra table operations dropdown (insert/delete at active row/col, alignment, header tint, max width)
    auto* btnMore = new QToolButton(this);
    btnMore->setObjectName(QStringLiteral("btnTbMoreMenu"));
    btnMore->setText(QStringLiteral("Opciones ▾"));
    btnMore->setPopupMode(QToolButton::InstantPopup);
    btnMore->setFocusPolicy(Qt::NoFocus);
    auto* menuMore = new QMenu(btnMore);
    menuMore->addAction(QStringLiteral("↑ Insertar fila arriba"), this, [this]() { addRow(m_activeRow); });
    menuMore->addAction(QStringLiteral("↓ Insertar fila abajo"), this, [this]() { addRow(m_activeRow + 1); });
    menuMore->addAction(QStringLiteral("✕ Eliminar fila actual"), this, [this]() { removeRow(m_activeRow); });
    menuMore->addSeparator();
    menuMore->addAction(QStringLiteral("← Insertar columna izquierda"), this, [this]() { addColumn(m_activeCol); });
    menuMore->addAction(QStringLiteral("→ Insertar columna derecha"), this, [this]() { addColumn(m_activeCol + 1); });
    menuMore->addAction(QStringLiteral("✕ Eliminar columna actual"), this, [this]() { removeColumn(m_activeCol); });
    menuMore->addSeparator();
    auto* mAlign = menuMore->addMenu(QStringLiteral("Alineación de celda"));
    mAlign->addAction(QStringLiteral("⟸ Izquierda"), this, [this]() { setActiveCellAlignment(Qt::AlignLeft); });
    mAlign->addAction(QStringLiteral("⇔ Centrada"), this, [this]() { setActiveCellAlignment(Qt::AlignHCenter); });
    mAlign->addAction(QStringLiteral("⟹ Derecha"), this, [this]() { setActiveCellAlignment(Qt::AlignRight); });
    auto* mHdrCol = menuMore->addMenu(QStringLiteral("Color de encabezado"));
    const QList<QPair<QString, QColor>> hdrPresets = {
        {QStringLiteral("Salvia fresca (predeterminado)"), QColor(188, 216, 200)},
        {QStringLiteral("Verde salvia suave"), QColor(220, 252, 231)},
        {QStringLiteral("Ámbar suave"), QColor(254, 243, 199)},
        {QStringLiteral("Rosa terracota suave"), QColor(254, 226, 226)},
        {QStringLiteral("Azul cielo suave"), QColor(219, 234, 254)},
        {QStringLiteral("Gris pizarra suave"), QColor(226, 232, 240)},
        {QStringLiteral("Blanco (sin relleno)"), QColor(255, 255, 255)},
    };
    for (const auto& hp : hdrPresets) {
        mHdrCol->addAction(hp.first, this, [this, col = hp.second]() {
            m_table.headerFillColor = col;
            m_userModified = true;
            emitTableChanged();
        });
    }
    auto* mWidth = menuMore->addMenu(QStringLiteral("Ancho máximo de tabla"));
    mWidth->addAction(QStringLiteral("Automático (hasta borde derecho)"), this, [this]() {
        m_table.maxWidthPt = 0.0;
        m_userModified = true;
        emitTableChanged();
    });
    mWidth->addAction(QStringLiteral("Compacto (65% de hoja)"), this, [this]() {
        m_table.maxWidthPt = 360.0;
        m_userModified = true;
        emitTableChanged();
    });
    mWidth->addAction(QStringLiteral("Medio (80% de hoja)"), this, [this]() {
        m_table.maxWidthPt = 450.0;
        m_userModified = true;
        emitTableChanged();
    });
    btnMore->setMenu(menuMore);
    installStylusSafeMenuButton(btnMore);
    structRow->addWidget(btnMore);

    structRow->addSpacing(4);
    m_chkHeader = new QCheckBox(QStringLiteral("Encab."), this);
    m_chkHeader->setChecked(true);
    m_chkHeader->setFocusPolicy(Qt::NoFocus);
    m_chkBorders = new QCheckBox(QStringLiteral("Bordes"), this);
    m_chkBorders->setChecked(true);
    m_chkBorders->setFocusPolicy(Qt::NoFocus);
    m_chkZebra = new QCheckBox(QStringLiteral("Franjas"), this);
    m_chkZebra->setChecked(false);
    m_chkZebra->setFocusPolicy(Qt::NoFocus);
    structRow->addWidget(m_chkHeader);
    structRow->addWidget(m_chkBorders);
    structRow->addWidget(m_chkZebra);

    structRow->addStretch(1);

    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setObjectName(QStringLiteral("cmbTblFontSize"));
    populateTableSizeCombo(m_cmbFontSize, 12.0);
    m_cmbFontSize->setMaximumWidth(104);
    installStylusSafeComboBox(m_cmbFontSize);
    structRow->addWidget(m_cmbFontSize);

    m_btnCommitNew = new QPushButton(loadToolbarIcon(QStringLiteral("check-commit"), 14), QStringLiteral("Fijar"), this);
    m_btnCommitNew->setIconSize(QSize(14, 14));
    m_btnCommitNew->setObjectName(QStringLiteral("btnBuilderCommit"));
    m_btnCommitNew->setFocusPolicy(Qt::NoFocus);
    m_btnCommitNew->setToolTip(QStringLiteral("Fijar esta tabla en tu hoja y empezar otro bloque"));
    structRow->addWidget(m_btnCommitNew);

    m_btnAccept = new QPushButton(QStringLiteral("Insertar tabla"), this);
    m_btnAccept->setObjectName(QStringLiteral("btnBuilderAccept"));
    m_btnAccept->setFocusPolicy(Qt::NoFocus);
    structRow->addWidget(m_btnAccept);

    auto* btnCancel = new QPushButton(this);
    btnCancel->setIcon(loadToolbarIcon(QStringLiteral("close-x"), 13));
    btnCancel->setIconSize(QSize(13, 13));
    btnCancel->setObjectName(QStringLiteral("btnBuilderCancel"));
    btnCancel->setFixedWidth(26);
    btnCancel->setFocusPolicy(Qt::NoFocus);
    btnCancel->setToolTip(QStringLiteral("Salir del modo constructor (Esc)"));
    structRow->addWidget(btnCancel);
    root->addLayout(structRow);

    // ------------------------------------------------------------------------
    // Row 2: Active cell navigator + Text/Math toggle + shared color swatches + mode tools
    // ------------------------------------------------------------------------
    auto* cellRow = new QHBoxLayout();
    cellRow->setSpacing(3);

    auto* btnNavL = makeMiniStep(QStringLiteral("←"), QStringLiteral("btnTbCellLeft"), QStringLiteral("Celda izquierda"));
    auto* btnNavU = makeMiniStep(QStringLiteral("↑"), QStringLiteral("btnTbCellUp"), QStringLiteral("Celda arriba"));
    m_lblCellBadge = new QLabel(QStringLiteral("F1·C1"), this);
    m_lblCellBadge->setObjectName(QStringLiteral("lblTbActiveCell"));
    m_lblCellBadge->setMinimumWidth(42);
    m_lblCellBadge->setAlignment(Qt::AlignCenter);
    m_lblCellBadge->setStyleSheet(QStringLiteral(
        "QLabel { background: #1e3a8a; color: #eff6ff; border: 1px solid #3b82f6; border-radius: 3px; font-weight: bold; font-size: 10px; padding: 1px 4px; }"));
    auto* btnNavD = makeMiniStep(QStringLiteral("↓"), QStringLiteral("btnTbCellDown"), QStringLiteral("Celda abajo"));
    auto* btnNavR = makeMiniStep(QStringLiteral("→"), QStringLiteral("btnTbCellRight"), QStringLiteral("Celda derecha"));
    cellRow->addWidget(btnNavL);
    cellRow->addWidget(btnNavU);
    cellRow->addWidget(m_lblCellBadge);
    cellRow->addWidget(btnNavD);
    cellRow->addWidget(btnNavR);

    cellRow->addSpacing(4);
    auto* modeGrp = new QButtonGroup(this);
    modeGrp->setExclusive(true);
    m_btnModeText = new QToolButton(this);
    m_btnModeText->setObjectName(QStringLiteral("btnTbCellModeText"));
    m_btnModeText->setIcon(loadBundledRasterIcon(QStringLiteral("constructor-hand.png")));
    m_btnModeText->setIconSize(QSize(16, 16));
    m_btnModeText->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnModeText->setText(QStringLiteral("Texto"));
    m_btnModeText->setCheckable(true);
    m_btnModeText->setChecked(true);
    m_btnModeText->setFocusPolicy(Qt::NoFocus);
    m_btnModeMath = new QToolButton(this);
    m_btnModeMath->setObjectName(QStringLiteral("btnTbCellModeMath"));
    m_btnModeMath->setIcon(loadToolbarIcon(QStringLiteral("mode-formula"), 14));
    m_btnModeMath->setIconSize(QSize(14, 14));
    m_btnModeMath->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnModeMath->setText(QStringLiteral("Fórmula"));
    m_btnModeMath->setCheckable(true);
    m_btnModeMath->setFocusPolicy(Qt::NoFocus);
    modeGrp->addButton(m_btnModeText);
    modeGrp->addButton(m_btnModeMath);
    cellRow->addWidget(m_btnModeText);
    cellRow->addWidget(m_btnModeMath);

    cellRow->addSpacing(4);
    const auto& palette = studyColorPalette();
    int inkIdx = 0;
    for (const auto& sp : palette) {
        if (sp.category != StudyColorCategory::Ink) continue;
        auto* sw = new QToolButton(this);
        sw->setFixedSize(inkIdx == 0 ? 36 : 18, 20);
        sw->setFocusPolicy(Qt::NoFocus);
        sw->setToolTip(QStringLiteral("%1 — %2").arg(sp.name, sp.roleHint));
        if (inkIdx == 0) {
            sw->setText(QStringLiteral("Negro"));
            sw->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; color: #f8fafc; border: 1px solid #cbd5e1; border-radius: 3px; font-size: 9px; padding: 0 2px; }")
                                  .arg(sp.color.name()));
        } else {
            sw->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 1px solid #cbd5e1; border-radius: 3px; padding: 0; }"
                "QToolButton:hover { border: 2px solid #ffffff; }")
                                  .arg(sp.color.name()));
        }
        const QColor c = sp.color;
        connect(sw, &QToolButton::clicked, this, [this, c]() { applyColor(c); });
        cellRow->addWidget(sw);
        ++inkIdx;
    }
    auto* btnGuide = new QPushButton(this);
    btnGuide->setIcon(loadToolbarIcon(QStringLiteral("palette"), 14));
    btnGuide->setIconSize(QSize(14, 14));
    btnGuide->setFixedWidth(24);
    btnGuide->setFocusPolicy(Qt::NoFocus);
    btnGuide->setToolTip(QStringLiteral("Guía / Paleta armónica (Botón 5 Huion)"));
    connect(btnGuide, &QPushButton::clicked, this, &TableBuilderBar::openColorGuideDialog);
    cellRow->addWidget(btnGuide);

    m_btnBold = new QToolButton(this);
    m_btnBold->setObjectName(QStringLiteral("btnTbCellBold"));
    m_btnBold->setText(QStringLiteral("N"));
    m_btnBold->setCheckable(true);
    m_btnBold->setFixedSize(22, 20);
    m_btnBold->setFocusPolicy(Qt::NoFocus);
    m_btnBold->setToolTip(QStringLiteral("Negrilla en la celda o selección (Ctrl+B)"));
    m_btnBold->setStyleSheet(QStringLiteral(
        "QToolButton { font-weight: 800; font-size: 10.5px; padding: 0; }"
        "QToolButton:checked { background: #1e40af; color: #ffffff; border-color: #60a5fa; }"));
    connect(m_btnBold, &QToolButton::clicked, this, &TableBuilderBar::toggleBoldOnActiveCell);
    cellRow->addWidget(m_btnBold);

    m_lblActiveColorChip = new QLabel(this);
    m_lblActiveColorChip->setFixedSize(12, 16);
    m_lblActiveColorChip->setToolTip(QStringLiteral("Color activo para texto en la celda"));
    cellRow->addWidget(m_lblActiveColorChip);

    // Contextual Text-cell tools
    m_textToolsHost = new QWidget(this);
    auto* ttLay = new QHBoxLayout(m_textToolsHost);
    ttLay->setContentsMargins(2, 0, 0, 0);
    ttLay->setSpacing(3);
    auto* btnCorrect = new QPushButton(loadToolbarIcon(QStringLiteral("spell-fix"), 14), QStringLiteral("Corregir"), m_textToolsHost);
    btnCorrect->setIconSize(QSize(14, 14));
    btnCorrect->setFocusPolicy(Qt::NoFocus);
    m_btnTextSymbols = new QToolButton(m_textToolsHost);
    m_btnTextSymbols->setObjectName(QStringLiteral("btnTbCellTextSymbols"));
    m_btnTextSymbols->setIcon(loadToolbarIcon(QStringLiteral("symbols"), 14));
    m_btnTextSymbols->setIconSize(QSize(14, 14));
    m_btnTextSymbols->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnTextSymbols->setText(QStringLiteral("Símb."));
    m_btnTextSymbols->setCheckable(true);
    m_btnTextSymbols->setFocusPolicy(Qt::NoFocus);
    ttLay->addWidget(btnCorrect);
    ttLay->addWidget(m_btnTextSymbols);
    cellRow->addWidget(m_textToolsHost);

    // Contextual Math-cell tools
    m_mathToolsHost = new QWidget(this);
    auto* mtLay = new QHBoxLayout(m_mathToolsHost);
    mtLay->setContentsMargins(2, 0, 0, 0);
    mtLay->setSpacing(2);
    auto* btnMErase = new QPushButton(m_mathToolsHost);
    btnMErase->setIcon(loadToolbarIcon(QStringLiteral("block-erase"), 13));
    btnMErase->setIconSize(QSize(13, 13));
    btnMErase->setFixedWidth(24);
    btnMErase->setFocusPolicy(Qt::NoFocus);
    btnMErase->setToolTip(QStringLiteral("Borrar selección o bloque anterior"));
    auto* btnMExit = new QPushButton(loadToolbarIcon(QStringLiteral("block-exit"), 13), QStringLiteral("Salir"), m_mathToolsHost);
    btnMExit->setIconSize(QSize(13, 13));
    btnMExit->setFocusPolicy(Qt::NoFocus);
    auto* btnMPrev = new QPushButton(m_mathToolsHost);
    btnMPrev->setIcon(loadToolbarIcon(QStringLiteral("nav-prev"), 12));
    btnMPrev->setIconSize(QSize(12, 12));
    btnMPrev->setFixedWidth(24);
    btnMPrev->setFocusPolicy(Qt::NoFocus);
    btnMPrev->setToolTip(QStringLiteral("Anterior término/hueco"));
    auto* btnMNext = new QPushButton(loadToolbarIcon(QStringLiteral("nav-next"), 12), QStringLiteral("Sig."), m_mathToolsHost);
    btnMNext->setIconSize(QSize(12, 12));
    btnMNext->setFocusPolicy(Qt::NoFocus);
    btnMNext->setToolTip(QStringLiteral("Salir a línea central / siguiente hueco / siguiente celda (Tab)"));
    auto* btnMParens = new QPushButton(QStringLiteral("(…)"), m_mathToolsHost);
    btnMParens->setFocusPolicy(Qt::NoFocus);
    m_btnTemplates = new QToolButton(m_mathToolsHost);
    m_btnTemplates->setObjectName(QStringLiteral("btnTbCellTemplates"));
    m_btnTemplates->setIcon(loadToolbarIcon(QStringLiteral("templates"), 14));
    m_btnTemplates->setIconSize(QSize(14, 14));
    m_btnTemplates->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnTemplates->setText(QStringLiteral("Plant."));
    m_btnTemplates->setCheckable(true);
    m_btnTemplates->setFocusPolicy(Qt::NoFocus);
    m_btnMathSymbols = new QToolButton(m_mathToolsHost);
    m_btnMathSymbols->setObjectName(QStringLiteral("btnTbCellMathSymbols"));
    m_btnMathSymbols->setIcon(loadToolbarIcon(QStringLiteral("symbols"), 14));
    m_btnMathSymbols->setIconSize(QSize(14, 14));
    m_btnMathSymbols->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnMathSymbols->setText(QStringLiteral("Símb."));
    m_btnMathSymbols->setCheckable(true);
    m_btnMathSymbols->setFocusPolicy(Qt::NoFocus);
    mtLay->addWidget(btnMErase);
    mtLay->addWidget(btnMExit);
    mtLay->addWidget(btnMPrev);
    mtLay->addWidget(btnMNext);
    mtLay->addWidget(btnMParens);
    mtLay->addWidget(m_btnTemplates);
    mtLay->addWidget(m_btnMathSymbols);
    m_mathToolsHost->setVisible(false);
    cellRow->addWidget(m_mathToolsHost);

    cellRow->addStretch(1);
    m_btnInkToggle = new QToolButton(this);
    m_btnInkToggle->setObjectName(QStringLiteral("btnTbInkToggle"));
    m_btnInkToggle->setIcon(loadBundledRasterIcon(QStringLiteral("constructor-hand.png")));
    m_btnInkToggle->setIconSize(QSize(17, 17));
    m_btnInkToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnInkToggle->setText(QStringLiteral("Lápiz"));
    m_btnInkToggle->setCheckable(true);
    m_btnInkToggle->setChecked(true);
    m_btnInkToggle->setFocusPolicy(Qt::NoFocus);
    m_btnInkToggle->setToolTip(QStringLiteral("Abrir/ocultar área de escritura a mano para rellenar la celda"));
    cellRow->addWidget(m_btnInkToggle);
    root->addLayout(cellRow);

    // ------------------------------------------------------------------------
    // Row 3: Active cell editor stack (Text cell | Math cell + live preview)
    // ------------------------------------------------------------------------
    m_editorStack = new QStackedWidget(this);
    m_editorStack->setFixedHeight(54);

    // Page 0: Rich Text Cell Editor
    m_textEdit = new QTextEdit(m_editorStack);
    m_textEdit->setObjectName(QStringLiteral("tbCellTextEdit"));
    m_textEdit->setAcceptRichText(false);
    m_textEdit->setPlaceholderText(QStringLiteral("Escribe el contenido de esta celda (Enter = nueva línea, Tab = siguiente celda, o cambia a ∑ Fórmula)…"));
    m_textEdit->installEventFilter(this);
    m_editorStack->addWidget(m_textEdit);

    // Page 1: Math Cell Editor + clickable MathPreviewWidget
    auto* mathPage = new QWidget(m_editorStack);
    auto* mpLay = new QHBoxLayout(mathPage);
    mpLay->setContentsMargins(0, 0, 0, 0);
    mpLay->setSpacing(6);
    auto* leftMathCol = new QVBoxLayout();
    leftMathCol->setSpacing(1);
    m_lblMathContext = new QLabel(QStringLiteral("📍 Nivel principal"), mathPage);
    m_lblMathContext->setStyleSheet(QStringLiteral("color: #93c5fd; font-size: 9.5px; font-weight: 600;"));
    m_mathEdit = new QPlainTextEdit(mathPage);
    m_mathEdit->setObjectName(QStringLiteral("tbCellMathEdit"));
    QFont mono(QStringLiteral("DejaVu Sans Mono"));
    mono.setPointSize(9);
    m_mathEdit->setFont(mono);
    m_mathEdit->setPlaceholderText(QStringLiteral("Fórmula LaTeX de la celda (usa ⊞ Plant. o θ Símb.)…"));
    m_mathEdit->installEventFilter(this);
    leftMathCol->addWidget(m_lblMathContext);
    leftMathCol->addWidget(m_mathEdit, 1);

    m_mathPreview = new MathPreviewWidget(mathPage);
    m_mathPreview->setObjectName(QStringLiteral("tbCellMathPreview"));
    m_mathPreview->setFixedHeight(52);
    m_mathPreview->setMinimumWidth(260);
    mpLay->addLayout(leftMathCol, 1);
    mpLay->addWidget(m_mathPreview, 1);
    m_editorStack->addWidget(mathPage);
    root->addWidget(m_editorStack);

    // ------------------------------------------------------------------------
    // Optional collapsible handwriting pad
    // ------------------------------------------------------------------------
    m_inkCard = new QFrame(this);
    m_inkCard->setStyleSheet(QStringLiteral("QFrame { background: #1a212e; border: 1px solid #303a4f; border-radius: 5px; }"));
    auto* inkLay = new QVBoxLayout(m_inkCard);
    inkLay->setContentsMargins(6, 3, 6, 4);
    inkLay->setSpacing(2);
    auto* inkHdr = new QHBoxLayout();
    m_lblInkHint = new QLabel(QStringLiteral("Escribe a mano para insertar en la celda activa:"), m_inkCard);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 10px; border: none;"));
    auto* btnRec = new QPushButton(QStringLiteral("Pasar a celda"), m_inkCard);
    btnRec->setFocusPolicy(Qt::NoFocus);
    btnRec->setStyleSheet(QStringLiteral("QPushButton { background: #1d4ed8; color: #ffffff; border: none; font-weight: bold; }"));
    auto* btnEraseInk = new QToolButton(m_inkCard);
    btnEraseInk->setObjectName(QStringLiteral("btnTableInkEraser"));
    btnEraseInk->setText(QStringLiteral("Borrador"));
    btnEraseInk->setCheckable(true);
    btnEraseInk->setFocusPolicy(Qt::NoFocus);
    btnEraseInk->setToolTip(QStringLiteral("Activar borrador en esta área (también puedes mantener el botón borrador del lápiz Huion o clic derecho)."));
    btnEraseInk->setStyleSheet(QStringLiteral(
        "QToolButton:checked { background: #7f1d1d; color: #fecaca; border: 1px solid #ef4444; font-weight: bold; }"));
    auto* btnClrInk = new QPushButton(QStringLiteral("Limpiar"), m_inkCard);
    btnClrInk->setFocusPolicy(Qt::NoFocus);
    btnClrInk->setToolTip(QStringLiteral("Limpiar todo el trazo de esta área"));
    inkHdr->addWidget(m_lblInkHint, 1);
    inkHdr->addWidget(btnRec);
    inkHdr->addWidget(btnEraseInk);
    inkHdr->addWidget(btnClrInk);
    m_inkPad = new MiniInkPadWidget(m_inkCard);
    m_inkPad->setMinimumHeight(76);
    m_inkPad->setMaximumHeight(92);
    connect(btnEraseInk, &QToolButton::toggled, m_inkPad, &MiniInkPadWidget::setEraserMode);
    connect(m_inkPad, &MiniInkPadWidget::eraserModeChanged, btnEraseInk, &QToolButton::setChecked);
    inkLay->addLayout(inkHdr);
    inkLay->addWidget(m_inkPad);
    m_inkCard->setVisible(true);
    root->addWidget(m_inkCard);

    // ------------------------------------------------------------------------
    // Connections
    // ------------------------------------------------------------------------
    connect(btnRowMinus, &QPushButton::clicked, this, [this]() { removeRow(m_table.rows - 1); });
    connect(btnRowPlus, &QPushButton::clicked, this, [this]() { addRow(-1); });
    connect(btnColMinus, &QPushButton::clicked, this, [this]() { removeColumn(m_table.cols - 1); });
    connect(btnColPlus, &QPushButton::clicked, this, [this]() { addColumn(-1); });

    connect(btnNavL, &QPushButton::clicked, this, [this]() { moveCellBy(0, -1); });
    connect(btnNavR, &QPushButton::clicked, this, [this]() { moveCellBy(0, 1); });
    connect(btnNavU, &QPushButton::clicked, this, [this]() { moveCellBy(-1, 0); });
    connect(btnNavD, &QPushButton::clicked, this, [this]() { moveCellBy(1, 0); });

    connect(m_btnModeText, &QToolButton::clicked, this, [this]() { setActiveCellKind(TableCellKind::Text); });
    connect(m_btnModeMath, &QToolButton::clicked, this, [this]() { setActiveCellKind(TableCellKind::Math); });

    connect(m_chkHeader, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loadingCell) return;
        m_table.headerRow = on;
        m_userModified = true;
        emitTableChanged();
    });
    connect(m_chkBorders, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loadingCell) return;
        m_table.showOuterBorder = on;
        m_table.showInnerGrid = on;
        m_userModified = true;
        emitTableChanged();
    });
    connect(m_chkZebra, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loadingCell) return;
        m_table.zebraRows = on;
        m_userModified = true;
        emitTableChanged();
    });

    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        const double pt = m_cmbFontSize->currentData().toDouble();
        if (pt > 0.0) {
            m_fontSizePt = pt;
            m_table.fontSize = pt;
            if (!m_loadingCell) m_userModified = true;
            emit fontSizeChanged(pt);
            emitTableChanged();
        }
    });

    connect(btnCorrect, &QPushButton::clicked, this, &TableBuilderBar::onCorrectTextCell);
    connect(btnMErase, &QPushButton::clicked, this, [this]() {
        if (mathnav::eraseBlockOrSelection(m_mathEdit)) updateMathPreview();
    });
    connect(btnMExit, &QPushButton::clicked, this, [this]() {
        if (mathnav::exitCurrentBlock(m_mathEdit)) updateMathPreview();
    });
    connect(btnMPrev, &QPushButton::clicked, this, [this]() {
        if (!mathnav::selectNextSlot(m_mathEdit, true)) moveCellSequential(true);
        else updateMathPreview();
    });
    connect(btnMNext, &QPushButton::clicked, this, [this]() {
        if (!mathnav::selectNextSlot(m_mathEdit, false)) moveCellSequential(false);
        else updateMathPreview();
    });
    connect(btnMParens, &QPushButton::clicked, this, [this]() {
        mathnav::wrapSelectionOrAllInDelimiters(m_mathEdit, QStringLiteral("\\left("), QStringLiteral("\\right)"));
        updateMathPreview();
    });

    connect(m_btnTemplates, &QToolButton::clicked, this, [this]() {
        if (m_templatesDrawer) emit drawerToggleRequested(m_templatesDrawer, QStringLiteral("Plantillas y Vectores"));
    });
    connect(m_btnMathSymbols, &QToolButton::clicked, this, [this]() {
        if (m_mathSymbolsDrawer) emit drawerToggleRequested(m_mathSymbolsDrawer, QStringLiteral("Símbolos Matemáticos"));
    });
    connect(m_btnTextSymbols, &QToolButton::clicked, this, [this]() {
        if (m_textSymbolsDrawer) emit drawerToggleRequested(m_textSymbolsDrawer, QStringLiteral("Símbolos y Signos"));
    });
    connect(m_btnInkToggle, &QToolButton::toggled, this, &TableBuilderBar::setInkPadVisible);
    connect(btnRec, &QPushButton::clicked, this, &TableBuilderBar::onRecognizeInkClicked);
    connect(btnClrInk, &QPushButton::clicked, m_inkPad, &MiniInkPadWidget::clear);

    connect(m_textEdit, &QTextEdit::textChanged, this, [this]() {
        if (m_loadingCell) return;
        flushActiveEditorToCell();
        emitTableChanged();
    });
    connect(m_textEdit, &QTextEdit::cursorPositionChanged, this, &TableBuilderBar::syncBoldButtonState);
    connect(m_textEdit, &QTextEdit::selectionChanged, this, &TableBuilderBar::syncBoldButtonState);
    connect(m_mathEdit, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_loadingCell) return;
        flushActiveEditorToCell();
        updateMathPreview();
        emitTableChanged();
    });
    connect(m_mathEdit, &QPlainTextEdit::cursorPositionChanged, this, [this]() {
        updateMathPreview();
        syncBoldButtonState();
    });
    connect(m_mathEdit, &QPlainTextEdit::selectionChanged, this, &TableBuilderBar::syncBoldButtonState);
    connect(m_mathPreview, &MathPreviewWidget::targetClicked, this,
            [this](int cs, int ce, bool isSlot, bool rightEdge) {
                const QString clean = mathnav::cleanResultLatex(m_mathEdit);
                mathnav::jumpCursorFromPreviewHit(m_mathEdit, clean, cs, ce, isSlot, rightEdge);
                updateMathPreview();
            });
    connect(m_mathPreview, &MathPreviewWidget::rangeSelected, this,
            [this](int cs, int ce) {
                const QString clean = mathnav::cleanResultLatex(m_mathEdit);
                mathnav::selectRangeInPreviewCoords(m_mathEdit, clean, cs, ce);
                updateMathPreview();
            });
    connect(m_mathPreview, &MathPreviewWidget::groupDoubleClicked, this,
            [this](int cs, int ce) {
                const QString clean = mathnav::cleanResultLatex(m_mathEdit);
                mathnav::selectEnclosingGroupAt(m_mathEdit, clean, cs, ce);
                updateMathPreview();
            });

    connect(m_btnCommitNew, &QPushButton::clicked, this, &TableBuilderBar::commitAndNewRequested);
    connect(m_btnAccept, &QPushButton::clicked, this, &TableBuilderBar::acceptRequested);
    connect(btnCancel, &QPushButton::clicked, this, &TableBuilderBar::cancelRequested);

    updateActiveTextColorChip();
}

void TableBuilderBar::beginSession(const TableItem& initialTable, bool editMode, int startRow, int startCol) {
    m_table = initialTable;
    TableRenderer::ensureGridShape(m_table);
    m_editMode = editMode;
    m_userModified = editMode;
    m_activeRow = std::clamp(startRow, 0, m_table.rows - 1);
    m_activeCol = std::clamp(startCol, 0, m_table.cols - 1);
    m_fontSizePt = std::clamp(m_table.fontSize > 0.0 ? m_table.fontSize : 12.0, 7.0, 32.0);
    m_activeTextColor = m_table.textColor.isValid() ? m_table.textColor : QColor(18, 22, 32);

    if (m_btnCommitNew) m_btnCommitNew->setVisible(!editMode);
    if (m_btnAccept) m_btnAccept->setText(editMode ? QStringLiteral("Guardar cambios") : QStringLiteral("Insertar tabla"));
    if (m_inkPad) m_inkPad->clear();

    syncStyleControlsFromTable();
    syncRowColLabels();
    updateActiveTextColorChip();
    loadActiveCellIntoEditor(true);
    emitTableChanged();
}

void TableBuilderBar::setPositionPage(const QPointF& posPage) {
    m_table.pos = posPage;
}

TableItem TableBuilderBar::resultTable() const {
    TableItem copy = m_table;
    TableRenderer::ensureGridShape(copy);
    if (m_activeRow >= 0 && m_activeRow < copy.rows && m_activeCol >= 0 && m_activeCol < copy.cols) {
        TableCell& cell = TableRenderer::cellAt(copy, m_activeRow, m_activeCol);
        if (cell.kind == TableCellKind::Math && m_mathEdit) {
            cell.text = mathnav::cleanResultLatex(m_mathEdit);
        } else if (cell.kind == TableCellKind::Text && m_textEdit) {
            QString full;
            QVector<TextColorSpan> spans;
            QVector<TextRange> bolds;
            QTextDocument* doc = m_textEdit->document();
            for (QTextBlock blk = doc->begin(); blk.isValid(); blk = blk.next()) {
                if (blk != doc->begin()) full += QLatin1Char('\n');
                for (auto it = blk.begin(); !it.atEnd(); ++it) {
                    const QTextFragment frag = it.fragment();
                    if (!frag.isValid()) continue;
                    const QString t = frag.text();
                    const QColor fc = readInkColorFromFormat(frag.charFormat(), copy.textColor);
                    const bool isBold = (frag.charFormat().fontWeight() >= QFont::Bold);
                    const int st = full.size();
                    full += t;
                    appendColorRunTable(spans, st, t.size(), fc);
                    if (isBold) appendRangeRunTable(bolds, st, t.size());
                }
            }
            cell.text = full;
            cell.boldSpans = std::move(bolds);
            cell.highlightSpans = clampHighlightSpans(cell.highlightSpans, full.size());
            bool multi = false;
            if (!spans.isEmpty()) {
                const QColor firstCol = spans.first().color;
                for (const auto& sp : spans) {
                    if (sp.color.rgb() != firstCol.rgb()) {
                        multi = true;
                        break;
                    }
                }
                cell.color = firstCol;
            }
            cell.colorSpans = multi ? spans : QVector<TextColorSpan>{};
        }
    }
    return copy;
}

bool TableBuilderBar::isModified() const {
    return m_userModified || TableRenderer::hasAnyContent(m_table);
}

TableCellKind TableBuilderBar::activeCellKind() const {
    return TableRenderer::cellAt(m_table, m_activeRow, m_activeCol).kind;
}

void TableBuilderBar::selectCell(int row, int col, bool focusEditor) {
    flushActiveEditorToCell();
    TableRenderer::ensureGridShape(m_table);
    m_activeRow = std::clamp(row, 0, m_table.rows - 1);
    m_activeCol = std::clamp(col, 0, m_table.cols - 1);
    loadActiveCellIntoEditor(focusEditor);
    emitTableChanged();
}

void TableBuilderBar::setActiveCellKind(TableCellKind kind) {
    flushActiveEditorToCell();
    TableCell& cell = TableRenderer::cellAt(m_table, m_activeRow, m_activeCol);
    if (cell.kind == kind) {
        loadActiveCellIntoEditor(true);
        return;
    }
    cell.kind = kind;
    if (kind == TableCellKind::Math) {
        cell.colorSpans.clear();
        if (cell.hAlign == Qt::AlignLeft) {
            cell.hAlign = Qt::AlignHCenter;
        }
    }
    m_userModified = true;
    loadActiveCellIntoEditor(true);
    emitTableChanged();
}

void TableBuilderBar::moveCellBy(int dRow, int dCol) {
    selectCell(m_activeRow + dRow, m_activeCol + dCol, true);
}

void TableBuilderBar::moveCellSequential(bool backwards) {
    const int total = m_table.rows * m_table.cols;
    if (total <= 1) return;
    int idx = m_activeRow * m_table.cols + m_activeCol;
    idx = backwards ? std::max(0, idx - 1) : std::min(total - 1, idx + 1);
    selectCell(idx / m_table.cols, idx % m_table.cols, true);
}

void TableBuilderBar::addRow(int insertAt) {
    flushActiveEditorToCell();
    const int target = (insertAt < 0) ? m_table.rows : insertAt;
    TableRenderer::addRow(m_table, target);
    if (insertAt >= 0 && insertAt <= m_activeRow) {
        m_activeRow = std::min(m_table.rows - 1, m_activeRow + 1);
    }
    m_userModified = true;
    syncRowColLabels();
    loadActiveCellIntoEditor(true);
    emitTableChanged();
}

void TableBuilderBar::removeRow(int rowIdx) {
    if (m_table.rows <= 1) return;
    flushActiveEditorToCell();
    TableRenderer::removeRow(m_table, rowIdx);
    m_activeRow = std::clamp(m_activeRow, 0, m_table.rows - 1);
    m_userModified = true;
    syncRowColLabels();
    loadActiveCellIntoEditor(true);
    emitTableChanged();
}

void TableBuilderBar::addColumn(int insertAt) {
    flushActiveEditorToCell();
    const int target = (insertAt < 0) ? m_table.cols : insertAt;
    TableRenderer::addColumn(m_table, target);
    if (insertAt >= 0 && insertAt <= m_activeCol) {
        m_activeCol = std::min(m_table.cols - 1, m_activeCol + 1);
    }
    m_userModified = true;
    syncRowColLabels();
    loadActiveCellIntoEditor(true);
    emitTableChanged();
}

void TableBuilderBar::removeColumn(int colIdx) {
    if (m_table.cols <= 1) return;
    flushActiveEditorToCell();
    TableRenderer::removeColumn(m_table, colIdx);
    m_activeCol = std::clamp(m_activeCol, 0, m_table.cols - 1);
    m_userModified = true;
    syncRowColLabels();
    loadActiveCellIntoEditor(true);
    emitTableChanged();
}

void TableBuilderBar::selectFontSizePreset(double ptSize) {
    if (!m_cmbFontSize) return;
    int bestIdx = 0;
    double best = 1e9;
    for (int i = 0; i < m_cmbFontSize->count(); ++i) {
        const double d = std::abs(m_cmbFontSize->itemData(i).toDouble() - ptSize);
        if (d < best) {
            best = d;
            bestIdx = i;
        }
    }
    m_cmbFontSize->setCurrentIndex(bestIdx);
}

void TableBuilderBar::cycleFontSizeGroup(const QVector<double>& presetsPt) {
    if (presetsPt.isEmpty()) return;
    double next = presetsPt.first();
    for (int i = 0; i < presetsPt.size(); ++i) {
        if (std::abs(m_fontSizePt - presetsPt[i]) < 0.25) {
            next = presetsPt[(i + 1) % presetsPt.size()];
            break;
        }
    }
    selectFontSizePreset(next);
}

void TableBuilderBar::applyColor(const QColor& color) {
    if (!color.isValid()) return;
    if (activeCellKind() == TableCellKind::Math) {
        mathnav::applyPartColor(m_mathEdit, m_table.textColor, color);
        updateMathPreview();
        flushActiveEditorToCell();
        emitTableChanged();
    } else {
        applyTextColorToSelection(color);
        flushActiveEditorToCell();
        emitTableChanged();
    }
}

void TableBuilderBar::openColorGuideDialog() {
    QColor picked;
    if (execHarmonicColorPaletteDialog(this, m_activeTextColor, picked, nullptr, nullptr, &m_activeColorDlg)) {
        applyColor(picked);
    }
}

void TableBuilderBar::pasteIntoActiveCell() {
    if (activeCellKind() == TableCellKind::Math && m_mathEdit) {
        m_mathEdit->paste();
        m_mathEdit->setFocus();
    } else if (m_textEdit) {
        m_textEdit->paste();
        m_textEdit->setFocus();
    }
}

void TableBuilderBar::insertFormulaSnippet(const QString& snippet) {
    if (activeCellKind() != TableCellKind::Math) {
        setActiveCellKind(TableCellKind::Math);
    }
    mathnav::insertSnippet(m_mathEdit, snippet);
    updateMathPreview();
    flushActiveEditorToCell();
    emitTableChanged();
}

void TableBuilderBar::insertTextToken(const QString& token) {
    if (activeCellKind() == TableCellKind::Math) {
        insertFormulaSnippet(token);
        return;
    }
    if (!m_textEdit) return;
    QTextCharFormat fmt;
    fmt.setForeground(kEditorDisplayWhite);
    fmt.setProperty(kPropInkColor, m_activeTextColor);
    if (m_btnBold && m_btnBold->isChecked()) {
        fmt.setFontWeight(QFont::Bold);
    }
    QTextCursor c = m_textEdit->textCursor();
    c.insertText(token, fmt);
    m_textEdit->setTextCursor(c);
    m_textEdit->setFocus();
}

bool TableBuilderBar::isInkPadVisible() const {
    return m_inkCard && m_inkCard->isVisible();
}

void TableBuilderBar::setInkPadVisible(bool visible) {
    if (m_inkCard) m_inkCard->setVisible(visible);
    if (m_btnInkToggle && m_btnInkToggle->isChecked() != visible) {
        QSignalBlocker blk(m_btnInkToggle);
        m_btnInkToggle->setChecked(visible);
    }
    if (layout()) layout()->activate();
    updateGeometry();
    emit inkPadVisibilityChanged(visible);
}

void TableBuilderBar::restoreSessionCursor(int row, int col, int cursorPos, bool inkVisible) {
    selectCell(row, col, true);
    setInkPadVisible(inkVisible);
    if (activeCellKind() == TableCellKind::Math && m_mathEdit) {
        QTextCursor c = m_mathEdit->textCursor();
        c.setPosition(std::clamp(cursorPos, 0, static_cast<int>(m_mathEdit->toPlainText().size())));
        m_mathEdit->setTextCursor(c);
        updateMathPreview();
    } else if (m_textEdit) {
        QTextCursor c = m_textEdit->textCursor();
        c.setPosition(std::clamp(cursorPos, 0, static_cast<int>(m_textEdit->toPlainText().size())));
        m_textEdit->setTextCursor(c);
    }
}

int TableBuilderBar::activeCursorPosition() const {
    if (activeCellKind() == TableCellKind::Math && m_mathEdit) {
        return m_mathEdit->textCursor().position();
    }
    return m_textEdit ? m_textEdit->textCursor().position() : 0;
}

bool TableBuilderBar::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Escape) {
            emit cancelRequested();
            return true;
        }
        if (ke->key() == Qt::Key_B && (ke->modifiers() & Qt::ControlModifier)) {
            toggleBoldOnActiveCell();
            return true;
        }
        if (watched == m_textEdit) {
            if (ke->key() == Qt::Key_Tab) {
                moveCellSequential(false);
                return true;
            }
            if (ke->key() == Qt::Key_Backtab) {
                moveCellSequential(true);
                return true;
            }
        } else if (watched == m_mathEdit) {
            if (ke->key() == Qt::Key_Tab) {
                if (!mathnav::selectNextSlot(m_mathEdit, false)) {
                    moveCellSequential(false);
                } else {
                    updateMathPreview();
                }
                return true;
            }
            if (ke->key() == Qt::Key_Backtab) {
                if (!mathnav::selectNextSlot(m_mathEdit, true)) {
                    moveCellSequential(true);
                } else {
                    updateMathPreview();
                }
                return true;
            }
            if (ke->key() == Qt::Key_Right && (ke->modifiers() & Qt::AltModifier)) {
                if (mathnav::exitCurrentBlock(m_mathEdit)) {
                    updateMathPreview();
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void TableBuilderBar::onRecognizeInkClicked() {
    if (!m_inkPad || m_inkPad->strokes().isEmpty()) {
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Primero dibuja texto o una fórmula en el recuadro."));
        return;
    }
    const QVector<Stroke> strokes = m_inkPad->strokes();
    if (activeCellKind() == TableCellKind::Math) {
        QString recognized;
        if (m_mathRec && m_mathRec->isReady()) {
            const auto maths = m_mathRec->recognizeStrokes(strokes, m_hwRec);
            if (!maths.isEmpty()) {
                QStringList chunks;
                for (const auto& rm : maths) {
                    const QString n = MathLayout::normalizeLatex(rm.latex).trimmed();
                    if (!n.isEmpty()) chunks << n;
                }
                recognized = chunks.join(QLatin1Char(' '));
            }
        }
        if (recognized.isEmpty() && m_hwRec && m_hwRec->isReady()) {
            float conf = 0.0f;
            recognized = m_hwRec->recognizeSingleLine(strokes, &conf).trimmed();
        }
        if (recognized.isEmpty()) {
            if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("No se pudo reconocer el trazo."));
            return;
        }
        insertFormulaSnippet(recognized);
        m_inkPad->clear();
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Insertado: \"%1\"").arg(recognized));
    } else {
        if (!m_hwRec || !m_hwRec->isReady()) {
            if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Reconocimiento no disponible."));
            return;
        }
        float conf = 0.0f;
        QString text = m_hwRec->recognizeSingleLine(strokes, &conf).trimmed();
        if (text.isEmpty()) {
            if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("No se pudo reconocer el trazo."));
            return;
        }
        if (m_hwRec->isSpellCheckEnabled()) {
            const SpellCorrector& sc = m_hwRec->spellCorrector();
            text = sc.correctLine(SpellCorrector::normalizePunctuationSpacing(text));
        }
        insertTextToken(m_textEdit->toPlainText().isEmpty() ? text : (QLatin1Char(' ') + text));
        m_inkPad->clear();
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Insertado: \"%1\"").arg(text));
    }
}

void TableBuilderBar::updateMathPreview() {
    if (!m_mathEdit || !m_mathPreview) return;
    const QString raw = m_mathEdit->toPlainText();
    const QTextCursor cur = m_mathEdit->textCursor();
    if (m_lblMathContext) {
        m_lblMathContext->setText(mathnav::describeCursorLocation(raw, cur.selectionStart(), cur.selectionEnd()));
    }
    const QString withCursor = mathnav::buildPreviewWithVisualCursor(raw, cur.selectionStart(), cur.selectionEnd());
    const QString clean = mathnav::cleanResultLatex(m_mathEdit);
    MathItem prevItem;
    prevItem.latex = withCursor;
    prevItem.color = m_table.textColor;
    prevItem.fontSize = m_fontSizePt;
    prevItem.fontFamily = m_table.fontFamily;
    MathItem cleanItem = prevItem;
    cleanItem.latex = clean;
    m_mathPreview->setPreviewItem(prevItem);
    const int selCs = cur.hasSelection() ? mathnav::mapCleanPosToRawPos(clean, raw, cur.selectionStart()) : -1;
    const int selCe = cur.hasSelection() ? mathnav::mapCleanPosToRawPos(clean, raw, cur.selectionEnd()) : -1;
    m_mathPreview->setInteractiveSelectionState(true, cleanItem, selCs, selCe);
}

void TableBuilderBar::flushActiveEditorToCell() {
    if (m_loadingCell) return;
    TableRenderer::ensureGridShape(m_table);
    TableCell& cell = TableRenderer::cellAt(m_table, m_activeRow, m_activeCol);
    if (cell.kind == TableCellKind::Math && m_mathEdit) {
        cell.text = m_mathEdit->toPlainText();
        cell.colorSpans.clear();
    } else if (cell.kind == TableCellKind::Text && m_textEdit) {
        QString full;
        QVector<TextColorSpan> spans;
        QVector<TextRange> bolds;
        QTextDocument* doc = m_textEdit->document();
        for (QTextBlock blk = doc->begin(); blk.isValid(); blk = blk.next()) {
            if (blk != doc->begin()) full += QLatin1Char('\n');
            for (auto it = blk.begin(); !it.atEnd(); ++it) {
                const QTextFragment frag = it.fragment();
                if (!frag.isValid()) continue;
                const QString t = frag.text();
                const QColor fc = readInkColorFromFormat(frag.charFormat(), m_table.textColor);
                const bool isBold = (frag.charFormat().fontWeight() >= QFont::Bold);
                const int st = full.size();
                full += t;
                appendColorRunTable(spans, st, t.size(), fc);
                if (isBold) appendRangeRunTable(bolds, st, t.size());
            }
        }
        cell.text = full;
        cell.boldSpans = std::move(bolds);
        cell.highlightSpans = clampHighlightSpans(cell.highlightSpans, full.size());
        bool multi = false;
        if (!spans.isEmpty()) {
            const QColor firstCol = spans.first().color;
            for (const auto& sp : spans) {
                if (sp.color.rgb() != firstCol.rgb()) {
                    multi = true;
                    break;
                }
            }
            cell.color = firstCol;
        }
        cell.colorSpans = multi ? spans : QVector<TextColorSpan>{};
    }
}

void TableBuilderBar::loadActiveCellIntoEditor(bool focusEditor) {
    m_loadingCell = true;
    TableRenderer::ensureGridShape(m_table);
    const TableCell& cell = TableRenderer::cellAt(m_table, m_activeRow, m_activeCol);
    const bool isMath = (cell.kind == TableCellKind::Math);

    if (m_lblCellBadge) {
        m_lblCellBadge->setText(QStringLiteral("F%1·C%2").arg(m_activeRow + 1).arg(m_activeCol + 1));
    }
    if (m_btnModeText && m_btnModeMath) {
        const QSignalBlocker b1(m_btnModeText), b2(m_btnModeMath);
        m_btnModeText->setChecked(!isMath);
        m_btnModeMath->setChecked(isMath);
    }
    if (m_textToolsHost) m_textToolsHost->setVisible(!isMath);
    if (m_mathToolsHost) m_mathToolsHost->setVisible(isMath);
    if (m_editorStack) m_editorStack->setCurrentIndex(isMath ? 1 : 0);

    if (isMath && m_mathEdit) {
        const QSignalBlocker blk(m_mathEdit);
        m_mathEdit->setPlainText(cell.text);
        QTextCursor c = m_mathEdit->textCursor();
        c.movePosition(QTextCursor::End);
        m_mathEdit->setTextCursor(c);
        updateMathPreview();
        if (focusEditor) m_mathEdit->setFocus();
    } else if (m_textEdit) {
        const QSignalBlocker blk(m_textEdit);
        m_textEdit->clear();
        QFont f(m_table.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : m_table.fontFamily);
        f.setPointSizeF(std::clamp(m_fontSizePt, 10.0, 15.0));
        m_textEdit->setFont(f);
        if (!cell.text.isEmpty()) {
            QTextCursor c(m_textEdit->document());
            QTextCharFormat baseFmt;
            // Always render editor text crisp white on the dark #0f141c editor box; keep real ink color in kPropInkColor.
            baseFmt.setForeground(kEditorDisplayWhite);
            baseFmt.setProperty(kPropInkColor, cell.color.isValid() ? cell.color : m_table.textColor);
            baseFmt.setFontWeight(QFont::Normal);
            c.insertText(cell.text, baseFmt);
            const int len = cell.text.size();
            for (const auto& sp : cell.colorSpans) {
                if (sp.start < 0 || sp.start >= len || sp.length <= 0 || !sp.color.isValid()) continue;
                c.setPosition(sp.start);
                c.setPosition(std::min(len, sp.start + sp.length), QTextCursor::KeepAnchor);
                QTextCharFormat fmt;
                fmt.setForeground(kEditorDisplayWhite);
                fmt.setProperty(kPropInkColor, sp.color);
                c.mergeCharFormat(fmt);
            }
            for (const auto& br : cell.boldSpans) {
                if (br.start < 0 || br.start >= len || br.length <= 0) continue;
                c.setPosition(br.start);
                c.setPosition(std::min(len, br.start + br.length), QTextCursor::KeepAnchor);
                QTextCharFormat fmt;
                fmt.setFontWeight(QFont::Bold);
                c.mergeCharFormat(fmt);
            }
            c.movePosition(QTextCursor::End);
            m_textEdit->setTextCursor(c);
        } else {
            QTextCharFormat fmt;
            fmt.setForeground(kEditorDisplayWhite);
            fmt.setProperty(kPropInkColor, m_activeTextColor);
            fmt.setFontWeight(QFont::Normal);
            m_textEdit->mergeCurrentCharFormat(fmt);
        }
        if (focusEditor) m_textEdit->setFocus();
    }
    syncBoldButtonState();
    m_loadingCell = false;
}

void TableBuilderBar::syncStyleControlsFromTable() {
    m_loadingCell = true;
    if (m_chkHeader) m_chkHeader->setChecked(m_table.headerRow);
    if (m_chkBorders) m_chkBorders->setChecked(m_table.showOuterBorder || m_table.showInnerGrid);
    if (m_chkZebra) m_chkZebra->setChecked(m_table.zebraRows);
    if (m_cmbFontSize) populateTableSizeCombo(m_cmbFontSize, m_fontSizePt);
    m_loadingCell = false;
}

void TableBuilderBar::syncRowColLabels() {
    if (m_lblRowCount) m_lblRowCount->setText(QString::number(m_table.rows));
    if (m_lblColCount) m_lblColCount->setText(QString::number(m_table.cols));
}

void TableBuilderBar::emitTableChanged() {
    emit activeTableChanged(resultTable(), m_activeRow, m_activeCol, isModified());
}

void TableBuilderBar::setActiveCellAlignment(Qt::AlignmentFlag align) {
    flushActiveEditorToCell();
    TableRenderer::cellAt(m_table, m_activeRow, m_activeCol).hAlign = static_cast<int>(align);
    m_userModified = true;
    emitTableChanged();
}

void TableBuilderBar::applyTextColorToSelection(const QColor& color) {
    m_activeTextColor = color;
    updateActiveTextColorChip();
    if (!m_textEdit) return;
    QTextCursor c = m_textEdit->textCursor();
    QTextCharFormat fmt;
    // Keep dark-box text readable in white regardless of selected ink color.
    fmt.setForeground(kEditorDisplayWhite);
    fmt.setProperty(kPropInkColor, color);
    if (c.hasSelection()) {
        c.mergeCharFormat(fmt);
    }
    m_textEdit->mergeCurrentCharFormat(fmt);
    m_textEdit->setFocus();
}

void TableBuilderBar::toggleBoldOnActiveCell() {
    if (activeCellKind() == TableCellKind::Math) {
        mathnav::toggleBoldOnSelectionOrCursor(m_mathEdit);
        updateMathPreview();
        flushActiveEditorToCell();
        syncBoldButtonState();
        emitTableChanged();
        return;
    }
    if (!m_textEdit) return;
    QTextCursor c = m_textEdit->textCursor();
    const bool curBold = (c.charFormat().fontWeight() >= QFont::Bold);
    const bool nextBold = !curBold;
    QTextCharFormat fmt;
    fmt.setFontWeight(nextBold ? QFont::Bold : QFont::Normal);
    if (c.hasSelection()) {
        c.mergeCharFormat(fmt);
        m_textEdit->setTextCursor(c);
    } else {
        m_textEdit->mergeCurrentCharFormat(fmt);
    }
    syncBoldButtonState();
    flushActiveEditorToCell();
    emitTableChanged();
    m_textEdit->setFocus();
}

void TableBuilderBar::syncBoldButtonState() {
    if (!m_btnBold) return;
    bool isBold = false;
    if (activeCellKind() == TableCellKind::Math && m_mathEdit) {
        const QTextCursor cur = m_mathEdit->textCursor();
        isBold = mathnav::describeCursorLocation(m_mathEdit->toPlainText(), cur.selectionStart(), cur.selectionEnd())
                     .contains(QStringLiteral("En negrilla"));
    } else if (m_textEdit) {
        isBold = (m_textEdit->textCursor().charFormat().fontWeight() >= QFont::Bold);
    }
    QSignalBlocker blk(m_btnBold);
    m_btnBold->setChecked(isBold);
}

void TableBuilderBar::updateActiveTextColorChip() {
    if (!m_lblActiveColorChip) return;
    m_lblActiveColorChip->setStyleSheet(
        QStringLiteral("QLabel { background: %1; border: 1px solid #cbd5e1; border-radius: 3px; }")
            .arg(m_activeTextColor.name()));
}

void TableBuilderBar::onCorrectTextCell() {
    if (!m_textEdit || !m_hwRec || !m_hwRec->isSpellCheckEnabled()) return;
    const QString cur = m_textEdit->toPlainText();
    if (cur.trimmed().isEmpty()) return;
    const SpellCorrector& sc = m_hwRec->spellCorrector();
    QStringList fixedLines;
    for (const QString& ln : cur.split(QLatin1Char('\n'))) {
        QString fixed = SpellCorrector::normalizePunctuationSpacing(ln);
        fixed = sc.correctLine(fixed);
        fixed = sc.normalizeMidSentenceCase(fixed);
        fixedLines << fixed;
    }
    const QString fixed = fixedLines.join(QLatin1Char('\n'));
    if (fixed != cur) {
        QSignalBlocker blk(m_textEdit);
        m_textEdit->setPlainText(fixed);
        QTextCursor c(m_textEdit->document());
        c.select(QTextCursor::Document);
        QTextCharFormat fmt;
        fmt.setForeground(kEditorDisplayWhite);
        fmt.setProperty(kPropInkColor, m_activeTextColor);
        c.mergeCharFormat(fmt);
        c.movePosition(QTextCursor::End);
        m_textEdit->setTextCursor(c);
        flushActiveEditorToCell();
        emitTableChanged();
    }
}

}  // namespace judanotes
