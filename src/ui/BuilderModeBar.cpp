#include "ui/BuilderModeBar.h"

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "model/MathLayout.h"
#include "model/PlaneRenderer.h"
#include "ui/ColorPaletteDialog.h"
#include "ui/IconHelper.h"
#include "ui/MathBlockNav.h"
#include "ui/MathEditorWidgets.h"
#include "ui/MathTemplateDialog.h"
#include "ui/StylusPopupHelper.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSyntaxHighlighter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextFragment>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <memory>

namespace judanotes {

namespace {

const QList<QPair<QString, double>>& builderSizePresets() {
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

QString barStyleSheet() {
    return QStringLiteral(
        "QWidget#formulaBuilderBar, QWidget#textBuilderBar, QWidget#planeBuilderBar {"
        "  background: #141923; border-top: 2px solid #2d6cdf; color: #f1f5f9;"
        "}"
        "QLabel { color: #e2e8f0; background: transparent; border: none; font-size: 11px; }"
        "QComboBox, QSpinBox, QDoubleSpinBox, QLineEdit, QPlainTextEdit {"
        "  background: #0f141c; color: #f8fafc; border: 1px solid #323c4e; border-radius: 4px; padding: 2px 5px; font-size: 11px;"
        "}"
        "QPushButton, QToolButton {"
        "  background: #222b3c; color: #e2e8f0; border: 1px solid #38455c; border-radius: 4px; padding: 2px 4px; font-size: 11px; min-height: 22px;"
        "}"
        "QPushButton:hover, QToolButton:hover { background: #2d394f; border-color: #60a5fa; }"
        "QToolButton:checked { background: #1e40af; color: #ffffff; border-color: #60a5fa; }"
        "QPushButton#btnBuilderAccept { background: #2d6cdf; color: #ffffff; font-weight: bold; border: none; padding: 2px 9px; }"
        "QPushButton#btnBuilderAccept:hover { background: #3b7cf2; }"
        "QPushButton#btnBuilderCommit { background: #1e463a; color: #bbf7d0; border: 1px solid #22c55e; font-weight: 600; padding: 2px 6px; }"
        "QPushButton#btnBuilderCommit:hover { background: #26594a; }"
        "QPushButton#btnBuilderCancel { background: #2a2430; color: #fecaca; border: 1px solid #7f3a46; }"
        "QPushButton#btnBuilderCancel:hover { background: #3f2830; }"
        "QCheckBox { color: #f1f5f9; background: transparent; font-size: 11px; spacing: 3px; }"
        "QCheckBox::indicator { width: 13px; height: 13px; border-radius: 3px; border: 1px solid #64748b; background: #0f141c; }"
        "QCheckBox::indicator:checked { background: #3b82f6; border-color: #93c5fd; }");
}

QString drawerStyleSheet() {
    return QStringLiteral(
        "QWidget { background: #171c26; color: #f1f5f9; }"
        "QLabel { color: #e2e8f0; background: transparent; border: none; font-size: 10px; }"
        "QCheckBox { color: #f1f5f9; background: transparent; font-size: 10px; spacing: 3px; }"
        "QCheckBox::indicator { width: 12px; height: 12px; border-radius: 3px; border: 1px solid #64748b; background: #0f141c; }"
        "QCheckBox::indicator:checked { background: #3b82f6; border-color: #93c5fd; }"
        "QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QTableWidget {"
        "  background: #0f141c; color: #f8fafc; border: 1px solid #323c4e; border-radius: 3px; padding: 1px 4px; font-size: 10px;"
        "}"
        "QHeaderView::section { background: #1c222e; color: #94a3b8; border: none; padding: 2px; font-size: 9.5px; }"
        "QPushButton, QToolButton {"
        "  background: #232c3d; color: #e2e8f0; border: 1px solid #3a475f; border-radius: 3px; padding: 1px 4px; font-size: 10px; min-height: 18px;"
        "}"
        "QPushButton:hover, QToolButton:hover { background: #2e3b52; border-color: #60a5fa; }"
        "QTabWidget::pane { border: 1px solid #2e3748; border-radius: 4px; background: #1a202b; }"
        "QTabBar::tab { background: #141922; color: #94a3b8; padding: 2px 6px; border-radius: 3px; margin-right: 2px; font-size: 10px; }"
        "QTabBar::tab:selected { background: #23334d; color: #ffffff; font-weight: bold; }");
}

void populateSizeCombo(QComboBox* cmb, double initialPt) {
    const auto& presets = builderSizePresets();
    cmb->clear();
    int best = 2;
    double bestDiff = 1e9;
    for (int i = 0; i < presets.size(); ++i) {
        cmb->addItem(presets[i].first, presets[i].second);
        const double d = std::abs(presets[i].second - initialPt);
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    cmb->setCurrentIndex(best);
}

double selectSizeInCombo(QComboBox* cmb, double ptSize) {
    if (!cmb || cmb->count() == 0) {
        return ptSize;
    }
    int best = 0;
    double bestDiff = 1e9;
    for (int i = 0; i < cmb->count(); ++i) {
        const double d = std::abs(cmb->itemData(i).toDouble() - ptSize);
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    cmb->setCurrentIndex(best);
    return cmb->itemData(best).toDouble();
}

void cycleComboPresets(QComboBox* cmb, const QVector<double>& groupPt) {
    if (!cmb || groupPt.isEmpty()) {
        return;
    }
    const double cur = cmb->currentData().toDouble();
    int curIdx = -1;
    for (int i = 0; i < groupPt.size(); ++i) {
        if (std::abs(groupPt[i] - cur) < 0.25) {
            curIdx = i;
            break;
        }
    }
    const double next = groupPt[(curIdx + 1) % groupPt.size()];
    selectSizeInCombo(cmb, next);
}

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

void appendRangeRun(QVector<TextRange>& ranges, int start, int length) {
    if (length <= 0) {
        return;
    }
    if (!ranges.isEmpty() && ranges.last().start + ranges.last().length == start) {
        ranges.last().length += length;
    } else {
        ranges.push_back({start, length});
    }
}

QWidget* makeSearchableSymbolsWidget(QWidget* owner,
                                     bool insertAsLatex,
                                     const std::function<void(const QString&)>& onInsert,
                                     const QString& objNamePrefix) {
    auto* panel = new QWidget(owner);
    panel->setObjectName(objNamePrefix + QStringLiteral("SymbolsPanel"));
    panel->setStyleSheet(drawerStyleSheet());
    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(3, 3, 3, 3);
    lay->setSpacing(2);

    auto* filterEdit = new QLineEdit(panel);
    filterEdit->setObjectName(objNamePrefix + QStringLiteral("SymbolFilter"));
    filterEdit->setPlaceholderText(QStringLiteral("Filtrar símbolo…"));
    filterEdit->setClearButtonEnabled(true);
    lay->addWidget(filterEdit);

    auto* scroll = new QScrollArea(panel);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumHeight(80);
    scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);

    auto* container = new QWidget();
    auto* cLay = new QVBoxLayout(container);
    cLay->setContentsMargins(0, 0, 2, 0);
    cLay->setSpacing(2);

    auto compactSymLabel = [](const QString& rawLabel) -> QString {
        QString s = rawLabel.simplified();
        const int p = s.indexOf(QLatin1Char('('));
        if (p > 1) s = s.left(p).trimmed();
        s.replace(QStringLiteral("Aproximadamente igual"), QStringLiteral("Aprox. igual"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Aproximadamente"), QStringLiteral("Aprox."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Composición de funciones"), QStringLiteral("Comp. func."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Composición de"), QStringLiteral("Comp."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Producto punto"), QStringLiteral("Prod. punto"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Producto cruz"), QStringLiteral("Prod. cruz"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Llave puntuda"), QStringLiteral("Puntuda"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Menor o igual que"), QStringLiteral("Menor/igual"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Mayor o igual que"), QStringLiteral("Mayor/igual"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Menor o igual"), QStringLiteral("Menor/igual"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Mayor o igual"), QStringLiteral("Mayor/igual"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Mucho menor que"), QStringLiteral("Mucho menor"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Mucho mayor que"), QStringLiteral("Mucho mayor"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Idéntico / Congruente"), QStringLiteral("Idéntico"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Proporcional a"), QStringLiteral("Proporc."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Delta minúscula"), QStringLiteral("Delta min."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Sigma minúscula"), QStringLiteral("Sigma min."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Omega minúscula"), QStringLiteral("Omega min."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Delta mayúscula"), QStringLiteral("Delta may."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Sigma mayúscula"), QStringLiteral("Sigma may."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Omega mayúscula"), QStringLiteral("Omega may."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Theta mayúscula"), QStringLiteral("Theta may."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Phi mayúscula"), QStringLiteral("Phi may."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Flujo eléctrico"), QStringLiteral("Flujo eléctr."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Grado sexagesimal"), QStringLiteral("Grado"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Símbolo de ángulo"), QStringLiteral("Ángulo"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Perpendicular"), QStringLiteral("Perp."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Más o menos"), QStringLiteral("Más/menos"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Menos o más"), QStringLiteral("Menos/más"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Distinto de"), QStringLiteral("Distinto"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Derivada parcial"), QStringLiteral("Parcial"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Tiende a / Flecha simple"), QStringLiteral("Tiende a"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Entonces / Implica"), QStringLiteral("Implica"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("No pertenece a"), QStringLiteral("No pert."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("No pertenece"), QStringLiteral("No pert."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Pertenece a"), QStringLiteral("Pertenece"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Subconjunto propio"), QStringLiteral("Subconj. prop."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Subconjunto o igual"), QStringLiteral("Subconj./igual"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Subconjunto"), QStringLiteral("Subconj."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Unión de conjuntos"), QStringLiteral("Unión"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Intersección de conjuntos"), QStringLiteral("Intersección"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Intersección"), QStringLiteral("Intersec."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Equivalente"), QStringLiteral("Equiv."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Implicación"), QStringLiteral("Implica"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Conjunto vacío"), QStringLiteral("Vacío"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Números reales"), QStringLiteral("Reales"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Números enteros"), QStringLiteral("Enteros"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Números naturales"), QStringLiteral("Naturales"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Números complejos"), QStringLiteral("Complejos"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Números racionales"), QStringLiteral("Racionales"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Doble flecha"), QStringLiteral("Dob. flecha"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Flecha derecha"), QStringLiteral("Flecha der."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Flecha izquierda"), QStringLiteral("Flecha izq."), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Si y solo si"), QStringLiteral("Sii"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Para todo"), QStringLiteral("Para todo"), Qt::CaseInsensitive);
        s.replace(QStringLiteral("Por lo tanto"), QStringLiteral("Por tanto"), Qt::CaseInsensitive);
        return s.trimmed();
    };

    struct Entry { QToolButton* btn = nullptr; QString blob; };
    struct Cat { QLabel* header = nullptr; QVector<Entry> entries; };
    auto cats = std::make_shared<QVector<Cat>>();

    for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
        auto* hdr = new QLabel(cat.title, container);
        hdr->setStyleSheet(QStringLiteral("color: #93c5fd; font-weight: bold; font-size: 9.5px; margin-top: 2px;"));
        cLay->addWidget(hdr);

        auto* grid = new QGridLayout();
        grid->setSpacing(2);
        Cat cu;
        cu.header = hdr;
        int col = 0;
        int row = 0;
        constexpr int kCols = 2;
        for (const auto& item : cat.items) {
            auto* b = new QToolButton(container);
            b->setFocusPolicy(Qt::NoFocus);
            b->setMinimumSize(0, 19);
            b->setFixedHeight(20);
            b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            b->setStyleSheet(QStringLiteral(
                "QToolButton { background: #232c3d; color: #e2e8f0; border: 1px solid #3a475f; "
                "border-radius: 3px; padding: 0px 3px; font-size: 10px; }"
                "QToolButton:hover { background: #2e3b52; border-color: #60a5fa; }"));
            const QString glyphTxt = item.glyph.isEmpty() ? item.latex : item.glyph;
            const QString shortDesc = compactSymLabel(item.label);
            QString txt = (!glyphTxt.isEmpty() && !shortDesc.startsWith(glyphTxt))
                              ? QStringLiteral("%1 %2").arg(glyphTxt, shortDesc)
                              : shortDesc;
            if (txt.size() > 16) txt = txt.left(15) + QStringLiteral("…");
            if (glyphTxt == QStringLiteral("Φ")) {
                // Render the classic serifed capital Phi from Coming Soon inside the drawer button
                // instead of the system sans-serif fallback glyph.
                QPixmap pm(32, 32);
                pm.setDevicePixelRatio(2.0);
                pm.fill(Qt::transparent);
                QPainter gp(&pm);
                gp.setRenderHint(QPainter::Antialiasing, true);
                gp.setRenderHint(QPainter::TextAntialiasing, true);
                QFont pf(QStringLiteral("Coming Soon"));
                pf.setPixelSize(13);
                gp.setFont(pf);
                gp.setPen(QColor(226, 232, 240));
                gp.drawText(QRect(0, 0, 16, 16), Qt::AlignCenter, QStringLiteral("Φ"));
                gp.end();
                b->setIcon(QIcon(pm));
                b->setIconSize(QSize(12, 12));
                b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                QString labelOnly = shortDesc;
                if (labelOnly.startsWith(glyphTxt)) labelOnly = labelOnly.mid(glyphTxt.size()).trimmed();
                if (labelOnly.size() > 14) labelOnly = labelOnly.left(13) + QStringLiteral("…");
                b->setText(labelOnly);
            } else {
                b->setText(txt);
            }
            b->setToolTip(insertAsLatex
                              ? QStringLiteral("%1\nLaTeX: %2").arg(item.label, item.latex)
                              : item.label);
            const QString tok = insertAsLatex ? (item.latex + QLatin1Char(' ')) : glyphTxt;
            QObject::connect(b, &QToolButton::clicked, panel, [onInsert, tok]() {
                onInsert(tok);
            });
            grid->addWidget(b, row, col);
            cu.entries.push_back({b, (item.label + QLatin1Char(' ') + glyphTxt + QLatin1Char(' ') + item.latex).toLower()});
            if (++col >= kCols) {
                col = 0;
                ++row;
            }
        }
        cLay->addLayout(grid);
        cats->push_back(std::move(cu));
    }
    cLay->addStretch(1);
    scroll->setWidget(container);
    lay->addWidget(scroll, 1);

    QObject::connect(filterEdit, &QLineEdit::textChanged, panel, [cats](const QString& q) {
        const QString needle = q.trimmed().toLower();
        for (const auto& cu : *cats) {
            int vis = 0;
            for (const auto& e : cu.entries) {
                const bool m = needle.isEmpty() || e.blob.contains(needle);
                e.btn->setVisible(m);
                if (m) ++vis;
            }
            cu.header->setVisible(vis > 0);
        }
    });
    return panel;
}

}  // namespace

// ============================================================================
// FormulaBuilderBar
// ============================================================================

FormulaBuilderBar::FormulaBuilderBar(HandwritingRecognizer* hwRec,
                                     MathRecognizer* mathRec,
                                     QWidget* parent)
    : QWidget(parent), m_hwRec(hwRec), m_mathRec(mathRec) {
    setObjectName(QStringLiteral("formulaBuilderBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(barStyleSheet());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(3);

    // Compact Bar Stylesheet (fits 1366x768 effortlessly even with left sidebar open!)
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(2);

    auto* badge = new QToolButton(this);
    badge->setIcon(loadToolbarIcon(QStringLiteral("mode-formula"), 15));
    badge->setIconSize(QSize(14, 14));
    badge->setText(QStringLiteral("Fórm."));
    badge->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    badge->setFocusPolicy(Qt::NoFocus);
    badge->setToolTip(QStringLiteral("Modo Constructor de Fórmulas en vivo"));
    badge->setStyleSheet(QStringLiteral(
        "QToolButton { background: #1e3a8a; color: #dbeafe; border: 1px solid #3b82f6; border-radius: 4px; "
        "padding: 1px 5px; font-weight: bold; font-size: 10.5px; }"));
    topRow->addWidget(badge);

    // Per-part colors
    const auto& palette = studyColorPalette();
    int inkIdx = 0;
    for (const auto& sp : palette) {
        if (sp.category != StudyColorCategory::Ink) continue;
        auto* btn = new QToolButton(this);
        btn->setObjectName(inkIdx == 0 ? QStringLiteral("fbColorBase") : QStringLiteral("fbColor_%1").arg(inkIdx));
        btn->setFixedSize(inkIdx == 0 ? 40 : 18, 20);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(QStringLiteral("%1 — %2").arg(sp.name, sp.roleHint));
        if (inkIdx == 0) {
            btn->setText(QStringLiteral("Negro"));
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; color: #f8fafc; border: 1px solid #cbd5e1; border-radius: 4px; font-size: 9.5px; padding: 0 2px; }")
                                   .arg(sp.color.name()));
        } else {
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 1px solid #cbd5e1; border-radius: 4px; padding: 0; }"
                "QToolButton:hover { border: 2px solid #ffffff; }")
                                   .arg(sp.color.name()));
        }
        const QColor targetCol = sp.color;
        connect(btn, &QToolButton::clicked, this, [this, targetCol]() { applyPartColor(targetCol); });
        topRow->addWidget(btn);
        ++inkIdx;
    }
    auto* btnGuide = new QPushButton(this);
    btnGuide->setIcon(loadToolbarIcon(QStringLiteral("palette"), 15));
    btnGuide->setIconSize(QSize(15, 15));
    btnGuide->setObjectName(QStringLiteral("btnFbColorGuide"));
    btnGuide->setToolTip(QStringLiteral("Guía / Paleta armónica (Botón 5 Huion)"));
    btnGuide->setFocusPolicy(Qt::NoFocus);
    btnGuide->setFixedWidth(26);
    connect(btnGuide, &QPushButton::clicked, this, &FormulaBuilderBar::openColorGuideDialog);
    topRow->addWidget(btnGuide);

    m_btnBold = new QToolButton(this);
    m_btnBold->setObjectName(QStringLiteral("btnFbBold"));
    m_btnBold->setText(QStringLiteral("N"));
    m_btnBold->setCheckable(true);
    m_btnBold->setFixedSize(22, 22);
    m_btnBold->setFocusPolicy(Qt::NoFocus);
    m_btnBold->setToolTip(QStringLiteral("Negrilla en selección o bloque (Ctrl+B)"));
    m_btnBold->setStyleSheet(QStringLiteral(
        "QToolButton { font-weight: 800; font-size: 11px; padding: 0; }"
        "QToolButton:checked { background: #1e40af; color: #ffffff; border-color: #60a5fa; }"));
    connect(m_btnBold, &QToolButton::clicked, this, [this]() {
        mathnav::toggleBoldOnSelectionOrCursor(m_latexEdit);
        updatePreview();
    });
    topRow->addWidget(m_btnBold);

    // Block navigation & edit controls (compact labels so everything fits on 1366px with sidebar open)
    m_btnUndo = new QPushButton(this);
    m_btnUndo->setIcon(loadToolbarIcon(QStringLiteral("undo"), 14));
    m_btnUndo->setIconSize(QSize(14, 14));
    m_btnUndo->setToolTip(QStringLiteral("Deshacer último cambio (Ctrl+Z)"));
    m_btnUndo->setFocusPolicy(Qt::NoFocus);
    m_btnUndo->setFixedWidth(26);
    m_btnUndo->setEnabled(false);

    auto* btnErase = new QPushButton(loadToolbarIcon(QStringLiteral("block-erase"), 14), QStringLiteral("Bloq."), this);
    btnErase->setIconSize(QSize(14, 14));
    btnErase->setObjectName(QStringLiteral("btnFbEraseBlock"));
    btnErase->setToolTip(QStringLiteral("Borrar selección o bloque anterior"));
    btnErase->setFocusPolicy(Qt::NoFocus);
    btnErase->setStyleSheet(QStringLiteral("QPushButton { background: #3b232a; color: #fecaca; border: 1px solid #ef4444; padding: 2px 5px; }"));

    auto* btnExit = new QPushButton(loadToolbarIcon(QStringLiteral("block-exit"), 14), QStringLiteral("Salir"), this);
    btnExit->setIconSize(QSize(14, 14));
    btnExit->setObjectName(QStringLiteral("btnFbExitBlock"));
    btnExit->setToolTip(QStringLiteral("Salir del bloque actual (Alt+→)"));
    btnExit->setFocusPolicy(Qt::NoFocus);
    btnExit->setStyleSheet(QStringLiteral("QPushButton { background: #24344d; color: #bae6fd; border: 1px solid #38bdf8; font-weight: 600; padding: 2px 5px; }"));

    auto* btnPrev = new QPushButton(loadToolbarIcon(QStringLiteral("nav-prev"), 13), QStringLiteral("Ant."), this);
    btnPrev->setIconSize(QSize(13, 13));
    btnPrev->setObjectName(QStringLiteral("btnFbPrevSlot"));
    btnPrev->setToolTip(QStringLiteral("Ir al término o hueco [ ] anterior (Shift+Tab)"));
    btnPrev->setFocusPolicy(Qt::NoFocus);

    auto* btnNext = new QPushButton(loadToolbarIcon(QStringLiteral("nav-next"), 13), QStringLiteral("Sig."), this);
    btnNext->setIconSize(QSize(13, 13));
    btnNext->setObjectName(QStringLiteral("btnFbNextSlot"));
    btnNext->setToolTip(QStringLiteral("Salir del subíndice/raíz a la línea central o pasar al siguiente término/hueco [ ] (Tab)"));
    btnNext->setFocusPolicy(Qt::NoFocus);

    auto* btnWrapP = new QPushButton(QStringLiteral("(…)"), this);
    btnWrapP->setToolTip(QStringLiteral("Envolver selección o fórmula en paréntesis"));
    btnWrapP->setFocusPolicy(Qt::NoFocus);

    auto* btnWrapA = new QPushButton(QStringLiteral("⟨…⟩"), this);
    btnWrapA->setToolTip(QStringLiteral("Envolver selección o fórmula en llaves puntudas"));
    btnWrapA->setFocusPolicy(Qt::NoFocus);

    auto* btnClear = new QPushButton(QStringLiteral("Limpiar"), this);
    btnClear->setFocusPolicy(Qt::NoFocus);

    topRow->addWidget(m_btnUndo);
    topRow->addWidget(btnErase);
    topRow->addWidget(btnExit);
    topRow->addWidget(btnPrev);
    topRow->addWidget(btnNext);
    topRow->addWidget(btnWrapP);
    topRow->addWidget(btnWrapA);
    topRow->addWidget(btnClear);

    // Floating / Pinnable drawer toggles
    m_btnTemplates = new QToolButton(this);
    m_btnTemplates->setObjectName(QStringLiteral("btnFbTemplatesDrawer"));
    m_btnTemplates->setIcon(loadToolbarIcon(QStringLiteral("templates"), 15));
    m_btnTemplates->setIconSize(QSize(14, 14));
    m_btnTemplates->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnTemplates->setText(QStringLiteral("Plant."));
    m_btnTemplates->setCheckable(true);
    m_btnTemplates->setFocusPolicy(Qt::NoFocus);
    m_btnTemplates->setToolTip(QStringLiteral("Abrir/cerrar panel lateral de fracciones, raíces, vectores, cálculo y matrices"));

    m_btnSymbols = new QToolButton(this);
    m_btnSymbols->setObjectName(QStringLiteral("btnFbSymbolsDrawer"));
    m_btnSymbols->setIcon(loadToolbarIcon(QStringLiteral("symbols"), 15));
    m_btnSymbols->setIconSize(QSize(14, 14));
    m_btnSymbols->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnSymbols->setText(QStringLiteral("Símb."));
    m_btnSymbols->setCheckable(true);
    m_btnSymbols->setFocusPolicy(Qt::NoFocus);
    m_btnSymbols->setToolTip(QStringLiteral("Abrir/cerrar buscador completo de símbolos matemáticos"));

    m_btnInkToggle = new QToolButton(this);
    m_btnInkToggle->setObjectName(QStringLiteral("btnFbInkToggle"));
    m_btnInkToggle->setIcon(loadBundledRasterIcon(QStringLiteral("constructor-hand.png")));
    m_btnInkToggle->setIconSize(QSize(17, 17));
    m_btnInkToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnInkToggle->setText(QStringLiteral("Lápiz"));
    m_btnInkToggle->setCheckable(true);
    m_btnInkToggle->setChecked(true);
    m_btnInkToggle->setFocusPolicy(Qt::NoFocus);
    m_btnInkToggle->setToolTip(QStringLiteral("Mostrar u ocultar el área de escritura a mano inferior para ver más hoja"));

    topRow->addStretch(1);
    topRow->addWidget(m_btnTemplates);
    topRow->addWidget(m_btnSymbols);
    topRow->addWidget(m_btnInkToggle);

    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setObjectName(QStringLiteral("cmbFbFontSize"));
    populateSizeCombo(m_cmbFontSize, 15.0);
    m_cmbFontSize->setMaximumWidth(96);
    installStylusSafeComboBox(m_cmbFontSize);
    topRow->addWidget(m_cmbFontSize);

    m_btnCommitNew = new QPushButton(loadToolbarIcon(QStringLiteral("check-commit"), 14), QStringLiteral("Fijar"), this);
    m_btnCommitNew->setIconSize(QSize(14, 14));
    m_btnCommitNew->setObjectName(QStringLiteral("btnBuilderCommit"));
    m_btnCommitNew->setFocusPolicy(Qt::NoFocus);
    m_btnCommitNew->setToolTip(QStringLiteral("Fijar esta ecuación en tu hoja y empezar una nueva al instante"));
    topRow->addWidget(m_btnCommitNew);

    m_btnAccept = new QPushButton(QStringLiteral("Insertar"), this);
    m_btnAccept->setObjectName(QStringLiteral("btnBuilderAccept"));
    m_btnAccept->setFocusPolicy(Qt::NoFocus);
    topRow->addWidget(m_btnAccept);

    auto* btnCancel = new QPushButton(this);
    btnCancel->setIcon(loadToolbarIcon(QStringLiteral("close-x"), 13));
    btnCancel->setIconSize(QSize(13, 13));
    btnCancel->setObjectName(QStringLiteral("btnBuilderCancel"));
    btnCancel->setToolTip(QStringLiteral("Salir del modo constructor (Esc)"));
    btnCancel->setFixedWidth(26);
    btnCancel->setFocusPolicy(Qt::NoFocus);
    topRow->addWidget(btnCancel);

    root->addLayout(topRow);

    // Row 2: Live LaTeX input + clickable MathPreviewWidget side-by-side (super compact!)
    auto* composeRow = new QHBoxLayout();
    composeRow->setSpacing(6);

    auto* leftEditCol = new QVBoxLayout();
    leftEditCol->setSpacing(2);
    m_lblCursorContext = new QLabel(QStringLiteral("📍 Nivel principal"), this);
    m_lblCursorContext->setStyleSheet(QStringLiteral("color: #93c5fd; font-size: 10px; font-weight: 600;"));
    m_latexEdit = new QPlainTextEdit(this);
    m_latexEdit->setObjectName(QStringLiteral("fbLatexEdit"));
    m_latexEdit->setFixedHeight(52);
    QFont mono(QStringLiteral("DejaVu Sans Mono"));
    mono.setPointSize(9);
    m_latexEdit->setFont(mono);
    m_latexEdit->setPlaceholderText(QStringLiteral("Escribe o arma tu fórmula (ej. \\frac{1}{\\sqrt{6}}, vectores, matrices…)"));
    m_latexEdit->installEventFilter(this);
    leftEditCol->addWidget(m_lblCursorContext);
    leftEditCol->addWidget(m_latexEdit);

    m_preview = new MathPreviewWidget(this);
    m_preview->setObjectName(QStringLiteral("fbMathPreview"));
    m_preview->setMinimumSize(260, 68);
    m_preview->setMaximumHeight(74);

    composeRow->addLayout(leftEditCol, 5);
    composeRow->addWidget(m_preview, 6);
    root->addLayout(composeRow);

    // Row 3: Collapsible full-width handwriting ink pad
    m_inkCard = new QFrame(this);
    m_inkCard->setStyleSheet(QStringLiteral("QFrame { background: #1a2130; border: 1px solid #30394b; border-radius: 6px; }"));
    auto* inkLay = new QVBoxLayout(m_inkCard);
    inkLay->setContentsMargins(6, 2, 6, 3);
    inkLay->setSpacing(2);

    auto* inkHdr = new QHBoxLayout();
    auto* lblInk = new QLabel(QStringLiteral("Escribir término o ecuación a mano:"), m_inkCard);
    lblInk->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 10.5px; color: #dbe4f3; border: none;"));
    m_lblInkHint = new QLabel(QStringLiteral("Escribe a lo ancho y pulsa 'Pasar al cursor'."), m_inkCard);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10px; border: none; margin-left: 6px;"));
    auto* btnRec = new QPushButton(QStringLiteral("Pasar al cursor"), m_inkCard);
    btnRec->setObjectName(QStringLiteral("btnFbRecognizeInk"));
    btnRec->setFocusPolicy(Qt::NoFocus);
    btnRec->setStyleSheet(QStringLiteral("QPushButton { background: #1e3a5f; border: 1px solid #4e7fb8; font-weight: bold; }"));
    auto* btnEraseInk = new QToolButton(m_inkCard);
    btnEraseInk->setObjectName(QStringLiteral("btnFbInkEraser"));
    btnEraseInk->setText(QStringLiteral("Borrador"));
    btnEraseInk->setCheckable(true);
    btnEraseInk->setFocusPolicy(Qt::NoFocus);
    btnEraseInk->setToolTip(QStringLiteral("Activar borrador en esta área (también puedes mantener el botón borrador del lápiz Huion o clic derecho)."));
    btnEraseInk->setStyleSheet(QStringLiteral(
        "QToolButton:checked { background: #7f1d1d; color: #fecaca; border: 1px solid #ef4444; font-weight: bold; }"));
    auto* btnClrInk = new QPushButton(QStringLiteral("Limpiar"), m_inkCard);
    btnClrInk->setFocusPolicy(Qt::NoFocus);
    btnClrInk->setToolTip(QStringLiteral("Limpiar todo el trazo de esta área"));
    inkHdr->addWidget(lblInk);
    inkHdr->addWidget(m_lblInkHint, 1);
    inkHdr->addWidget(btnRec);
    inkHdr->addWidget(btnEraseInk);
    inkHdr->addWidget(btnClrInk);
    inkLay->addLayout(inkHdr);

    m_inkPad = new MiniInkPadWidget(m_inkCard);
    m_inkPad->setFixedHeight(96);
    m_inkPad->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(btnEraseInk, &QToolButton::toggled, m_inkPad, &MiniInkPadWidget::setEraserMode);
    connect(m_inkPad, &MiniInkPadWidget::eraserModeChanged, btnEraseInk, &QToolButton::setChecked);
    inkLay->addWidget(m_inkPad);
    root->addWidget(m_inkCard);

    buildTemplatesPanel();
    buildSymbolsPanel();

    // Wiring
    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= 0) {
            m_fontSizePt = m_cmbFontSize->itemData(idx).toDouble();
            updatePreview();
            emit fontSizeChanged(m_fontSizePt);
        }
    });
    connect(m_latexEdit, &QPlainTextEdit::textChanged, this, &FormulaBuilderBar::updatePreview);
    connect(m_latexEdit, &QPlainTextEdit::cursorPositionChanged, this, &FormulaBuilderBar::updatePreview);
    connect(m_latexEdit, &QPlainTextEdit::selectionChanged, this, &FormulaBuilderBar::updatePreview);
    auto* scFbBold = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_B), m_latexEdit);
    scFbBold->setContext(Qt::WidgetShortcut);
    connect(scFbBold, &QShortcut::activated, this, [this]() {
        mathnav::toggleBoldOnSelectionOrCursor(m_latexEdit);
        updatePreview();
    });
    connect(m_latexEdit, &QPlainTextEdit::undoAvailable, m_btnUndo, &QPushButton::setEnabled);
    connect(m_preview, &MathPreviewWidget::targetClicked, this, [this](int s, int e, bool isSlot, bool rightEdge) {
        mathnav::jumpCursorFromPreviewHit(m_latexEdit, resultLatex(), s, e, isSlot, rightEdge);
        updatePreview();
    });
    connect(m_preview, &MathPreviewWidget::rangeSelected, this, [this](int s, int e) {
        mathnav::selectRangeInPreviewCoords(m_latexEdit, resultLatex(), s, e);
        updatePreview();
    });
    connect(m_preview, &MathPreviewWidget::groupDoubleClicked, this, [this](int s, int e) {
        mathnav::selectEnclosingGroupAt(m_latexEdit, resultLatex(), s, e);
        updatePreview();
    });

    connect(m_btnUndo, &QPushButton::clicked, this, [this]() { m_latexEdit->undo(); m_latexEdit->setFocus(); });
    connect(btnErase, &QPushButton::clicked, this, [this]() { eraseBlockOrSelection(); });
    connect(btnExit, &QPushButton::clicked, this, [this]() { exitCurrentBlock(); });
    connect(btnPrev, &QPushButton::clicked, this, [this]() { selectNextSlot(true); });
    connect(btnNext, &QPushButton::clicked, this, [this]() { selectNextSlot(false); });
    connect(btnWrapP, &QPushButton::clicked, this, [this]() {
        mathnav::wrapSelectionOrAllInDelimiters(m_latexEdit, QStringLiteral("\\left("), QStringLiteral("\\right)"));
    });
    connect(btnWrapA, &QPushButton::clicked, this, [this]() {
        mathnav::wrapSelectionOrAllInDelimiters(m_latexEdit, QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle"));
    });
    connect(btnClear, &QPushButton::clicked, this, [this]() { clearEditor(); });

    connect(m_btnTemplates, &QToolButton::clicked, this, [this]() {
        emit drawerToggleRequested(m_templatesPanel, QStringLiteral("Plantillas y Vectores"));
    });
    connect(m_btnSymbols, &QToolButton::clicked, this, [this]() {
        emit drawerToggleRequested(m_symbolsPanel, QStringLiteral("Símbolos Matemáticos"));
    });
    connect(m_btnInkToggle, &QToolButton::toggled, this, &FormulaBuilderBar::setInkPadVisible);
    connect(btnRec, &QPushButton::clicked, this, &FormulaBuilderBar::onRecognizeInkClicked);
    connect(btnClrInk, &QPushButton::clicked, this, [this]() { if (m_inkPad) m_inkPad->clear(); });
    connect(m_btnCommitNew, &QPushButton::clicked, this, &FormulaBuilderBar::commitAndNewRequested);
    connect(m_btnAccept, &QPushButton::clicked, this, &FormulaBuilderBar::acceptRequested);
    connect(btnCancel, &QPushButton::clicked, this, &FormulaBuilderBar::cancelRequested);
}

void FormulaBuilderBar::buildTemplatesPanel() {
    m_templatesPanel = new QWidget(this);
    m_templatesPanel->setObjectName(QStringLiteral("fbTemplatesDrawerPanel"));
    m_templatesPanel->setStyleSheet(drawerStyleSheet());
    m_templatesPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto* outer = new QVBoxLayout(m_templatesPanel);
    outer->setContentsMargins(3, 3, 3, 3);
    outer->setSpacing(2);

    auto makeBtn = [this](QWidget* p, const QString& label, const QString& latex, const QString& tip = QString()) {
        auto* b = new QToolButton(p);
        b->setText(label);
        if (!tip.isEmpty()) b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumSize(0, 19);
        b->setFixedHeight(20);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setStyleSheet(QStringLiteral(
            "QToolButton { background: #232c3d; color: #e2e8f0; border: 1px solid #3a475f; "
            "border-radius: 3px; padding: 0px 3px; font-size: 10px; }"
            "QToolButton:hover { background: #2e3b52; border-color: #60a5fa; }"));
        connect(b, &QToolButton::clicked, this, [this, latex]() { insertSnippet(latex); });
        return b;
    };

    auto makeTabScroll = [](QWidget* parent, QWidget* content, const QString& objName) {
        auto* sc = new QScrollArea(parent);
        sc->setObjectName(objName);
        sc->setWidgetResizable(true);
        sc->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sc->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sc->setFrameShape(QFrame::NoFrame);
        sc->setMinimumHeight(40);
        sc->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
        sc->setWidget(content);
        return sc;
    };

    // Keep the tab bar permanently pinned at the top while each tab scrolls independently.
    auto* tabs = new QTabWidget(m_templatesPanel);
    tabs->setObjectName(QStringLiteral("fbTemplatesTabWidget"));
    tabs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    tabs->setMinimumHeight(80);
    tabs->tabBar()->setExpanding(false);

    // Tab 1: Basic / Vectors
    auto* tabBasic = new QWidget();
    auto* bLay = new QVBoxLayout(tabBasic);
    bLay->setContentsMargins(3, 3, 3, 3);
    bLay->setSpacing(2);

    auto* gStruct = new QGridLayout();
    gStruct->setSpacing(2);
    const QList<QPair<QString, QString>> basicPieces = {
        {QStringLiteral("a/b Fracc."), QStringLiteral("\\frac{\\slot}{\\slot}")},
        {QStringLiteral("√x Raíz"), QStringLiteral("\\sqrt{\\slot}")},
        {QStringLiteral("ⁿ√x Raíz n"), QStringLiteral("\\sqrt[\\slot]{\\slot}")},
        {QStringLiteral("xⁿ Potenc."), QStringLiteral("{\\slot}^{\\slot}")},
        {QStringLiteral("xₙ Subínd."), QStringLiteral("{\\slot}_{\\slot}")},
        {QStringLiteral("a = b"), QStringLiteral("\\slot = \\slot")},
        {QStringLiteral("(…) Parént."), QStringLiteral("\\left(\\slot\\right)")},
        {QStringLiteral("[…] Corch."), QStringLiteral("\\left[\\slot\\right]")},
        {QStringLiteral("⟨…⟩ Punt."), QStringLiteral("\\left\\langle\\slot\\right\\rangle")},
        {QStringLiteral("{…} Llaves"), QStringLiteral("\\left\\{\\slot\\right\\}")},
        {QStringLiteral("|x| Abs."), QStringLiteral("\\left|\\slot\\right|")},
        {QStringLiteral("‖x‖ Norma"), QStringLiteral("\\left\\|\\slot\\right\\|")},
        {QStringLiteral("‖x‖² Nor.²"), QStringLiteral("\\left\\|\\slot\\right\\|^{2}")},
        {QStringLiteral("v⃗ Vector"), QStringLiteral("\\vec{\\slot}")},
        {QStringLiteral("x̂ Unit."), QStringLiteral("\\hat{\\slot}")},
        {QStringLiteral("x̄ Media"), QStringLiteral("\\bar{\\slot}")},
    };
    for (int i = 0; i < basicPieces.size(); ++i) {
        gStruct->addWidget(makeBtn(tabBasic, basicPieces[i].first, basicPieces[i].second), i / 2, i % 2);
    }
    bLay->addLayout(gStruct);

    auto* lblOps = new QLabel(QStringLiteral("Operadores y coma:"), tabBasic);
    lblOps->setStyleSheet(QStringLiteral("color: #93c5fd; font-weight: bold; font-size: 9.5px; margin-top: 2px;"));
    bLay->addWidget(lblOps);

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
        QString tip;
        if (quickOps[i].second == QStringLiteral(", ")) {
            tip = QStringLiteral(", (coma)");
        } else if (quickOps[i].first == QStringLiteral("<")) {
            tip = QStringLiteral("< (menor que)");
        } else if (quickOps[i].first == QStringLiteral(">")) {
            tip = QStringLiteral("> (mayor que)");
        }
        gOps->addWidget(makeBtn(tabBasic, quickOps[i].first, quickOps[i].second, tip),
                        i / 6, i % 6);
    }
    bLay->addLayout(gOps);

    auto* lblVec = new QLabel(QStringLiteral("Vector de N componentes:"), tabBasic);
    lblVec->setStyleSheet(QStringLiteral("color: #93c5fd; font-weight: bold; font-size: 9.5px; margin-top: 2px;"));
    bLay->addWidget(lblVec);

    auto* vRow1 = new QHBoxLayout();
    vRow1->setSpacing(2);
    m_spinVecCount = new QSpinBox(tabBasic);
    m_spinVecCount->setRange(2, 12);
    m_spinVecCount->setValue(3);
    m_spinVecCount->setSuffix(QStringLiteral(" p."));
    m_spinVecCount->setFixedWidth(56);
    auto* btnVS = new QPushButton(QStringLiteral("(□, …)"), tabBasic);
    auto* btnVF = new QPushButton(QStringLiteral("(□/□, …)"), tabBasic);
    vRow1->addWidget(m_spinVecCount);
    vRow1->addWidget(btnVS);
    vRow1->addWidget(btnVF);
    bLay->addLayout(vRow1);

    auto* vRow2 = new QHBoxLayout();
    vRow2->setSpacing(2);
    auto* btnVB = new QPushButton(QStringLiteral("[□, …]"), tabBasic);
    auto* btnVA = new QPushButton(QStringLiteral("⟨□, …⟩"), tabBasic);
    auto* btnVAF = new QPushButton(QStringLiteral("⟨□/□, …⟩"), tabBasic);
    vRow2->addWidget(btnVB);
    vRow2->addWidget(btnVA);
    vRow2->addWidget(btnVAF);
    bLay->addLayout(vRow2);
    bLay->addStretch(1);

    connect(btnVS, &QPushButton::clicked, this, [this]() { insertVectorOfSlots(m_spinVecCount->value(), QStringLiteral("\\left("), QStringLiteral("\\right)")); });
    connect(btnVF, &QPushButton::clicked, this, [this]() { insertVectorOfFractions(m_spinVecCount->value(), QStringLiteral("\\left("), QStringLiteral("\\right)")); });
    connect(btnVB, &QPushButton::clicked, this, [this]() { insertVectorOfSlots(m_spinVecCount->value(), QStringLiteral("\\left["), QStringLiteral("\\right]")); });
    connect(btnVA, &QPushButton::clicked, this, [this]() { insertVectorOfSlots(m_spinVecCount->value(), QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle")); });
    connect(btnVAF, &QPushButton::clicked, this, [this]() { insertVectorOfFractions(m_spinVecCount->value(), QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle")); });
    tabs->addTab(makeTabScroll(tabs, tabBasic, QStringLiteral("fbBasicTemplatesScroll")), QStringLiteral("Básico / Vectores"));

    // Tab 2: Calculus / Matrices
    auto* tabCalc = new QWidget();
    auto* cLay = new QVBoxLayout(tabCalc);
    cLay->setContentsMargins(3, 3, 3, 3);
    cLay->setSpacing(2);

    auto* gCalc = new QGridLayout();
    gCalc->setSpacing(2);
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
        gCalc->addWidget(makeBtn(tabCalc, calcPieces[i].first, calcPieces[i].second), i / 2, i % 2);
    }
    cLay->addLayout(gCalc);

    auto* lblMat = new QLabel(QStringLiteral("Matriz / Sistema:"), tabCalc);
    lblMat->setStyleSheet(QStringLiteral("color: #93c5fd; font-weight: bold; font-size: 9.5px; margin-top: 2px;"));
    cLay->addWidget(lblMat);

    auto* mRow1 = new QHBoxLayout();
    mRow1->setSpacing(2);
    m_spinMatRows = new QSpinBox(tabCalc);
    m_spinMatRows->setRange(2, 8);
    m_spinMatRows->setValue(2);
    m_spinMatRows->setPrefix(QStringLiteral("F:"));
    m_spinMatCols = new QSpinBox(tabCalc);
    m_spinMatCols->setRange(1, 6);
    m_spinMatCols->setValue(2);
    m_spinMatCols->setPrefix(QStringLiteral("C:"));
    mRow1->addWidget(m_spinMatRows);
    mRow1->addWidget(m_spinMatCols);
    cLay->addLayout(mRow1);

    auto* mGrid = new QGridLayout();
    mGrid->setSpacing(2);
    auto* btnPMat = new QPushButton(QStringLiteral("( ) Matriz"), tabCalc);
    auto* btnBMat = new QPushButton(QStringLiteral("[ ] Matriz"), tabCalc);
    auto* btnVMat = new QPushButton(QStringLiteral("| | Det."), tabCalc);
    auto* btnCases = new QPushButton(QStringLiteral("{ Sistema"), tabCalc);
    mGrid->addWidget(btnPMat, 0, 0);
    mGrid->addWidget(btnBMat, 0, 1);
    mGrid->addWidget(btnVMat, 1, 0);
    mGrid->addWidget(btnCases, 1, 1);
    cLay->addLayout(mGrid);
    cLay->addStretch(1);

    connect(btnPMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("pmatrix")); });
    connect(btnBMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("bmatrix")); });
    connect(btnVMat, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(false, QStringLiteral("vmatrix")); });
    connect(btnCases, &QPushButton::clicked, this, [this]() { insertMatrixOrCases(true, QStringLiteral("cases")); });
    tabs->addTab(makeTabScroll(tabs, tabCalc, QStringLiteral("fbCalcTemplatesScroll")), QStringLiteral("Cálculo / Matrices"));

    outer->addWidget(tabs, 1);
}

void FormulaBuilderBar::buildSymbolsPanel() {
    m_symbolsPanel = makeSearchableSymbolsWidget(
        this, true, [this](const QString& tok) { insertSnippet(tok); }, QStringLiteral("fb"));
}

void FormulaBuilderBar::beginSession(const QString& fontFamily,
                                     const QColor& baseInkColor,
                                     double fontSizePt,
                                     const QString& initialLatex,
                                     bool editMode) {
    m_fontFamily = fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily;
    m_baseInkColor = baseInkColor.isValid() ? baseInkColor : QColor(18, 22, 32);
    m_editMode = editMode;
    m_fontSizePt = selectSizeInCombo(m_cmbFontSize, fontSizePt > 0.0 ? fontSizePt : 15.0);
    if (m_btnCommitNew) m_btnCommitNew->setVisible(!editMode);
    if (m_btnAccept) m_btnAccept->setText(editMode ? QStringLiteral("Guardar cambios") : QStringLiteral("Insertar"));
    if (m_inkPad) m_inkPad->clear();
    if (m_latexEdit) {
        m_latexEdit->setPlainText(initialLatex);
        QTextCursor c = m_latexEdit->textCursor();
        c.movePosition(QTextCursor::End);
        m_latexEdit->setTextCursor(c);
        m_latexEdit->setFocus();
    }
    updatePreview();
}

QString FormulaBuilderBar::resultLatex() const {
    return mathnav::cleanResultLatex(m_latexEdit);
}

QString FormulaBuilderBar::rawLatexText() const {
    return m_latexEdit ? m_latexEdit->toPlainText() : QString();
}

int FormulaBuilderBar::cursorPosition() const {
    return m_latexEdit ? m_latexEdit->textCursor().position() : 0;
}

void FormulaBuilderBar::restoreCursorPosition(int pos) {
    if (!m_latexEdit) return;
    QTextCursor c = m_latexEdit->textCursor();
    const int len = m_latexEdit->toPlainText().size();
    c.setPosition(std::clamp(pos, 0, len));
    m_latexEdit->setTextCursor(c);
}

bool FormulaBuilderBar::isInkPadVisible() const {
    return m_inkCard && m_inkCard->isVisible();
}

void FormulaBuilderBar::setInkPadVisible(bool visible) {
    if (m_inkCard) {
        m_inkCard->setVisible(visible);
    }
    if (m_btnInkToggle && m_btnInkToggle->isChecked() != visible) {
        QSignalBlocker blk(m_btnInkToggle);
        m_btnInkToggle->setChecked(visible);
    }
    if (layout()) layout()->activate();
    updateGeometry();
    emit inkPadVisibilityChanged(visible);
}

void FormulaBuilderBar::applyPartColor(const QColor& color) {
    mathnav::applyPartColor(m_latexEdit, m_baseInkColor, color);
    updatePreview();
}

void FormulaBuilderBar::openColorGuideDialog() {
    QColor picked;
    if (execHarmonicColorPaletteDialog(window(), m_baseInkColor, picked, nullptr, nullptr, &m_activeColorDlg)) {
        applyPartColor(picked);
    }
}

void FormulaBuilderBar::cycleFontSizeGroup(const QVector<double>& presetsPt) {
    cycleComboPresets(m_cmbFontSize, presetsPt);
}

void FormulaBuilderBar::selectFontSizePreset(double ptSize) {
    m_fontSizePt = selectSizeInCombo(m_cmbFontSize, ptSize);
    updatePreview();
}

void FormulaBuilderBar::pasteIntoEditor() {
    if (m_latexEdit) {
        m_latexEdit->paste();
        m_latexEdit->setFocus();
    }
}

void FormulaBuilderBar::setLatexText(const QString& latex) {
    if (m_latexEdit) {
        m_latexEdit->setPlainText(latex);
        updatePreview();
    }
}

void FormulaBuilderBar::insertSnippet(const QString& snippet) {
    if (m_externalSnippetSink) {
        m_externalSnippetSink(snippet);
        return;
    }
    mathnav::insertSnippet(m_latexEdit, snippet);
    updatePreview();
}

bool FormulaBuilderBar::selectNextSlot(bool backwards) {
    const bool ok = mathnav::selectNextSlot(m_latexEdit, backwards);
    if (ok) updatePreview();
    return ok;
}

bool FormulaBuilderBar::exitCurrentBlock() {
    const bool ok = mathnav::exitCurrentBlock(m_latexEdit);
    if (ok) updatePreview();
    return ok;
}

bool FormulaBuilderBar::eraseBlockOrSelection() {
    const bool ok = mathnav::eraseBlockOrSelection(m_latexEdit);
    if (ok) updatePreview();
    return ok;
}

void FormulaBuilderBar::clearEditor() {
    if (!m_latexEdit) return;
    QTextCursor c = m_latexEdit->textCursor();
    c.beginEditBlock();
    c.select(QTextCursor::Document);
    c.removeSelectedText();
    c.endEditBlock();
    m_latexEdit->setFocus();
    updatePreview();
}

void FormulaBuilderBar::insertVectorOfSlots(int count, const QString& openDelim, const QString& closeDelim) {
    const int n = std::clamp(count, 2, 16);
    QStringList elems;
    for (int i = 0; i < n; ++i) elems << QStringLiteral("\\slot");
    insertSnippet(openDelim + elems.join(QStringLiteral(", ")) + closeDelim);
}

void FormulaBuilderBar::insertVectorOfFractions(int count, const QString& openDelim, const QString& closeDelim) {
    const int n = std::clamp(count, 2, 16);
    QStringList elems;
    for (int i = 0; i < n; ++i) elems << QStringLiteral("\\frac{\\slot}{\\slot}");
    insertSnippet(openDelim + elems.join(QStringLiteral(", ")) + closeDelim);
}

void FormulaBuilderBar::insertMatrixOrCases(bool isPiecewise, const QString& envName) {
    const int rows = std::clamp(m_spinMatRows ? m_spinMatRows->value() : 2, 2, 8);
    const int cols = isPiecewise ? 2 : std::clamp(m_spinMatCols ? m_spinMatCols->value() : 2, 1, 6);
    QStringList rowStrs;
    for (int r = 0; r < rows; ++r) {
        QStringList cells;
        for (int c = 0; c < cols; ++c) cells << QStringLiteral("\\slot");
        rowStrs << cells.join(QStringLiteral(" & "));
    }
    insertSnippet(QStringLiteral("\\begin{%1}%2\\end{%1}").arg(envName, rowStrs.join(QStringLiteral(" \\\\ "))));
}

bool FormulaBuilderBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_latexEdit && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Tab) {
            selectNextSlot(false);
            return true;
        } else if (ke->key() == Qt::Key_Backtab) {
            selectNextSlot(true);
            return true;
        } else if (ke->key() == Qt::Key_Right && (ke->modifiers() & Qt::AltModifier)) {
            if (exitCurrentBlock()) return true;
        } else if (ke->key() == Qt::Key_Escape) {
            emit cancelRequested();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FormulaBuilderBar::onRecognizeInkClicked() {
    if (!m_inkPad || m_inkPad->strokes().isEmpty()) {
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Primero dibuja un término o símbolo en el recuadro."));
        return;
    }
    const QVector<Stroke> strokes = m_inkPad->strokes();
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
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("No se pudo reconocer el trazo. Intenta escribirlo más claro."));
        return;
    }
    insertSnippet(recognized);
    m_inkPad->clear();
    if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Insertado: \"%1\". Puedes seguir escribiendo.").arg(recognized));
}

void FormulaBuilderBar::updatePreview() {
    if (!m_latexEdit || !m_preview) {
        return;
    }
    const QString raw = m_latexEdit->toPlainText();
    const QTextCursor cur = m_latexEdit->textCursor();
    if (m_lblCursorContext) {
        m_lblCursorContext->setText(mathnav::describeCursorLocation(raw, cur.selectionStart(), cur.selectionEnd()));
    }
    if (m_btnBold) {
        const QString loc = mathnav::describeCursorLocation(raw, cur.selectionStart(), cur.selectionEnd());
        QSignalBlocker b(m_btnBold);
        m_btnBold->setChecked(loc.contains(QStringLiteral("En negrilla")));
    }
    const QString withCursor = mathnav::buildPreviewWithVisualCursor(raw, cur.selectionStart(), cur.selectionEnd());
    const QString clean = mathnav::cleanResultLatex(m_latexEdit);
    MathItem prevItem;
    prevItem.latex = withCursor;
    prevItem.color = m_baseInkColor;
    prevItem.fontSize = m_fontSizePt;
    prevItem.fontFamily = m_fontFamily;
    MathItem cleanItem = prevItem;
    cleanItem.latex = clean;
    m_preview->setPreviewItem(prevItem);
    const int selCleanStart = cur.hasSelection() ? mathnav::mapCleanPosToRawPos(clean, raw, cur.selectionStart()) : -1;
    const int selCleanEnd = cur.hasSelection() ? mathnav::mapCleanPosToRawPos(clean, raw, cur.selectionEnd()) : -1;
    m_preview->setInteractiveSelectionState(true, cleanItem, selCleanStart, selCleanEnd);
    const bool showBoxes = m_editMode || (!raw.contains(QStringLiteral("\\slot")) && !raw.trimmed().isEmpty());
    QVector<QPair<int, int>> cleanBoxes;
    if (showBoxes) {
        for (const auto& rg : mathnav::findNavigableEditRanges(raw)) {
            const int cs = mathnav::mapCleanPosToRawPos(clean, raw, rg.first);
            const int ce = mathnav::mapCleanPosToRawPos(clean, raw, rg.second);
            if (ce > cs) {
                cleanBoxes.push_back({cs, ce});
            }
        }
    }
    m_preview->setEditBoxes(showBoxes, cleanBoxes);
    emit activeLatexChanged(clean, m_baseInkColor, m_fontSizePt, m_fontFamily);
}

// ============================================================================
// TextBuilderBar
// ============================================================================

TextBuilderBar::TextBuilderBar(HandwritingRecognizer* hwRec, QWidget* parent)
    : QWidget(parent), m_hwRec(hwRec) {
    setObjectName(QStringLiteral("textBuilderBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(barStyleSheet());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(3);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(2);

    auto* badge = new QToolButton(this);
    badge->setIcon(loadBundledRasterIcon(QStringLiteral("constructor-hand.png")));
    badge->setIconSize(QSize(16, 16));
    badge->setText(QStringLiteral("Texto"));
    badge->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    badge->setFocusPolicy(Qt::NoFocus);
    badge->setStyleSheet(QStringLiteral(
        "QToolButton { background: #14532d; color: #dcfce7; border: 1px solid #22c55e; border-radius: 4px; "
        "padding: 1px 5px; font-weight: bold; font-size: 10.5px; }"));
    topRow->addWidget(badge);

    const auto& palette = studyColorPalette();
    int inkIdx = 0;
    for (const auto& sp : palette) {
        if (sp.category != StudyColorCategory::Ink) continue;
        auto* btn = new QToolButton(this);
        btn->setObjectName(inkIdx == 0 ? QStringLiteral("tbColorBase") : QStringLiteral("tbColor_%1").arg(inkIdx));
        btn->setFixedSize(inkIdx == 0 ? 40 : 18, 20);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(QStringLiteral("%1 — %2").arg(sp.name, sp.roleHint));
        if (inkIdx == 0) {
            btn->setText(QStringLiteral("Negro"));
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; color: #f8fafc; border: 1px solid #cbd5e1; border-radius: 4px; font-size: 9.5px; padding: 0 2px; }")
                                   .arg(sp.color.name()));
        } else {
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 1px solid #cbd5e1; border-radius: 4px; padding: 0; }"
                "QToolButton:hover { border: 2px solid #ffffff; }")
                                   .arg(sp.color.name()));
        }
        const QColor targetCol = sp.color;
        connect(btn, &QToolButton::clicked, this, [this, targetCol]() { applySelectionOrCursorColor(targetCol); });
        topRow->addWidget(btn);
        ++inkIdx;
    }

    auto* btnGuide = new QPushButton(this);
    btnGuide->setIcon(loadToolbarIcon(QStringLiteral("palette"), 15));
    btnGuide->setIconSize(QSize(15, 15));
    btnGuide->setToolTip(QStringLiteral("Guía / Paleta armónica (Botón 5 Huion)"));
    btnGuide->setFixedWidth(26);
    btnGuide->setFocusPolicy(Qt::NoFocus);
    connect(btnGuide, &QPushButton::clicked, this, &TextBuilderBar::openColorGuideDialog);
    topRow->addWidget(btnGuide);

    m_btnBold = new QToolButton(this);
    m_btnBold->setObjectName(QStringLiteral("btnTbBold"));
    m_btnBold->setText(QStringLiteral("N"));
    m_btnBold->setCheckable(true);
    m_btnBold->setFixedSize(22, 22);
    m_btnBold->setFocusPolicy(Qt::NoFocus);
    m_btnBold->setToolTip(QStringLiteral("Negrilla en selección o texto nuevo (Ctrl+B)"));
    m_btnBold->setStyleSheet(QStringLiteral(
        "QToolButton { font-weight: 800; font-size: 11px; padding: 0; }"
        "QToolButton:checked { background: #1e40af; color: #ffffff; border-color: #60a5fa; }"));
    connect(m_btnBold, &QToolButton::clicked, this, &TextBuilderBar::toggleBoldOnSelectionOrCursor);
    topRow->addWidget(m_btnBold);

    m_lblActiveColorChip = new QLabel(this);
    m_lblActiveColorChip->setFixedHeight(20);
    topRow->addWidget(m_lblActiveColorChip);

    m_btnUndo = new QPushButton(this);
    m_btnUndo->setIcon(loadToolbarIcon(QStringLiteral("undo"), 14));
    m_btnUndo->setIconSize(QSize(14, 14));
    m_btnUndo->setFixedWidth(26);
    m_btnUndo->setFocusPolicy(Qt::NoFocus);
    m_btnUndo->setEnabled(false);
    m_btnRedo = new QPushButton(this);
    m_btnRedo->setIcon(loadToolbarIcon(QStringLiteral("redo"), 14));
    m_btnRedo->setIconSize(QSize(14, 14));
    m_btnRedo->setFixedWidth(26);
    m_btnRedo->setFocusPolicy(Qt::NoFocus);
    m_btnRedo->setEnabled(false);
    auto* btnBullet = new QPushButton(QStringLiteral("•"), this);
    btnBullet->setToolTip(QStringLiteral("Insertar viñeta"));
    btnBullet->setFixedWidth(26);
    btnBullet->setFocusPolicy(Qt::NoFocus);
    auto* btnParen = new QPushButton(QStringLiteral("(…)"), this);
    btnParen->setFocusPolicy(Qt::NoFocus);
    auto* btnBrk = new QPushButton(QStringLiteral("[…]"), this);
    btnBrk->setFocusPolicy(Qt::NoFocus);
    auto* btnQ = new QPushButton(QStringLiteral("¿…?"), this);
    btnQ->setFocusPolicy(Qt::NoFocus);
    auto* btnClear = new QPushButton(QStringLiteral("Limpiar"), this);
    btnClear->setFocusPolicy(Qt::NoFocus);

    topRow->addWidget(m_btnUndo);
    topRow->addWidget(m_btnRedo);
    topRow->addWidget(btnBullet);
    topRow->addWidget(btnParen);
    topRow->addWidget(btnBrk);
    topRow->addWidget(btnQ);
    topRow->addWidget(btnClear);

    m_btnSymbols = new QToolButton(this);
    m_btnSymbols->setObjectName(QStringLiteral("btnTbSymbolsDrawer"));
    m_btnSymbols->setIcon(loadToolbarIcon(QStringLiteral("symbols"), 15));
    m_btnSymbols->setIconSize(QSize(14, 14));
    m_btnSymbols->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnSymbols->setText(QStringLiteral("Símb."));
    m_btnSymbols->setCheckable(true);
    m_btnSymbols->setFocusPolicy(Qt::NoFocus);

    m_btnInkToggle = new QToolButton(this);
    m_btnInkToggle->setObjectName(QStringLiteral("btnTbInkToggle"));
    m_btnInkToggle->setIcon(loadBundledRasterIcon(QStringLiteral("constructor-hand.png")));
    m_btnInkToggle->setIconSize(QSize(17, 17));
    m_btnInkToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnInkToggle->setText(QStringLiteral("Lápiz"));
    m_btnInkToggle->setCheckable(true);
    m_btnInkToggle->setChecked(true);
    m_btnInkToggle->setFocusPolicy(Qt::NoFocus);

    topRow->addStretch(1);
    topRow->addWidget(m_btnSymbols);
    topRow->addWidget(m_btnInkToggle);

    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setObjectName(QStringLiteral("cmbTbFontSize"));
    populateSizeCombo(m_cmbFontSize, 15.0);
    m_cmbFontSize->setMaximumWidth(104);
    installStylusSafeComboBox(m_cmbFontSize);
    topRow->addWidget(m_cmbFontSize);

    m_btnCommitNew = new QPushButton(loadToolbarIcon(QStringLiteral("check-commit"), 14), QStringLiteral("Fijar"), this);
    m_btnCommitNew->setIconSize(QSize(14, 14));
    m_btnCommitNew->setObjectName(QStringLiteral("btnBuilderCommit"));
    m_btnCommitNew->setToolTip(QStringLiteral("Fijar este bloque en tu hoja y empezar uno nuevo"));
    m_btnCommitNew->setFocusPolicy(Qt::NoFocus);
    topRow->addWidget(m_btnCommitNew);

    m_btnAccept = new QPushButton(QStringLiteral("Insertar"), this);
    m_btnAccept->setObjectName(QStringLiteral("btnBuilderAccept"));
    m_btnAccept->setFocusPolicy(Qt::NoFocus);
    topRow->addWidget(m_btnAccept);

    auto* btnCancel = new QPushButton(this);
    btnCancel->setIcon(loadToolbarIcon(QStringLiteral("close-x"), 13));
    btnCancel->setIconSize(QSize(13, 13));
    btnCancel->setObjectName(QStringLiteral("btnBuilderCancel"));
    btnCancel->setFixedWidth(26);
    btnCancel->setFocusPolicy(Qt::NoFocus);
    topRow->addWidget(btnCancel);

    root->addLayout(topRow);

    // Row 2: Wide WYSIWYG rich editor on white sheet background
    m_textEdit = new QTextEdit(this);
    m_textEdit->setObjectName(QStringLiteral("tbTextEditor"));
    m_textEdit->setAcceptRichText(false);
    m_textEdit->setFixedHeight(62);
    m_textEdit->setContextMenuPolicy(Qt::CustomContextMenu);
    m_textEdit->setStyleSheet(QStringLiteral(
        "QTextEdit { background: #ffffff; color: #121620; border: 1px solid #475569; "
        "border-radius: 5px; padding: 4px 8px; selection-background-color: #bfdbfe; selection-color: #1e293b; }"));
    m_textEdit->setPlaceholderText(QStringLiteral("Escribe aquí tus apuntes (selecciona palabras para cambiarles color) o usa el lápiz abajo…"));
    root->addWidget(m_textEdit);

    // Real-time visual spellcheck highlighter (red wavy underline; never exported to canvas/PDF).
    class TextSpellHighlighter final : public QSyntaxHighlighter {
    public:
        TextSpellHighlighter(QTextDocument* doc, HandwritingRecognizer* rec)
            : QSyntaxHighlighter(doc), m_rec(rec) {}

    protected:
        void highlightBlock(const QString& text) override {
            if (!m_rec) return;
            const SpellCorrector& sc = m_rec->spellCorrector();
            if (!sc.isReady() || !sc.isEnabled() || text.isEmpty()) return;

            QTextCharFormat badFmt;
            badFmt.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
            badFmt.setUnderlineColor(QColor(220, 38, 38));

            auto isAcronym = [](const QString& w) {
                if (w.size() < 2) return false;
                for (QChar c : w) {
                    if (!c.isLetter() || !c.isUpper()) return false;
                }
                return true;
            };
            auto isWordCh = [](QChar c) { return c.isLetter(); };

            const int n = text.size();
            int i = 0;
            while (i < n) {
                if (!isWordCh(text[i])) {
                    ++i;
                    continue;
                }
                const int s1 = i;
                while (i < n && isWordCh(text[i])) ++i;
                const int e1 = i;
                const QString w1 = text.mid(s1, e1 - s1);
                const bool digitLeft = (s1 > 0 && text[s1 - 1].isDigit());

                // Check OCR-hyphenated word pairs (e.g. "admini-tea") as a single token.
                if (i + 1 < n && (text[i] == QLatin1Char('-') || text[i] == QChar(0x2013)) && isWordCh(text[i + 1])) {
                    const int s2 = i + 1;
                    int j = s2;
                    while (j < n && isWordCh(text[j])) ++j;
                    const QString w2 = text.mid(s2, j - s2);
                    const bool digitRight = (j < n && text[j].isDigit());
                    if (!digitLeft && !digitRight && !isAcronym(w1) && !isAcronym(w2) &&
                        (!sc.isWordValid(w1) || !sc.isWordValid(w2))) {
                        setFormat(s1, j - s1, badFmt);
                    }
                    i = j;
                    continue;
                }

                const bool digitRight = (e1 < n && text[e1].isDigit());
                if (digitLeft || digitRight || w1.size() <= 1 || isAcronym(w1)) {
                    continue;
                }
                if (!sc.isWordValid(w1)) {
                    setFormat(s1, e1 - s1, badFmt);
                }
            }
        }

    private:
        HandwritingRecognizer* m_rec = nullptr;
    };
    m_spellHighlighter = new TextSpellHighlighter(m_textEdit->document(), m_hwRec);

    m_lblCharInfo = new QLabel(this);
    m_lblCharInfo->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10px;"));
    m_lblCharInfo->setMinimumHeight(14);
    root->addWidget(m_lblCharInfo);

    // Row 3: Collapsible full-width handwriting ink pad
    m_inkCard = new QFrame(this);
    m_inkCard->setStyleSheet(QStringLiteral("QFrame { background: #1a2130; border: 1px solid #30394b; border-radius: 6px; }"));
    auto* inkLay = new QVBoxLayout(m_inkCard);
    inkLay->setContentsMargins(6, 2, 6, 3);
    inkLay->setSpacing(2);

    auto* inkHdr = new QHBoxLayout();
    auto* lblInk = new QLabel(QStringLiteral("Escribir texto a mano:"), m_inkCard);
    lblInk->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 10.5px; color: #dbe4f3; border: none;"));
    m_lblInkHint = new QLabel(QStringLiteral("Escribe a lo ancho y pulsa 'Pasar al texto'."), m_inkCard);
    m_lblInkHint->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10px; border: none; margin-left: 6px;"));
    m_btnCorrect = new QPushButton(loadToolbarIcon(QStringLiteral("spell-fix"), 14), QStringLiteral("Corregir"), m_inkCard);
    m_btnCorrect->setIconSize(QSize(14, 14));
    m_btnCorrect->setObjectName(QStringLiteral("btnTbCorrectSpelling"));
    m_btnCorrect->setFocusPolicy(Qt::NoFocus);
    m_btnCorrect->setEnabled(m_hwRec && m_hwRec->spellCorrector().isReady());
    m_btnCorrect->setToolTip(QStringLiteral(
        "Revisar y corregir ortografía, guiones rotos (ej. admini-tea → administra),\n"
        "palabras separadas (Estable C e → establece), espacios tras ,/: y mayúsculas\n"
        "en medio de frase. Puedes deshacer con Ctrl+Z."));
    m_btnCorrect->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1c3a32; color: #bbf7d0; border: 1px solid #2f855a; font-weight: 600; padding: 2px 8px; }"
        "QPushButton:hover { background: #244f44; border-color: #4ade80; }"));

    m_btnAutoLower = new QToolButton(m_inkCard);
    m_btnAutoLower->setObjectName(QStringLiteral("btnTbAutoLower"));
    m_btnAutoLower->setText(QStringLiteral("aa auto"));
    m_btnAutoLower->setCheckable(true);
    m_btnAutoLower->setChecked(true);
    m_btnAutoLower->setFocusPolicy(Qt::NoFocus);
    m_btnAutoLower->setStyleSheet(QStringLiteral(
        "QToolButton { background: #222b3c; color: #cbd5e1; border: 1px solid #38455c; border-radius: 4px; padding: 2px 7px; font-size: 11px; }"
        "QToolButton:checked { background: #1e40af; color: #ffffff; border: 1px solid #60a5fa; font-weight: 600; }"
        "QToolButton:hover { border-color: #93c5fd; }"));
    m_btnAutoLower->setToolTip(QStringLiteral(
        "ACTIVO: evita mayúsculas iniciales accidentales en medio de frase al pasar a texto o corregir.\n"
        "Conserva inicios de oración, nombres propios, siglas y palabras en TODO MAYÚSCULAS.\n"
        "Desactívalo si deseas conservar mayúsculas en títulos o nombres comunes."));
    auto* btnRec = new QPushButton(QStringLiteral("Pasar al texto"), m_inkCard);
    btnRec->setObjectName(QStringLiteral("btnTbRecognizeInk"));
    btnRec->setFocusPolicy(Qt::NoFocus);
    btnRec->setEnabled(m_hwRec && m_hwRec->isReady());
    btnRec->setStyleSheet(QStringLiteral("QPushButton { background: #1e3a5f; border: 1px solid #4e7fb8; font-weight: bold; }"));
    auto* btnEraseInk = new QToolButton(m_inkCard);
    btnEraseInk->setObjectName(QStringLiteral("btnTbInkEraser"));
    btnEraseInk->setText(QStringLiteral("Borrador"));
    btnEraseInk->setCheckable(true);
    btnEraseInk->setFocusPolicy(Qt::NoFocus);
    btnEraseInk->setToolTip(QStringLiteral("Activar borrador en esta área (también puedes mantener el botón borrador del lápiz Huion o clic derecho)."));
    btnEraseInk->setStyleSheet(QStringLiteral(
        "QToolButton:checked { background: #7f1d1d; color: #fecaca; border: 1px solid #ef4444; font-weight: bold; }"));
    auto* btnClrInk = new QPushButton(QStringLiteral("Limpiar"), m_inkCard);
    btnClrInk->setFocusPolicy(Qt::NoFocus);
    btnClrInk->setToolTip(QStringLiteral("Limpiar todo el trazo de esta área"));
    inkHdr->addWidget(lblInk);
    inkHdr->addWidget(m_lblInkHint, 1);
    inkHdr->addWidget(m_btnCorrect);
    inkHdr->addWidget(m_btnAutoLower);
    inkHdr->addWidget(btnRec);
    inkHdr->addWidget(btnEraseInk);
    inkHdr->addWidget(btnClrInk);
    inkLay->addLayout(inkHdr);

    m_inkPad = new MiniInkPadWidget(m_inkCard);
    m_inkPad->setFixedHeight(96);
    m_inkPad->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(btnEraseInk, &QToolButton::toggled, m_inkPad, &MiniInkPadWidget::setEraserMode);
    connect(m_inkPad, &MiniInkPadWidget::eraserModeChanged, btnEraseInk, &QToolButton::setChecked);
    inkLay->addWidget(m_inkPad);
    root->addWidget(m_inkCard);

    buildSymbolsPanel();
    refreshEditorFont();
    updateActiveColorBadge();

    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= 0) {
            m_fontSizePt = m_cmbFontSize->itemData(idx).toDouble();
            refreshEditorFont();
            emitCurrentText();
            emit fontSizeChanged(m_fontSizePt);
        }
    });
    connect(m_textEdit, &QTextEdit::textChanged, this, &TextBuilderBar::emitCurrentText);
    connect(m_textEdit, &QTextEdit::cursorPositionChanged, this, &TextBuilderBar::syncBoldButtonState);
    connect(m_textEdit, &QTextEdit::selectionChanged, this, &TextBuilderBar::syncBoldButtonState);
    auto* scTbBold = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_B), m_textEdit);
    scTbBold->setContext(Qt::WidgetShortcut);
    connect(scTbBold, &QShortcut::activated, this, &TextBuilderBar::toggleBoldOnSelectionOrCursor);
    connect(m_textEdit, &QWidget::customContextMenuRequested, this, &TextBuilderBar::showSpellContextMenu);
    connect(m_textEdit, &QTextEdit::undoAvailable, m_btnUndo, &QPushButton::setEnabled);
    connect(m_textEdit, &QTextEdit::redoAvailable, m_btnRedo, &QPushButton::setEnabled);
    connect(m_btnUndo, &QPushButton::clicked, m_textEdit, &QTextEdit::undo);
    connect(m_btnRedo, &QPushButton::clicked, m_textEdit, &QTextEdit::redo);
    connect(btnBullet, &QPushButton::clicked, this, [this]() { insertTextToken(QStringLiteral("• ")); });
    connect(btnParen, &QPushButton::clicked, this, [this]() { insertPairOrWrap(QStringLiteral("("), QStringLiteral(")")); });
    connect(btnBrk, &QPushButton::clicked, this, [this]() { insertPairOrWrap(QStringLiteral("["), QStringLiteral("]")); });
    connect(btnQ, &QPushButton::clicked, this, [this]() { insertPairOrWrap(QStringLiteral("¿"), QStringLiteral("?")); });
    connect(btnClear, &QPushButton::clicked, this, &TextBuilderBar::clearEditor);
    connect(m_btnSymbols, &QToolButton::clicked, this, [this]() {
        emit drawerToggleRequested(m_symbolsPanel, QStringLiteral("Símbolos y Signos"));
    });
    connect(m_btnInkToggle, &QToolButton::toggled, this, &TextBuilderBar::setInkPadVisible);
    connect(m_btnCorrect, &QPushButton::clicked, this, &TextBuilderBar::onCorrectTextClicked);
    connect(btnRec, &QPushButton::clicked, this, &TextBuilderBar::onRecognizeInkClicked);
    connect(btnClrInk, &QPushButton::clicked, this, [this]() { if (m_inkPad) m_inkPad->clear(); });
    connect(m_btnCommitNew, &QPushButton::clicked, this, &TextBuilderBar::commitAndNewRequested);
    connect(m_btnAccept, &QPushButton::clicked, this, &TextBuilderBar::acceptRequested);
    connect(btnCancel, &QPushButton::clicked, this, &TextBuilderBar::cancelRequested);
}

void TextBuilderBar::buildSymbolsPanel() {
    m_symbolsPanel = makeSearchableSymbolsWidget(
        this, false, [this](const QString& sym) { insertTextToken(sym); }, QStringLiteral("tb"));
}

void TextBuilderBar::beginSession(const QString& fontFamily,
                                  const QColor& baseInkColor,
                                  double fontSizePt,
                                  const TextItem& initialItem,
                                  bool editMode) {
    m_fontFamily = fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily;
    m_baseInkColor = baseInkColor.isValid() ? baseInkColor : QColor(18, 22, 32);
    m_activeColor = m_baseInkColor;
    m_editMode = editMode;
    m_fontSizePt = selectSizeInCombo(m_cmbFontSize, fontSizePt > 0.0 ? fontSizePt : 15.0);
    if (m_btnCommitNew) m_btnCommitNew->setVisible(!editMode);
    if (m_btnAccept) m_btnAccept->setText(editMode ? QStringLiteral("Guardar cambios") : QStringLiteral("Insertar"));
    if (m_inkPad) m_inkPad->clear();
    refreshEditorFont();
    updateActiveColorBadge();
    setFromTextItem(initialItem);
    rehighlightSpelling();
    if (m_textEdit) m_textEdit->setFocus();
}

void TextBuilderBar::rehighlightSpelling() {
    if (m_spellHighlighter) m_spellHighlighter->rehighlight();
}

int TextBuilderBar::cursorPosition() const {
    return m_textEdit ? m_textEdit->textCursor().position() : 0;
}

void TextBuilderBar::restoreCursorPosition(int pos) {
    if (!m_textEdit) return;
    QTextCursor c = m_textEdit->textCursor();
    const int len = m_textEdit->toPlainText().size();
    c.setPosition(std::clamp(pos, 0, len));
    m_textEdit->setTextCursor(c);
}

void TextBuilderBar::setActiveColor(const QColor& col) {
    if (!col.isValid()) return;
    m_activeColor = col;
    updateActiveColorBadge();
}

void TextBuilderBar::onCorrectTextClicked() {
    if (!m_textEdit || !m_hwRec) return;
    const SpellCorrector& sc = m_hwRec->spellCorrector();
    const QString orig = m_textEdit->toPlainText();
    if (orig.isEmpty()) {
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("No hay texto para corregir."));
        return;
    }

    const bool autoLower = (!m_btnAutoLower || m_btnAutoLower->isChecked());
    const QStringList lines = orig.split(QLatin1Char('\n'));
    QStringList fixedLines;
    fixedLines.reserve(lines.size());
    for (const QString& ln : lines) {
        QString fixed = SpellCorrector::normalizePunctuationSpacing(ln);
        fixed = sc.correctLine(fixed);
        if (autoLower) {
            fixed = sc.normalizeMidSentenceCase(fixed);
        }
        fixedLines << fixed;
    }
    const QString updated = fixedLines.join(QLatin1Char('\n'));
    if (updated == orig) {
        rehighlightSpelling();
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Ortografía correcta ✓."));
        return;
    }

    // Minimal common-prefix/common-suffix replacement inside one undo block preserves
    // untouched color spans on the rest of the paragraph and makes Ctrl+Z atomic.
    int prefix = 0;
    const int minLen = std::min(orig.size(), updated.size());
    while (prefix < minLen && orig[prefix] == updated[prefix]) {
        ++prefix;
    }
    int origEnd = orig.size();
    int updEnd = updated.size();
    while (origEnd > prefix && updEnd > prefix && orig[origEnd - 1] == updated[updEnd - 1]) {
        --origEnd;
        --updEnd;
    }

    QTextCursor c(m_textEdit->document());
    c.beginEditBlock();
    c.setPosition(prefix);
    c.setPosition(origEnd, QTextCursor::KeepAnchor);
    c.insertText(updated.mid(prefix, updEnd - prefix));
    c.endEditBlock();
    m_textEdit->setTextCursor(c);
    rehighlightSpelling();
    if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Texto corregido ✓ (Ctrl+Z para deshacer)."));
}

void TextBuilderBar::showSpellContextMenu(const QPoint& pos) {
    if (!m_textEdit) return;
    QMenu* menu = m_textEdit->createStandardContextMenu();
    if (m_hwRec) {
        const SpellCorrector& sc = m_hwRec->spellCorrector();
        if (sc.isReady() && sc.isEnabled()) {
            QTextCursor wordCur = m_textEdit->cursorForPosition(pos);
            const QString blockText = wordCur.block().text();
            const int rel = wordCur.positionInBlock();
            auto isWordCh = [](QChar ch) { return ch.isLetter() || ch == QLatin1Char('-') || ch == QChar(0x2013); };
            int s = rel;
            while (s > 0 && isWordCh(blockText[s - 1])) --s;
            int e = rel;
            while (e < blockText.size() && isWordCh(blockText[e])) ++e;
            while (s < e && !blockText[s].isLetter()) ++s;
            while (e > s && !blockText[e - 1].isLetter()) --e;
            if (e > s) {
                const QString rawWord = blockText.mid(s, e - s);
                const QString queryWord = rawWord.contains(QLatin1Char('-')) || rawWord.contains(QChar(0x2013))
                                              ? QString(rawWord).remove(QLatin1Char('-')).remove(QChar(0x2013))
                                              : rawWord;
                const bool bad = (rawWord != queryWord) ? !sc.isWordValid(queryWord) : !sc.isWordValid(rawWord);
                const QStringList suggs = bad ? sc.suggestionsForWord(queryWord, 6)
                                              : (rawWord != queryWord ? QStringList{queryWord} : QStringList{});
                if (!suggs.isEmpty() || bad || rawWord != queryWord) {
                    QAction* firstAct = menu->actions().isEmpty() ? nullptr : menu->actions().first();
                    if (rawWord != queryWord && sc.isWordValid(queryWord)) {
                        QAction* actJoin = new QAction(QStringLiteral("Corregir → «%1»").arg(queryWord), menu);
                        menu->insertAction(firstAct, actJoin);
                        const int absS = wordCur.block().position() + s;
                        const int absE = wordCur.block().position() + e;
                        connect(actJoin, &QAction::triggered, this, [this, absS, absE, queryWord]() {
                            QTextCursor c(m_textEdit->document());
                            c.setPosition(absS);
                            c.setPosition(absE, QTextCursor::KeepAnchor);
                            c.insertText(queryWord);
                        });
                    }
                    for (const QString& sug : suggs) {
                        QAction* actSug = new QAction(QStringLiteral("Corregir → «%1»").arg(sug), menu);
                        QFont bf = actSug->font();
                        bf.setBold(true);
                        actSug->setFont(bf);
                        menu->insertAction(firstAct, actSug);
                        const int absS = wordCur.block().position() + s;
                        const int absE = wordCur.block().position() + e;
                        connect(actSug, &QAction::triggered, this, [this, absS, absE, sug]() {
                            QTextCursor c(m_textEdit->document());
                            c.setPosition(absS);
                            c.setPosition(absE, QTextCursor::KeepAnchor);
                            c.insertText(sug);
                        });
                    }
                    if (!suggs.isEmpty() || rawWord != queryWord) {
                        menu->insertSeparator(firstAct);
                    }
                }
            }
            QAction* actAll = new QAction(QStringLiteral("✓ Revisar y corregir todo"), menu);
            connect(actAll, &QAction::triggered, this, &TextBuilderBar::onCorrectTextClicked);
            menu->addSeparator();
            menu->addAction(actAll);
        }
    }
    menu->exec(m_textEdit->mapToGlobal(pos));
    menu->deleteLater();
}

void TextBuilderBar::setFromTextItem(const TextItem& item) {
    if (!m_textEdit) return;
    QSignalBlocker blk(m_textEdit);
    m_textEdit->clear();
    if (!item.text.isEmpty()) {
        QTextCursor c(m_textEdit->document());
        QTextCharFormat baseFmt;
        baseFmt.setForeground(item.color.isValid() ? item.color : m_baseInkColor);
        baseFmt.setFontWeight(QFont::Normal);
        c.insertText(item.text, baseFmt);
        if (!item.colorSpans.isEmpty()) {
            const int len = item.text.size();
            for (const auto& sp : item.colorSpans) {
                if (sp.start < 0 || sp.start >= len || sp.length <= 0 || !sp.color.isValid()) continue;
                c.setPosition(sp.start);
                c.setPosition(std::min(len, sp.start + sp.length), QTextCursor::KeepAnchor);
                QTextCharFormat fmt;
                fmt.setForeground(sp.color);
                c.mergeCharFormat(fmt);
            }
        }
        if (!item.boldSpans.isEmpty()) {
            const int len = item.text.size();
            for (const auto& br : item.boldSpans) {
                if (br.start < 0 || br.start >= len || br.length <= 0) continue;
                c.setPosition(br.start);
                c.setPosition(std::min(len, br.start + br.length), QTextCursor::KeepAnchor);
                QTextCharFormat fmt;
                fmt.setFontWeight(QFont::Bold);
                c.mergeCharFormat(fmt);
            }
        }
        c.movePosition(QTextCursor::End);
        m_textEdit->setTextCursor(c);
    }
    syncBoldButtonState();
    emitCurrentText();
}

TextItem TextBuilderBar::resultTextItem(const QPointF& anchorPos) const {
    TextItem out;
    out.pos = anchorPos;
    out.fontFamily = m_fontFamily;
    out.fontSize = m_fontSizePt;
    out.color = m_baseInkColor;
    if (!m_textEdit) return out;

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
            const QColor fc = frag.charFormat().foreground().color();
            const bool isBold = (frag.charFormat().fontWeight() >= QFont::Bold);
            const int st = full.size();
            full += t;
            appendColorRun(spans, st, t.size(), fc.isValid() ? fc : m_baseInkColor);
            if (isBold) {
                appendRangeRun(bolds, st, t.size());
            }
        }
    }
    out.text = full;
    out.boldSpans = std::move(bolds);
    if (!spans.isEmpty()) {
        bool multi = false;
        const QColor firstCol = spans.first().color;
        for (const auto& s : spans) {
            if (s.color.rgb() != firstCol.rgb()) {
                multi = true;
                break;
            }
        }
        out.color = firstCol;
        if (multi) out.colorSpans = spans;
    }
    return out;
}

bool TextBuilderBar::isInkPadVisible() const {
    return m_inkCard && m_inkCard->isVisible();
}

void TextBuilderBar::setInkPadVisible(bool visible) {
    if (m_inkCard) m_inkCard->setVisible(visible);
    if (m_btnInkToggle && m_btnInkToggle->isChecked() != visible) {
        QSignalBlocker blk(m_btnInkToggle);
        m_btnInkToggle->setChecked(visible);
    }
    if (layout()) layout()->activate();
    updateGeometry();
    emit inkPadVisibilityChanged(visible);
}

void TextBuilderBar::applySelectionOrCursorColor(const QColor& color) {
    if (!color.isValid() || !m_textEdit) return;
    m_activeColor = color;
    QTextCharFormat fmt;
    fmt.setForeground(color);
    QTextCursor c = m_textEdit->textCursor();
    if (c.hasSelection()) {
        c.mergeCharFormat(fmt);
        m_textEdit->setTextCursor(c);
    } else {
        m_textEdit->mergeCurrentCharFormat(fmt);
    }
    updateActiveColorBadge();
    emitCurrentText();
    m_textEdit->setFocus();
}

void TextBuilderBar::toggleBoldOnSelectionOrCursor() {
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
    emitCurrentText();
    m_textEdit->setFocus();
}

void TextBuilderBar::syncBoldButtonState() {
    if (!m_btnBold || !m_textEdit) return;
    const QTextCursor c = m_textEdit->textCursor();
    const bool isBold = (c.charFormat().fontWeight() >= QFont::Bold);
    QSignalBlocker b(m_btnBold);
    m_btnBold->setChecked(isBold);
}

void TextBuilderBar::openColorGuideDialog() {
    QColor picked;
    if (execHarmonicColorPaletteDialog(window(), m_activeColor, picked, nullptr, nullptr, &m_activeColorDlg)) {
        applySelectionOrCursorColor(picked);
    }
}

void TextBuilderBar::cycleFontSizeGroup(const QVector<double>& presetsPt) {
    cycleComboPresets(m_cmbFontSize, presetsPt);
}

void TextBuilderBar::selectFontSizePreset(double ptSize) {
    m_fontSizePt = selectSizeInCombo(m_cmbFontSize, ptSize);
    refreshEditorFont();
    emitCurrentText();
}

void TextBuilderBar::pasteIntoEditor() {
    if (m_textEdit) {
        m_textEdit->paste();
        m_textEdit->setFocus();
    }
}

void TextBuilderBar::insertPairOrWrap(const QString& openStr, const QString& closeStr) {
    if (!m_textEdit) return;
    QTextCursor c = m_textEdit->textCursor();
    QTextCharFormat fmt;
    fmt.setForeground(m_activeColor);
    const QString sel = c.selectedText();
    if (!sel.isEmpty()) {
        c.beginEditBlock();
        c.insertText(openStr + sel + closeStr, fmt);
        c.endEditBlock();
    } else {
        c.insertText(openStr + closeStr, fmt);
        c.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, closeStr.size());
    }
    m_textEdit->setTextCursor(c);
    m_textEdit->setFocus();
}

void TextBuilderBar::insertTextToken(const QString& token) {
    if (m_externalSnippetSink) {
        m_externalSnippetSink(token);
        return;
    }
    if (!m_textEdit) return;
    QTextCharFormat fmt;
    fmt.setForeground(m_activeColor);
    QTextCursor c = m_textEdit->textCursor();
    c.insertText(token, fmt);
    m_textEdit->setTextCursor(c);
    m_textEdit->setFocus();
}

void TextBuilderBar::clearEditor() {
    if (!m_textEdit) return;
    QTextCursor c = m_textEdit->textCursor();
    c.beginEditBlock();
    c.select(QTextCursor::Document);
    c.removeSelectedText();
    c.endEditBlock();
    m_textEdit->setFocus();
    emitCurrentText();
}

void TextBuilderBar::refreshEditorFont() {
    if (!m_textEdit) return;
    QFont f(m_fontFamily);
    f.setPointSizeF(std::clamp(m_fontSizePt * 1.15, 11.0, 24.0));
    m_textEdit->setFont(f);
}

void TextBuilderBar::updateActiveColorBadge() {
    if (!m_lblActiveColorChip) return;
    const QString lumText = (m_activeColor.lightness() > 145) ? QStringLiteral("#111827") : QStringLiteral("#f8fafc");
    m_lblActiveColorChip->setText(QStringLiteral("Activo"));
    m_lblActiveColorChip->setStyleSheet(QStringLiteral(
        "QLabel { background: %1; color: %2; border: 1px solid #cbd5e1; border-radius: 4px; "
        "padding: 0 6px; font-size: 10px; font-weight: bold; }")
                                            .arg(m_activeColor.name(), lumText));
}

void TextBuilderBar::emitCurrentText() {
    const TextItem item = resultTextItem();
    const bool hasContent = !item.text.trimmed().isEmpty();
    if (m_lblCharInfo) {
        m_lblCharInfo->setText(QStringLiteral("Fuente: %1 · %2 pt · %3 caracteres")
                                   .arg(m_fontFamily)
                                   .arg(QString::number(m_fontSizePt, 'g', 3))
                                   .arg(item.text.size()));
    }
    emit activeTextChanged(item, hasContent);
}

void TextBuilderBar::onRecognizeInkClicked() {
    if (!m_hwRec || !m_hwRec->isReady() || !m_inkPad || m_inkPad->strokes().isEmpty()) {
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Escribe una palabra o frase antes de convertir."));
        return;
    }
    const auto lines = m_hwRec->recognizeStrokes(m_inkPad->strokes());
    QStringList outLines;
    for (const auto& l : lines) {
        if (!l.text.trimmed().isEmpty()) outLines << l.text.trimmed();
    }
    if (outLines.isEmpty()) {
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("No se pudo reconocer el trazo. Intenta escribirlo más claro."));
        return;
    }
    QString rec = outLines.join(QLatin1Char(' ')).trimmed();
    if (rec.isEmpty()) {
        if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("No se pudo reconocer el trazo. Intenta escribirlo más claro."));
        return;
    }
    QString toInsert = rec;
    if (m_textEdit) {
        const QString full = m_textEdit->toPlainText();
        const QTextCursor cur = m_textEdit->textCursor();
        const int selStart = std::clamp(cur.selectionStart(), 0, static_cast<int>(full.size()));
        const int selEnd = std::clamp(cur.selectionEnd(), selStart, static_cast<int>(full.size()));
        const bool autoLower = (!m_btnAutoLower || m_btnAutoLower->isChecked());
        const bool prevIsLetter = (selStart > 0 && full.at(selStart - 1).isLetter());
        const bool nextIsLetter = (selEnd < full.size() && full.at(selEnd).isLetter());

        // Extract word immediately before cursor to detect in-word letter edits and ALL-CAPS words.
        int ws = selStart;
        while (ws > 0 && full.at(ws - 1).isLetter()) --ws;
        const QString prevWord = full.mid(ws, selStart - ws);
        bool prevWordAllUpper = (prevWord.size() >= 2);
        for (QChar ch : prevWord) {
            if (!ch.isUpper()) { prevWordAllUpper = false; break; }
        }
        bool recAllLetters = !rec.isEmpty();
        for (QChar ch : rec) {
            if (!ch.isLetter()) { recAllLetters = false; break; }
        }

        if (prevIsLetter && nextIsLetter) {
            // Cursor is directly inside a word (e.g. "Estable|e" + "C" -> "Establece"):
            // attach cleanly with NO spaces and lowercase unless editing an ALL-CAPS word.
            if (autoLower && !prevWordAllUpper && recAllLetters) {
                rec = rec.toLower();
            }
            toInsert = rec;
        } else if (prevIsLetter && !nextIsLetter && recAllLetters && !prevWordAllUpper &&
                   m_hwRec->spellCorrector().isReady() &&
                   !m_hwRec->spellCorrector().isWordValid(prevWord) &&
                   m_hwRec->spellCorrector().isWordValid(prevWord + rec.toLower())) {
            // Cursor completes an unfinished/misspelled word (e.g. "establ|" + "ece" -> "establece").
            if (autoLower) {
                rec = rec.toLower();
            }
            toInsert = rec;
        } else {
            if (autoLower) {
                rec = m_hwRec->normalizeMidSentenceCase(rec, full.left(selStart));
                toInsert = rec;
            }
            if (selStart > 0) {
                const QChar prev = full.at(selStart - 1);
                const bool isOpening = QStringLiteral("([{«\"'¿¡-/\n").contains(prev);
                const bool punctNeedsSpace = (prev == QLatin1Char(',') || prev == QLatin1Char(';') || prev == QLatin1Char(':')) &&
                                             toInsert.at(0).isLetter();
                if ((!prev.isSpace() && !isOpening && !toInsert.startsWith(QLatin1Char(' ')) &&
                     !QStringLiteral(".,;:!?)]}»").contains(toInsert.at(0))) ||
                    punctNeedsSpace) {
                    toInsert.prepend(QLatin1Char(' '));
                }
            }
            if (selEnd < full.size()) {
                const QChar next = full.at(selEnd);
                if (next.isLetterOrNumber() && !toInsert.endsWith(QLatin1Char(' '))) {
                    toInsert.append(QLatin1Char(' '));
                }
            }
        }
    } else if (!m_btnAutoLower || m_btnAutoLower->isChecked()) {
        rec = m_hwRec->normalizeMidSentenceCase(rec);
        toInsert = rec;
    }
    insertTextToken(toInsert);
    m_inkPad->clear();
    if (m_lblInkHint) m_lblInkHint->setText(QStringLiteral("Insertado: «%1».").arg(rec));
}

// ============================================================================
// PlaneBuilderBar
// ============================================================================

PlaneBuilderBar::PlaneBuilderBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("planeBuilderBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(barStyleSheet());

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(6, 5, 6, 5);
    row->setSpacing(5);

    auto* badge = new QToolButton(this);
    badge->setIcon(loadToolbarIcon(QStringLiteral("mode-plane"), 15));
    badge->setIconSize(QSize(14, 14));
    badge->setText(QStringLiteral("Planos"));
    badge->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    badge->setFocusPolicy(Qt::NoFocus);
    badge->setStyleSheet(QStringLiteral(
        "QToolButton { background: #3b2f6e; color: #ede9fe; border: 1px solid #8b5cf6; border-radius: 4px; "
        "padding: 1px 6px; font-weight: bold; font-size: 11px; }"));
    row->addWidget(badge);

    m_btnMode2D = new QToolButton(this);
    m_btnMode2D->setText(QStringLiteral("2D"));
    m_btnMode2D->setCheckable(true);
    m_btnMode2D->setFocusPolicy(Qt::NoFocus);

    m_btnMode3D = new QToolButton(this);
    m_btnMode3D->setText(QStringLiteral("3D"));
    m_btnMode3D->setCheckable(true);
    m_btnMode3D->setFocusPolicy(Qt::NoFocus);
    row->addWidget(m_btnMode2D);
    row->addWidget(m_btnMode3D);

    row->addWidget(new QLabel(QStringLiteral("Tam:"), this));
    m_spinScale = new QDoubleSpinBox(this);
    m_spinScale->setRange(56.0, 420.0);
    m_spinScale->setSingleStep(10.0);
    m_spinScale->setDecimals(0);
    m_spinScale->setSuffix(QStringLiteral(" pt"));
    m_spinScale->setFixedWidth(70);
    row->addWidget(m_spinScale);

    m_chkGrid = new QCheckBox(QStringLiteral("Cuad."), this);
    m_chkZero = new QCheckBox(QStringLiteral("0"), this);
    row->addWidget(m_chkGrid);
    row->addWidget(m_chkZero);

    m_chkPosX = new QCheckBox(QStringLiteral("+X"), this);
    m_chkNegX = new QCheckBox(QStringLiteral("−X"), this);
    m_chkPosY = new QCheckBox(QStringLiteral("+Y"), this);
    m_chkNegY = new QCheckBox(QStringLiteral("−Y"), this);
    m_chkPosZ = new QCheckBox(QStringLiteral("+Z"), this);
    m_chkNegZ = new QCheckBox(QStringLiteral("−Z"), this);
    row->addWidget(m_chkPosX);
    row->addWidget(m_chkNegX);
    row->addWidget(m_chkPosY);
    row->addWidget(m_chkNegY);
    row->addWidget(m_chkPosZ);
    row->addWidget(m_chkNegZ);

    auto* btnFull = new QPushButton(QStringLiteral("4 cuad."), this);
    btnFull->setFocusPolicy(Qt::NoFocus);
    auto* btnQ1 = new QPushButton(QStringLiteral("Solo +X,+Y"), this);
    btnQ1->setFocusPolicy(Qt::NoFocus);
    row->addWidget(btnFull);
    row->addWidget(btnQ1);

    row->addStretch(1);

    m_btnInspector = new QToolButton(this);
    m_btnInspector->setObjectName(QStringLiteral("btnPbInspectorDrawer"));
    m_btnInspector->setIcon(loadToolbarIcon(QStringLiteral("axes-points"), 15));
    m_btnInspector->setIconSize(QSize(14, 14));
    m_btnInspector->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnInspector->setText(QStringLiteral("Ejes y Puntos"));
    m_btnInspector->setCheckable(true);
    m_btnInspector->setFocusPolicy(Qt::NoFocus);
    row->addWidget(m_btnInspector);

    m_btnCommitNew = new QPushButton(loadToolbarIcon(QStringLiteral("check-commit"), 14), QStringLiteral("Fijar"), this);
    m_btnCommitNew->setIconSize(QSize(14, 14));
    m_btnCommitNew->setObjectName(QStringLiteral("btnBuilderCommit"));
    m_btnCommitNew->setFocusPolicy(Qt::NoFocus);
    m_btnCommitNew->setToolTip(QStringLiteral("Fijar este plano en la hoja y continuar con otro bloque"));
    row->addWidget(m_btnCommitNew);

    m_btnAccept = new QPushButton(QStringLiteral("Insertar plano"), this);
    m_btnAccept->setObjectName(QStringLiteral("btnBuilderAccept"));
    m_btnAccept->setFocusPolicy(Qt::NoFocus);
    row->addWidget(m_btnAccept);

    auto* btnCancel = new QPushButton(this);
    btnCancel->setIcon(loadToolbarIcon(QStringLiteral("close-x"), 13));
    btnCancel->setIconSize(QSize(13, 13));
    btnCancel->setObjectName(QStringLiteral("btnBuilderCancel"));
    btnCancel->setFixedWidth(28);
    btnCancel->setFocusPolicy(Qt::NoFocus);
    row->addWidget(btnCancel);

    buildInspectorPanel();

    auto syncMode = [this](bool is3D) {
        m_btnMode2D->blockSignals(true);
        m_btnMode3D->blockSignals(true);
        m_btnMode2D->setChecked(!is3D);
        m_btnMode3D->setChecked(is3D);
        m_btnMode2D->blockSignals(false);
        m_btnMode3D->blockSignals(false);
        m_chkPosZ->setVisible(is3D);
        m_chkNegZ->setVisible(is3D);
        if (m_spinPtZ) m_spinPtZ->setVisible(is3D);
        if (m_axisTabs) m_axisTabs->setTabVisible(2, is3D);
        syncUiToPlane();
    };
    connect(m_btnMode2D, &QToolButton::clicked, this, [syncMode]() { syncMode(false); });
    connect(m_btnMode3D, &QToolButton::clicked, this, [syncMode]() { syncMode(true); });
    connect(btnFull, &QPushButton::clicked, this, [this]() {
        m_chkPosX->setChecked(true);
        m_chkNegX->setChecked(true);
        m_chkPosY->setChecked(true);
        m_chkNegY->setChecked(true);
        syncUiToPlane();
    });
    connect(btnQ1, &QPushButton::clicked, this, [this]() {
        m_chkPosX->setChecked(true);
        m_chkNegX->setChecked(false);
        m_chkPosY->setChecked(true);
        m_chkNegY->setChecked(false);
        syncUiToPlane();
    });
    for (QCheckBox* cb : {m_chkGrid, m_chkZero, m_chkPosX, m_chkNegX, m_chkPosY, m_chkNegY, m_chkPosZ, m_chkNegZ}) {
        connect(cb, &QCheckBox::toggled, this, [this](bool) { syncUiToPlane(); });
    }
    connect(m_spinScale, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { syncUiToPlane(); });
    connect(m_btnInspector, &QToolButton::clicked, this, [this]() {
        emit drawerToggleRequested(m_inspectorPanel, QStringLiteral("Ejes, Líneas y Puntos"));
    });
    connect(m_btnCommitNew, &QPushButton::clicked, this, &PlaneBuilderBar::commitAndNewRequested);
    connect(m_btnAccept, &QPushButton::clicked, this, &PlaneBuilderBar::acceptRequested);
    connect(btnCancel, &QPushButton::clicked, this, &PlaneBuilderBar::cancelRequested);
}

void PlaneBuilderBar::buildInspectorPanel() {
    m_inspectorPanel = new QWidget(this);
    m_inspectorPanel->setObjectName(QStringLiteral("pbInspectorPanel"));
    m_inspectorPanel->setStyleSheet(drawerStyleSheet());
    m_inspectorPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto* lay = new QVBoxLayout(m_inspectorPanel);
    lay->setContentsMargins(5, 5, 5, 5);
    lay->setSpacing(4);

    m_mainTabs = new QTabWidget(m_inspectorPanel);
    m_mainTabs->setMinimumHeight(80);
    m_mainTabs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto* tabAxes = new QWidget(m_mainTabs);
    auto* axesLay = new QVBoxLayout(tabAxes);
    axesLay->setContentsMargins(4, 4, 4, 4);
    m_axisTabs = new QTabWidget(tabAxes);
    buildAxisTab(m_axisTabs, 0, QStringLiteral("Eje X"));
    buildAxisTab(m_axisTabs, 1, QStringLiteral("Eje Y"));
    buildAxisTab(m_axisTabs, 2, QStringLiteral("Eje Z"));
    axesLay->addWidget(m_axisTabs);
    m_mainTabs->addTab(tabAxes, loadToolbarIcon(QStringLiteral("axes-points"), 14), QStringLiteral("Ejes / Líneas"));

    auto* tabPts = new QWidget(m_mainTabs);
    auto* ptsLay = new QVBoxLayout(tabPts);
    ptsLay->setContentsMargins(6, 6, 6, 6);
    ptsLay->setSpacing(5);

    auto* pf1 = new QHBoxLayout();
    m_spinPtX = new QDoubleSpinBox(tabPts);
    m_spinPtX->setRange(-100000.0, 100000.0);
    m_spinPtX->setDecimals(2);
    m_spinPtY = new QDoubleSpinBox(tabPts);
    m_spinPtY->setRange(-100000.0, 100000.0);
    m_spinPtY->setDecimals(2);
    m_spinPtZ = new QDoubleSpinBox(tabPts);
    m_spinPtZ->setRange(-100000.0, 100000.0);
    m_spinPtZ->setDecimals(2);
    pf1->addWidget(new QLabel(QStringLiteral("X:"), tabPts));
    pf1->addWidget(m_spinPtX, 1);
    pf1->addWidget(new QLabel(QStringLiteral("Y:"), tabPts));
    pf1->addWidget(m_spinPtY, 1);
    pf1->addWidget(m_spinPtZ, 1);
    ptsLay->addLayout(pf1);

    auto* pf2 = new QHBoxLayout();
    m_editPtLabel = new QLineEdit(tabPts);
    m_editPtLabel->setPlaceholderText(QStringLiteral("Etiqueta (vacío = coord.)"));
    m_btnPtColor = new QToolButton(tabPts);
    m_btnPtColor->setFixedSize(24, 24);
    auto syncColorBtn = [this]() {
        m_btnPtColor->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: 1px solid #cbd5e1; border-radius: 4px; }").arg(m_activePointColor.name()));
    };
    syncColorBtn();
    connect(m_btnPtColor, &QToolButton::clicked, this, [this, syncColorBtn]() {
        const QColor c = QColorDialog::getColor(m_activePointColor, window(), QStringLiteral("Color del punto"), QColorDialog::DontUseNativeDialog);
        if (c.isValid()) {
            m_activePointColor = c;
            syncColorBtn();
        }
    });
    pf2->addWidget(m_editPtLabel, 1);
    pf2->addWidget(m_btnPtColor);
    ptsLay->addLayout(pf2);

    auto* pf3 = new QHBoxLayout();
    m_chkPtVector = new QCheckBox(QStringLiteral("Vector desde (0,0)"), tabPts);
    auto* btnAddPt = new QPushButton(QStringLiteral("+ Añadir"), tabPts);
    auto* btnDelPt = new QPushButton(QStringLiteral("Quitar"), tabPts);
    auto* btnClrPts = new QPushButton(QStringLiteral("Limpiar"), tabPts);
    pf3->addWidget(m_chkPtVector, 1);
    pf3->addWidget(btnAddPt);
    pf3->addWidget(btnDelPt);
    pf3->addWidget(btnClrPts);
    ptsLay->addLayout(pf3);

    auto* batchRow = new QHBoxLayout();
    m_editBatchPoints = new QLineEdit(tabPts);
    m_editBatchPoints->setPlaceholderText(QStringLiteral("(-1, 1), (2, 5)…"));
    auto* btnBatch = new QPushButton(QStringLiteral("Poner"), tabPts);
    batchRow->addWidget(m_editBatchPoints, 1);
    batchRow->addWidget(btnBatch);
    ptsLay->addLayout(batchRow);

    m_tblPoints = new QTableWidget(0, 4, tabPts);
    m_tblPoints->setMinimumHeight(60);
    m_tblPoints->setHorizontalHeaderLabels({QStringLiteral("Coord."), QStringLiteral("Etiq."), QStringLiteral("Vec"), QStringLiteral("Col")});
    m_tblPoints->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_tblPoints->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_tblPoints->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tblPoints->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tblPoints->verticalHeader()->setVisible(false);
    m_tblPoints->verticalHeader()->setDefaultSectionSize(22);
    m_tblPoints->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tblPoints->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ptsLay->addWidget(m_tblPoints, 1);

    connect(btnAddPt, &QPushButton::clicked, this, [this]() {
        addCoordinatePoint(m_spinPtX->value(), m_spinPtY->value(), m_plane.is3D ? m_spinPtZ->value() : 0.0,
                           m_editPtLabel->text().trimmed(), m_chkPtVector->isChecked(), m_activePointColor);
        m_editPtLabel->clear();
    });
    connect(btnBatch, &QPushButton::clicked, this, [this]() {
        if (addCoordinatePointsFromText(m_editBatchPoints->text(), m_chkPtVector->isChecked()) > 0) m_editBatchPoints->clear();
    });
    connect(btnDelPt, &QPushButton::clicked, this, [this]() {
        const int r = m_tblPoints->currentRow();
        if (r >= 0 && r < m_plane.points.size()) {
            m_plane.points.removeAt(r);
            rebuildPointsTable();
            emit planeChanged(m_plane);
        }
    });
    connect(btnClrPts, &QPushButton::clicked, this, [this]() {
        m_plane.points.clear();
        rebuildPointsTable();
        emit planeChanged(m_plane);
    });

    m_mainTabs->addTab(tabPts, loadToolbarIcon(QStringLiteral("point-pin"), 14), QStringLiteral("Puntos"));
    lay->addWidget(m_mainTabs, 1);
}

void PlaneBuilderBar::buildAxisTab(QTabWidget* axisTabs, int axisIdx, const QString& title) {
    auto* page = new QWidget(axisTabs);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(5, 5, 5, 5);
    lay->setSpacing(5);

    AxisEditor& ed = m_axes[axisIdx];

    auto* rMeta = new QHBoxLayout();
    ed.editName = new QLineEdit(page);
    ed.editName->setFixedWidth(48);
    ed.cmbUnit = new QComboBox(page);
    ed.cmbUnit->setEditable(true);
    ed.cmbUnit->addItem(QStringLiteral("Sin unidades"), QString());
    for (const QString& u : {QStringLiteral("cm"), QStringLiteral("m"), QStringLiteral("mm"),
                             QStringLiteral("s"), QStringLiteral("N"), QStringLiteral("V"),
                             QStringLiteral("A"), QStringLiteral("kg"), QStringLiteral("°"), QStringLiteral("rad")}) {
        ed.cmbUnit->addItem(u, u);
    }
    installStylusSafeComboBox(ed.cmbUnit);
    rMeta->addWidget(new QLabel(QStringLiteral("Eje:"), page));
    rMeta->addWidget(ed.editName);
    rMeta->addWidget(new QLabel(QStringLiteral("Und:"), page));
    rMeta->addWidget(ed.cmbUnit, 1);
    lay->addLayout(rMeta);

    ed.chkUnitOnTicks = new QCheckBox(QStringLiteral("Unidad en cada línea (1cm, 3cm)"), page);
    lay->addWidget(ed.chkUnitOnTicks);

    auto* rGen = new QHBoxLayout();
    ed.spinMin = new QDoubleSpinBox(page);
    ed.spinMin->setRange(-100000.0, 0.0);
    ed.spinMin->setDecimals(1);
    ed.spinMin->setMinimumWidth(46);
    ed.spinMin->setMaximumWidth(66);
    ed.spinMax = new QDoubleSpinBox(page);
    ed.spinMax->setRange(0.0, 100000.0);
    ed.spinMax->setDecimals(1);
    ed.spinMax->setMinimumWidth(46);
    ed.spinMax->setMaximumWidth(66);
    ed.spinStep = new QDoubleSpinBox(page);
    ed.spinStep->setRange(0.05, 50000.0);
    ed.spinStep->setValue(1.0);
    ed.spinStep->setDecimals(1);
    ed.spinStep->setMinimumWidth(44);
    ed.spinStep->setMaximumWidth(58);
    auto* btnGen = new QPushButton(QStringLiteral("Rango"), page);
    rGen->addWidget(new QLabel(QStringLiteral("De:"), page));
    rGen->addWidget(ed.spinMin, 1);
    rGen->addWidget(new QLabel(QStringLiteral("a:"), page));
    rGen->addWidget(ed.spinMax, 1);
    rGen->addWidget(new QLabel(QStringLiteral("Paso:"), page));
    rGen->addWidget(ed.spinStep, 1);
    rGen->addWidget(btnGen);
    lay->addLayout(rGen);

    auto* rQuick = new QHBoxLayout();
    ed.editQuickList = new QLineEdit(page);
    ed.editQuickList->setPlaceholderText(QStringLiteral("Lista: ej. 1, 3, 6"));
    auto* btnApply = new QPushButton(QStringLiteral("Usar"), page);
    auto* btnAdd = new QPushButton(QStringLiteral("+"), page);
    btnAdd->setFixedWidth(26);
    auto* btnDel = new QPushButton(QStringLiteral("−"), page);
    btnDel->setFixedWidth(26);
    rQuick->addWidget(ed.editQuickList, 1);
    rQuick->addWidget(btnApply);
    rQuick->addWidget(btnAdd);
    rQuick->addWidget(btnDel);
    lay->addLayout(rQuick);

    ed.tblTicks = new QTableWidget(0, 2, page);
    ed.tblTicks->setMinimumHeight(60);
    ed.tblTicks->setHorizontalHeaderLabels({QStringLiteral("Valor"), QStringLiteral("Etiqueta")});
    ed.tblTicks->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    ed.tblTicks->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    ed.tblTicks->verticalHeader()->setVisible(false);
    ed.tblTicks->verticalHeader()->setDefaultSectionSize(22);
    ed.tblTicks->setSelectionBehavior(QAbstractItemView::SelectRows);
    lay->addWidget(ed.tblTicks, 1);

    connect(ed.editName, &QLineEdit::textChanged, this, [this](const QString&) { syncUiToPlane(); });
    connect(ed.cmbUnit, &QComboBox::currentTextChanged, this, [this](const QString&) { syncUiToPlane(); });
    connect(ed.chkUnitOnTicks, &QCheckBox::toggled, this, [this](bool) { syncUiToPlane(); });
    connect(ed.spinMin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, axisIdx](double) { onAxisRangeEdited(axisIdx); });
    connect(ed.spinMax, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, axisIdx](double) { onAxisRangeEdited(axisIdx); });

    connect(btnGen, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = false;
        const AxisEditor& a = m_axes[axisIdx];
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        const double step = (a.spinStep->value() > 0.0) ? a.spinStep->value() : PlaneRenderer::niceStepForRange(a.spinMin->value(), a.spinMax->value());
        vec = PlaneRenderer::generateUniformTicks(a.spinMin->value(), a.spinMax->value(), step);
        rebuildTicksTable(axisIdx);
        recomputeScaleFromTargetSize();
        emit planeChanged(m_plane);
    });
    connect(btnApply, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = true;
        applyQuickTickList(axisIdx, m_axes[axisIdx].editQuickList->text());
    });
    connect(btnAdd, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = true;
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        const double nextV = vec.isEmpty() ? 1.0 : (vec.last().value + m_axes[axisIdx].spinStep->value());
        vec.push_back({nextV, QString()});
        refreshAxisBoundsFromTicks(axisIdx);
        rebuildTicksTable(axisIdx);
        recomputeScaleFromTargetSize();
        emit planeChanged(m_plane);
    });
    connect(btnDel, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = true;
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        const int r = m_axes[axisIdx].tblTicks->currentRow();
        if (r >= 0 && r < vec.size()) {
            vec.removeAt(r);
            rebuildTicksTable(axisIdx);
            recomputeScaleFromTargetSize();
            emit planeChanged(m_plane);
        }
    });
    connect(ed.tblTicks, &QTableWidget::cellChanged, this, [this, axisIdx](int row, int col) {
        if (m_updatingUi) return;
        m_customTicks[axisIdx] = true;
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        if (row < 0 || row >= vec.size()) return;
        if (col == 0) {
            bool ok = false;
            const double v = m_axes[axisIdx].tblTicks->item(row, 0)->text().replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
            if (ok) vec[row].value = v;
            refreshAxisBoundsFromTicks(axisIdx);
            recomputeScaleFromTargetSize();
        } else {
            vec[row].label = m_axes[axisIdx].tblTicks->item(row, 1)->text().trimmed();
        }
        emit planeChanged(m_plane);
    });
    axisTabs->addTab(page, title);
}

void PlaneBuilderBar::beginSession(const PlaneItem& initialPlane, bool editMode) {
    m_plane = initialPlane;
    m_editMode = editMode;
    m_modified = editMode;
    m_targetSpanPt = std::clamp(PlaneRenderer::maxSpanUnits(initialPlane) * initialPlane.pixelsPerUnit, 56.0, 420.0);
    for (int i = 0; i < 3; ++i) m_customTicks[i] = false;
    if (m_btnCommitNew) m_btnCommitNew->setVisible(!editMode);
    if (m_btnAccept) m_btnAccept->setText(editMode ? QStringLiteral("Guardar cambios") : QStringLiteral("Insertar plano"));
    loadPlaneIntoUi();
    emit planeChanged(m_plane);
}

void PlaneBuilderBar::setOriginPage(const QPointF& originPage) {
    m_plane.originPage = originPage;
}

void PlaneBuilderBar::restoreSessionMeta(double targetSpanPt, const bool customTicks[3]) {
    m_targetSpanPt = std::clamp(targetSpanPt, 56.0, 420.0);
    if (customTicks) {
        for (int i = 0; i < 3; ++i) m_customTicks[i] = customTicks[i];
    }
    if (m_spinScale) {
        const QSignalBlocker blk(m_spinScale);
        m_spinScale->setValue(m_targetSpanPt);
    }
}

void PlaneBuilderBar::loadPlaneIntoUi() {
    m_updatingUi = true;
    m_btnMode2D->setChecked(!m_plane.is3D);
    m_btnMode3D->setChecked(m_plane.is3D);
    m_spinScale->setValue(m_targetSpanPt);
    m_chkGrid->setChecked(m_plane.showGridLines);
    m_chkZero->setChecked(m_plane.showOriginZero);
    m_chkPosX->setChecked(m_plane.showPosX);
    m_chkNegX->setChecked(m_plane.showNegX);
    m_chkPosY->setChecked(m_plane.showPosY);
    m_chkNegY->setChecked(m_plane.showNegY);
    m_chkPosZ->setChecked(m_plane.showPosZ);
    m_chkNegZ->setChecked(m_plane.showNegZ);
    m_chkPosZ->setVisible(m_plane.is3D);
    m_chkNegZ->setVisible(m_plane.is3D);
    if (m_spinPtZ) m_spinPtZ->setVisible(m_plane.is3D);
    if (m_axisTabs) m_axisTabs->setTabVisible(2, m_plane.is3D);

    m_axes[0].editName->setText(m_plane.axisLabelX);
    m_axes[1].editName->setText(m_plane.axisLabelY);
    m_axes[2].editName->setText(m_plane.axisLabelZ);
    m_axes[0].cmbUnit->setCurrentText(m_plane.unitX.isEmpty() ? QStringLiteral("Sin unidades") : m_plane.unitX);
    m_axes[1].cmbUnit->setCurrentText(m_plane.unitY.isEmpty() ? QStringLiteral("Sin unidades") : m_plane.unitY);
    m_axes[2].cmbUnit->setCurrentText(m_plane.unitZ.isEmpty() ? QStringLiteral("Sin unidades") : m_plane.unitZ);
    for (int i = 0; i < 3; ++i) m_axes[i].chkUnitOnTicks->setChecked(m_plane.appendUnitToTicks);
    m_axes[0].spinMin->setValue(m_plane.minX);
    m_axes[0].spinMax->setValue(m_plane.maxX);
    m_axes[1].spinMin->setValue(m_plane.minY);
    m_axes[1].spinMax->setValue(m_plane.maxY);
    m_axes[2].spinMin->setValue(m_plane.minZ);
    m_axes[2].spinMax->setValue(m_plane.maxZ);
    for (int i = 0; i < 3; ++i) rebuildTicksTable(i);
    rebuildPointsTable();
    m_updatingUi = false;
}

void PlaneBuilderBar::syncUiToPlane() {
    if (m_updatingUi) return;
    m_modified = true;
    m_plane.is3D = m_btnMode3D->isChecked();
    m_targetSpanPt = m_spinScale->value();
    m_plane.showGridLines = m_chkGrid->isChecked();
    m_plane.showOriginZero = m_chkZero->isChecked();
    m_plane.showPosX = m_chkPosX->isChecked();
    m_plane.showNegX = m_chkNegX->isChecked();
    m_plane.showPosY = m_chkPosY->isChecked();
    m_plane.showNegY = m_chkNegY->isChecked();
    m_plane.showPosZ = m_chkPosZ->isChecked();
    m_plane.showNegZ = m_chkNegZ->isChecked();

    auto cleanUnit = [](const QString& t) {
        const QString s = t.trimmed();
        return (s.startsWith(QStringLiteral("Sin unidades"))) ? QString() : s;
    };
    m_plane.axisLabelX = m_axes[0].editName->text().trimmed();
    m_plane.axisLabelY = m_axes[1].editName->text().trimmed();
    m_plane.axisLabelZ = m_axes[2].editName->text().trimmed();
    m_plane.unitX = cleanUnit(m_axes[0].cmbUnit->currentText());
    m_plane.unitY = cleanUnit(m_axes[1].cmbUnit->currentText());
    m_plane.unitZ = cleanUnit(m_axes[2].cmbUnit->currentText());
    m_plane.appendUnitToTicks = m_axes[0].chkUnitOnTicks->isChecked() ||
                                m_axes[1].chkUnitOnTicks->isChecked() ||
                                m_axes[2].chkUnitOnTicks->isChecked();
    recomputeScaleFromTargetSize();
    emit planeChanged(m_plane);
}

void PlaneBuilderBar::rebuildTicksTable(int axisIdx) {
    const bool was = m_updatingUi;
    m_updatingUi = true;
    const QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    QTableWidget* tbl = m_axes[axisIdx].tblTicks;
    tbl->setRowCount(vec.size());
    for (int r = 0; r < vec.size(); ++r) {
        tbl->setItem(r, 0, new QTableWidgetItem(QString::number(vec[r].value, 'g', 5)));
        tbl->setItem(r, 1, new QTableWidgetItem(vec[r].label));
    }
    m_updatingUi = was;
}

void PlaneBuilderBar::rebuildPointsTable() {
    m_tblPoints->setRowCount(m_plane.points.size());
    for (int r = 0; r < m_plane.points.size(); ++r) {
        const auto& pt = m_plane.points[r];
        const QString coord = m_plane.is3D
                                  ? QStringLiteral("(%1,%2,%3)").arg(pt.x, 0, 'g', 4).arg(pt.y, 0, 'g', 4).arg(pt.z, 0, 'g', 4)
                                  : QStringLiteral("(%1,%2)").arg(pt.x, 0, 'g', 4).arg(pt.y, 0, 'g', 4);
        m_tblPoints->setItem(r, 0, new QTableWidgetItem(coord));
        m_tblPoints->setItem(r, 1, new QTableWidgetItem(pt.label));
        m_tblPoints->setItem(r, 2, new QTableWidgetItem(pt.drawVectorFromOrigin ? QStringLiteral("Sí") : QStringLiteral("No")));
        auto* ci = new QTableWidgetItem();
        ci->setBackground(pt.color);
        m_tblPoints->setItem(r, 3, ci);
    }
}

void PlaneBuilderBar::refreshAxisBoundsFromTicks(int axisIdx) {
    const QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    if (vec.isEmpty()) return;
    double mn = 0.0;
    double mx = 0.0;
    for (const auto& t : vec) {
        mn = std::min(mn, t.value);
        mx = std::max(mx, t.value);
    }
    if (mx - mn < 0.5) mx = mn + 1.0;
    const bool was = m_updatingUi;
    m_updatingUi = true;
    if (axisIdx == 0) { m_plane.minX = mn; m_plane.maxX = mx; }
    else if (axisIdx == 1) { m_plane.minY = mn; m_plane.maxY = mx; }
    else { m_plane.minZ = mn; m_plane.maxZ = mx; }
    m_axes[axisIdx].spinMin->setValue(mn);
    m_axes[axisIdx].spinMax->setValue(mx);
    m_updatingUi = was;
}

void PlaneBuilderBar::recomputeScaleFromTargetSize() {
    const double span = PlaneRenderer::maxSpanUnits(m_plane);
    m_plane.pixelsPerUnit = std::clamp(m_targetSpanPt / span, 0.005, 240.0);
}

void PlaneBuilderBar::onAxisRangeEdited(int axisIdx) {
    if (m_updatingUi) return;
    const double mn = m_axes[axisIdx].spinMin->value();
    const double mx = m_axes[axisIdx].spinMax->value();
    if (axisIdx == 0) { m_plane.minX = mn; m_plane.maxX = mx; }
    else if (axisIdx == 1) { m_plane.minY = mn; m_plane.maxY = mx; }
    else { m_plane.minZ = mn; m_plane.maxZ = mx; }
    if (!m_customTicks[axisIdx]) {
        const double step = PlaneRenderer::niceStepForRange(mn, mx);
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        vec = PlaneRenderer::generateUniformTicks(mn, mx, step);
        const bool was = m_updatingUi;
        m_updatingUi = true;
        m_axes[axisIdx].spinStep->setValue(step);
        m_updatingUi = was;
        rebuildTicksTable(axisIdx);
    }
    recomputeScaleFromTargetSize();
    emit planeChanged(m_plane);
}

void PlaneBuilderBar::applyQuickTickList(int axisIdx, const QString& csvValues) {
    if (axisIdx < 0 || axisIdx > 2) return;
    static const QRegularExpression reNum(QStringLiteral("[-+]?\\d+(?:[.,]\\d+)?"));
    QVector<PlaneTick> next;
    auto it = reNum.globalMatch(csvValues);
    while (it.hasNext()) {
        const auto m = it.next();
        bool ok = false;
        const double v = m.captured(0).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
        if (ok) next.push_back({v, QString()});
    }
    if (next.isEmpty()) return;
    std::sort(next.begin(), next.end(), [](const PlaneTick& a, const PlaneTick& b) { return a.value < b.value; });
    QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    vec = std::move(next);
    refreshAxisBoundsFromTicks(axisIdx);
    rebuildTicksTable(axisIdx);
    recomputeScaleFromTargetSize();
    emit planeChanged(m_plane);
}

void PlaneBuilderBar::addCoordinatePoint(double x, double y, double z, const QString& label, bool drawVector, const QColor& color) {
    PlanePoint pt;
    pt.x = x;
    pt.y = y;
    pt.z = z;
    pt.label = label;
    pt.drawVectorFromOrigin = drawVector;
    pt.color = color.isValid() ? color : m_activePointColor;
    m_plane.points.push_back(pt);
    // Auto-expand bounds gracefully if point falls outside
    if (x < m_plane.minX) m_plane.minX = std::floor(x);
    if (x > m_plane.maxX) m_plane.maxX = std::ceil(x);
    if (y < m_plane.minY) m_plane.minY = std::floor(y);
    if (y > m_plane.maxY) m_plane.maxY = std::ceil(y);
    recomputeScaleFromTargetSize();
    rebuildPointsTable();
    emit planeChanged(m_plane);
}

int PlaneBuilderBar::addCoordinatePointsFromText(const QString& batchText, bool drawVector) {
    static const QRegularExpression reTuple(
        QStringLiteral("\\(\\s*([-+]?\\d+(?:\\.\\d+)?)\\s*,\\s*([-+]?\\d+(?:\\.\\d+)?)(?:\\s*,\\s*([-+]?\\d+(?:\\.\\d+)?))?\\s*\\)"));
    int added = 0;
    auto it = reTuple.globalMatch(batchText);
    while (it.hasNext()) {
        const auto m = it.next();
        const double x = m.captured(1).toDouble();
        const double y = m.captured(2).toDouble();
        const double z = m.captured(3).isEmpty() ? 0.0 : m.captured(3).toDouble();
        addCoordinatePoint(x, y, z, QString(), drawVector, m_activePointColor);
        ++added;
    }
    return added;
}

}  // namespace judanotes
