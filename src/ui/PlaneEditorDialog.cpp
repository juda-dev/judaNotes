#include "ui/PlaneEditorDialog.h"

#include "model/PlaneRenderer.h"
#include "ui/SheetReferenceWidget.h"
#include "ui/StylusPopupHelper.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace judanotes {

class PlanePreviewWidget final : public QWidget {
public:
    explicit PlanePreviewWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("planePreviewCanvas"));
        setMinimumSize(270, 235);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setPlane(const PlaneItem& pl) {
        m_plane = pl;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF outer = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(QColor(71, 85, 105), 1.2));
        p.setBrush(Qt::white);
        p.drawRoundedRect(outer, 7.0, 7.0);

        p.save();
        p.setClipRect(rect().adjusted(2, 2, -2, -2));

        // Subtle engineering notebook background grid
        p.setPen(QPen(QColor(236, 241, 247), 0.7));
        for (int x = 18; x < width() - 4; x += 18) {
            p.drawLine(x, 3, x, height() - 3);
        }
        for (int y = 18; y < height() - 4; y += 18) {
            p.drawLine(3, y, width() - 3, y);
        }

        PlaneItem previewPlane = m_plane;
        // Guarantee high-contrast visibility on white preview paper even if pen ink is light.
        if (!previewPlane.color.isValid() || previewPlane.color.lightness() > 170) {
            previewPlane.color = QColor(20, 24, 34);
        }
        previewPlane.strokeWidth = std::max(1.0, previewPlane.strokeWidth);

        const QRectF b = PlaneRenderer::bounds(previewPlane);
        if (b.width() < 2.0 || b.height() < 2.0) {
            p.restore();
            return;
        }
        const double pad = 16.0;
        const double scale = std::clamp(
            std::min((width() - 2.0 * pad) / b.width(),
                     (height() - 2.0 * pad) / b.height()),
            0.25, 4.5);
        p.translate(width() * 0.5, height() * 0.5);
        p.scale(scale, scale);
        p.translate(-b.center());
        PlaneRenderer::render(p, previewPlane);
        p.restore();
    }

private:
    PlaneItem m_plane;
};

PlaneEditorDialog::PlaneEditorDialog(const PlaneItem& initialPlane,
                                     bool editingExisting,
                                     QWidget* parent)
    : QDialog(parent),
      m_plane(initialPlane),
      m_targetSpanPt(std::clamp(PlaneRenderer::maxSpanUnits(initialPlane) * initialPlane.pixelsPerUnit, 56.0, 420.0)) {
    setObjectName(QStringLiteral("PlaneEditorDialog"));
    setWindowTitle(editingExisting ? QStringLiteral("Editar plano cartesiano — JuDa Notes")
                                   : QStringLiteral("Personalizar plano cartesiano — JuDa Notes"));
    setStyleSheet(QStringLiteral(
        "QDialog { background: #161b24; color: #f1f5f9; }"
        "QLabel { color: #dce4f0; }"
        "QLineEdit, QDoubleSpinBox, QComboBox, QTableWidget { background: #10141c; color: #f8fafc; "
        "border: 1px solid #323c4e; border-radius: 5px; padding: 3px 6px; }"
        "QHeaderView::section { background: #1c222e; color: #94a3b8; border: none; padding: 4px; font-size: 11px; }"
        "QPushButton { background: #232c3d; color: #e2e8f0; border: 1px solid #3a475f; "
        "border-radius: 5px; padding: 5px 10px; font-size: 11.5px; }"
        "QPushButton:hover { background: #2d384d; border-color: #60a5fa; }"
        "QTabWidget::pane { border: 1px solid #2e3748; border-radius: 6px; background: #1a202b; }"
        "QTabBar::tab { background: #141922; color: #94a3b8; padding: 5px 11px; border-radius: 4px; margin-right: 2px; }"
        "QTabBar::tab:selected { background: #23334d; color: #ffffff; font-weight: bold; }"));
    setMinimumSize(780, 520);
    resize(980, 620);
    setupUi(editingExisting);
    loadPlaneIntoUi();
    updateLivePreview();
}

void PlaneEditorDialog::setupUi(bool editingExisting) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    // ── Vertical Splitter: Top (Visible Sheet Reference) | Bottom (Config + Live 1:1 Preview) ──
    m_vSplitter = new QSplitter(Qt::Vertical, this);
    m_vSplitter->setChildrenCollapsible(false);

    m_sheetPanel = new SheetReferencePanel(m_vSplitter);
    m_sheetPanel->setVisible(false);
    m_vSplitter->addWidget(m_sheetPanel);

    auto* editorPane = new QWidget(m_vSplitter);
    auto* body = new QHBoxLayout(editorPane);
    body->setContentsMargins(0, 4, 0, 0);
    body->setSpacing(12);

    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(7);

    // ── Card 1: Dimension, Physical Footprint, and Enabled Axes ──
    auto* grpTop = new QFrame(editorPane);
    grpTop->setStyleSheet(QStringLiteral("QFrame { background: #1d2330; border: 1px solid #30394b; border-radius: 7px; }"));
    auto* topLay = new QVBoxLayout(grpTop);
    topLay->setContentsMargins(9, 7, 9, 7);
    topLay->setSpacing(6);

    auto* r1 = new QHBoxLayout();
    r1->setSpacing(6);
    const QString modeBtnCss = QStringLiteral(
        "QToolButton { background: #242c3c; color: #cbd5e1; border: 1px solid #38445c; "
        "border-radius: 5px; padding: 4px 10px; font-weight: 600; font-size: 11.5px; }"
        "QToolButton:checked { background: #1f4f9c; color: #ffffff; border-color: #60a5fa; }");

    m_btnMode2D = new QToolButton(grpTop);
    m_btnMode2D->setObjectName(QStringLiteral("btnPlaneMode2D"));
    m_btnMode2D->setText(QStringLiteral("2D (X, Y)"));
    m_btnMode2D->setCheckable(true);
    m_btnMode2D->setStyleSheet(modeBtnCss);

    m_btnMode3D = new QToolButton(grpTop);
    m_btnMode3D->setObjectName(QStringLiteral("btnPlaneMode3D"));
    m_btnMode3D->setText(QStringLiteral("3D (X, Y, Z)"));
    m_btnMode3D->setCheckable(true);
    m_btnMode3D->setStyleSheet(modeBtnCss);

    auto* lblScale = new QLabel(QStringLiteral("Tamaño plano:"), grpTop);
    m_spinScale = new QDoubleSpinBox(grpTop);
    m_spinScale->setObjectName(QStringLiteral("spinPlaneScale"));
    m_spinScale->setRange(56.0, 420.0);
    m_spinScale->setSingleStep(10.0);
    m_spinScale->setDecimals(0);
    m_spinScale->setSuffix(QStringLiteral(" pt"));
    m_spinScale->setFixedWidth(74);
    m_spinScale->setToolTip(QStringLiteral("Tamaño físico en la hoja: si cambias el rango a valores grandes, las unidades se reescalan solas para mantener este tamaño."));

    m_chkGrid = new QCheckBox(QStringLiteral("Cuadrícula"), grpTop);
    m_chkZero = new QCheckBox(QStringLiteral("Mostrar 0"), grpTop);

    r1->addWidget(m_btnMode2D);
    r1->addWidget(m_btnMode3D);
    r1->addSpacing(6);
    r1->addWidget(lblScale);
    r1->addWidget(m_spinScale);
    r1->addWidget(m_chkGrid);
    r1->addWidget(m_chkZero);
    r1->addStretch(1);

    m_btnToggleSheet = new QToolButton(grpTop);
    m_btnToggleSheet->setObjectName(QStringLiteral("btnPlaneToggleSheet"));
    m_btnToggleSheet->setText(QStringLiteral("👁 Hoja"));
    m_btnToggleSheet->setCheckable(true);
    m_btnToggleSheet->setChecked(false);
    m_btnToggleSheet->setVisible(false);
    m_btnToggleSheet->setStyleSheet(modeBtnCss);
    m_btnToggleSheet->setToolTip(QStringLiteral("Mostrar u ocultar el fragmento visible de tu hoja para consultar valores"));
    r1->addWidget(m_btnToggleSheet);
    topLay->addLayout(r1);

    auto* r2 = new QHBoxLayout();
    r2->setSpacing(6);
    r2->addWidget(new QLabel(QStringLiteral("Semiejes:"), grpTop));
    m_chkPosX = new QCheckBox(QStringLiteral("+X"), grpTop);
    m_chkNegX = new QCheckBox(QStringLiteral("−X"), grpTop);
    m_chkPosY = new QCheckBox(QStringLiteral("+Y"), grpTop);
    m_chkNegY = new QCheckBox(QStringLiteral("−Y"), grpTop);
    m_chkPosZ = new QCheckBox(QStringLiteral("+Z"), grpTop);
    m_chkNegZ = new QCheckBox(QStringLiteral("−Z"), grpTop);
    m_chkPosX->setObjectName(QStringLiteral("chkAxisPosX"));
    m_chkNegX->setObjectName(QStringLiteral("chkAxisNegX"));
    m_chkPosY->setObjectName(QStringLiteral("chkAxisPosY"));
    m_chkNegY->setObjectName(QStringLiteral("chkAxisNegY"));

    auto* btnPresetFull = new QPushButton(QStringLiteral("4 cuad."), grpTop);
    auto* btnPresetQ1 = new QPushButton(QStringLiteral("Solo +X,+Y"), grpTop);
    btnPresetFull->setFixedHeight(23);
    btnPresetQ1->setFixedHeight(23);
    btnPresetQ1->setObjectName(QStringLiteral("btnPlaneFirstQuad"));

    r2->addWidget(m_chkPosX);
    r2->addWidget(m_chkNegX);
    r2->addWidget(m_chkPosY);
    r2->addWidget(m_chkNegY);
    r2->addWidget(m_chkPosZ);
    r2->addWidget(m_chkNegZ);
    r2->addStretch(1);
    r2->addWidget(btnPresetFull);
    r2->addWidget(btnPresetQ1);
    topLay->addLayout(r2);
    leftCol->addWidget(grpTop);

    // ── Card 2: Main Tabs (Axes/Lines/Units | Plotted Points & Vectors) ──
    m_mainTabs = new QTabWidget(editorPane);
    m_mainTabs->setObjectName(QStringLiteral("planeEditorMainTabs"));

    auto* tabAxes = new QWidget(m_mainTabs);
    auto* axesOuter = new QVBoxLayout(tabAxes);
    axesOuter->setContentsMargins(6, 6, 6, 6);
    m_axisTabs = new QTabWidget(tabAxes);
    buildAxisTab(m_axisTabs, 0, QStringLiteral("Eje X"));
    buildAxisTab(m_axisTabs, 1, QStringLiteral("Eje Y"));
    buildAxisTab(m_axisTabs, 2, QStringLiteral("Eje Z (3D)"));
    axesOuter->addWidget(m_axisTabs);
    m_mainTabs->addTab(tabAxes, QStringLiteral("📏 Ejes, Líneas y Unidades"));

    // Tab 2: Points / Vectors
    auto* tabPts = new QWidget(m_mainTabs);
    auto* ptsLay = new QVBoxLayout(tabPts);
    ptsLay->setContentsMargins(8, 8, 8, 8);
    ptsLay->setSpacing(7);

    auto* ptForm1 = new QHBoxLayout();
    ptForm1->setSpacing(5);
    m_spinPtX = new QDoubleSpinBox(tabPts);
    m_spinPtX->setObjectName(QStringLiteral("spinPointX"));
    m_spinPtX->setRange(-100000.0, 100000.0);
    m_spinPtX->setDecimals(2);
    m_spinPtX->setFixedWidth(68);
    m_spinPtY = new QDoubleSpinBox(tabPts);
    m_spinPtY->setObjectName(QStringLiteral("spinPointY"));
    m_spinPtY->setRange(-100000.0, 100000.0);
    m_spinPtY->setDecimals(2);
    m_spinPtY->setFixedWidth(68);
    m_spinPtZ = new QDoubleSpinBox(tabPts);
    m_spinPtZ->setObjectName(QStringLiteral("spinPointZ"));
    m_spinPtZ->setRange(-100000.0, 100000.0);
    m_spinPtZ->setDecimals(2);
    m_spinPtZ->setFixedWidth(62);

    m_editPtLabel = new QLineEdit(tabPts);
    m_editPtLabel->setObjectName(QStringLiteral("editPointLabel"));
    m_editPtLabel->setPlaceholderText(QStringLiteral("Nombre (vacío = coord.)"));

    m_btnPtColor = new QToolButton(tabPts);
    m_btnPtColor->setFixedSize(24, 24);
    m_btnPtColor->setToolTip(QStringLiteral("Color del punto / vector"));
    auto syncPtColorBtn = [this]() {
        m_btnPtColor->setStyleSheet(
            QStringLiteral("QToolButton { background: %1; border: 1.5px solid #cbd5e1; border-radius: 5px; }")
                .arg(m_activePointColor.name()));
    };
    syncPtColorBtn();
    connect(m_btnPtColor, &QToolButton::clicked, this, [this, syncPtColorBtn]() {
        const QColor c = QColorDialog::getColor(
            m_activePointColor, this, QStringLiteral("Color del punto"),
            QColorDialog::DontUseNativeDialog);
        if (c.isValid()) {
            m_activePointColor = c;
            syncPtColorBtn();
        }
    });

    ptForm1->addWidget(new QLabel(QStringLiteral("X:"), tabPts));
    ptForm1->addWidget(m_spinPtX);
    ptForm1->addWidget(new QLabel(QStringLiteral("Y:"), tabPts));
    ptForm1->addWidget(m_spinPtY);
    ptForm1->addWidget(m_spinPtZ);
    ptForm1->addWidget(m_editPtLabel, 1);
    ptForm1->addWidget(m_btnPtColor);
    ptsLay->addLayout(ptForm1);

    auto* ptForm2 = new QHBoxLayout();
    ptForm2->setSpacing(6);
    m_chkPtVector = new QCheckBox(QStringLiteral("Vector desde origen (0,0)"), tabPts);
    m_chkPtVector->setObjectName(QStringLiteral("chkPointVector"));
    auto* btnAddPt = new QPushButton(QStringLiteral("+ Añadir punto"), tabPts);
    btnAddPt->setObjectName(QStringLiteral("btnAddPlanePoint"));
    auto* btnDelPt = new QPushButton(QStringLiteral("Quitar"), tabPts);
    auto* btnClrPts = new QPushButton(QStringLiteral("Limpiar"), tabPts);
    ptForm2->addWidget(m_chkPtVector);
    ptForm2->addStretch(1);
    ptForm2->addWidget(btnAddPt);
    ptForm2->addWidget(btnDelPt);
    ptForm2->addWidget(btnClrPts);
    ptsLay->addLayout(ptForm2);

    auto* batchRow = new QHBoxLayout();
    batchRow->setSpacing(6);
    m_editBatchPoints = new QLineEdit(tabPts);
    m_editBatchPoints->setObjectName(QStringLiteral("editBatchPoints"));
    m_editBatchPoints->setPlaceholderText(QStringLiteral("Varios puntos a la vez: (-1, 1), (2, 5)"));
    auto* btnBatch = new QPushButton(QStringLiteral("Poner puntos"), tabPts);
    btnBatch->setObjectName(QStringLiteral("btnAddBatchPoints"));
    batchRow->addWidget(m_editBatchPoints, 1);
    batchRow->addWidget(btnBatch);
    ptsLay->addLayout(batchRow);

    m_tblPoints = new QTableWidget(0, 4, tabPts);
    m_tblPoints->setObjectName(QStringLiteral("tblPlanePoints"));
    m_tblPoints->setHorizontalHeaderLabels({QStringLiteral("Coordenadas"), QStringLiteral("Etiqueta"), QStringLiteral("Vector"), QStringLiteral("Color")});
    m_tblPoints->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_tblPoints->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_tblPoints->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tblPoints->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tblPoints->verticalHeader()->setVisible(false);
    m_tblPoints->verticalHeader()->setDefaultSectionSize(23);
    m_tblPoints->setMinimumHeight(105);
    m_tblPoints->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tblPoints->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ptsLay->addWidget(m_tblPoints, 1);

    m_mainTabs->addTab(tabPts, QStringLiteral("📍 Puntos / Coordenadas"));
    leftCol->addWidget(m_mainTabs, 1);

    body->addLayout(leftCol, 6);

    // ── Right Column: Live Proportional 1:1 Preview ──
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(5);
    auto* lblPrev = new QLabel(QStringLiteral("Vista previa (mantiene escala 1:1 sin deformarse)"), editorPane);
    lblPrev->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 12px; color: #dbe4f3;"));
    m_preview = new PlanePreviewWidget(editorPane);
    m_lblPreviewInfo = new QLabel(editorPane);
    m_lblPreviewInfo->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 11px;"));
    rightCol->addWidget(lblPrev);
    rightCol->addWidget(m_preview, 1);
    rightCol->addWidget(m_lblPreviewInfo);
    body->addLayout(rightCol, 5);

    m_vSplitter->addWidget(editorPane);
    m_vSplitter->setStretchFactor(0, 1);
    m_vSplitter->setStretchFactor(1, 0);
    m_vSplitter->setSizes({245, 455});
    root->addWidget(m_vSplitter, 1);

    // ── Footer ──
    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* btnCancel = new QPushButton(QStringLiteral("Cancelar"), this);
    m_btnAccept = new QPushButton(editingExisting ? QStringLiteral("Guardar cambios en el plano")
                                                  : QStringLiteral("Insertar plano en la hoja"),
                                  this);
    m_btnAccept->setObjectName(QStringLiteral("btnAcceptPlane"));
    m_btnAccept->setDefault(true);
    m_btnAccept->setStyleSheet(
        QStringLiteral("QPushButton { background: #2d6cdf; color: white; font-weight: bold; "
                       "padding: 7px 16px; border-radius: 5px; border: none; }"
                       "QPushButton:hover { background: #3b7cf2; }"));
    footer->addWidget(btnCancel);
    footer->addWidget(m_btnAccept);
    root->addLayout(footer);

    // Wiring
    auto syncMode = [this](bool is3D) {
        m_btnMode2D->blockSignals(true);
        m_btnMode3D->blockSignals(true);
        m_btnMode2D->setChecked(!is3D);
        m_btnMode3D->setChecked(is3D);
        m_btnMode2D->blockSignals(false);
        m_btnMode3D->blockSignals(false);
        m_chkPosZ->setVisible(is3D);
        m_chkNegZ->setVisible(is3D);
        m_spinPtZ->setVisible(is3D);
        m_axisTabs->setTabVisible(2, is3D);
        syncUiToPlane();
    };
    connect(m_btnMode2D, &QToolButton::clicked, this, [syncMode]() { syncMode(false); });
    connect(m_btnMode3D, &QToolButton::clicked, this, [syncMode]() { syncMode(true); });

    connect(btnPresetFull, &QPushButton::clicked, this, [this]() {
        m_chkPosX->setChecked(true);
        m_chkNegX->setChecked(true);
        m_chkPosY->setChecked(true);
        m_chkNegY->setChecked(true);
        syncUiToPlane();
    });
    connect(btnPresetQ1, &QPushButton::clicked, this, [this]() {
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

    connect(btnAddPt, &QPushButton::clicked, this, [this]() {
        addCoordinatePoint(m_spinPtX->value(), m_spinPtY->value(), m_plane.is3D ? m_spinPtZ->value() : 0.0,
                           m_editPtLabel->text().trimmed(), m_chkPtVector->isChecked(), m_activePointColor);
        m_editPtLabel->clear();
    });
    connect(btnBatch, &QPushButton::clicked, this, [this]() {
        if (addCoordinatePointsFromText(m_editBatchPoints->text(), m_chkPtVector->isChecked()) > 0) {
            m_editBatchPoints->clear();
        }
    });
    connect(btnDelPt, &QPushButton::clicked, this, [this]() {
        const int r = m_tblPoints->currentRow();
        if (r >= 0 && r < m_plane.points.size()) {
            m_plane.points.removeAt(r);
            rebuildPointsTable();
            updateLivePreview();
        }
    });
    connect(btnClrPts, &QPushButton::clicked, this, [this]() {
        m_plane.points.clear();
        rebuildPointsTable();
        updateLivePreview();
    });

    connect(m_btnToggleSheet, &QToolButton::toggled, this, [this](bool visible) {
        if (m_sheetPanel) {
            m_sheetPanel->setVisible(visible);
        }
    });
    connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_btnAccept, &QPushButton::clicked, this, [this]() {
        syncUiToPlane();
        accept();
    });
}

void PlaneEditorDialog::buildAxisTab(QTabWidget* axisTabs, int axisIdx, const QString& title) {
    auto* page = new QWidget(axisTabs);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(6);

    AxisEditor& ed = m_axes[axisIdx];

    auto* rowMeta = new QHBoxLayout();
    rowMeta->setSpacing(6);
    ed.editName = new QLineEdit(page);
    ed.editName->setFixedWidth(54);
    ed.editName->setPlaceholderText(QStringLiteral("x/y"));

    ed.cmbUnit = new QComboBox(page);
    ed.cmbUnit->setEditable(true);
    ed.cmbUnit->setMinimumWidth(135);
    ed.cmbUnit->addItem(QStringLiteral("Sin unidades (solo números)"), QString());
    for (const QString& u : {QStringLiteral("cm"), QStringLiteral("m"), QStringLiteral("mm"),
                             QStringLiteral("s"), QStringLiteral("N"), QStringLiteral("V"),
                             QStringLiteral("A"), QStringLiteral("kg"), QStringLiteral("°"), QStringLiteral("rad")}) {
        ed.cmbUnit->addItem(u, u);
    }
    installStylusSafeComboBox(ed.cmbUnit);

    ed.chkUnitOnTicks = new QCheckBox(QStringLiteral("Unidad en cada línea (1cm, 3cm)"), page);
    ed.chkUnitOnTicks->setObjectName(QStringLiteral("chkUnitOnTicks_%1").arg(axisIdx));

    rowMeta->addWidget(new QLabel(QStringLiteral("Nombre:"), page));
    rowMeta->addWidget(ed.editName);
    rowMeta->addWidget(new QLabel(QStringLiteral("Unidades:"), page));
    rowMeta->addWidget(ed.cmbUnit);
    rowMeta->addWidget(ed.chkUnitOnTicks, 1);
    lay->addLayout(rowMeta);

    auto* rowGen = new QHBoxLayout();
    rowGen->setSpacing(5);
    ed.spinMin = new QDoubleSpinBox(page);
    ed.spinMin->setObjectName(QStringLiteral("spinAxisMin_%1").arg(axisIdx));
    ed.spinMin->setRange(-100000.0, 0.0);
    ed.spinMin->setDecimals(1);
    ed.spinMin->setFixedWidth(68);
    ed.spinMax = new QDoubleSpinBox(page);
    ed.spinMax->setObjectName(QStringLiteral("spinAxisMax_%1").arg(axisIdx));
    ed.spinMax->setRange(0.0, 100000.0);
    ed.spinMax->setDecimals(1);
    ed.spinMax->setFixedWidth(68);
    ed.spinStep = new QDoubleSpinBox(page);
    ed.spinStep->setRange(0.05, 50000.0);
    ed.spinStep->setValue(1.0);
    ed.spinStep->setDecimals(1);
    ed.spinStep->setFixedWidth(58);
    auto* btnGen = new QPushButton(QStringLiteral("Generar rango"), page);

    rowGen->addWidget(new QLabel(QStringLiteral("De:"), page));
    rowGen->addWidget(ed.spinMin);
    rowGen->addWidget(new QLabel(QStringLiteral("a:"), page));
    rowGen->addWidget(ed.spinMax);
    rowGen->addWidget(new QLabel(QStringLiteral("Paso:"), page));
    rowGen->addWidget(ed.spinStep);
    rowGen->addWidget(btnGen);
    rowGen->addStretch(1);
    lay->addLayout(rowGen);

    auto* rowQuick = new QHBoxLayout();
    rowQuick->setSpacing(5);
    ed.editQuickList = new QLineEdit(page);
    ed.editQuickList->setObjectName(QStringLiteral("editQuickTicks_%1").arg(axisIdx));
    ed.editQuickList->setPlaceholderText(QStringLiteral("Lista rápida de líneas: ej. 1, 3, 6 (o -2, 2, 5)"));
    auto* btnApplyQuick = new QPushButton(QStringLiteral("Usar lista"), page);
    btnApplyQuick->setObjectName(QStringLiteral("btnApplyQuickTicks_%1").arg(axisIdx));
    auto* btnAddTick = new QPushButton(QStringLiteral("+ Línea"), page);
    auto* btnDelTick = new QPushButton(QStringLiteral("−"), page);
    btnDelTick->setFixedWidth(30);
    rowQuick->addWidget(ed.editQuickList, 1);
    rowQuick->addWidget(btnApplyQuick);
    rowQuick->addWidget(btnAddTick);
    rowQuick->addWidget(btnDelTick);
    lay->addLayout(rowQuick);

    ed.tblTicks = new QTableWidget(0, 2, page);
    ed.tblTicks->setObjectName(QStringLiteral("tblAxisTicks_%1").arg(axisIdx));
    ed.tblTicks->setHorizontalHeaderLabels({QStringLiteral("Posición (valor)"), QStringLiteral("Texto debajo (vacío = auto)")});
    ed.tblTicks->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    ed.tblTicks->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    ed.tblTicks->verticalHeader()->setVisible(false);
    ed.tblTicks->verticalHeader()->setDefaultSectionSize(23);
    ed.tblTicks->setMinimumHeight(105);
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
        updateLivePreview();
    });
    connect(btnApplyQuick, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = true;
        applyQuickTickList(axisIdx, m_axes[axisIdx].editQuickList->text());
    });
    connect(btnAddTick, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = true;
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        const double nextV = vec.isEmpty() ? 1.0 : (vec.last().value + m_axes[axisIdx].spinStep->value());
        vec.push_back({nextV, QString()});
        refreshAxisBoundsFromTicks(axisIdx);
        rebuildTicksTable(axisIdx);
        recomputeScaleFromTargetSize();
        updateLivePreview();
    });
    connect(btnDelTick, &QPushButton::clicked, this, [this, axisIdx]() {
        m_customTicks[axisIdx] = true;
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        const int r = m_axes[axisIdx].tblTicks->currentRow();
        if (r >= 0 && r < vec.size()) {
            vec.removeAt(r);
            rebuildTicksTable(axisIdx);
            recomputeScaleFromTargetSize();
            updateLivePreview();
        }
    });
    connect(ed.tblTicks, &QTableWidget::cellChanged, this, [this, axisIdx](int row, int col) {
        if (m_updatingUi) {
            return;
        }
        m_customTicks[axisIdx] = true;
        QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
        if (row < 0 || row >= vec.size()) {
            return;
        }
        if (col == 0) {
            bool ok = false;
            const double val = m_axes[axisIdx].tblTicks->item(row, 0)->text().trimmed().toDouble(&ok);
            if (ok) {
                vec[row].value = val;
                refreshAxisBoundsFromTicks(axisIdx);
                recomputeScaleFromTargetSize();
            }
        } else if (col == 1) {
            vec[row].label = m_axes[axisIdx].tblTicks->item(row, 1)->text();
        }
        updateLivePreview();
    });

    axisTabs->addTab(page, title);
}

void PlaneEditorDialog::refreshAxisBoundsFromTicks(int axisIdx) {
    const QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    double& minRef = (axisIdx == 0) ? m_plane.minX : ((axisIdx == 1) ? m_plane.minY : m_plane.minZ);
    double& maxRef = (axisIdx == 0) ? m_plane.maxX : ((axisIdx == 1) ? m_plane.maxY : m_plane.maxZ);
    for (const auto& t : vec) {
        if (t.value > maxRef) maxRef = t.value;
        if (t.value < minRef) minRef = t.value;
    }
    const QSignalBlocker b1(m_axes[axisIdx].spinMin);
    const QSignalBlocker b2(m_axes[axisIdx].spinMax);
    m_axes[axisIdx].spinMin->setValue(minRef);
    m_axes[axisIdx].spinMax->setValue(maxRef);
}

void PlaneEditorDialog::recomputeScaleFromTargetSize() {
    const double span = PlaneRenderer::maxSpanUnits(m_plane);
    m_plane.pixelsPerUnit = std::clamp(m_targetSpanPt / span, 0.005, 240.0);
}

void PlaneEditorDialog::onAxisRangeEdited(int axisIdx) {
    if (m_updatingUi) {
        return;
    }
    syncUiToPlane();
    if (axisIdx < 0 || axisIdx > 2 || m_customTicks[axisIdx]) {
        recomputeScaleFromTargetSize();
        updateLivePreview();
        return;
    }
    AxisEditor& a = m_axes[axisIdx];
    const double lo = a.spinMin->value();
    const double hi = a.spinMax->value();
    const double step = PlaneRenderer::niceStepForRange(lo, hi, 8);
    {
        const QSignalBlocker b(a.spinStep);
        a.spinStep->setValue(step);
    }
    QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    vec = PlaneRenderer::generateUniformTicks(lo, hi, step);
    rebuildTicksTable(axisIdx);
    recomputeScaleFromTargetSize();
    updateLivePreview();
}

void PlaneEditorDialog::applyQuickTickList(int axisIdx, const QString& csvValues) {
    QVector<PlaneTick> parsed;
    for (const QString& raw : csvValues.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = raw.trimmed().toDouble(&ok);
        if (ok) {
            parsed.push_back({v, QString()});
        }
    }
    if (parsed.isEmpty()) {
        return;
    }
    m_customTicks[axisIdx] = true;
    QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    vec = parsed;
    refreshAxisBoundsFromTicks(axisIdx);
    rebuildTicksTable(axisIdx);
    recomputeScaleFromTargetSize();
    updateLivePreview();
}

void PlaneEditorDialog::addCoordinatePoint(double x, double y, double z,
                                           const QString& label, bool drawVector, const QColor& color) {
    PlanePoint pt;
    pt.x = x;
    pt.y = y;
    pt.z = z;
    pt.label = label;
    pt.drawVectorFromOrigin = drawVector;
    pt.color = color.isValid() ? color : m_activePointColor;
    m_plane.points.push_back(pt);

    if (pt.x < 0.0 && !m_plane.showNegX) { m_plane.showNegX = true; m_chkNegX->setChecked(true); }
    if (pt.x > 0.0 && !m_plane.showPosX) { m_plane.showPosX = true; m_chkPosX->setChecked(true); }
    if (pt.y < 0.0 && !m_plane.showNegY) { m_plane.showNegY = true; m_chkNegY->setChecked(true); }
    if (pt.y > 0.0 && !m_plane.showPosY) { m_plane.showPosY = true; m_chkPosY->setChecked(true); }

    recomputeScaleFromTargetSize();
    rebuildPointsTable();
    updateLivePreview();
}

int PlaneEditorDialog::addCoordinatePointsFromText(const QString& batchText, bool drawVector) {
    static const QRegularExpression rePair(
        QStringLiteral("\\(?\\s*([-+]?\\d+(?:\\.\\d+)?)\\s*,\\s*([-+]?\\d+(?:\\.\\d+)?)(?:\\s*,\\s*([-+]?\\d+(?:\\.\\d+)?))?\\s*\\)?"));
    int added = 0;
    auto it = rePair.globalMatch(batchText);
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

void PlaneEditorDialog::loadPlaneIntoUi() {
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
    m_spinPtZ->setVisible(m_plane.is3D);
    m_axisTabs->setTabVisible(2, m_plane.is3D);

    auto loadAxis = [&](int idx, const QString& name, const QString& unit, double minV, double maxV) {
        AxisEditor& ed = m_axes[idx];
        ed.editName->setText(name);
        if (unit.trimmed().isEmpty()) {
            ed.cmbUnit->setCurrentIndex(0);
        } else {
            const int uiIdx = ed.cmbUnit->findData(unit);
            if (uiIdx >= 0) {
                ed.cmbUnit->setCurrentIndex(uiIdx);
            } else {
                ed.cmbUnit->setEditText(unit);
            }
        }
        ed.chkUnitOnTicks->setChecked(m_plane.appendUnitToTicks);
        ed.spinMin->setValue(minV);
        ed.spinMax->setValue(maxV);
    };
    loadAxis(0, m_plane.axisLabelX, m_plane.unitX, m_plane.minX, m_plane.maxX);
    loadAxis(1, m_plane.axisLabelY, m_plane.unitY, m_plane.minY, m_plane.maxY);
    loadAxis(2, m_plane.axisLabelZ, m_plane.unitZ, m_plane.minZ, m_plane.maxZ);

    m_updatingUi = false;
    for (int i = 0; i < 3; ++i) {
        rebuildTicksTable(i);
    }
    rebuildPointsTable();
}

void PlaneEditorDialog::syncUiToPlane() {
    if (m_updatingUi) {
        return;
    }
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

    auto readUnit = [](const QComboBox* cmb) -> QString {
        if (cmb->currentIndex() == 0 && cmb->currentText().contains(QStringLiteral("Sin unidades"))) {
            return {};
        }
        return cmb->currentText().trimmed();
    };

    m_plane.axisLabelX = m_axes[0].editName->text().trimmed().isEmpty() ? QStringLiteral("x") : m_axes[0].editName->text().trimmed();
    m_plane.axisLabelY = m_axes[1].editName->text().trimmed().isEmpty() ? QStringLiteral("y") : m_axes[1].editName->text().trimmed();
    m_plane.axisLabelZ = m_axes[2].editName->text().trimmed().isEmpty() ? QStringLiteral("z") : m_axes[2].editName->text().trimmed();
    m_plane.unitX = readUnit(m_axes[0].cmbUnit);
    m_plane.unitY = readUnit(m_axes[1].cmbUnit);
    m_plane.unitZ = readUnit(m_axes[2].cmbUnit);
    const int curAxis = std::clamp(m_axisTabs->currentIndex(), 0, 2);
    m_plane.appendUnitToTicks = m_axes[curAxis].chkUnitOnTicks->isChecked();
    for (int i = 0; i < 3; ++i) {
        if (i != curAxis) {
            const QSignalBlocker b(m_axes[i].chkUnitOnTicks);
            m_axes[i].chkUnitOnTicks->setChecked(m_plane.appendUnitToTicks);
        }
    }

    m_plane.minX = m_axes[0].spinMin->value();
    m_plane.maxX = m_axes[0].spinMax->value();
    m_plane.minY = m_axes[1].spinMin->value();
    m_plane.maxY = m_axes[1].spinMax->value();
    m_plane.minZ = m_axes[2].spinMin->value();
    m_plane.maxZ = m_axes[2].spinMax->value();
    recomputeScaleFromTargetSize();
    updateLivePreview();
}

void PlaneEditorDialog::rebuildTicksTable(int axisIdx) {
    m_updatingUi = true;
    const QVector<PlaneTick>& vec = (axisIdx == 0) ? m_plane.ticksX : ((axisIdx == 1) ? m_plane.ticksY : m_plane.ticksZ);
    QTableWidget* tbl = m_axes[axisIdx].tblTicks;
    tbl->setRowCount(vec.size());
    for (int i = 0; i < vec.size(); ++i) {
        tbl->setItem(i, 0, new QTableWidgetItem(PlaneRenderer::formatNumber(vec[i].value)));
        tbl->setItem(i, 1, new QTableWidgetItem(vec[i].label));
    }
    m_updatingUi = false;
}

void PlaneEditorDialog::rebuildPointsTable() {
    m_tblPoints->setRowCount(m_plane.points.size());
    for (int i = 0; i < m_plane.points.size(); ++i) {
        const auto& pt = m_plane.points[i];
        const QString coord = m_plane.is3D
                                  ? QStringLiteral("(%1, %2, %3)").arg(PlaneRenderer::formatNumber(pt.x), PlaneRenderer::formatNumber(pt.y), PlaneRenderer::formatNumber(pt.z))
                                  : QStringLiteral("(%1, %2)").arg(PlaneRenderer::formatNumber(pt.x), PlaneRenderer::formatNumber(pt.y));
        m_tblPoints->setItem(i, 0, new QTableWidgetItem(coord));
        m_tblPoints->setItem(i, 1, new QTableWidgetItem(pt.label.isEmpty() ? QStringLiteral("auto") : pt.label));
        m_tblPoints->setItem(i, 2, new QTableWidgetItem(pt.drawVectorFromOrigin ? QStringLiteral("Sí") : QStringLiteral("No")));
        auto* cItem = new QTableWidgetItem(pt.color.name());
        cItem->setForeground(pt.color);
        m_tblPoints->setItem(i, 3, cItem);
    }
}

void PlaneEditorDialog::setSheetSnapshot(const QPixmap& snapshot) {
    if (!m_sheetPanel || !m_btnToggleSheet) {
        return;
    }
    m_sheetPanel->setSnapshot(snapshot);
    const bool hasSnap = m_sheetPanel->hasSnapshot();
    m_btnToggleSheet->setVisible(hasSnap);
    m_btnToggleSheet->setChecked(hasSnap);
    m_sheetPanel->setVisible(hasSnap);
    if (hasSnap) {
        resize(std::max(width(), 1040), std::max(height(), 710));
        if (m_vSplitter) {
            m_vSplitter->setSizes({1000, 1});
        }
    }
}

void PlaneEditorDialog::setSheetPageContext(const QPixmap& fullPageSnapshot,
                                            const QSizeF& pageSizePt,
                                            const QPointF& initialAnchorPt) {
    if (!m_sheetPanel || !m_btnToggleSheet) {
        return;
    }
    m_sheetPanel->setComposeMode(false);
    m_sheetPanel->setPageComposeContext(fullPageSnapshot, pageSizePt, initialAnchorPt);
    m_btnToggleSheet->setVisible(true);
    m_btnToggleSheet->setChecked(true);
    m_sheetPanel->setVisible(true);
    resize(std::max(width(), 1100), std::max(height(), 735));
    if (m_vSplitter) {
        m_vSplitter->setSizes({1000, 1});
    }
}

void PlaneEditorDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_initialSplitterApplied && m_vSplitter && m_sheetPanel && m_sheetPanel->isVisible()) {
        m_initialSplitterApplied = true;
        m_vSplitter->setSizes({1000, 1});
    }
}

bool PlaneEditorDialog::hasSheetSnapshot() const {
    return m_sheetPanel && m_sheetPanel->hasSnapshot();
}

QRect PlaneEditorDialog::sheetInkCropRect() const {
    return m_sheetPanel ? m_sheetPanel->inkCropRect() : QRect();
}

void PlaneEditorDialog::updateLivePreview() {
    if (m_preview) {
        m_preview->setPlane(m_plane);
    }
    if (m_lblPreviewInfo) {
        const QRectF b = PlaneRenderer::bounds(m_plane);
        m_lblPreviewInfo->setText(
            QStringLiteral("Tamaño en hoja: %1 × %2 pt  ·  Escala 1:1: %3 pt/u")
                .arg(qRound(b.width()))
                .arg(qRound(b.height()))
                .arg(m_plane.pixelsPerUnit, 0, 'f', m_plane.pixelsPerUnit < 2.0 ? 2 : 1));
    }
}

}  // namespace judanotes
