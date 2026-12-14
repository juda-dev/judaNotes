#include "ui/MainWindow.h"

#include "io/NotebookIO.h"
#include "ui/CanvasWidget.h"
#include "ui/MathTemplateDialog.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace judanotes {

MainWindow::MainWindow(const QString& initialFile, QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("JuDa Notes"));
    resize(1320, 760);

    QSettings settings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    const QString defaultDocs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_workspaceDir = settings.value(QStringLiteral("workspaceDir"), defaultDocs + QStringLiteral("/JuDaNotes")).toString();
    QDir().mkpath(m_workspaceDir);
    QDir().mkpath(m_workspaceDir + QStringLiteral("/General"));

    initRecognizer();
    setupUi();
    setupSidebar();
    setupMenuAndToolbars();

    loadOrCreateInitialNotebook(initialFile);

    QTimer::singleShot(40, this, [this]() {
        if (m_scrollArea && m_canvas) {
            m_canvas->applyFitToViewport(m_scrollArea->viewport()->size());
        }
    });

    m_autosaveTimer.setInterval(30000);
    connect(&m_autosaveTimer, &QTimer::timeout, this, [this]() {
        if (m_dirty && !m_currentFilePath.isEmpty()) {
            onSaveNotebook();
        }
    });
    m_autosaveTimer.start();

    m_thumbRefreshTimer.setSingleShot(true);
    m_thumbRefreshTimer.setInterval(450);
    connect(&m_thumbRefreshTimer, &QTimer::timeout, this, &MainWindow::refreshThumbnails);
}

MainWindow::~MainWindow() = default;

void MainWindow::initRecognizer() {
    const QStringList modelDirs = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/judanotes/models"),
        QStringLiteral(JUDANOTES_INSTALL_DATADIR "/models"),
        QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models"),
    };
    for (const QString& dir : modelDirs) {
        if (!m_recognizer.isReady()) {
            const QString modelPath = dir + QStringLiteral("/latin_ppocrv5_rec.onnx");
            const QString dictPath = dir + QStringLiteral("/latin_ppocrv5_dict.txt");
            if (QFileInfo::exists(modelPath) && QFileInfo::exists(dictPath)) {
                m_recognizer.initialize(modelPath, dictPath);
            }
        }
        if (!m_mathRecognizer.isReady()) {
            const QString mathDir = dir + QStringLiteral("/math");
            if (QFileInfo::exists(mathDir + QStringLiteral("/encoder_model.onnx")) &&
                QFileInfo::exists(mathDir + QStringLiteral("/decoder_model.onnx"))) {
                m_mathRecognizer.initialize(mathDir);
            }
        }
    }
}

void MainWindow::setupUi() {
    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setWidgetResizable(false);
    m_scrollArea->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scrollArea->setStyleSheet(QStringLiteral("QScrollArea { background: #2c3038; border: none; }"));
    m_scrollArea->viewport()->installEventFilter(this);

    m_canvas = new CanvasWidget(m_scrollArea);
    m_canvas->setRecognizer(&m_recognizer);
    m_canvas->setMathRecognizer(&m_mathRecognizer);
    m_scrollArea->setWidget(m_canvas);
    setCentralWidget(m_scrollArea);

    connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, this, &MainWindow::onScrollBarMoved);
    connect(m_scrollArea->horizontalScrollBar(), &QScrollBar::valueChanged, m_canvas, &CanvasWidget::onScrollChanged);
    connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, m_canvas, &CanvasWidget::onScrollChanged);

    connect(m_canvas, &CanvasWidget::documentModified, this, [this]() {
        m_dirty = true;
        updateWindowTitle();
        m_thumbRefreshTimer.start();
    });
    connect(m_canvas, &CanvasWidget::currentPageChanged, this, [this](int) { syncPageInspector(); });
    connect(m_canvas, &CanvasWidget::pageCountChanged, this, [this]() {
        syncPageInspector();
        refreshThumbnails();
        if (m_scrollArea && m_canvas) {
            const bool fitSingle = (m_canvas->zoomMode() == CanvasWidget::ZoomMode::FitPage && m_notebook.pages.size() <= 1);
            m_scrollArea->setHorizontalScrollBarPolicy(
                m_canvas->zoomMode() == CanvasWidget::ZoomMode::Manual ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
            m_scrollArea->setVerticalScrollBarPolicy(fitSingle ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        }
    });
    connect(m_canvas, &CanvasWidget::zoomChanged, this, [this](double z) {
        m_updatingUi = true;
        if (m_cmbZoom) {
            m_cmbZoom->setCurrentText(QStringLiteral("%1%").arg(qRound(z * 100.0)));
        }
        m_updatingUi = false;
    });
    connect(m_canvas, &CanvasWidget::zoomModeChanged, this, [this](CanvasWidget::ZoomMode mode) {
        m_updatingUi = true;
        if (m_btnFitPage) {
            m_btnFitPage->setChecked(mode == CanvasWidget::ZoomMode::FitPage);
        }
        if (m_btnFitWidth) {
            m_btnFitWidth->setChecked(mode == CanvasWidget::ZoomMode::FitWidth);
        }
        if (m_scrollArea) {
            const bool fitSingle = (mode == CanvasWidget::ZoomMode::FitPage && m_notebook.pages.size() <= 1);
            m_scrollArea->setHorizontalScrollBarPolicy(
                mode == CanvasWidget::ZoomMode::Manual ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
            m_scrollArea->setVerticalScrollBarPolicy(fitSingle ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        }
        m_updatingUi = false;
    });
    connect(m_canvas, &CanvasWidget::toolChangedExternally, this, &MainWindow::syncToolButton);
    connect(m_canvas, &CanvasWidget::statusMessage, this, [this](const QString& msg) {
        statusBar()->showMessage(msg, 4500);
    });

    // Bottom-right Zoom & Fit Cluster (ergonomic placement, keeps top bar compact).
    auto* zoomWidget = new QWidget(this);
    zoomWidget->setStyleSheet(QStringLiteral(
        "QToolButton { padding: 3px 8px; border-radius: 4px; border: 1px solid transparent; }"
        "QToolButton:checked { background: rgba(59, 130, 246, 0.28); border: 1px solid #3b82f6; color: #eff6ff; }"
        "QToolButton:hover:!checked { background: rgba(148, 163, 184, 0.16); }"));
    auto* zoomLay = new QHBoxLayout(zoomWidget);
    zoomLay->setContentsMargins(0, 1, 4, 1);
    zoomLay->setSpacing(4);

    m_btnFitPage = new QToolButton(zoomWidget);
    m_btnFitPage->setText(QStringLiteral("Encajar hoja"));
    m_btnFitPage->setCheckable(true);
    m_btnFitPage->setChecked(false);
    m_btnFitPage->setToolTip(QStringLiteral("Ajusta la hoja al máximo sin barras de scroll"));
    connect(m_btnFitPage, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoomMode(CanvasWidget::ZoomMode::FitPage, m_scrollArea->viewport()->size());
    });

    m_btnFitWidth = new QToolButton(zoomWidget);
    m_btnFitWidth->setText(QStringLiteral("Ancho"));
    m_btnFitWidth->setCheckable(true);
    m_btnFitWidth->setChecked(true);
    m_btnFitWidth->setToolTip(QStringLiteral("Ajusta al ancho máximo disponible sin scroll horizontal"));
    connect(m_btnFitWidth, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoomMode(CanvasWidget::ZoomMode::FitWidth, m_scrollArea->viewport()->size());
    });

    auto* btnZoomOut = new QToolButton(zoomWidget);
    btnZoomOut->setText(QStringLiteral("−"));
    btnZoomOut->setToolTip(QStringLiteral("Alejar (Ctrl+Rueda abajo)"));
    connect(btnZoomOut, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoom(m_canvas->zoom() / 1.15);
    });

    m_cmbZoom = new QComboBox(zoomWidget);
    m_cmbZoom->setEditable(true);
    m_cmbZoom->setFixedWidth(68);
    for (int pct : {75, 100, 125, 150, 200, 250}) {
        m_cmbZoom->addItem(QStringLiteral("%1%").arg(pct), pct / 100.0);
    }
    m_cmbZoom->setCurrentText(QStringLiteral("105%"));
    connect(m_cmbZoom, &QComboBox::currentTextChanged, this, [this](const QString& txt) {
        if (m_updatingUi) {
            return;
        }
        const QString clean = txt.section('%', 0, 0).trimmed();
        bool ok = false;
        const double val = clean.toDouble(&ok);
        if (ok && val >= 35.0 && val <= 400.0) {
            m_canvas->setZoom(val / 100.0);
        }
    });

    auto* btnZoomIn = new QToolButton(zoomWidget);
    btnZoomIn->setText(QStringLiteral("+"));
    btnZoomIn->setToolTip(QStringLiteral("Acercar (Ctrl+Rueda arriba)"));
    connect(btnZoomIn, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoom(m_canvas->zoom() * 1.15);
    });

    zoomLay->addWidget(m_btnFitPage);
    zoomLay->addWidget(m_btnFitWidth);
    zoomLay->addSpacing(4);
    zoomLay->addWidget(btnZoomOut);
    zoomLay->addWidget(m_cmbZoom);
    zoomLay->addWidget(btnZoomIn);
    statusBar()->addPermanentWidget(zoomWidget);

    const QString htrState = m_recognizer.isReady()
        ? (m_mathRecognizer.isReady()
               ? QStringLiteral("Listo · Escritura (1) · Libre (2) · Mates (9: integrales, límites, fracciones) · Encajar hoja adapta sin scroll.")
               : QStringLiteral("Listo · Escritura (1) pasa a fuente · Libre (2) dibuja · Encajar hoja adapta sin scroll."))
        : QStringLiteral("Aviso: modelo HTR no encontrado; Pluma Libre y dibujo activos.");
    statusBar()->showMessage(htrState);
}

void MainWindow::setupMenuAndToolbars() {
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&Archivo"));
    auto* actNewNb = fileMenu->addAction(QStringLiteral("Nuevo cuaderno..."), QKeySequence::New, this, &MainWindow::onNewNotebook);
    auto* actOpenNb = fileMenu->addAction(QStringLiteral("Abrir cuaderno (.jdnote)..."), QKeySequence::Open, this, &MainWindow::onOpenNotebookDialog);
    fileMenu->addAction(QStringLiteral("Nueva materia (carpeta)..."), this, &MainWindow::onNewSubject);
    auto* actSave = fileMenu->addAction(QStringLiteral("Guardar"), QKeySequence::Save, this, &MainWindow::onSaveNotebook);
    auto* actSaveAs = fileMenu->addAction(QStringLiteral("Guardar como (.jdnote)..."), QKeySequence::SaveAs, this, &MainWindow::onSaveNotebookAs);
    fileMenu->addSeparator();
    auto* actInsertImg = fileMenu->addAction(QStringLiteral("Insertar imagen..."), this, &MainWindow::onInsertImageFromFile);
    auto* actImportPdf = fileMenu->addAction(QStringLiteral("Insertar páginas de PDF..."), this, &MainWindow::onInsertPdfPages);
    auto* actExportPdf = fileMenu->addAction(QStringLiteral("Exportar cuaderno a PDF..."), this, &MainWindow::onExportPdf);
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("Salir"), QKeySequence::Quit, this, &QWidget::close);

    auto* editMenu = menuBar()->addMenu(QStringLiteral("&Edición"));
    auto* actUndo = m_canvas->undoStack()->createUndoAction(this, QStringLiteral("Deshacer"));
    actUndo->setShortcut(QKeySequence::Undo);
    auto* actRedo = m_canvas->undoStack()->createRedoAction(this, QStringLiteral("Rehacer"));
    actRedo->setShortcut(QKeySequence::Redo);
    editMenu->addAction(actUndo);
    editMenu->addAction(actRedo);
    editMenu->addSeparator();
    editMenu->addAction(QStringLiteral("Convertir trazos seleccionados/página a texto"), QKeySequence(QStringLiteral("Ctrl+B")), this, &MainWindow::onConvertTextClicked);
    editMenu->addAction(QStringLiteral("Convertir trazos seleccionados/página a ecuación matemática"), QKeySequence(QStringLiteral("Ctrl+M")), m_canvas, &CanvasWidget::convertHandwritingToMath);
    editMenu->addAction(QStringLiteral("Insertar fórmula por teclado (LaTeX)..."), this, [this]() {
        bool ok = false;
        const QString latex = QInputDialog::getText(
            this, QStringLiteral("Insertar ecuación matemática"),
            QStringLiteral("Escribe en LaTeX (ej: \\int_{a}^{b} x^{2} dx, \\frac{a+b}{c}, \\sum_{i=1}^{n} i):"),
            QLineEdit::Normal, QStringLiteral("\\int_{0}^{1} x^{2} dx"), &ok);
        if (ok && !latex.trimmed().isEmpty()) {
            m_canvas->insertMathLatex(latex);
        }
    });
    editMenu->addAction(QStringLiteral("Alinear trazos sin convertir a texto"), QKeySequence(QStringLiteral("Ctrl+L")), this, &MainWindow::onBeautifyInkClicked);
    editMenu->addSeparator();
    editMenu->addAction(QStringLiteral("Seleccionar todo"), QKeySequence::SelectAll, m_canvas, &CanvasWidget::selectAllOnCurrentPage);
    editMenu->addAction(QStringLiteral("Copiar selección"), QKeySequence::Copy, m_canvas, &CanvasWidget::copySelection);
    auto* actPaste = editMenu->addAction(QStringLiteral("Pegar (selección, imagen o texto)"), this, &MainWindow::onPasteAction);
    actPaste->setObjectName(QStringLiteral("actPaste"));
    actPaste->setShortcuts({QKeySequence::Paste, QKeySequence(Qt::Key_Paste), QKeySequence(Qt::Key_F16), QKeySequence(Qt::Key_Launch7)});
    editMenu->addAction(QStringLiteral("Eliminar selección"), QKeySequence::Delete, m_canvas, &CanvasWidget::deleteSelection);

    editMenu->addSeparator();
    auto* huionMenu = editMenu->addMenu(QStringLiteral("Botones Huion H640P / Accesos rápidos"));
    auto* actSizeTitle = huionMenu->addAction(QStringLiteral("Alternar Título / Subtítulo / Grande [Botón 1]"), this, [this]() {
        cycleFontSizeGroup({24.0, 19.0, 30.0});
    });
    actSizeTitle->setObjectName(QStringLiteral("actSizeTitle"));
    actSizeTitle->setShortcuts({QKeySequence(Qt::Key_F13), QKeySequence(Qt::Key_Tools), QKeySequence(QStringLiteral("Ctrl+1"))});

    auto* actSizeNormal = huionMenu->addAction(QStringLiteral("Tamaño Normal (15 pt) [Botón 2]"), this, [this]() {
        selectFontSizePreset(15.0);
    });
    actSizeNormal->setObjectName(QStringLiteral("actSizeNormal"));
    actSizeNormal->setShortcuts({QKeySequence(Qt::Key_F14), QKeySequence(Qt::Key_Launch5), QKeySequence(QStringLiteral("Ctrl+2"))});

    auto* actSizeMini = huionMenu->addAction(QStringLiteral("Alternar Mini / Pequeño [Botón 3]"), this, [this]() {
        cycleFontSizeGroup({10.0, 12.0});
    });
    actSizeMini->setObjectName(QStringLiteral("actSizeMini"));
    actSizeMini->setShortcuts({QKeySequence(Qt::Key_F15), QKeySequence(Qt::Key_Launch6), QKeySequence(QStringLiteral("Ctrl+3"))});

    huionMenu->addAction(actPaste);

    auto* actCycleColor = huionMenu->addAction(QStringLiteral("Abrir selector de colores con guía [Botón 5]"), this, &MainWindow::openColorPaletteDialog);
    actCycleColor->setObjectName(QStringLiteral("actCycleColor"));
    actCycleColor->setShortcuts({QKeySequence(Qt::Key_F17), QKeySequence(Qt::Key_Launch8), QKeySequence(QStringLiteral("Ctrl+Shift+C"))});

    auto* actBlackColor = huionMenu->addAction(QStringLiteral("Color Negro tinta [Botón 6]"), this, &MainWindow::selectBlackColor);
    actBlackColor->setObjectName(QStringLiteral("actBlackColor"));
    actBlackColor->setShortcuts({QKeySequence(Qt::Key_F18), QKeySequence(Qt::Key_Launch9), QKeySequence(QStringLiteral("Ctrl+0"))});

    auto* viewMenu = menuBar()->addMenu(QStringLiteral("&Vista"));
    if (m_actToggleSidebar) {
        viewMenu->addAction(m_actToggleSidebar);
    }
    viewMenu->addAction(QStringLiteral("Encajar hoja (sin scroll)"), this, [this]() {
        m_canvas->setZoomMode(CanvasWidget::ZoomMode::FitPage, m_scrollArea->viewport()->size());
    });
    viewMenu->addAction(QStringLiteral("Ajustar al ancho"), this, [this]() {
        m_canvas->setZoomMode(CanvasWidget::ZoomMode::FitWidth, m_scrollArea->viewport()->size());
    });
    viewMenu->addSeparator();
    auto* actToggleRulers = new QAction(QStringLiteral("📏 Reglas"), this);
    actToggleRulers->setCheckable(true);
    actToggleRulers->setChecked(m_canvas->rulersVisible());
    actToggleRulers->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    actToggleRulers->setToolTip(QStringLiteral("Mostrar u ocultar reglas tipo Photoshop (Ctrl+R). Arrastra desde una regla para sacar guías."));
    connect(actToggleRulers, &QAction::toggled, m_canvas, &CanvasWidget::setRulersVisible);
    connect(m_canvas, &CanvasWidget::rulersVisibilityChanged, actToggleRulers, &QAction::setChecked);
    viewMenu->addAction(actToggleRulers);

    auto* mRulerOpts = new QMenu(this);
    auto* actShowGuides = mRulerOpts->addAction(QStringLiteral("Mostrar guías visuales"));
    actShowGuides->setCheckable(true);
    actShowGuides->setChecked(true);
    connect(actShowGuides, &QAction::toggled, m_canvas, &CanvasWidget::setGuidesVisible);

    auto* actSnapGuides = mRulerOpts->addAction(QStringLiteral("Imán a guías"));
    actSnapGuides->setCheckable(true);
    actSnapGuides->setChecked(true);
    connect(actSnapGuides, &QAction::toggled, m_canvas, &CanvasWidget::setSnapToGuides);

    mRulerOpts->addSeparator();
    auto* unitGroup = new QActionGroup(mRulerOpts);
    unitGroup->setExclusive(true);
    auto* actUnitCm = mRulerOpts->addAction(QStringLiteral("Unidades: Centímetros (cm)"));
    actUnitCm->setCheckable(true);
    actUnitCm->setChecked(true);
    auto* actUnitPt = mRulerOpts->addAction(QStringLiteral("Unidades: Puntos (pt)"));
    actUnitPt->setCheckable(true);
    unitGroup->addAction(actUnitCm);
    unitGroup->addAction(actUnitPt);
    connect(actUnitCm, &QAction::triggered, this, [this]() { m_canvas->setRulerUnit(CanvasWidget::RulerUnit::Centimeters); });
    connect(actUnitPt, &QAction::triggered, this, [this]() { m_canvas->setRulerUnit(CanvasWidget::RulerUnit::Points); });

    mRulerOpts->addSeparator();
    mRulerOpts->addAction(QStringLiteral("+ Añadir guía horizontal..."), this, [this]() {
        const bool isCm = (m_canvas->rulerUnit() == CanvasWidget::RulerUnit::Centimeters);
        bool ok = false;
        const double val = QInputDialog::getDouble(
            this, QStringLiteral("Nueva guía horizontal"),
            isCm ? QStringLiteral("Posición vertical desde arriba (cm):") : QStringLiteral("Posición vertical desde arriba (pt):"),
            isCm ? 5.0 : 144.0, 0.0, isCm ? 28.0 : 792.0, isCm ? 2 : 0, &ok);
        if (ok) {
            m_canvas->addGuide(m_canvas->currentPageIndex(), Qt::Horizontal, isCm ? val * (72.0 / 2.54) : val);
        }
    });
    mRulerOpts->addAction(QStringLiteral("+ Añadir guía vertical..."), this, [this]() {
        const bool isCm = (m_canvas->rulerUnit() == CanvasWidget::RulerUnit::Centimeters);
        bool ok = false;
        const double val = QInputDialog::getDouble(
            this, QStringLiteral("Nueva guía vertical"),
            isCm ? QStringLiteral("Posición horizontal desde la izquierda (cm):") : QStringLiteral("Posición horizontal desde la izquierda (pt):"),
            isCm ? 3.0 : 72.0, 0.0, isCm ? 22.0 : 612.0, isCm ? 2 : 0, &ok);
        if (ok) {
            m_canvas->addGuide(m_canvas->currentPageIndex(), Qt::Vertical, isCm ? val * (72.0 / 2.54) : val);
        }
    });
    mRulerOpts->addAction(QStringLiteral("Limpiar todas las guías"), this, [this]() {
        m_canvas->clearGuides(-1);
    });
    viewMenu->addMenu(mRulerOpts)->setText(QStringLiteral("Opciones de reglas y guías"));

    const QString compactBarCss = QStringLiteral(
        "QToolBar { spacing: 2px; padding: 3px 4px; border: none; }"
        "QToolButton { padding: 3px 5px; border-radius: 4px; }"
        "QToolButton[popupMode=\"2\"] { padding: 3px 16px 3px 5px; }"
        "QToolButton[popupMode=\"1\"] { padding: 3px 19px 3px 5px; }"
        "QToolButton::menu-indicator { subcontrol-origin: padding; subcontrol-position: right center; right: 4px; width: 8px; }"
        "QToolButton::menu-button { border-left: 1px solid rgba(148, 163, 184, 0.35); border-top-right-radius: 4px; border-bottom-right-radius: 4px; width: 14px; }"
        "QToolButton::menu-arrow { width: 7px; height: 7px; }"
        "QToolButton:checked { background: rgba(59, 130, 246, 0.25); border: 1px solid #3b82f6; }");

    // Toolbar 1 (Compact): File dropdown, Save, Insert Image/PDF, Undo/Redo, Font, Pages, Panel.
    auto* tbMain = addToolBar(QStringLiteral("Principal"));
    tbMain->setObjectName(QStringLiteral("tbMain"));
    tbMain->setMovable(false);
    tbMain->setStyleSheet(compactBarCss);

    auto* btnFileMenu = new QToolButton(this);
    btnFileMenu->setText(QStringLiteral("Archivo"));
    btnFileMenu->setPopupMode(QToolButton::InstantPopup);
    auto* mFilePop = new QMenu(btnFileMenu);
    mFilePop->addAction(actNewNb);
    mFilePop->addAction(actOpenNb);
    mFilePop->addAction(actSave);
    mFilePop->addAction(actSaveAs);
    mFilePop->addSeparator();
    mFilePop->addAction(actExportPdf);
    btnFileMenu->setMenu(mFilePop);
    tbMain->addWidget(btnFileMenu);

    auto* actQuickSave = tbMain->addAction(QStringLiteral("Guardar"), this, &MainWindow::onSaveNotebook);
    actQuickSave->setToolTip(QStringLiteral("Guardar cuaderno (.jdnote) (Ctrl+S)"));

    tbMain->addSeparator();
    auto* actQuickImg = tbMain->addAction(QStringLiteral("+ Imagen"), this, &MainWindow::onInsertImageFromFile);
    actQuickImg->setToolTip(QStringLiteral("Insertar imagen en la hoja (o pega con Ctrl+V)"));
    auto* actQuickPdf = tbMain->addAction(QStringLiteral("+ PDF"), this, &MainWindow::onInsertPdfPages);
    actQuickPdf->setToolTip(QStringLiteral("Insertar páginas elegidas desde un archivo PDF"));
    auto* actQuickExport = tbMain->addAction(QStringLiteral("PDF ↗"), this, &MainWindow::onExportPdf);
    actQuickExport->setToolTip(QStringLiteral("Exportar cuaderno completo a PDF"));
    Q_UNUSED(actInsertImg);
    Q_UNUSED(actImportPdf);

    tbMain->addSeparator();
    auto* actTbUndo = tbMain->addAction(QStringLiteral("↶"), m_canvas->undoStack(), &QUndoStack::undo);
    actTbUndo->setToolTip(QStringLiteral("Deshacer (Ctrl+Z)"));
    auto* actTbRedo = tbMain->addAction(QStringLiteral("↷"), m_canvas->undoStack(), &QUndoStack::redo);
    actTbRedo->setToolTip(QStringLiteral("Rehacer (Ctrl+Y)"));

    tbMain->addSeparator();
    tbMain->addWidget(new QLabel(QStringLiteral("Letra: "), this));
    auto* cmbFont = new QComboBox(this);
    cmbFont->setMaximumWidth(155);
    cmbFont->setToolTip(QStringLiteral("Fuente para escritura, texto y fórmulas"));
    cmbFont->addItem(QStringLiteral("Coming Soon (Tu letra)"), QStringLiteral("Coming Soon"));
    cmbFont->addItem(QStringLiteral("Caveat (Fina)"), QStringLiteral("Caveat"));
    cmbFont->addItem(QStringLiteral("Annie (Imprenta)"), QStringLiteral("Annie Use Your Telescope"));
    cmbFont->addItem(QStringLiteral("Kalam Light"), QStringLiteral("Kalam"));
    cmbFont->addItem(QStringLiteral("Shadows Light"), QStringLiteral("Shadows Into Light Two"));
    cmbFont->addItem(QStringLiteral("DejaVu Sans"), QStringLiteral("DejaVu Sans"));
    connect(cmbFont, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, cmbFont](int idx) {
        m_canvas->setTextFontFamily(cmbFont->itemData(idx).toString());
    });
    tbMain->addWidget(cmbFont);

    tbMain->addWidget(new QLabel(QStringLiteral(" Tam: "), this));
    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setMaximumWidth(122);
    m_cmbFontSize->setToolTip(QStringLiteral("Tamaño para Pluma Escritura, Plantillas Matemáticas, Texto por teclado y selección actual"));
    m_cmbFontSize->addItem(QStringLiteral("Mini (10 pt)"), 10.0);
    m_cmbFontSize->addItem(QStringLiteral("Pequeño (12 pt)"), 12.0);
    m_cmbFontSize->addItem(QStringLiteral("Normal (15 pt)"), 15.0);
    m_cmbFontSize->addItem(QStringLiteral("Subtítulo (19 pt)"), 19.0);
    m_cmbFontSize->addItem(QStringLiteral("Título (24 pt)"), 24.0);
    m_cmbFontSize->addItem(QStringLiteral("Grande (30 pt)"), 30.0);
    m_cmbFontSize->addItem(QStringLiteral("Auto (según trazo)"), 0.0);
    m_cmbFontSize->setCurrentIndex(2);
    m_canvas->setPreferredFontSize(15.0);
    connect(m_cmbFontSize, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const double sz = m_cmbFontSize->itemData(idx).toDouble();
        m_canvas->setPreferredFontSize(sz);
        if (sz > 0.0) {
            m_canvas->resizeSelectionFontSize(sz);
        }
    });
    tbMain->addWidget(m_cmbFontSize);

    tbMain->addSeparator();
    auto* actAddPg = tbMain->addAction(QStringLiteral("+ Hoja"), this, &MainWindow::onAddPage);
    actAddPg->setToolTip(QStringLiteral("Añadir nueva hoja al final del cuaderno"));
    auto* actDelPg = tbMain->addAction(QStringLiteral("− Hoja"), this, &MainWindow::onDeletePage);
    actDelPg->setToolTip(QStringLiteral("Eliminar hoja actual"));

    m_spinPage = new QSpinBox(this);
    m_spinPage->setMinimum(1);
    m_spinPage->setMaximum(1);
    m_spinPage->setFixedWidth(48);
    connect(m_spinPage, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::onPageJumpSpinChanged);
    tbMain->addWidget(m_spinPage);
    m_lblPageTotal = new QLabel(QStringLiteral(" / 1 "), this);
    tbMain->addWidget(m_lblPageTotal);

    if (m_actToggleSidebar) {
        tbMain->addSeparator();
        m_actToggleSidebar->setText(QStringLiteral("Panel"));
        m_actToggleSidebar->setToolTip(QStringLiteral("Mostrar u ocultar panel organizador (F9)"));
        tbMain->addAction(m_actToggleSidebar);
    }
    auto* btnRulers = new QToolButton(this);
    btnRulers->setDefaultAction(actToggleRulers);
    btnRulers->setPopupMode(QToolButton::MenuButtonPopup);
    btnRulers->setMenu(mRulerOpts);
    tbMain->addWidget(btnRulers);

    addToolBarBreak();

    // Toolbar 2 (Compact): Writing & Editing tools, Eraser Size, Shapes menu, Planes menu, Anchored Color/Thickness Strip (zero overflow!).
    auto* tbTools = addToolBar(QStringLiteral("Herramientas"));
    tbTools->setObjectName(QStringLiteral("tbTools"));
    tbTools->setMovable(false);
    tbTools->setStyleSheet(compactBarCss);
    m_toolGroup = new QActionGroup(this);
    m_toolGroup->setExclusive(true);

    auto registerToolAction = [&](const QString& label, ToolKind kind, const QString& tip, const QString& shortcut = QString(), bool addToBar = true) -> QAction* {
        QAction* act = new QAction(label, this);
        act->setCheckable(true);
        act->setToolTip(tip);
        if (!shortcut.isEmpty()) {
            act->setShortcut(QKeySequence(shortcut));
        }
        m_toolGroup->addAction(act);
        m_toolActions.insert(static_cast<int>(kind), act);
        connect(act, &QAction::triggered, this, [this, kind]() { m_canvas->setTool(kind); });
        if (addToBar) {
            tbTools->addAction(act);
        }
        return act;
    };

    auto* actWritingPen = registerToolAction(QStringLiteral("✍ Escritura"), ToolKind::WritingPen,
                                             QStringLiteral("Pluma Escritura (1): pasa texto a tu fuente seleccionada"), QStringLiteral("1"));
    actWritingPen->setChecked(true);
    registerToolAction(QStringLiteral("✒ Libre"), ToolKind::FreePen,
                       QStringLiteral("Pluma Libre (2): trazo libre sin convertir"), QStringLiteral("2"));
    registerToolAction(QStringLiteral("∑ Mates"), ToolKind::MathPen,
                       QStringLiteral("Pluma Matemática (9): integrales con límites, fracciones, raíces, sumatorias y símbolos en tu fuente"), QStringLiteral("9"));

    auto* btnFormulaMenu = new QToolButton(this);
    btnFormulaMenu->setObjectName(QStringLiteral("btnFormulaMenu"));
    btnFormulaMenu->setText(QStringLiteral("∑ Fórmulas"));
    btnFormulaMenu->setToolTip(QStringLiteral("Plantillas de Mate 1–4 y Física 1–3 con campos editables y vista previa en tamaño actual"));
    btnFormulaMenu->setPopupMode(QToolButton::InstantPopup);
    btnFormulaMenu->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto* mFormulas = new QMenu(btnFormulaMenu);

    const QList<QPair<QString, QString>> quickFormulas = {
        {QStringLiteral("‖x‖  Magnitud / Norma de vector"), QStringLiteral("magnitud_norma")},
        {QStringLiteral("‖x‖² Magnitud al cuadrado"), QStringLiteral("magnitud_cuadrada")},
        {QStringLiteral("|x|   Valor absoluto"), QStringLiteral("valor_absoluto")},
        {QStringLiteral("√x   Raíz cuadrada"), QStringLiteral("raiz_cuadrada")},
        {QStringLiteral("a/b  Fracción"), QStringLiteral("fraccion")},
        {QStringLiteral("∫ₐᵇ  Integral definida"), QStringLiteral("integral_def")},
        {QStringLiteral("∬ₐᵇ  Integral doble con límites"), QStringLiteral("integral_doble_lim")},
        {QStringLiteral("∭ₐᵇ  Integral triple con límites"), QStringLiteral("integral_triple_lim")},
        {QStringLiteral("lím  Límite"), QStringLiteral("limite")},
    };
    for (const auto& qf : quickFormulas) {
        auto* qAct = mFormulas->addAction(qf.first);
        const QString tmplId = qf.second;
        connect(qAct, &QAction::triggered, this, [this, tmplId]() {
            openMathTemplateDialog(tmplId);
        });
    }
    mFormulas->addSeparator();
    auto* actOpenBuilder = mFormulas->addAction(QStringLiteral("✎ Abrir constructor completo..."));
    connect(actOpenBuilder, &QAction::triggered, this, [this]() {
        openMathTemplateDialog(QStringLiteral("integral_def"));
    });
    mFormulas->addSeparator();
    for (const QString& cat : MathFormulaCatalog::categories()) {
        auto* sub = mFormulas->addMenu(cat);
        for (const auto& tmpl : MathFormulaCatalog::templates()) {
            if (tmpl.category != cat) {
                continue;
            }
            auto* act = sub->addAction(tmpl.name);
            act->setStatusTip(tmpl.description);
            const QString tmplId = tmpl.id;
            connect(act, &QAction::triggered, this, [this, tmplId]() {
                openMathTemplateDialog(tmplId);
            });
        }
    }
    btnFormulaMenu->setMenu(mFormulas);
    tbTools->addWidget(btnFormulaMenu);

    // Math Symbols quick dropdown (Greek angles, operators, geometry, relations, sets)
    auto* btnMathSymbols = new QToolButton(this);
    btnMathSymbols->setObjectName(QStringLiteral("btnMathSymbols"));
    btnMathSymbols->setText(QStringLiteral("θ Símbolos"));
    btnMathSymbols->setToolTip(QStringLiteral("Insertar símbolos matemáticos y letras griegas (θ, α, °, π, ⊥, ∞, …) en el tamaño actual"));
    btnMathSymbols->setPopupMode(QToolButton::InstantPopup);
    btnMathSymbols->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto* mSymbols = new QMenu(btnMathSymbols);

    struct MathSymbolItem {
        QString glyph;
        QString label;
        QString latex;
    };
    struct MathSymbolCategory {
        QString title;
        QVector<MathSymbolItem> items;
    };
    const QVector<MathSymbolItem> quickSymbols = {
        {QStringLiteral("θ"), QStringLiteral("θ   Theta (ángulo)"), QStringLiteral("\\theta")},
        {QStringLiteral("α"), QStringLiteral("α   Alfa (ángulo)"), QStringLiteral("\\alpha")},
        {QStringLiteral("β"), QStringLiteral("β   Beta (ángulo)"), QStringLiteral("\\beta")},
        {QStringLiteral("°"), QStringLiteral("°   Grado sexagesimal"), QStringLiteral("\\degree")},
        {QStringLiteral("π"), QStringLiteral("π   Pi (3.1416…)"), QStringLiteral("\\pi")},
        {QStringLiteral("Δ"), QStringLiteral("Δ   Delta (cambio / incremento)"), QStringLiteral("\\Delta")},
        {QStringLiteral("∞"), QStringLiteral("∞   Infinito"), QStringLiteral("\\infty")},
        {QStringLiteral("≈"), QStringLiteral("≈   Aproximadamente igual"), QStringLiteral("\\approx")},
    };
    const QVector<MathSymbolCategory> symbolCategories = {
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

    auto addSymbolAction = [&](QMenu* menu, const MathSymbolItem& item) {
        QAction* act = menu->addAction(item.label);
        act->setData(item.latex);
        connect(act, &QAction::triggered, this, [this, item]() {
            insertMathSymbol(item.glyph, item.latex, item.label);
        });
    };

    for (const auto& qs : quickSymbols) {
        addSymbolAction(mSymbols, qs);
    }
    mSymbols->addSeparator();
    for (const auto& cat : symbolCategories) {
        QMenu* sub = mSymbols->addMenu(cat.title);
        for (const auto& it : cat.items) {
            addSymbolAction(sub, it);
        }
    }
    btnMathSymbols->setMenu(mSymbols);
    tbTools->addWidget(btnMathSymbols);

    tbTools->addSeparator();
    auto* actWordHl = registerToolAction(QStringLiteral("🔖 Palabra"), ToolKind::WordHighlighter,
                                         QStringLiteral("Resaltar Palabra (3): resalta el contorno de cada letra sin hacer bloque"),
                                         QStringLiteral("3"), false);
    actWordHl->setObjectName(QStringLiteral("actWordHighlight"));
    auto* actRemoveHl = registerToolAction(
        QStringLiteral("🧹 Sin resalt."), ToolKind::HighlightEraser,
        QStringLiteral("Quitar resaltado: arrastra o toca sobre palabras/trazos resaltados para quitar solo el resaltado sin borrar el texto"),
        {}, false);
    actRemoveHl->setObjectName(QStringLiteral("actHighlightEraser"));
    auto* btnWordHl = new QToolButton(this);
    btnWordHl->setObjectName(QStringLiteral("btnWordHighlight"));
    btnWordHl->setDefaultAction(actWordHl);
    btnWordHl->setPopupMode(QToolButton::MenuButtonPopup);
    auto* mWordHlMenu = new QMenu(btnWordHl);
    mWordHlMenu->addAction(actWordHl);
    mWordHlMenu->addAction(actRemoveHl);
    connect(mWordHlMenu, &QMenu::triggered, this, [btnWordHl](QAction* chosen) {
        btnWordHl->setDefaultAction(chosen);
    });
    btnWordHl->setMenu(mWordHlMenu);
    tbTools->addWidget(btnWordHl);

    registerToolAction(QStringLiteral("🖍 Libre"), ToolKind::Highlighter,
                       QStringLiteral("Resaltador Libre (4): trazo libre transparente debajo del texto"), QStringLiteral("4"));

    // Eraser button + stable size selector menu (`InstantPopup` / `MenuButtonPopup`).
    auto* actEraser = registerToolAction(QStringLiteral("⌫ Borrar"), ToolKind::Eraser,
                                         QStringLiteral("Borrador por letra/segmento (5). Usa [ y ] para tamaño."), QStringLiteral("5"), false);
    auto* btnEraser = new QToolButton(this);
    btnEraser->setDefaultAction(actEraser);
    btnEraser->setPopupMode(QToolButton::MenuButtonPopup);
    auto* mEraserMenu = new QMenu(btnEraser);
    auto* eraserSizeGroup = new QActionGroup(mEraserMenu);
    eraserSizeGroup->setExclusive(true);
    const QList<QPair<QString, double>> eraserSizes = {
        {QStringLiteral("Diminuto (1.5 pt · 1 letra exacta)"), 1.5},
        {QStringLiteral("Fino (4 pt · letra)"), 4.0},
        {QStringLiteral("Medio (10 pt)"), 10.0},
        {QStringLiteral("Grande (18 pt)"), 18.0},
        {QStringLiteral("Extra (28 pt)"), 28.0},
    };
    for (int idx = 0; idx < eraserSizes.size(); ++idx) {
        const auto& es = eraserSizes[idx];
        auto* aSize = mEraserMenu->addAction(es.first);
        aSize->setCheckable(true);
        if (idx == 2) {
            aSize->setChecked(true);
        }
        eraserSizeGroup->addAction(aSize);
        connect(aSize, &QAction::triggered, this, [this, r = es.second, actEraser]() {
            m_canvas->setEraserRadius(r);
            actEraser->trigger();
            statusBar()->showMessage(QStringLiteral("Borrador ajustado a %1 pt.").arg(QString::number(r, 'g', 3)), 2500);
        });
    }
    btnEraser->setMenu(mEraserMenu);
    tbTools->addWidget(btnEraser);

    auto* actSelectTool = registerToolAction(
        QStringLiteral("⬚ Selec."), ToolKind::Lasso,
        QStringLiteral("Seleccionar marco rectangular o lazo para mover, escalar y recolorear (6). Arrastra para seleccionar todo lo incluido."),
        QStringLiteral("6"), false);
    auto* btnSelect = new QToolButton(this);
    btnSelect->setDefaultAction(actSelectTool);
    btnSelect->setPopupMode(QToolButton::MenuButtonPopup);
    auto* mSelectMenu = new QMenu(btnSelect);
    auto* selModeGroup = new QActionGroup(mSelectMenu);
    selModeGroup->setExclusive(true);
    auto* actSelRect = mSelectMenu->addAction(QStringLiteral("▭ Marco rectangular (Tablas, bloques y resaltados)"));
    actSelRect->setCheckable(true);
    actSelRect->setChecked(true);
    auto* actSelLasso = mSelectMenu->addAction(QStringLiteral("〰 Lazo libre"));
    actSelLasso->setCheckable(true);
    selModeGroup->addAction(actSelRect);
    selModeGroup->addAction(actSelLasso);
    connect(actSelRect, &QAction::triggered, this, [this, actSelectTool]() {
        m_canvas->setSelectionMode(CanvasWidget::SelectionMode::Rect);
        actSelectTool->setText(QStringLiteral("⬚ Selec."));
        actSelectTool->trigger();
    });
    connect(actSelLasso, &QAction::triggered, this, [this, actSelectTool]() {
        m_canvas->setSelectionMode(CanvasWidget::SelectionMode::Lasso);
        actSelectTool->setText(QStringLiteral("〰 Lazo"));
        actSelectTool->trigger();
    });
    btnSelect->setMenu(mSelectMenu);
    tbTools->addWidget(btnSelect);
    registerToolAction(QStringLiteral("✋ Mover"), ToolKind::Hand,
                       QStringLiteral("Mover hoja (7)"), QStringLiteral("7"));
    registerToolAction(QStringLiteral("T Texto"), ToolKind::Text,
                       QStringLiteral("Escribir o editar texto por teclado (8)"), QStringLiteral("8"));

    tbTools->addSeparator();

    // Shapes compact dropdown (short labels keep toolbar width stable even when Rect/Ellipse is active).
    auto* btnShapes = new QToolButton(this);
    btnShapes->setPopupMode(QToolButton::MenuButtonPopup);
    btnShapes->setToolTip(QStringLiteral("Figuras geométricas (Línea, Flechas, Rectángulo, Elipse)"));
    auto* mShapes = new QMenu(btnShapes);
    auto* actLine = registerToolAction(QStringLiteral("╱ Línea"), ToolKind::Line, QStringLiteral("Línea recta (Shift = 15°)"), {}, false);
    auto* actArrow = registerToolAction(QStringLiteral("➔ Flecha"), ToolKind::Arrow, QStringLiteral("Flecha"), {}, false);
    auto* actDArrow = registerToolAction(QStringLiteral("↔ Doble"), ToolKind::DoubleArrow, QStringLiteral("Flecha doble"), {}, false);
    auto* actRect = registerToolAction(QStringLiteral("▭ Rect."), ToolKind::Rect, QStringLiteral("Rectángulo (Shift = cuadrado)"), {}, false);
    auto* actEllipse = registerToolAction(QStringLiteral("◯ Elipse"), ToolKind::Ellipse, QStringLiteral("Elipse / Círculo (Shift = círculo)"), {}, false);
    mShapes->addAction(actLine);
    mShapes->addAction(actArrow);
    mShapes->addAction(actDArrow);
    mShapes->addAction(actRect);
    mShapes->addAction(actEllipse);
    btnShapes->setDefaultAction(actLine);
    connect(mShapes, &QMenu::triggered, this, [btnShapes](QAction* chosen) {
        btnShapes->setDefaultAction(chosen);
    });
    btnShapes->setMenu(mShapes);
    tbTools->addWidget(btnShapes);

    // Planes & Grid Patches dropdown.
    auto* btnPlanes = new QToolButton(this);
    btnPlanes->setText(QStringLiteral("❖ Planos"));
    btnPlanes->setPopupMode(QToolButton::InstantPopup);
    btnPlanes->setToolTip(QStringLiteral("Planos cartesianos 2D/3D, pedacitos de cuadrícula e imán"));
    auto* mPlanes = new QMenu(btnPlanes);
    mPlanes->addAction(QStringLiteral("✚ Insertar Plano 2D (±X, ±Y)"), this, [this]() {
        m_canvas->insertCartesian2D();
        syncToolButton(ToolKind::Lasso);
        m_canvas->setTool(ToolKind::Lasso);
    });
    mPlanes->addAction(QStringLiteral("❖ Insertar Plano 3D (X, Y, Z)"), this, [this]() {
        m_canvas->insertCartesian3D();
        syncToolButton(ToolKind::Lasso);
        m_canvas->setTool(ToolKind::Lasso);
    });
    mPlanes->addSeparator();
    mPlanes->addAction(registerToolAction(QStringLiteral("▦ Pedazo Isométrico"), ToolKind::IsoPatch,
                                        QStringLiteral("Coloca un pedacito isométrico sobre hoja blanca"), {}, false));
    mPlanes->addAction(registerToolAction(QStringLiteral("⊞ Pedazo Cuadriculado"), ToolKind::GridPatch,
                                        QStringLiteral("Coloca un pedacito cuadriculado sobre hoja blanca"), {}, false));
    mPlanes->addSeparator();
    auto* actSnap = mPlanes->addAction(QStringLiteral("Imán a cuadrícula (18 pt)"));
    actSnap->setCheckable(true);
    connect(actSnap, &QAction::toggled, m_canvas, &CanvasWidget::setSnapToGrid);
    btnPlanes->setMenu(mPlanes);
    tbTools->addWidget(btnPlanes);

    tbTools->addSeparator();

    m_studyColors = {
        // Columna 1: Tintas editoriales (cuerpo, fórmulas, ejes y anotaciones)
        {QStringLiteral("Negro tinta"), QColor(18, 22, 32), QStringLiteral("Texto principal, cuerpo de apuntes, tablas y ecuaciones base."), false},
        {QStringLiteral("Índigo profundo"), QColor(43, 76, 126), QStringLiteral("Subtítulos en tinta, nombres de teoremas, vectores y ejes."), false},
        {QStringLiteral("Terracota coral"), QColor(200, 90, 72), QStringLiteral("Resultados finales, signos clave, errores que evitar y alertas."), false},
        {QStringLiteral("Salvia oscuro"), QColor(47, 111, 94), QStringLiteral("Pasos de demostración, comprobaciones y segundas curvas."), false},
        {QStringLiteral("Berenjena cálida"), QColor(122, 73, 104), QStringLiteral("Dudas de clase, preguntas de parcial y notas al margen."), false},
        // Columna 2: Resaltadores editoriales armónicos (combinan limpios entre sí)
        {QStringLiteral("Ámbar dorado"), QColor(242, 193, 78), QStringLiteral("Títulos principales, fórmulas centrales e ideas que memorizar."), true},
        {QStringLiteral("Coral melocotón"), QColor(240, 138, 108), QStringLiteral("Conceptos clave, advertencias importantes y puntos de examen."), true},
        {QStringLiteral("Azul pizarra"), QColor(123, 167, 204), QStringLiteral("Subtítulos, definiciones técnicas y vocabulario (ej. Escalar, Vector)."), true},
        {QStringLiteral("Salvia fresca"), QColor(132, 184, 153), QStringLiteral("Encabezados de tablas, procesos paso a paso y ejemplos resueltos."), true},
        {QStringLiteral("Malva rosado"), QColor(201, 150, 184), QStringLiteral("Notas secundarias, excepciones y contrastes entre métodos."), true},
    };
    const QList<QPair<QString, QColor>> quickInkColors = {
        {m_studyColors[0].name + QStringLiteral(" — ") + m_studyColors[0].roleHint, m_studyColors[0].color},
        {m_studyColors[1].name + QStringLiteral(" — ") + m_studyColors[1].roleHint, m_studyColors[1].color},
        {m_studyColors[2].name + QStringLiteral(" — ") + m_studyColors[2].roleHint, m_studyColors[2].color},
        {m_studyColors[5].name + QStringLiteral(" — ") + m_studyColors[5].roleHint, m_studyColors[5].color},
    };

    // Anchored Color + Thickness dropdown right under the button (never jumps to bottom-left via toolbar overflow!)
    m_btnActiveColor = new QToolButton(this);
    m_btnActiveColor->setObjectName(QStringLiteral("btnActiveColor"));
    m_btnActiveColor->setFixedSize(40, 24);
    m_btnActiveColor->setPopupMode(QToolButton::InstantPopup);
    m_btnActiveColor->setToolTip(QStringLiteral("Color activo, paleta armónica y grosor (Botón 5 abre guía completa)"));

    auto* mColorMenu = new QMenu(m_btnActiveColor);
    mColorMenu->setStyleSheet(QStringLiteral("QMenu { background: #1e2430; border: 1px solid #3e4758; padding: 6px; }"));
    auto* popHost = new QWidget(mColorMenu);
    auto* popLay = new QVBoxLayout(popHost);
    popLay->setContentsMargins(6, 6, 6, 6);
    popLay->setSpacing(6);

    auto addPaletteSection = [&](const QString& heading, bool wantHighlighter) {
        auto* lblSec = new QLabel(heading, popHost);
        lblSec->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px; font-weight: bold;"));
        popLay->addWidget(lblSec);

        auto* row = new QHBoxLayout();
        row->setSpacing(6);
        for (const auto& sp : m_studyColors) {
            if (sp.isHighlighter != wantHighlighter) {
                continue;
            }
            auto* sw = new QToolButton(popHost);
            sw->setFixedSize(26, 26);
            sw->setToolTip(QStringLiteral("%1\nUso recomendado: %2").arg(sp.name, sp.roleHint));
            sw->setStyleSheet(
                QStringLiteral("QToolButton { background: %1; border: 1.5px solid #64748b; border-radius: 13px; }"
                               "QToolButton:hover { border: 2px solid #f8fafc; }")
                    .arg(sp.color.name()));
            connect(sw, &QToolButton::clicked, this, [this, c = sp.color, mColorMenu]() {
                applySelectedColor(c);
                mColorMenu->close();
            });
            row->addWidget(sw);
        }
        popLay->addLayout(row);
    };
    addPaletteSection(QStringLiteral("Tintas · Escritura, fórmulas y ejes"), false);
    addPaletteSection(QStringLiteral("Resaltadores · Títulos, tablas y claves"), true);

    auto* btnGuidePop = new QPushButton(QStringLiteral("Abrir selector con guía de colores (Botón 5)"), popHost);
    btnGuidePop->setStyleSheet(
        QStringLiteral("QPushButton { background: #263145; color: #93c5fd; border: 1px solid #3b82f6; "
                       "border-radius: 4px; padding: 4px 8px; font-weight: 600; }"
                       "QPushButton:hover { background: #31405a; }"));
    connect(btnGuidePop, &QPushButton::clicked, this, [this, mColorMenu]() {
        mColorMenu->close();
        openColorPaletteDialog();
    });
    popLay->addWidget(btnGuidePop);

    auto* btnCustomPop = new QPushButton(QStringLiteral("+ Elegir otro color..."), popHost);
    btnCustomPop->setStyleSheet(
        QStringLiteral("QPushButton { background: #2c3444; color: #e2e8f0; border: 1px solid #475569; "
                       "border-radius: 4px; padding: 4px 8px; }"
                       "QPushButton:hover { background: #374156; }"));
    connect(btnCustomPop, &QPushButton::clicked, this, [this, mColorMenu]() {
        mColorMenu->close();
        const QColor c = QColorDialog::getColor(m_canvas->color(), this, QStringLiteral("Elegir color personalizado"));
        if (c.isValid()) {
            applySelectedColor(c);
        }
    });
    popLay->addWidget(btnCustomPop);

    auto* lblWidthPop = new QLabel(QStringLiteral("Grosor de pluma y figuras"), popHost);
    lblWidthPop->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px; font-weight: bold; margin-top: 2px;"));
    popLay->addWidget(lblWidthPop);

    m_cmbWidth = new QComboBox(this);
    m_cmbWidth->setMaximumWidth(74);
    m_cmbWidth->setToolTip(QStringLiteral("Grosor de pluma y figuras"));
    m_cmbWidth->addItem(QStringLiteral("Fino"), 1.2);
    m_cmbWidth->addItem(QStringLiteral("Medio"), 1.55);
    m_cmbWidth->addItem(QStringLiteral("Grueso"), 2.4);
    m_cmbWidth->setCurrentIndex(1);

    auto* widthRow = new QHBoxLayout();
    widthRow->setSpacing(4);
    const QList<QPair<QString, int>> widthOpts = {
        {QStringLiteral("Fino"), 0},
        {QStringLiteral("Medio"), 1},
        {QStringLiteral("Grueso"), 2},
    };
    QVector<QPushButton*> widthBtns;
    for (const auto& wo : widthOpts) {
        auto* wb = new QPushButton(wo.first, popHost);
        wb->setCheckable(true);
        wb->setChecked(wo.second == 1);
        wb->setStyleSheet(
            QStringLiteral("QPushButton { background: #2c3444; color: #e2e8f0; border: 1px solid #475569; "
                           "border-radius: 4px; padding: 4px 8px; }"
                           "QPushButton:checked { background: #2563eb; color: white; border-color: #60a5fa; }"));
        widthRow->addWidget(wb);
        widthBtns.push_back(wb);
    }
    popLay->addLayout(widthRow);

    auto syncWidthBtns = [widthBtns](int activeIdx) {
        for (int k = 0; k < widthBtns.size(); ++k) {
            widthBtns[k]->blockSignals(true);
            widthBtns[k]->setChecked(k == activeIdx);
            widthBtns[k]->blockSignals(false);
        }
    };
    for (int k = 0; k < widthBtns.size(); ++k) {
        connect(widthBtns[k], &QPushButton::clicked, this, [this, k, mColorMenu, syncWidthBtns]() {
            if (m_cmbWidth) {
                m_cmbWidth->setCurrentIndex(k);
            }
            syncWidthBtns(k);
            mColorMenu->close();
        });
    }
    connect(m_cmbWidth, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, syncWidthBtns](int idx) {
        if (idx >= 0) {
            m_canvas->setStrokeWidth(m_cmbWidth->itemData(idx).toDouble());
            syncWidthBtns(idx);
        }
    });

    auto* wa = new QWidgetAction(mColorMenu);
    wa->setDefaultWidget(popHost);
    mColorMenu->addAction(wa);
    m_btnActiveColor->setMenu(mColorMenu);
    tbTools->addWidget(m_btnActiveColor);

    // 4 instant 1-tap quick ink/highlighter swatches right inline beside [■ ▾]
    for (const auto& entry : quickInkColors) {
        auto* btnColor = new QToolButton(this);
        btnColor->setToolTip(entry.first + QStringLiteral(" (1 clic rápido)"));
        btnColor->setFixedSize(18, 18);
        btnColor->setStyleSheet(
            QStringLiteral("QToolButton { background: %1; border: 1px solid #475569; border-radius: 9px; margin: 0px 1px; }"
                           "QToolButton:hover { border: 1.5px solid #f8fafc; }")
                .arg(entry.second.name()));
        connect(btnColor, &QToolButton::clicked, this, [this, c = entry.second]() { applySelectedColor(c); });
        tbTools->addWidget(btnColor);
    }

    applySelectedColor(QColor(18, 22, 32));
    tbTools->addWidget(m_cmbWidth);
}

void MainWindow::applySelectedColor(const QColor& c) {
    m_canvas->setColor(c);
    m_canvas->recolorSelection(c);
    if (m_btnActiveColor) {
        m_btnActiveColor->setStyleSheet(
            QStringLiteral("QToolButton { background: %1; border: 2px solid #f8fafc; border-radius: 5px; "
                           "padding: 2px 16px 2px 4px; }"
                           "QToolButton::menu-indicator { subcontrol-origin: padding; subcontrol-position: right center; "
                           "right: 4px; width: 9px; background: rgba(15, 23, 42, 0.55); border-radius: 3px; }")
                .arg(c.name()));
    }
}

void MainWindow::selectFontSizePreset(double pointSize) {
    if (m_cmbFontSize) {
        for (int i = 0; i < m_cmbFontSize->count(); ++i) {
            if (std::abs(m_cmbFontSize->itemData(i).toDouble() - pointSize) < 0.25) {
                if (m_cmbFontSize->currentIndex() != i) {
                    m_cmbFontSize->setCurrentIndex(i);
                } else if (m_canvas) {
                    m_canvas->setPreferredFontSize(pointSize);
                    if (pointSize > 0.0) {
                        m_canvas->resizeSelectionFontSize(pointSize);
                    }
                }
                statusBar()->showMessage(QStringLiteral("Tamaño: %1").arg(m_cmbFontSize->itemText(i)), 2500);
                return;
            }
        }
    }
    if (m_canvas) {
        m_canvas->setPreferredFontSize(pointSize);
        if (pointSize > 0.0) {
            m_canvas->resizeSelectionFontSize(pointSize);
        }
    }
}

void MainWindow::cycleFontSizeGroup(const QVector<double>& presetsPt) {
    if (presetsPt.isEmpty()) {
        return;
    }
    const double currentPt = m_cmbFontSize
        ? m_cmbFontSize->currentData().toDouble()
        : (m_canvas ? m_canvas->preferredFontSize() : 0.0);
    double nextPt = presetsPt.first();
    for (int i = 0; i < presetsPt.size(); ++i) {
        if (std::abs(currentPt - presetsPt[i]) < 0.25) {
            nextPt = presetsPt[(i + 1) % presetsPt.size()];
            break;
        }
    }
    selectFontSizePreset(nextPt);
}

void MainWindow::openColorPaletteDialog() {
    if (m_activeColorDlg) {
        m_activeColorDlg->reject();
        return;
    }

    QDialog dlg(this);
    m_activeColorDlg = &dlg;
    dlg.setObjectName(QStringLiteral("ColorPaletteDialog"));
    dlg.setWindowTitle(QStringLiteral("Paleta armónica y guía de uso — JuDa Notes"));
    dlg.setMinimumWidth(740);
    dlg.setStyleSheet(QStringLiteral("QDialog { background: #161b24; color: #f1f5f9; }"));

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(18, 16, 18, 14);
    root->setSpacing(12);

    auto* lblTitle = new QLabel(QStringLiteral("Selector de colores para apuntes armónicos"), &dlg);
    lblTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: #f8fafc;"));
    root->addWidget(lblTitle);

    auto* lblSub = new QLabel(
        QStringLiteral("Colores calibrados para combinar bien entre sí sobre papel blanco. Haz clic en cualquiera para aplicarlo y cerrar."),
        &dlg);
    lblSub->setWordWrap(true);
    lblSub->setStyleSheet(QStringLiteral("font-size: 12px; color: #94a3b8;"));
    root->addWidget(lblSub);

    auto* cols = new QHBoxLayout();
    cols->setSpacing(14);
    const QColor activeColor = m_canvas ? m_canvas->color() : QColor(18, 22, 32);

    auto buildGroupColumn = [&](const QString& heading, const QString& accentCss, bool wantHighlighter) {
        auto* colWidget = new QWidget(&dlg);
        auto* colLay = new QVBoxLayout(colWidget);
        colLay->setContentsMargins(0, 4, 0, 0);
        colLay->setSpacing(8);

        auto* lblHead = new QLabel(heading, colWidget);
        lblHead->setStyleSheet(accentCss + QStringLiteral(" font-size: 12.5px; font-weight: bold; padding-bottom: 2px;"));
        colLay->addWidget(lblHead);

        for (const auto& sp : m_studyColors) {
            if (sp.isHighlighter != wantHighlighter) {
                continue;
            }
            const bool isActive = (sp.color == activeColor);
            auto* card = new QPushButton(colWidget);
            card->setObjectName(QStringLiteral("swatchCard_") + sp.color.name().mid(1));
            card->setCursor(Qt::PointingHandCursor);
            card->setMinimumSize(330, 58);
            card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
            card->setStyleSheet(
                QStringLiteral("QPushButton { background: %1; border: %2; border-radius: 8px; text-align: left; padding: 0px; }"
                               "QPushButton:hover { background: #263042; border: 1.5px solid #93c5fd; }"
                               "QPushButton:pressed { background: #2f3b52; }")
                    .arg(isActive ? QStringLiteral("#222c3d") : QStringLiteral("#1d2330"),
                         isActive ? QStringLiteral("2px solid #60a5fa") : QStringLiteral("1px solid #334155")));

            auto* cardLay = new QHBoxLayout(card);
            cardLay->setContentsMargins(10, 8, 10, 8);
            cardLay->setSpacing(10);

            auto* pill = new QLabel(card);
            pill->setFixedSize(28, 28);
            pill->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            pill->setStyleSheet(
                QStringLiteral("background: %1; border: 1.5px solid %2; border-radius: 14px;")
                    .arg(sp.color.name(),
                         sp.color.lightness() < 60 ? QStringLiteral("#94a3b8") : QStringLiteral("rgba(255,255,255,0.35)")));
            cardLay->addWidget(pill, 0, Qt::AlignVCenter);

            auto* txtCol = new QVBoxLayout();
            txtCol->setContentsMargins(0, 0, 0, 0);
            txtCol->setSpacing(2);

            auto* topRow = new QHBoxLayout();
            topRow->setContentsMargins(0, 0, 0, 0);
            topRow->setSpacing(6);
            auto* lblName = new QLabel(sp.name, card);
            lblName->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblName->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: bold; color: #f8fafc; background: transparent;"));
            topRow->addWidget(lblName);
            if (isActive) {
                auto* badge = new QLabel(QStringLiteral("Activo"), card);
                badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
                badge->setStyleSheet(
                    QStringLiteral("font-size: 10.5px; font-weight: bold; color: #93c5fd; "
                                   "background: rgba(59, 130, 246, 0.24); border-radius: 4px; padding: 1px 6px;"));
                topRow->addWidget(badge);
            }
            topRow->addStretch(1);
            txtCol->addLayout(topRow);

            auto* lblDesc = new QLabel(sp.roleHint, card);
            lblDesc->setWordWrap(true);
            lblDesc->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblDesc->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #cbd5e1; background: transparent;"));
            txtCol->addWidget(lblDesc);

            cardLay->addLayout(txtCol, 1);

            connect(card, &QPushButton::clicked, &dlg, [this, &dlg, sp]() {
                applySelectedColor(sp.color);
                statusBar()->showMessage(QStringLiteral("Color: %1 — %2").arg(sp.name, sp.roleHint), 3500);
                dlg.accept();
            });
            colLay->addWidget(card);
        }
        colLay->addStretch(1);
        return colWidget;
    };

    cols->addWidget(buildGroupColumn(
        QStringLiteral("✒ Tintas · Escritura, fórmulas y diagramas"), QStringLiteral("color: #93c5fd;"), false), 1);
    cols->addWidget(buildGroupColumn(
        QStringLiteral("🖍 Resaltadores · Títulos, tablas y claves"), QStringLiteral("color: #fcd34d;"), true), 1);
    root->addLayout(cols);

    auto* footer = new QHBoxLayout();
    auto* btnCustom = new QPushButton(QStringLiteral("+ Elegir otro color personalizado..."), &dlg);
    btnCustom->setStyleSheet(
        QStringLiteral("QPushButton { background: #242c3b; color: #e2e8f0; border: 1px solid #475569; border-radius: 5px; padding: 6px 12px; }"
                       "QPushButton:hover { background: #303b4f; }"));
    connect(btnCustom, &QPushButton::clicked, &dlg, [this, &dlg, activeColor]() {
        const QColor c = QColorDialog::getColor(activeColor, &dlg, QStringLiteral("Elegir color personalizado"));
        if (c.isValid()) {
            applySelectedColor(c);
            statusBar()->showMessage(QStringLiteral("Color personalizado: %1").arg(c.name()), 3000);
            dlg.accept();
        }
    });
    auto* btnClose = new QPushButton(QStringLiteral("Cerrar (Esc)"), &dlg);
    btnClose->setStyleSheet(
        QStringLiteral("QPushButton { background: #242c3b; color: #cbd5e1; border: 1px solid #475569; border-radius: 5px; padding: 6px 14px; }"
                       "QPushButton:hover { background: #303b4f; }"));
    connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::reject);
    footer->addWidget(btnCustom);
    footer->addStretch(1);
    footer->addWidget(btnClose);
    root->addLayout(footer);

    dlg.adjustSize();
    dlg.move(geometry().center() - QPoint(dlg.width() / 2, dlg.height() / 2));
    dlg.exec();
    m_activeColorDlg = nullptr;
}

void MainWindow::selectBlackColor() {
    applySelectedColor(QColor(18, 22, 32));
    statusBar()->showMessage(QStringLiteral("Color: Negro tinta"), 2500);
}

void MainWindow::onPasteAction() {
    QWidget* fw = QApplication::focusWidget();
    if (auto* te = qobject_cast<QTextEdit*>(fw)) {
        te->paste();
        return;
    }
    if (auto* le = qobject_cast<QLineEdit*>(fw)) {
        le->paste();
        return;
    }
    if (m_canvas) {
        m_canvas->pasteClipboard();
    }
}

void MainWindow::insertMathSymbol(const QString& unicodeGlyph, const QString& latexToken, const QString& displayName) {
    QWidget* fw = QApplication::focusWidget();
    if (auto* te = qobject_cast<QTextEdit*>(fw)) {
        te->insertPlainText(unicodeGlyph);
        statusBar()->showMessage(QStringLiteral("Símbolo insertado en texto: %1").arg(displayName.trimmed()), 2500);
        return;
    }
    if (auto* le = qobject_cast<QLineEdit*>(fw)) {
        le->insert(unicodeGlyph);
        return;
    }
    if (!m_canvas) {
        return;
    }
    const double targetSize = (m_canvas->preferredFontSize() > 0.0) ? m_canvas->preferredFontSize() : 15.0;
    m_canvas->insertMathLatex(latexToken, targetSize);
    statusBar()->showMessage(
        QStringLiteral("Símbolo %1 insertado (%2 pt). Arrástralo donde lo necesites.")
            .arg(unicodeGlyph, QString::number(targetSize, 'g', 3)),
        3000);
}

void MainWindow::syncToolButton(ToolKind kind) {
    if (auto* act = m_toolActions.value(static_cast<int>(kind), nullptr)) {
        act->setChecked(true);
    }
}

void MainWindow::setupSidebar() {
    m_dock = new QDockWidget(QStringLiteral("Organizador"), this);
    m_dock->setMinimumWidth(240);
    m_dock->setMaximumWidth(330);

    m_sidebarTabs = new QTabWidget(m_dock);

    // Tab 1: Notebooks per Subject.
    auto* tabNotebooks = new QWidget(m_sidebarTabs);
    auto* nbLayout = new QVBoxLayout(tabNotebooks);
    nbLayout->setContentsMargins(6, 6, 6, 6);

    auto* rowFolder = new QHBoxLayout();
    auto* lblWs = new QLabel(QFileInfo(m_workspaceDir).fileName(), tabNotebooks);
    lblWs->setToolTip(m_workspaceDir);
    auto* btnFolder = new QPushButton(QStringLiteral("Carpeta..."), tabNotebooks);
    connect(btnFolder, &QPushButton::clicked, this, [this, lblWs]() {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Elegir carpeta de materias"), m_workspaceDir);
        if (!dir.isEmpty()) {
            m_workspaceDir = dir;
            QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes")).setValue(QStringLiteral("workspaceDir"), dir);
            m_fsModel->setRootPath(dir);
            m_treeView->setRootIndex(m_fsModel->index(dir));
            lblWs->setText(QFileInfo(dir).fileName());
            lblWs->setToolTip(dir);
        }
    });
    rowFolder->addWidget(lblWs, 1);
    rowFolder->addWidget(btnFolder);
    nbLayout->addLayout(rowFolder);

    auto* rowNbBtns = new QHBoxLayout();
    auto* btnSub = new QPushButton(QStringLiteral("+ Materia"), tabNotebooks);
    auto* btnNb = new QPushButton(QStringLiteral("+ Cuaderno"), tabNotebooks);
    connect(btnSub, &QPushButton::clicked, this, &MainWindow::onNewSubject);
    connect(btnNb, &QPushButton::clicked, this, &MainWindow::onNewNotebook);
    rowNbBtns->addWidget(btnSub);
    rowNbBtns->addWidget(btnNb);
    nbLayout->addLayout(rowNbBtns);

    m_fsModel = new QFileSystemModel(this);
    m_fsModel->setNameFilters({QStringLiteral("*.jdnote"), QStringLiteral("*.tnota")});
    m_fsModel->setNameFilterDisables(false);
    m_fsModel->setRootPath(m_workspaceDir);

    m_treeView = new QTreeView(tabNotebooks);
    m_treeView->setModel(m_fsModel);
    m_treeView->setRootIndex(m_fsModel->index(m_workspaceDir));
    for (int col = 1; col < 4; ++col) {
        m_treeView->hideColumn(col);
    }
    m_treeView->setHeaderHidden(true);
    connect(m_treeView, &QTreeView::doubleClicked, this, [this](const QModelIndex& idx) {
        const QString p = m_fsModel->filePath(idx);
        if (QFileInfo(p).isFile() && (p.endsWith(QStringLiteral(".jdnote")) || p.endsWith(QStringLiteral(".tnota")))) {
            openNotebookFile(p);
        }
    });
    nbLayout->addWidget(m_treeView, 1);
    m_sidebarTabs->addTab(tabNotebooks, QStringLiteral("Materias"));

    // Tab 2: Page Thumbnails & Background.
    auto* tabPages = new QWidget(m_sidebarTabs);
    auto* pgLayout = new QVBoxLayout(tabPages);
    pgLayout->setContentsMargins(6, 6, 6, 6);

    auto* rowBg = new QHBoxLayout();
    rowBg->addWidget(new QLabel(QStringLiteral("Hoja:"), tabPages));
    m_cmbBg = new QComboBox(tabPages);
    m_cmbBg->addItem(QStringLiteral("Carta Blanca"), static_cast<int>(BackgroundKind::Blank));
    m_cmbBg->addItem(QStringLiteral("Carta Cuadriculada"), static_cast<int>(BackgroundKind::Grid));
    m_cmbBg->addItem(QStringLiteral("Carta Rayada"), static_cast<int>(BackgroundKind::Ruled));
    m_cmbBg->addItem(QStringLiteral("Carta Isométrica"), static_cast<int>(BackgroundKind::Isometric));
    connect(m_cmbBg, qOverload<int>(&QComboBox::currentIndexChanged), this, &MainWindow::onChangePageBackground);
    rowBg->addWidget(m_cmbBg, 1);
    pgLayout->addLayout(rowBg);

    auto* rowPgBtns = new QHBoxLayout();
    auto* btnAddPg = new QPushButton(QStringLiteral("+ Hoja"), tabPages);
    auto* btnDelPg = new QPushButton(QStringLiteral("Eliminar"), tabPages);
    connect(btnAddPg, &QPushButton::clicked, this, &MainWindow::onAddPage);
    connect(btnDelPg, &QPushButton::clicked, this, &MainWindow::onDeletePage);
    rowPgBtns->addWidget(btnAddPg);
    rowPgBtns->addWidget(btnDelPg);
    pgLayout->addLayout(rowPgBtns);

    m_thumbList = new QListWidget(tabPages);
    m_thumbList->setIconSize(QSize(130, 168));
    m_thumbList->setViewMode(QListView::IconMode);
    m_thumbList->setResizeMode(QListView::Adjust);
    m_thumbList->setMovement(QListView::Static);
    m_thumbList->setSpacing(8);
    connect(m_thumbList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const int idx = item->data(Qt::UserRole).toInt();
        m_canvas->jumpToPage(idx);
    });
    pgLayout->addWidget(m_thumbList, 1);
    m_sidebarTabs->addTab(tabPages, QStringLiteral("Páginas"));

    // Tab 3: Bookmarks, Tags & Search.
    auto* tabSearch = new QWidget(m_sidebarTabs);
    auto* sLayout = new QVBoxLayout(tabSearch);
    sLayout->setContentsMargins(6, 6, 6, 6);

    sLayout->addWidget(new QLabel(QStringLiteral("<b>Página actual:</b>"), tabSearch));
    m_chkBookmarked = new QCheckBox(QStringLiteral("★ Marcar esta página"), tabSearch);
    sLayout->addWidget(m_chkBookmarked);

    m_editBookmarkTitle = new QLineEdit(tabSearch);
    m_editBookmarkTitle->setPlaceholderText(QStringLiteral("Título del marcador (ej. Teorema Stokes)"));
    sLayout->addWidget(m_editBookmarkTitle);

    m_editPageTags = new QLineEdit(tabSearch);
    m_editPageTags->setPlaceholderText(QStringLiteral("Etiquetas: #parcial, #formula"));
    sLayout->addWidget(m_editPageTags);

    auto* btnSaveMarks = new QPushButton(QStringLiteral("Guardar marca y etiquetas"), tabSearch);
    connect(btnSaveMarks, &QPushButton::clicked, this, &MainWindow::onUpdateCurrentBookmark);
    sLayout->addWidget(btnSaveMarks);

    sLayout->addSpacing(8);
    sLayout->addWidget(new QLabel(QStringLiteral("<b>Buscar en todas las materias:</b>"), tabSearch));
    auto* rowSearch = new QHBoxLayout();
    m_editSearch = new QLineEdit(tabSearch);
    m_editSearch->setPlaceholderText(QStringLiteral("Ej: #parcial o palabra..."));
    connect(m_editSearch, &QLineEdit::returnPressed, this, &MainWindow::onRunSearch);
    auto* btnSearch = new QPushButton(QStringLiteral("Buscar"), tabSearch);
    connect(btnSearch, &QPushButton::clicked, this, &MainWindow::onRunSearch);
    rowSearch->addWidget(m_editSearch, 1);
    rowSearch->addWidget(btnSearch);
    sLayout->addLayout(rowSearch);

    m_searchResults = new QListWidget(tabSearch);
    connect(m_searchResults, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const QString path = item->data(Qt::UserRole).toString();
        const int pgIdx = item->data(Qt::UserRole + 1).toInt();
        if (openNotebookFile(path)) {
            m_canvas->jumpToPage(pgIdx);
        }
    });
    connect(m_searchResults, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString path = item->data(Qt::UserRole).toString();
        const int pgIdx = item->data(Qt::UserRole + 1).toInt();
        if (path == m_currentFilePath) {
            m_canvas->jumpToPage(pgIdx);
        }
    });
    sLayout->addWidget(m_searchResults, 1);
    m_sidebarTabs->addTab(tabSearch, QStringLiteral("Marcas"));

    m_dock->setWidget(m_sidebarTabs);
    addDockWidget(Qt::LeftDockWidgetArea, m_dock);

    m_actToggleSidebar = m_dock->toggleViewAction();
    m_actToggleSidebar->setText(QStringLiteral("Panel"));
    m_actToggleSidebar->setShortcut(QKeySequence(QStringLiteral("F9")));
    connect(m_dock, &QDockWidget::visibilityChanged, this, [this](bool) {
        QTimer::singleShot(10, this, [this]() {
            if (m_scrollArea && m_canvas && m_canvas->zoomMode() != CanvasWidget::ZoomMode::Manual) {
                m_canvas->applyFitToViewport(m_scrollArea->viewport()->size());
            }
        });
    });
}

void MainWindow::loadOrCreateInitialNotebook(const QString& initialFile) {
    if (!initialFile.isEmpty() && openNotebookFile(initialFile)) {
        return;
    }
    const QString lastFile = QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes")).value(QStringLiteral("lastFile")).toString();
    if (!lastFile.isEmpty() && QFileInfo::exists(lastFile) && openNotebookFile(lastFile)) {
        return;
    }
    const QString starterPath = m_workspaceDir + QStringLiteral("/General/Apuntes_1.jdnote");
    if (QFileInfo::exists(starterPath) && openNotebookFile(starterPath)) {
        return;
    }

    m_notebook = Notebook{};
    m_notebook.title = QStringLiteral("Apuntes 1");
    Page starter;
    starter.background = BackgroundKind::Blank;
    m_notebook.pages = {starter};
    m_currentFilePath = starterPath;
    NotebookIO::saveNotebook(m_currentFilePath, m_notebook);
    m_dirty = false;
    m_canvas->setNotebook(&m_notebook);
    refreshThumbnails();
    syncPageInspector();
    updateWindowTitle();
}

bool MainWindow::openNotebookFile(const QString& path) {
    if (path == m_currentFilePath) {
        return true;
    }
    if (!maybeSaveCurrent()) {
        return false;
    }
    Notebook loaded;
    QString err;
    if (!NotebookIO::loadNotebook(path, loaded, &err)) {
        QMessageBox::warning(this, QStringLiteral("Error al abrir"), err);
        return false;
    }
    m_notebook = std::move(loaded);
    m_currentFilePath = path;
    m_dirty = false;
    QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes")).setValue(QStringLiteral("lastFile"), path);
    m_canvas->setNotebook(&m_notebook);
    refreshThumbnails();
    syncPageInspector();
    updateWindowTitle();
    return true;
}

bool MainWindow::maybeSaveCurrent() {
    if (!m_dirty || m_currentFilePath.isEmpty()) {
        return true;
    }
    onSaveNotebook();
    return true;
}

void MainWindow::onNewSubject() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Nueva materia"),
                                                QStringLiteral("Nombre de la materia (carpeta):"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    QDir(m_workspaceDir).mkpath(name);
    statusBar()->showMessage(QStringLiteral("Materia '%1' creada.").arg(name), 3000);
}

void MainWindow::onNewNotebook() {
    QString targetDir = m_workspaceDir + QStringLiteral("/General");
    const QModelIndex sel = m_treeView->currentIndex();
    if (sel.isValid()) {
        const QString selPath = m_fsModel->filePath(sel);
        const QFileInfo fi(selPath);
        targetDir = fi.isDir() ? selPath : fi.absolutePath();
    }

    bool ok = false;
    const QString title = QInputDialog::getText(this, QStringLiteral("Nuevo cuaderno Carta"),
                                                 QStringLiteral("Nombre del cuaderno:"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || title.isEmpty()) {
        return;
    }
    if (!maybeSaveCurrent()) {
        return;
    }

    QString safeName = title;
    safeName.replace('/', '_');
    const QString path = targetDir + QStringLiteral("/") + safeName + QStringLiteral(".jdnote");
    m_notebook = Notebook{};
    m_notebook.title = title;
    Page first;
    first.background = BackgroundKind::Blank;
    m_notebook.pages = {first};
    m_currentFilePath = path;
    NotebookIO::saveNotebook(path, m_notebook);
    m_dirty = false;
    QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes")).setValue(QStringLiteral("lastFile"), path);
    m_canvas->setNotebook(&m_notebook);
    refreshThumbnails();
    syncPageInspector();
    updateWindowTitle();
}

void MainWindow::onOpenNotebookDialog() {
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Abrir cuaderno editable"),
        m_workspaceDir, QStringLiteral("Cuadernos JuDa Notes (*.jdnote *.tnota)"));
    if (!path.isEmpty()) {
        openNotebookFile(path);
    }
}

void MainWindow::onSaveNotebook() {
    m_canvas->commitInlineTextEdit();
    if (m_currentFilePath.isEmpty()) {
        onSaveNotebookAs();
        return;
    }
    QString err;
    if (NotebookIO::saveNotebook(m_currentFilePath, m_notebook, &err)) {
        m_dirty = false;
        updateWindowTitle();
        statusBar()->showMessage(QStringLiteral("Guardado en %1").arg(QFileInfo(m_currentFilePath).fileName()), 2500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Error al guardar"), err);
    }
}

void MainWindow::onSaveNotebookAs() {
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Guardar cuaderno editable"),
        m_currentFilePath.isEmpty() ? m_workspaceDir : m_currentFilePath,
        QStringLiteral("JuDa Notes (*.jdnote)"));
    if (path.isEmpty()) {
        return;
    }
    if (!path.endsWith(QStringLiteral(".jdnote"))) {
        path += QStringLiteral(".jdnote");
    }
    m_currentFilePath = path;
    m_notebook.title = QFileInfo(path).completeBaseName();
    onSaveNotebook();
    QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes")).setValue(QStringLiteral("lastFile"), path);
}

void MainWindow::onInsertImageFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Insertar imagen en la hoja"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
        QStringLiteral("Imágenes (*.png *.jpg *.jpeg *.webp *.bmp *.svg)"));
    if (path.isEmpty()) {
        return;
    }
    QImage img(path);
    if (img.isNull()) {
        QMessageBox::warning(this, QStringLiteral("Error"), QStringLiteral("No se pudo cargar esa imagen."));
        return;
    }
    m_canvas->insertImage(img);
}

void MainWindow::onInsertPdfPages() {
    const QString pdfPath = QFileDialog::getOpenFileName(
        this, QStringLiteral("Insertar páginas desde PDF"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        QStringLiteral("PDF (*.pdf)"));
    if (pdfPath.isEmpty()) {
        return;
    }

    const int totalPdfPages = NotebookIO::pdfPageCount(pdfPath);
    if (totalPdfPages <= 0) {
        QMessageBox::warning(this, QStringLiteral("Error"), QStringLiteral("No se pudo leer el PDF."));
        return;
    }

    QVector<int> chosen;
    if (totalPdfPages > 1) {
        bool ok = false;
        const QString spec = QInputDialog::getText(
            this, QStringLiteral("Elegir páginas del PDF"),
            QStringLiteral("Este PDF tiene %1 páginas.\nIndica cuáles insertar (ej: 1, 3-5) o deja vacío para todas:").arg(totalPdfPages),
            QLineEdit::Normal, QString(), &ok);
        if (!ok) {
            return;
        }
        bool valid = false;
        chosen = NotebookIO::parsePageRange(spec, totalPdfPages, &valid);
        if (!valid) {
            QMessageBox::warning(this, QStringLiteral("Rango inválido"),
                                 QStringLiteral("Usa números entre 1 y %1 (ej: 2 o 1, 3-5).").arg(totalPdfPages));
            return;
        }
    }

    QVector<Page> imported;
    QString err;
    if (!NotebookIO::importPdfPages(pdfPath, imported, chosen, &err)) {
        QMessageBox::warning(this, QStringLiteral("Error al importar PDF"), err);
        return;
    }

    const int insertPos = std::clamp(m_canvas->currentPageIndex() + 1, 0, static_cast<int>(m_notebook.pages.size()));
    for (int i = 0; i < imported.size(); ++i) {
        m_notebook.pages.insert(insertPos + i, std::move(imported[i]));
    }
    m_dirty = true;
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(insertPos);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Insertadas %1 página(s) del PDF después de la hoja actual.").arg(imported.size()), 4500);
}

void MainWindow::onExportPdf() {
    m_canvas->commitInlineTextEdit();
    const QString base = QFileInfo(m_currentFilePath).completeBaseName();
    const QString outPdf = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar a PDF"),
                                                        m_workspaceDir + QStringLiteral("/") + base + QStringLiteral(".pdf"),
                                                        QStringLiteral("PDF (*.pdf)"));
    if (outPdf.isEmpty()) {
        return;
    }
    QString err;
    if (NotebookIO::exportPdf(outPdf, m_notebook, &err)) {
        statusBar()->showMessage(QStringLiteral("PDF exportado correctamente."), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Error al exportar PDF"), err);
    }
}

void MainWindow::onAddPage() {
    m_canvas->commitInlineTextEdit();
    Page pg;
    pg.background = BackgroundKind::Blank;
    if (!m_notebook.pages.isEmpty()) {
        const int cur = std::clamp(m_canvas->currentPageIndex(), 0, static_cast<int>(m_notebook.pages.size()) - 1);
        pg.background = m_notebook.pages[cur].background;
    }
    m_notebook.pages.push_back(std::move(pg));
    m_dirty = true;
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(m_notebook.pages.size() - 1);
    updateWindowTitle();
}

void MainWindow::onDeletePage() {
    m_canvas->commitInlineTextEdit();
    if (m_notebook.pages.size() <= 1) {
        QMessageBox::information(this, QStringLiteral("Aviso"), QStringLiteral("El cuaderno debe tener al menos una hoja."));
        return;
    }
    const int idx = m_canvas->currentPageIndex();
    if (idx < 0 || idx >= m_notebook.pages.size()) {
        return;
    }
    m_notebook.pages.removeAt(idx);
    m_dirty = true;
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(std::min(idx, static_cast<int>(m_notebook.pages.size()) - 1));
    updateWindowTitle();
}

void MainWindow::onChangePageBackground(int idx) {
    if (m_updatingUi) {
        return;
    }
    const int pgIdx = m_canvas->currentPageIndex();
    if (pgIdx < 0 || pgIdx >= m_notebook.pages.size()) {
        return;
    }
    m_notebook.pages[pgIdx].background = static_cast<BackgroundKind>(m_cmbBg->itemData(idx).toInt());
    m_dirty = true;
    m_canvas->invalidatePageCache(pgIdx);
    m_canvas->update();
    refreshThumbnails();
    updateWindowTitle();
}

void MainWindow::onConvertTextClicked() {
    m_canvas->convertHandwritingToText();
}

void MainWindow::onBeautifyInkClicked() {
    BeautifyOptions opts;
    opts.alignToGrid = true;
    opts.levelBaseline = true;
    opts.smoothCurves = true;
    opts.normalizeSlant = true;
    opts.smoothingPasses = 3;
    m_canvas->beautifySelectionOrPage(opts);
}

void MainWindow::onUpdateCurrentBookmark() {
    const int pgIdx = m_canvas->currentPageIndex();
    if (pgIdx < 0 || pgIdx >= m_notebook.pages.size()) {
        return;
    }
    Page& pg = m_notebook.pages[pgIdx];
    pg.bookmarked = m_chkBookmarked->isChecked();
    pg.bookmarkTitle = m_editBookmarkTitle->text().trimmed();

    pg.tags.clear();
    for (QString part : m_editPageTags->text().split(',', Qt::SkipEmptyParts)) {
        part = part.trimmed();
        if (!part.isEmpty()) {
            if (!part.startsWith('#')) {
                part.prepend('#');
            }
            pg.tags.append(part);
        }
    }
    m_dirty = true;
    onSaveNotebook();
    refreshThumbnails();
    onRunSearch();
    statusBar()->showMessage(QStringLiteral("Marca y etiquetas guardadas en página %1.").arg(pgIdx + 1), 3000);
}

void MainWindow::onRunSearch() {
    if (m_dirty && !m_currentFilePath.isEmpty()) {
        NotebookIO::saveNotebook(m_currentFilePath, m_notebook);
        m_dirty = false;
        updateWindowTitle();
    }
    m_searchResults->clear();
    const QVector<SearchMatch> matches = NotebookIO::searchNotebooks(m_workspaceDir, m_editSearch->text());
    for (const auto& m : matches) {
        QString label = QStringLiteral("%1 — Pág %2").arg(m.notebookTitle).arg(m.pageIndex + 1);
        if (m.bookmarked) {
            label.prepend(QStringLiteral("★ "));
        }
        if (!m.bookmarkTitle.isEmpty()) {
            label += QStringLiteral(" · %1").arg(m.bookmarkTitle);
        }
        if (!m.tags.isEmpty()) {
            label += QStringLiteral(" [%1]").arg(m.tags.join(QStringLiteral(" ")));
        }
        if (!m.snippet.isEmpty()) {
            label += QStringLiteral(" — \"%1\"").arg(m.snippet);
        }
        auto* item = new QListWidgetItem(label, m_searchResults);
        item->setData(Qt::UserRole, m.filePath);
        item->setData(Qt::UserRole + 1, m.pageIndex);
    }
}

void MainWindow::onPageJumpSpinChanged(int pageOneBased) {
    if (m_updatingUi) {
        return;
    }
    m_canvas->jumpToPage(pageOneBased - 1);
}

void MainWindow::onScrollBarMoved() {
    if (!m_notebook.pages.isEmpty()) {
        m_canvas->syncCurrentPageToViewport();
    }
}

void MainWindow::refreshThumbnails() {
    m_thumbList->clear();
    for (int i = 0; i < m_notebook.pages.size(); ++i) {
        const Page& pg = m_notebook.pages[i];
        QString title = QStringLiteral("Pág %1").arg(i + 1);
        if (pg.bookmarked) {
            title.prepend(QStringLiteral("★ "));
        }
        if (!pg.tags.isEmpty()) {
            title += QStringLiteral("\n") + pg.tags.join(' ');
        }
        auto* item = new QListWidgetItem(QIcon(m_canvas->renderThumbnail(i, QSize(128, 165))), title, m_thumbList);
        item->setData(Qt::UserRole, i);
    }
}

void MainWindow::syncPageInspector() {
    m_updatingUi = true;
    const int total = std::max(1, static_cast<int>(m_notebook.pages.size()));
    const int cur = std::clamp(m_canvas->currentPageIndex(), 0, total - 1);
    m_spinPage->setMaximum(total);
    m_spinPage->setValue(cur + 1);
    m_lblPageTotal->setText(QStringLiteral(" / %1 ").arg(total));

    if (cur < m_notebook.pages.size()) {
        const Page& pg = m_notebook.pages[cur];
        const int bgIdx = m_cmbBg->findData(static_cast<int>(pg.background));
        if (bgIdx >= 0) {
            m_cmbBg->setCurrentIndex(bgIdx);
        }
        m_chkBookmarked->setChecked(pg.bookmarked);
        m_editBookmarkTitle->setText(pg.bookmarkTitle);
        m_editPageTags->setText(pg.tags.join(QStringLiteral(", ")));
    }
    m_updatingUi = false;
}

void MainWindow::updateWindowTitle() {
    setWindowTitle(QStringLiteral("%1%2 — JuDa Notes").arg(m_notebook.title, m_dirty ? QStringLiteral(" *") : QString()));
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (m_scrollArea && watched == m_scrollArea->viewport() && event->type() == QEvent::Resize) {
        if (m_canvas && m_canvas->zoomMode() != CanvasWidget::ZoomMode::Manual) {
            QTimer::singleShot(0, this, [this]() {
                if (m_scrollArea && m_canvas) {
                    m_canvas->applyFitToViewport(m_scrollArea->viewport()->size());
                }
            });
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::openMathTemplateDialog(const QString& templateId) {
    if (!m_canvas) {
        return;
    }
    double initialSize = m_canvas->preferredFontSize();
    if (initialSize <= 0.0) {
        initialSize = 15.0;
    }

    // Ensure the formula dropdown popup is closed before capturing the visible sheet fragment.
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const QPixmap sheetSnapshot = m_canvas->grabVisibleSheetFragment();

    MathTemplateDialog dlg(templateId,
                           m_canvas->textFontFamily(),
                           m_canvas->color(),
                           initialSize,
                           &m_recognizer,
                           this);
    dlg.setSheetSnapshot(sheetSnapshot);

    const QRect winGeo = geometry();
    const int targetW = std::clamp(winGeo.width() - 40, 740, 1020);
    const int targetH = std::clamp(winGeo.height() - 70, 500, sheetSnapshot.isNull() ? 520 : 660);
    dlg.resize(targetW, targetH);
    dlg.move(winGeo.center().x() - targetW / 2,
             std::max(winGeo.top() + 36, winGeo.bottom() - targetH - 18));

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const double chosenSize = dlg.selectedFontSize();
    if (m_cmbFontSize && m_canvas->preferredFontSize() > 0.0) {
        for (int i = 0; i < m_cmbFontSize->count(); ++i) {
            if (std::abs(m_cmbFontSize->itemData(i).toDouble() - chosenSize) < 0.25) {
                m_cmbFontSize->blockSignals(true);
                m_cmbFontSize->setCurrentIndex(i);
                m_cmbFontSize->blockSignals(false);
                m_canvas->setPreferredFontSize(chosenSize);
                break;
            }
        }
    }

    m_canvas->insertMathLatex(dlg.resultLatex(), chosenSize);
    statusBar()->showMessage(
        QStringLiteral("Fórmula insertada (%1 pt). Si dejaste cuadros [ ], rellénalos con tu lápiz.")
            .arg(QString::number(chosenSize, 'g', 3)),
        4000);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    maybeSaveCurrent();
    event->accept();
}

}  // namespace judanotes
