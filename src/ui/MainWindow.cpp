#include "ui/MainWindow.h"

#include "io/NotebookIO.h"
#include "model/MathLayout.h"
#include "model/PlaneRenderer.h"
#include "model/TableRenderer.h"
#include "ui/BuilderModeBar.h"
#include "ui/TableBuilderBar.h"
#include "ui/CanvasWidget.h"
#include "ui/ColorPaletteDialog.h"
#include "ui/FloatingPinWidget.h"
#include "ui/FreeformFormulaDialog.h"
#include "ui/IconHelper.h"
#include "ui/MathTemplateDialog.h"
#include "ui/PlaneEditorDialog.h"
#include "ui/StylusPopupHelper.h"
#include "ui/TextBuilderDialog.h"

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
#include <QDirIterator>
#include <QDockWidget>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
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
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QPainter>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUndoGroup>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>
#include <functional>

namespace judanotes {

namespace {

/// QStackedWidget whose sizeHint / minimumSizeHint strictly track ONLY the currently visible page
/// so hidden builder bars (e.g. FormulaBuilderBar while in PlaneBuilderBar mode) never inflate window height.
class ActivePageStackedWidget final : public QStackedWidget {
public:
    explicit ActivePageStackedWidget(QWidget* parent = nullptr) : QStackedWidget(parent) {
        connect(this, &QStackedWidget::currentChanged, this, [this](int) {
            updateGeometry();
        });
    }
    QSize sizeHint() const override {
        return currentWidget() ? currentWidget()->sizeHint() : QSize(0, 0);
    }
    QSize minimumSizeHint() const override {
        return currentWidget() ? currentWidget()->minimumSizeHint() : QSize(0, 0);
    }
};

}  // namespace

namespace {

class NotebookTabBar final : public QTabBar {
public:
    explicit NotebookTabBar(QWidget* parent = nullptr, std::function<void(int)> onMiddleClose = {})
        : QTabBar(parent), m_onMiddleClose(std::move(onMiddleClose)) {}

protected:
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event && event->button() == Qt::MiddleButton && m_onMiddleClose) {
            const int idx = tabAt(event->pos());
            if (idx >= 0) {
                m_onMiddleClose(idx);
                event->accept();
                return;
            }
        }
        QTabBar::mouseReleaseEvent(event);
    }

private:
    std::function<void(int)> m_onMiddleClose;
};

class PageThumbnailListWidget final : public QListWidget {
public:
    explicit PageThumbnailListWidget(QWidget* parent = nullptr,
                                     std::function<void(int, int)> onPageMoved = {})
        : QListWidget(parent), m_onPageMoved(std::move(onPageMoved)) {
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(false);
        setDragDropMode(QAbstractItemView::DragDrop);
        setDefaultDropAction(Qt::MoveAction);
        setSelectionMode(QAbstractItemView::SingleSelection);
    }

protected:
    static constexpr const char* kPageMimeType = "application/x-judanotes-page-idx";

    void startDrag(Qt::DropActions /*supportedActions*/) override {
        QListWidgetItem* item = currentItem();
        if (!item || count() <= 1) {
            return;
        }
        const int fromIdx = item->data(Qt::UserRole).toInt();
        auto* mime = new QMimeData();
        mime->setData(QLatin1String(kPageMimeType), QByteArray::number(fromIdx));
        auto* drag = new QDrag(this);
        drag->setMimeData(mime);
        const QPixmap pm = item->icon().pixmap(QSize(72, 93));
        if (!pm.isNull()) {
            drag->setPixmap(pm);
            drag->setHotSpot(pm.rect().center());
        }
        m_dragFromIdx = fromIdx;
        drag->exec(Qt::MoveAction);
        m_dragFromIdx = -1;
        m_dropTargetIdx = -1;
        viewport()->update();
    }

    void dragEnterEvent(QDragEnterEvent* event) override {
        if (event && event->mimeData() && event->mimeData()->hasFormat(QLatin1String(kPageMimeType))) {
            event->acceptProposedAction();
            return;
        }
        event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent* event) override {
        if (!event || !event->mimeData() || !event->mimeData()->hasFormat(QLatin1String(kPageMimeType))) {
            if (event) event->ignore();
            return;
        }
        const int target = resolveDropIndex(event->position().toPoint());
        if (target != m_dropTargetIdx) {
            m_dropTargetIdx = target;
            viewport()->update();
        }
        event->acceptProposedAction();
    }

    void dragLeaveEvent(QDragLeaveEvent* event) override {
        m_dropTargetIdx = -1;
        viewport()->update();
        QListWidget::dragLeaveEvent(event);
    }

    void dropEvent(QDropEvent* event) override {
        const int prevDrop = m_dropTargetIdx;
        m_dropTargetIdx = -1;
        viewport()->update();
        if (!event || !event->mimeData() || !event->mimeData()->hasFormat(QLatin1String(kPageMimeType))) {
            if (event) event->ignore();
            return;
        }
        bool ok = false;
        const int fromIdx = event->mimeData()->data(QLatin1String(kPageMimeType)).toInt(&ok);
        const int toIdx = (prevDrop >= 0) ? prevDrop : resolveDropIndex(event->position().toPoint());
        event->acceptProposedAction();
        if (ok && m_onPageMoved && fromIdx >= 0 && toIdx >= 0 && fromIdx != toIdx) {
            m_onPageMoved(fromIdx, toIdx);
        }
    }

    void paintEvent(QPaintEvent* event) override {
        QListWidget::paintEvent(event);
        if (m_dropTargetIdx >= 0 && m_dropTargetIdx < count()) {
            const QRect r = visualRect(model()->index(m_dropTargetIdx, 0));
            if (r.isValid()) {
                QPainter p(viewport());
                p.setRenderHint(QPainter::Antialiasing, true);
                const bool after = (m_dragFromIdx >= 0 && m_dropTargetIdx > m_dragFromIdx);
                const int barX = after ? (r.right() + 2) : (r.left() - 2);
                p.setPen(QPen(QColor(56, 189, 248), 3.0, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(QPoint(barX, r.top() + 4), QPoint(barX, r.bottom() - 4));
                p.setBrush(QColor(56, 189, 248));
                p.setPen(Qt::NoPen);
                p.drawEllipse(QPoint(barX, r.top() + 4), 3, 3);
                p.drawEllipse(QPoint(barX, r.bottom() - 4), 3, 3);
            }
        }
    }

private:
    int resolveDropIndex(const QPoint& pos) const {
        if (count() <= 0) {
            return -1;
        }
        const QModelIndex hit = indexAt(pos);
        if (hit.isValid()) {
            return hit.row();
        }
        // Pick nearest item center when hovering in spacing between thumbnails.
        int bestIdx = count() - 1;
        int bestDist = INT_MAX;
        for (int i = 0; i < count(); ++i) {
            const QRect r = visualRect(model()->index(i, 0));
            if (!r.isValid()) continue;
            const int d = (r.center() - pos).manhattanLength();
            if (d < bestDist) {
                bestDist = d;
                bestIdx = i;
            }
        }
        return bestIdx;
    }

    std::function<void(int, int)> m_onPageMoved;
    int m_dragFromIdx = -1;
    int m_dropTargetIdx = -1;
};

QString normalizeTabPath(const QString& path) {
    if (path.isEmpty()) {
        return {};
    }
    const QFileInfo fi(path);
    const QString canon = fi.canonicalFilePath();
    return canon.isEmpty() ? QDir::cleanPath(fi.absoluteFilePath()) : canon;
}

}  // namespace

MainWindow::MainWindow(const QString& initialFile, QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("JuDa Notes"));
    resize(1320, 760);

    m_sessionPersistenceEnabled = initialFile.isEmpty();
    m_undoGroup = new QUndoGroup(this);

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

    m_autosaveDebounceTimer.setSingleShot(true);
    m_autosaveDebounceTimer.setInterval(1800);
    connect(&m_autosaveDebounceTimer, &QTimer::timeout, this, [this]() {
        autosaveDirtyTabs(false);
    });

    m_autosaveTimer.setInterval(15000);
    connect(&m_autosaveTimer, &QTimer::timeout, this, [this]() {
        autosaveDirtyTabs(false);
    });
    m_autosaveTimer.start();

    if (qApp) {
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationInactive) {
                autosaveDirtyTabs(false);
            }
        });
    }

    m_thumbRefreshTimer.setSingleShot(true);
    m_thumbRefreshTimer.setInterval(450);
    connect(&m_thumbRefreshTimer, &QTimer::timeout, this, &MainWindow::refreshThumbnails);
}

MainWindow::~MainWindow() {
    if (m_canvas) {
        m_canvas->setNotebook(nullptr);
    }
    m_tabs.clear();
}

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
    m_centralStack = new QStackedWidget(this);
    m_scrollArea = new QScrollArea(m_centralStack);
    m_scrollArea->setObjectName(QStringLiteral("canvasScrollArea"));
    m_scrollArea->setWidgetResizable(false);
    m_scrollArea->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scrollArea->setStyleSheet(QStringLiteral(
        "QScrollArea { background: #22262e; border: none; }"
        "QScrollBar:vertical {"
        "  background: #171b22; width: 12px; padding: 2px; border: none;"
        "}"
        "QScrollBar::handle:vertical {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #475569, stop:1 #64748b);"
        "  min-height: 36px; border: none; border-radius: 4px;"
        "}"
        "QScrollBar::handle:vertical:hover {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #60a5fa, stop:1 #3b82f6);"
        "}"
        "QScrollBar::handle:vertical:pressed { background: #2563eb; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; width: 0px; border: none; background: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
        "QScrollBar:horizontal {"
        "  background: #171b22; height: 12px; padding: 2px; border: none;"
        "}"
        "QScrollBar::handle:horizontal {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #475569, stop:1 #64748b);"
        "  min-width: 36px; border: none; border-radius: 4px;"
        "}"
        "QScrollBar::handle:horizontal:hover {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #60a5fa, stop:1 #3b82f6);"
        "}"
        "QScrollBar::handle:horizontal:pressed { background: #2563eb; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { height: 0px; width: 0px; border: none; background: none; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; }"
        "QAbstractScrollArea::corner { background: #171b22; border: none; }"));
    m_scrollArea->viewport()->installEventFilter(this);

    m_canvas = new CanvasWidget(m_scrollArea);
    m_canvas->setRecognizer(&m_recognizer);
    m_canvas->setMathRecognizer(&m_mathRecognizer);
    m_scrollArea->setWidget(m_canvas);
    m_centralStack->addWidget(m_scrollArea);

    setupNewTabHub();
    m_centralStack->addWidget(m_newTabHub);

    setupBuilderWorkspace();
    setCentralWidget(m_workspaceContainer);

    connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, this, &MainWindow::onScrollBarMoved);
    connect(m_scrollArea->horizontalScrollBar(), &QScrollBar::valueChanged, m_canvas, &CanvasWidget::onScrollChanged);
    connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, m_canvas, &CanvasWidget::onScrollChanged);

    connect(m_canvas, &CanvasWidget::documentModified, this, [this]() {
        markActiveTabModified();
        syncToolbarFontSizeForSelection();
    });
    connect(m_canvas, &CanvasWidget::selectionChanged, this, [this](bool) {
        syncToolbarFontSizeForSelection();
    });
    connect(m_canvas, &CanvasWidget::regionPinned, this, &MainWindow::addFloatingPin);
    connect(m_canvas, &CanvasWidget::currentPageChanged, this, [this](int) { syncPageInspector(); });
    connect(m_canvas, &CanvasWidget::pageCountChanged, this, [this]() {
        if (auto* tab = activeTab()) {
            tab->thumbsValid = false;
        }
        syncPageInspector();
        refreshThumbnails();
        if (m_scrollArea && m_canvas) {
            const Notebook* nb = currentNotebookPtr();
            const int pgCount = nb ? static_cast<int>(nb->pages.size()) : 1;
            const bool fitSingle = (m_canvas->zoomMode() == CanvasWidget::ZoomMode::FitPage && pgCount <= 1);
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
            const Notebook* nb = currentNotebookPtr();
            const int pgCount = nb ? static_cast<int>(nb->pages.size()) : 1;
            const bool fitSingle = (mode == CanvasWidget::ZoomMode::FitPage && pgCount <= 1);
            m_scrollArea->setHorizontalScrollBarPolicy(
                mode == CanvasWidget::ZoomMode::Manual ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
            m_scrollArea->setVerticalScrollBarPolicy(fitSingle ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        }
        m_updatingUi = false;
    });
    connect(m_canvas, &CanvasWidget::toolChangedExternally, this, &MainWindow::syncToolButton);
    connect(m_canvas, &CanvasWidget::editPlaneRequested, this, &MainWindow::openEditPlaneDialog);
    connect(m_canvas, &CanvasWidget::editTableRequested, this, &MainWindow::openEditTableDialog);
    connect(m_canvas, &CanvasWidget::editMathRequested, this, &MainWindow::openEditMathDialog);
    connect(m_canvas, &CanvasWidget::builderAnchorMoved, this, [this](int pageIdx, QPointF pagePos) {
        m_builderPageIdx = pageIdx;
        if (m_builderMode == BuilderMode::Plane && m_planeBuilderBar) {
            m_planeBuilderBar->setOriginPage(pagePos);
            m_planeBuilderBar->markModified();
        } else if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
            m_tableBuilderBar->setPositionPage(pagePos);
        }
    });
    connect(m_canvas, &CanvasWidget::builderTableCellClicked, this, [this](int row, int col) {
        if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
            m_tableBuilderBar->selectCell(row, col, true);
        }
    });
    connect(m_canvas, &CanvasWidget::builderStagedPieceClicked, this, &MainWindow::swapStagedBuilderPiece);
    connect(m_canvas, &CanvasWidget::statusMessage, this, [this](const QString& msg) {
        showFooterMessage(msg, 4500);
    });

    // Bottom bar: Left open-notebook tabs + '+' new tab, concise status pill, and right Zoom & Fit Capsule.
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setStyleSheet(QStringLiteral(
        "QStatusBar { background: #11151d; border-top: 1px solid #242e40; padding: 1px 6px; min-height: 34px; }"
        "QStatusBar::item { border: none; }"));

    m_bottomTabHost = new QWidget(this);
    m_bottomTabHost->setObjectName(QStringLiteral("bottomTabBarHost"));
    m_bottomTabHost->setFixedHeight(30);
    m_bottomTabHost->installEventFilter(this);
    auto* tabLay = new QHBoxLayout(m_bottomTabHost);
    tabLay->setContentsMargins(2, 1, 4, 1);
    tabLay->setSpacing(5);

    const QString tabClosePath = findBundledIconPath(QStringLiteral("toolbar/tab-close.svg"));
    const QString tabCloseHoverPath = findBundledIconPath(QStringLiteral("toolbar/tab-close-hover.svg"));

    m_tabBar = new NotebookTabBar(m_bottomTabHost, [this](int idx) { closeTab(idx); });
    m_tabBar->setObjectName(QStringLiteral("notebookTabBar"));
    m_tabBar->setDocumentMode(false);
    m_tabBar->setExpanding(false);
    m_tabBar->setDrawBase(false);
    m_tabBar->setMovable(true);
    m_tabBar->setUsesScrollButtons(true);
    m_tabBar->setElideMode(Qt::ElideNone);
    m_tabBar->setIconSize(QSize(13, 13));
    m_tabBar->setFixedHeight(28);
    m_tabBar->setTabsClosable(false);
    m_tabBar->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tabBar->setStyleSheet(QStringLiteral(
        "QTabBar { background: transparent; border: none; }"
        "QTabBar::tab {"
        "  background: #1a2130; color: #9aa7bd; border: 1px solid #2a3447;"
        "  border-radius: 6px; padding: 2px 6px 2px 9px; margin-right: 4px;"
        "  min-width: 82px; max-width: 215px; min-height: 22px; max-height: 26px;"
        "  font-size: 11.5px; font-weight: 500;"
        "}"
        "QTabBar::tab:hover:!selected {"
        "  background: #232d40; color: #e2e8f0; border-color: #3f4f6b;"
        "}"
        "QTabBar::tab:selected {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #264e91, stop:1 #1b3668);"
        "  color: #ffffff; font-weight: 700;"
        "  border: 1px solid #60a5fa; border-bottom: 2.5px solid #38bdf8;"
        "}"
        "QTabBar::close-button {"
        "  image: url(%1); width: 14px; height: 14px; margin-right: 6px; margin-left: 0px;"
        "  subcontrol-position: right center; subcontrol-origin: border;"
        "  background: transparent; border: none; padding: 0px;"
        "}"
        "QTabBar::close-button:hover {"
        "  image: url(%2); background: transparent;"
        "}"
        "QTabBar::scroller { width: 18px; }")
                                .arg(tabClosePath, tabCloseHoverPath));

    connect(m_tabBar, &QTabBar::currentChanged, this, [this](int idx) {
        if (!m_switchingTabs && idx >= 0 && idx < m_tabs.size()) {
            switchToTab(idx);
        }
    });
    connect(m_tabBar, &QTabBar::tabCloseRequested, this, [this](int idx) {
        closeTab(idx);
    });
    connect(m_tabBar, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (m_switchingTabs || from < 0 || to < 0 || from >= m_tabs.size() || to >= m_tabs.size() || from == to) {
            return;
        }
        m_tabs.move(from, to);
        if (m_activeTab == from) {
            m_activeTab = to;
        } else if (from < m_activeTab && to >= m_activeTab) {
            --m_activeTab;
        } else if (from > m_activeTab && to <= m_activeTab) {
            ++m_activeTab;
        }
        updateAllTabPresentations();
        saveSessionTabs();
    });
    connect(m_tabBar, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const int idx = m_tabBar->tabAt(pos);
        if (idx < 0 || idx >= m_tabs.size()) {
            return;
        }
        QMenu menu(m_tabBar);
        menu.addAction(QStringLiteral("Guardar este cuaderno"), this, [this, idx]() {
            saveTab(idx, true);
        });
        menu.addSeparator();
        auto* actClose = menu.addAction(QStringLiteral("Cerrar pestaña"), this, [this, idx]() {
            closeTab(idx);
        });
        actClose->setEnabled(m_tabs.size() > 1);
        auto* actCloseOthers = menu.addAction(QStringLiteral("Cerrar otras pestañas"), this, [this, idx]() {
            closeOtherTabs(idx);
        });
        actCloseOthers->setEnabled(m_tabs.size() > 1);
        menu.exec(m_tabBar->mapToGlobal(pos));
    });

    m_btnNewTab = new QToolButton(m_bottomTabHost);
    m_btnNewTab->setObjectName(QStringLiteral("btnNewTab"));
    m_btnNewTab->setIcon(loadToolbarIcon(QStringLiteral("tab-plus"), 14));
    m_btnNewTab->setIconSize(QSize(13, 13));
    m_btnNewTab->setFixedSize(26, 26);
    m_btnNewTab->setToolTip(QStringLiteral("Abrir nueva pestaña para elegir o crear un cuaderno (Ctrl+T)"));
    m_btnNewTab->setStyleSheet(QStringLiteral(
        "QToolButton { background: #1a2232; border: 1px solid #2e3b52; border-radius: 6px; padding: 0px; }"
        "QToolButton:hover { background: #24385c; border-color: #60a5fa; }"));
    connect(m_btnNewTab, &QToolButton::clicked, this, &MainWindow::openNewLauncherTab);

    tabLay->addWidget(m_tabBar, 0);
    tabLay->addWidget(m_btnNewTab, 0);
    tabLay->addStretch(1);
    statusBar()->addPermanentWidget(m_bottomTabHost, 1);

    m_lblStatusPill = new QLabel(this);
    m_lblStatusPill->setObjectName(QStringLiteral("lblStatusPill"));
    m_lblStatusPill->setMaximumWidth(260);
    m_lblStatusPill->setStyleSheet(QStringLiteral(
        "QLabel { color: #94a3b8; font-size: 10.5px; padding: 2px 9px; "
        "background: #171e2b; border: 1px solid #263246; border-radius: 6px; }"));
    m_lblStatusPill->setVisible(false);
    m_statusClearTimer.setSingleShot(true);
    connect(&m_statusClearTimer, &QTimer::timeout, this, [this]() {
        if (m_lblStatusPill) {
            m_lblStatusPill->clear();
            m_lblStatusPill->setVisible(false);
        }
    });
    statusBar()->addPermanentWidget(m_lblStatusPill, 0);

    // Bottom-right Zoom & Fit Capsule (segmented pill control).
    auto* zoomWidget = new QFrame(this);
    zoomWidget->setObjectName(QStringLiteral("zoomCapsule"));
    zoomWidget->setStyleSheet(QStringLiteral(
        "QFrame#zoomCapsule { background: #171e2b; border: 1px solid #2a364d; border-radius: 7px; }"
        "QToolButton { background: transparent; color: #cbd5e1; padding: 2px 7px; border-radius: 5px; "
        "  border: 1px solid transparent; font-size: 11px; font-weight: 600; min-height: 20px; }"
        "QToolButton:checked { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #2563eb, stop:1 #1d4ed8);"
        "  border: 1px solid #60a5fa; color: #ffffff; }"
        "QToolButton:hover:!checked { background: rgba(148, 163, 184, 0.16); color: #f8fafc; }"
        "QComboBox { background: #0f141e; color: #eff6ff; border: 1px solid #2e3b52; border-radius: 5px; "
        "  padding: 1px 4px 1px 6px; font-size: 11px; font-weight: 600; min-height: 20px; }"
        "QComboBox:hover { border-color: #60a5fa; }"
        "QComboBox::drop-down { border: none; width: 14px; }"));
    auto* zoomLay = new QHBoxLayout(zoomWidget);
    zoomLay->setContentsMargins(3, 2, 3, 2);
    zoomLay->setSpacing(2);

    m_btnFitPage = new QToolButton(zoomWidget);
    m_btnFitPage->setIcon(loadToolbarIcon(QStringLiteral("fit-page"), 14));
    m_btnFitPage->setIconSize(QSize(13, 13));
    m_btnFitPage->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnFitPage->setText(QStringLiteral("Encajar hoja"));
    m_btnFitPage->setCheckable(true);
    m_btnFitPage->setChecked(false);
    m_btnFitPage->setToolTip(QStringLiteral("Ajusta la hoja al máximo sin barras de scroll"));
    connect(m_btnFitPage, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoomMode(CanvasWidget::ZoomMode::FitPage, m_scrollArea->viewport()->size());
    });

    m_btnFitWidth = new QToolButton(zoomWidget);
    m_btnFitWidth->setIcon(loadToolbarIcon(QStringLiteral("fit-width"), 14));
    m_btnFitWidth->setIconSize(QSize(13, 13));
    m_btnFitWidth->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnFitWidth->setText(QStringLiteral("Ancho"));
    m_btnFitWidth->setCheckable(true);
    m_btnFitWidth->setChecked(true);
    m_btnFitWidth->setToolTip(QStringLiteral("Ajusta al ancho máximo disponible sin scroll horizontal"));
    connect(m_btnFitWidth, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoomMode(CanvasWidget::ZoomMode::FitWidth, m_scrollArea->viewport()->size());
    });

    auto* zoomSep = new QFrame(zoomWidget);
    zoomSep->setFixedSize(1, 16);
    zoomSep->setStyleSheet(QStringLiteral("background: #2e3b52; border: none;"));

    auto* btnZoomOut = new QToolButton(zoomWidget);
    btnZoomOut->setIcon(loadToolbarIcon(QStringLiteral("zoom-out"), 15));
    btnZoomOut->setIconSize(QSize(14, 14));
    btnZoomOut->setFixedSize(24, 22);
    btnZoomOut->setToolTip(QStringLiteral("Alejar (Ctrl+Rueda abajo)"));
    connect(btnZoomOut, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoom(m_canvas->zoom() / 1.15);
    });

    m_cmbZoom = new QComboBox(zoomWidget);
    m_cmbZoom->setEditable(true);
    m_cmbZoom->setFixedWidth(64);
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
    btnZoomIn->setIcon(loadToolbarIcon(QStringLiteral("zoom-in"), 15));
    btnZoomIn->setIconSize(QSize(14, 14));
    btnZoomIn->setFixedSize(24, 22);
    btnZoomIn->setToolTip(QStringLiteral("Acercar (Ctrl+Rueda arriba)"));
    connect(btnZoomIn, &QToolButton::clicked, this, [this]() {
        m_canvas->setZoom(m_canvas->zoom() * 1.15);
    });

    zoomLay->addWidget(m_btnFitPage);
    zoomLay->addWidget(m_btnFitWidth);
    zoomLay->addSpacing(2);
    zoomLay->addWidget(zoomSep);
    zoomLay->addSpacing(2);
    zoomLay->addWidget(btnZoomOut);
    zoomLay->addWidget(m_cmbZoom);
    zoomLay->addWidget(btnZoomIn);
    statusBar()->addPermanentWidget(zoomWidget, 0);

    const QString htrState = m_recognizer.isReady()
        ? (m_mathRecognizer.isReady()
               ? QStringLiteral("Listo · Escritura · Fórmulas · Planos · Libre (2)")
               : QStringLiteral("Listo · Escritura · Libre (2)"))
        : QStringLiteral("Modelo HTR no encontrado · Pluma Libre activa");
    showFooterMessage(htrState, 4500);
}

void MainWindow::setupMenuAndToolbars() {
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&Archivo"));
    auto* actNewTab = fileMenu->addAction(QStringLiteral("Nueva pestaña (elegir o crear)..."), QKeySequence(QStringLiteral("Ctrl+T")), this, &MainWindow::openNewLauncherTab);
    actNewTab->setObjectName(QStringLiteral("actNewLauncherTab"));
    auto* actNewNb = fileMenu->addAction(QStringLiteral("Nuevo cuaderno (nueva pestaña)..."), QKeySequence::New, this, &MainWindow::onNewNotebook);
    auto* actOpenNb = fileMenu->addAction(QStringLiteral("Abrir cuaderno en pestaña (.jdnote)..."), QKeySequence::Open, this, &MainWindow::onOpenNotebookDialog);
    fileMenu->addAction(QStringLiteral("Nueva materia (carpeta)..."), this, &MainWindow::onNewSubject);
    auto* actSave = fileMenu->addAction(QStringLiteral("Guardar"), QKeySequence::Save, this, &MainWindow::onSaveNotebook);
    auto* actSaveAll = fileMenu->addAction(QStringLiteral("Guardar todos los cuadernos"), QKeySequence(QStringLiteral("Ctrl+Shift+S")), this, &MainWindow::onSaveAllNotebooks);
    actSaveAll->setObjectName(QStringLiteral("actSaveAllTabs"));
    auto* actSaveAs = fileMenu->addAction(QStringLiteral("Guardar como (.jdnote)..."), QKeySequence::SaveAs, this, &MainWindow::onSaveNotebookAs);
    fileMenu->addSeparator();
    auto* actCloseTab = fileMenu->addAction(QStringLiteral("Cerrar pestaña actual"), QKeySequence(QStringLiteral("Ctrl+W")), this, [this]() {
        if (m_activeTab >= 0) {
            closeTab(m_activeTab);
        }
    });
    actCloseTab->setObjectName(QStringLiteral("actCloseTab"));
    auto* actNextTab = fileMenu->addAction(QStringLiteral("Siguiente pestaña"), QKeySequence(QStringLiteral("Ctrl+Tab")), this, [this]() {
        if (m_tabs.size() > 1) {
            switchToTab((m_activeTab + 1) % static_cast<int>(m_tabs.size()));
        }
    });
    actNextTab->setObjectName(QStringLiteral("actNextTab"));
    auto* actPrevTab = fileMenu->addAction(QStringLiteral("Pestaña anterior"), QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), this, [this]() {
        if (m_tabs.size() > 1) {
            const int n = static_cast<int>(m_tabs.size());
            switchToTab((m_activeTab - 1 + n) % n);
        }
    });
    actPrevTab->setObjectName(QStringLiteral("actPrevTab"));
    fileMenu->addSeparator();
    auto* actInsertImg = fileMenu->addAction(QStringLiteral("Insertar imagen..."), this, &MainWindow::onInsertImageFromFile);
    auto* actImportPdf = fileMenu->addAction(QStringLiteral("Insertar páginas de PDF..."), this, &MainWindow::onInsertPdfPages);
    auto* actExportPdf = fileMenu->addAction(QStringLiteral("Exportar cuaderno a PDF..."), this, &MainWindow::onExportPdf);
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("Salir"), QKeySequence::Quit, this, &QWidget::close);

    auto* editMenu = menuBar()->addMenu(QStringLiteral("&Edición"));
    auto* actUndo = m_undoGroup->createUndoAction(this, QStringLiteral("Deshacer"));
    actUndo->setShortcut(QKeySequence::Undo);
    auto* actRedo = m_undoGroup->createRedoAction(this, QStringLiteral("Rehacer"));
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
    auto registerMathWrapAction = [&](const QString& label,
                                      const QString& objName,
                                      const QString& tip,
                                      const QKeySequence& shortcut,
                                      const QString& openD,
                                      const QString& closeD,
                                      const QString& fallbackTemplate) {
        auto* act = shortcut.isEmpty()
                        ? editMenu->addAction(label, this, [this, openD, closeD, fallbackTemplate]() {
                              if (!m_canvas->wrapSelectedMathInDelimiters(openD, closeD)) {
                                  openMathTemplateDialog(fallbackTemplate);
                              }
                          })
                        : editMenu->addAction(label, shortcut, this, [this, openD, closeD, fallbackTemplate]() {
                              if (!m_canvas->wrapSelectedMathInDelimiters(openD, closeD)) {
                                  openMathTemplateDialog(fallbackTemplate);
                              }
                          });
        act->setObjectName(objName);
        act->setToolTip(tip);
        return act;
    };
    registerMathWrapAction(
        QStringLiteral("( … ) Envolver fórmula seleccionada en paréntesis"),
        QStringLiteral("actWrapMathParens"),
        QStringLiteral("Envuelve la fórmula seleccionada con paréntesis grandes que cubren toda su altura"),
        QKeySequence(QStringLiteral("Ctrl+Shift+9")),
        QStringLiteral("\\left("), QStringLiteral("\\right)"),
        QStringLiteral("parentesis_grandes"));
    registerMathWrapAction(
        QStringLiteral("[ … ] Envolver fórmula seleccionada en corchetes"),
        QStringLiteral("actWrapMathBrackets"),
        QStringLiteral("Envuelve la fórmula seleccionada con corchetes grandes [ … ]"),
        {},
        QStringLiteral("\\left["), QStringLiteral("\\right]"),
        QStringLiteral("corchetes_grandes"));
    registerMathWrapAction(
        QStringLiteral("⟨ … ⟩ Envolver fórmula seleccionada en llaves puntudas"),
        QStringLiteral("actWrapMathAngles"),
        QStringLiteral("Envuelve vectores o fórmulas seleccionadas con llaves puntudas grandes ⟨ … ⟩"),
        {},
        QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle"),
        QStringLiteral("angulares_grandes"));
    editMenu->addAction(QStringLiteral("Alinear trazos sin convertir a texto"), QKeySequence(QStringLiteral("Ctrl+L")), this, &MainWindow::onBeautifyInkClicked);
    editMenu->addSeparator();
    editMenu->addAction(QStringLiteral("Seleccionar todo"), QKeySequence::SelectAll, m_canvas, &CanvasWidget::selectAllOnCurrentPage);
    editMenu->addAction(QStringLiteral("Copiar selección"), QKeySequence::Copy, m_canvas, &CanvasWidget::copySelection);
    auto* actPaste = editMenu->addAction(QStringLiteral("Pegar (selección, imagen o texto)"), this, &MainWindow::onPasteAction);
    actPaste->setObjectName(QStringLiteral("actPaste"));
    actPaste->setShortcuts({QKeySequence::Paste, QKeySequence(Qt::Key_Paste), QKeySequence(Qt::Key_F16), QKeySequence(Qt::Key_Launch7)});
    editMenu->addAction(QStringLiteral("Eliminar selección"), QKeySequence::Delete, m_canvas, &CanvasWidget::deleteSelection);
    editMenu->addSeparator();
    auto* actFindNotes = editMenu->addAction(loadToolbarIcon(QStringLiteral("search"), 16), QStringLiteral("Buscar en cuadernos..."), QKeySequence::Find, this, &MainWindow::openSearchPanel);
    actFindNotes->setObjectName(QStringLiteral("actFindNotes"));
    actFindNotes->setToolTip(QStringLiteral("Buscar palabras, frases, fórmulas o etiquetas en tus cuadernos (Ctrl+F)"));

    editMenu->addSeparator();
    auto* spellMenu = editMenu->addMenu(QStringLiteral("Ortografía al convertir texto"));
    auto* spellGroup = new QActionGroup(spellMenu);
    spellGroup->setExclusive(true);
    m_actSpellEs = spellMenu->addAction(QStringLiteral("Español Latinoamérica (es_CO)"), this, [this]() {
        setSpellLanguageAndPersist(SpellLanguage::SpanishLatAm);
    });
    m_actSpellEs->setObjectName(QStringLiteral("actSpellEs"));
    m_actSpellEs->setCheckable(true);
    spellGroup->addAction(m_actSpellEs);

    m_actSpellEn = spellMenu->addAction(QStringLiteral("Inglés (en_US)"), this, [this]() {
        setSpellLanguageAndPersist(SpellLanguage::EnglishUS);
    });
    m_actSpellEn->setObjectName(QStringLiteral("actSpellEn"));
    m_actSpellEn->setCheckable(true);
    spellGroup->addAction(m_actSpellEn);

    const QString savedSpell = QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"))
                                   .value(QStringLiteral("spellLanguage"), QStringLiteral("es")).toString();
    const SpellLanguage initLang = (savedSpell == QStringLiteral("en"))
                                       ? SpellLanguage::EnglishUS
                                       : SpellLanguage::SpanishLatAm;
    m_recognizer.setSpellLanguage(initLang);
    if (initLang == SpellLanguage::EnglishUS) m_actSpellEn->setChecked(true);
    else m_actSpellEs->setChecked(true);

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
    auto* actToggleRulers = new QAction(QStringLiteral("Reglas"), this);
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
        "QToolBar { spacing: 1px; padding: 3px 4px; border: none; border-bottom: 1px solid rgba(148, 163, 184, 0.14); }"
        "QToolBar::separator { width: 1px; background: rgba(148, 163, 184, 0.24); margin: 4px 2px; }"
        "QToolButton { padding: 2px 3px; border-radius: 5px; border: 1px solid transparent; }"
        "QToolButton:hover { background: rgba(148, 163, 184, 0.16); border-color: rgba(148, 163, 184, 0.28); }"
        "QToolButton[popupMode=\"2\"] { padding: 2px 14px 2px 3px; }"
        "QToolButton[popupMode=\"1\"] { padding: 2px 16px 2px 3px; }"
        "QToolButton::menu-indicator { subcontrol-origin: padding; subcontrol-position: right center; right: 3px; width: 8px; }"
        "QToolButton::menu-button { border-left: 1px solid rgba(148, 163, 184, 0.30); border-top-right-radius: 5px; border-bottom-right-radius: 5px; width: 13px; }"
        "QToolButton::menu-arrow { width: 7px; height: 7px; }"
        "QToolButton:checked { background: rgba(59, 130, 246, 0.28); border: 1px solid #3b82f6; color: #eff6ff; }");

    auto findBundledIcon = [](const QString& fileName) -> QString { return findBundledIconPath(fileName); };
    auto toolbarIcon = [](const QString& stem, int basePx = 18) -> QIcon { return loadToolbarIcon(stem, basePx); };

    actToggleRulers->setIcon(toolbarIcon(QStringLiteral("rulers"), 16));

    // Toolbar 1 (Compact): File dropdown, Save, Insert Image/PDF, Undo/Redo, Font, Pages, Panel, Search, Rulers.
    auto* tbMain = addToolBar(QStringLiteral("Principal"));
    tbMain->setObjectName(QStringLiteral("tbMain"));
    tbMain->setMovable(false);
    tbMain->setIconSize(QSize(16, 16));
    tbMain->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tbMain->setStyleSheet(compactBarCss);

    auto* btnFileMenu = new QToolButton(this);
    btnFileMenu->setText(QStringLiteral("Archivo"));
    btnFileMenu->setIcon(toolbarIcon(QStringLiteral("file-menu"), 16));
    btnFileMenu->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnFileMenu->setPopupMode(QToolButton::InstantPopup);
    auto* mFilePop = new QMenu(btnFileMenu);
    mFilePop->addAction(actNewTab);
    mFilePop->addAction(actNewNb);
    mFilePop->addAction(actOpenNb);
    mFilePop->addAction(actSave);
    mFilePop->addAction(actSaveAll);
    mFilePop->addAction(actSaveAs);
    mFilePop->addSeparator();
    mFilePop->addAction(actCloseTab);
    mFilePop->addSeparator();
    mFilePop->addAction(actExportPdf);
    btnFileMenu->setMenu(mFilePop);
    installStylusSafeMenuButton(btnFileMenu);
    tbMain->addWidget(btnFileMenu);

    auto* actQuickSave = tbMain->addAction(toolbarIcon(QStringLiteral("save"), 16), QStringLiteral("Guardar"), this, &MainWindow::onSaveNotebook);
    actQuickSave->setToolTip(QStringLiteral("Guardar cuaderno (.jdnote) (Ctrl+S). El autoguardado guarda tus cambios automáticamente."));

    tbMain->addSeparator();
    auto* actQuickImg = tbMain->addAction(toolbarIcon(QStringLiteral("image-add"), 16), QStringLiteral("Imagen"), this, &MainWindow::onInsertImageFromFile);
    actQuickImg->setToolTip(QStringLiteral("Insertar imagen en la hoja (o pega con Ctrl+V)"));
    auto* actQuickPdf = tbMain->addAction(toolbarIcon(QStringLiteral("pdf-add"), 16), QStringLiteral("+PDF"), this, &MainWindow::onInsertPdfPages);
    actQuickPdf->setToolTip(QStringLiteral("Insertar páginas elegidas desde un archivo PDF"));
    auto* actQuickExport = tbMain->addAction(toolbarIcon(QStringLiteral("pdf-export"), 16), QStringLiteral("PDF↗"), this, &MainWindow::onExportPdf);
    actQuickExport->setToolTip(QStringLiteral("Exportar cuaderno completo a PDF"));
    Q_UNUSED(actInsertImg);
    Q_UNUSED(actImportPdf);

    tbMain->addSeparator();
    auto* actTbUndo = new QAction(toolbarIcon(QStringLiteral("undo"), 16), QStringLiteral("Deshacer"), this);
    actTbUndo->setToolTip(QStringLiteral("Deshacer (Ctrl+Z)"));
    actTbUndo->setEnabled(false);
    connect(actTbUndo, &QAction::triggered, m_undoGroup, &QUndoGroup::undo);
    connect(m_undoGroup, &QUndoGroup::canUndoChanged, actTbUndo, &QAction::setEnabled);
    auto* btnTbUndo = new QToolButton(this);
    btnTbUndo->setDefaultAction(actTbUndo);
    btnTbUndo->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tbMain->addWidget(btnTbUndo);

    auto* actTbRedo = new QAction(toolbarIcon(QStringLiteral("redo"), 16), QStringLiteral("Rehacer"), this);
    actTbRedo->setToolTip(QStringLiteral("Rehacer (Ctrl+Y)"));
    actTbRedo->setEnabled(false);
    connect(actTbRedo, &QAction::triggered, m_undoGroup, &QUndoGroup::redo);
    connect(m_undoGroup, &QUndoGroup::canRedoChanged, actTbRedo, &QAction::setEnabled);
    auto* btnTbRedo = new QToolButton(this);
    btnTbRedo->setDefaultAction(actTbRedo);
    btnTbRedo->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tbMain->addWidget(btnTbRedo);

    tbMain->addSeparator();
    auto* cmbFont = new QComboBox(this);
    cmbFont->setMaximumWidth(138);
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

    m_cmbFontSize = new QComboBox(this);
    m_cmbFontSize->setMaximumWidth(114);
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
        if (sz < 0.0) {
            return;
        }
        m_canvas->setPreferredFontSize(sz);
        if (sz > 0.0) {
            m_canvas->resizeSelectionFontSize(sz);
        }
    });
    tbMain->addWidget(m_cmbFontSize);

    tbMain->addSeparator();
    auto* actAddPg = new QAction(toolbarIcon(QStringLiteral("page-add"), 16), QStringLiteral("+ Hoja"), this);
    actAddPg->setToolTip(QStringLiteral("Añadir nueva hoja al final (usa ▾ para insertar antes o después de la actual)"));
    connect(actAddPg, &QAction::triggered, this, &MainWindow::onAddPage);
    auto* mAddPageOpts = new QMenu(this);
    mAddPageOpts->addAction(toolbarIcon(QStringLiteral("page-add"), 14), QStringLiteral("Insertar hoja antes de la actual"), this, &MainWindow::onAddPageBefore);
    mAddPageOpts->addAction(toolbarIcon(QStringLiteral("page-add"), 14), QStringLiteral("Insertar hoja después de la actual"), this, &MainWindow::onAddPageAfter);
    mAddPageOpts->addSeparator();
    mAddPageOpts->addAction(toolbarIcon(QStringLiteral("page-add"), 14), QStringLiteral("Añadir hoja al final"), this, &MainWindow::onAddPage);
    auto* btnAddPgTop = new QToolButton(this);
    btnAddPgTop->setDefaultAction(actAddPg);
    btnAddPgTop->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnAddPgTop->setIconSize(QSize(16, 16));
    btnAddPgTop->setPopupMode(QToolButton::MenuButtonPopup);
    btnAddPgTop->setMenu(mAddPageOpts);
    installStylusSafeMenuButton(btnAddPgTop);
    tbMain->addWidget(btnAddPgTop);
    auto* actDelPg = tbMain->addAction(toolbarIcon(QStringLiteral("page-remove"), 16), QStringLiteral("− Hoja"), this, &MainWindow::onDeletePage);
    actDelPg->setToolTip(QStringLiteral("Eliminar hoja actual"));

    m_spinPage = new QSpinBox(this);
    m_spinPage->setMinimum(1);
    m_spinPage->setMaximum(1);
    m_spinPage->setFixedWidth(44);
    connect(m_spinPage, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::onPageJumpSpinChanged);
    tbMain->addWidget(m_spinPage);
    m_lblPageTotal = new QLabel(QStringLiteral("/1 "), this);
    tbMain->addWidget(m_lblPageTotal);

    if (m_actToggleSidebar) {
        tbMain->addSeparator();
        m_actToggleSidebar->setText(QStringLiteral("Panel"));
        m_actToggleSidebar->setIcon(toolbarIcon(QStringLiteral("panel"), 16));
        m_actToggleSidebar->setToolTip(QStringLiteral("Mostrar u ocultar panel organizador (F9)"));
        tbMain->addAction(m_actToggleSidebar);
    }
    auto* actQuickSearch = tbMain->addAction(toolbarIcon(QStringLiteral("search"), 16), QStringLiteral("Buscar"), this, &MainWindow::openSearchPanel);
    actQuickSearch->setObjectName(QStringLiteral("actQuickSearch"));
    actQuickSearch->setToolTip(QStringLiteral("Buscar palabras, frases, fórmulas o marcas en tus cuadernos (Ctrl+F)"));
    auto* btnRulers = new QToolButton(this);
    btnRulers->setDefaultAction(actToggleRulers);
    btnRulers->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnRulers->setIconSize(QSize(16, 16));
    btnRulers->setPopupMode(QToolButton::MenuButtonPopup);
    btnRulers->setMenu(mRulerOpts);
    tbMain->addWidget(btnRulers);

    m_btnSpellLang = new QToolButton(this);
    m_btnSpellLang->setObjectName(QStringLiteral("btnSpellLang"));
    m_btnSpellLang->setFixedWidth(34);
    m_btnSpellLang->setStyleSheet(QStringLiteral(
        "QToolButton#btnSpellLang { background: #263145; color: #93c5fd; border: 1px solid #3b4f73; border-radius: 5px; font-weight: 700; font-size: 11px; padding: 2px 3px; }"
        "QToolButton#btnSpellLang:hover { background: #31405a; border-color: #60a5fa; color: #eff6ff; }"));
    m_btnSpellLang->setText(m_recognizer.spellLanguage() == SpellLanguage::EnglishUS
                                ? QStringLiteral("EN")
                                : QStringLiteral("ES"));
    m_btnSpellLang->setToolTip(QStringLiteral("Diccionario ortográfico al convertir escritura (clic para alternar ES_CO / EN_US)"));
    connect(m_btnSpellLang, &QToolButton::clicked, this, [this]() {
        const SpellLanguage next = (m_recognizer.spellLanguage() == SpellLanguage::SpanishLatAm)
                                       ? SpellLanguage::EnglishUS
                                       : SpellLanguage::SpanishLatAm;
        setSpellLanguageAndPersist(next);
    });
    tbMain->addWidget(m_btnSpellLang);

    addToolBarBreak();

    // Toolbar 2 (Compact): Writing & Editing tools, Eraser Size, Shapes menu, Planes menu, Anchored Color/Thickness Strip (zero overflow!).
    auto* tbTools = addToolBar(QStringLiteral("Herramientas"));
    tbTools->setObjectName(QStringLiteral("tbTools"));
    tbTools->setMovable(false);
    tbTools->setIconSize(QSize(18, 18));
    tbTools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tbTools->setStyleSheet(compactBarCss);
    m_toolGroup = new QActionGroup(this);
    m_toolGroup->setExclusive(true);

    auto registerToolAction = [&](const QString& label, ToolKind kind, const QString& tip, const QString& shortcut = QString(), bool addToBar = true, const QString& iconStem = QString()) -> QAction* {
        QAction* act = new QAction(label, this);
        act->setCheckable(true);
        act->setToolTip(tip);
        if (!iconStem.isEmpty()) {
            act->setIcon(toolbarIcon(iconStem, 18));
        }
        if (!shortcut.isEmpty()) {
            act->setShortcut(QKeySequence(shortcut));
        }
        m_toolGroup->addAction(act);
        m_toolActions.insert(static_cast<int>(kind), act);
        connect(act, &QAction::triggered, this, [this, kind]() {
            if (m_btnPinSnippet) m_btnPinSnippet->setChecked(false);
            m_canvas->setTool(kind);
        });
        if (addToBar) {
            tbTools->addAction(act);
        }
        return act;
    };

    // Single unified Constructor button: custom Black hand + gold diamond watch + Huion stylus icon!
    // Main click opens Text mode directly; dropdown keeps ONLY Edit Selected + patches + snap.
    auto* actOpenUnified = new QAction(QStringLiteral("Constructor"), this);
    actOpenUnified->setObjectName(QStringLiteral("actOpenUnifiedConstructor"));
    const QString ctorIconPath = findBundledIcon(QStringLiteral("constructor-hand.png"));
    if (!ctorIconPath.isEmpty()) {
        actOpenUnified->setIcon(QIcon(ctorIconPath));
    }
    actOpenUnified->setToolTip(QStringLiteral(
        "Abrir Constructor unificado (empieza en Escritura; cambia entre Texto, Fórmula, Tabla y Plano sin perder nada). "
        "Usa ▾ para editar lo seleccionado, pedazos o imán."));
    connect(actOpenUnified, &QAction::triggered, this, [this]() {
        if (m_builderMode != BuilderMode::None) {
            switchBuilderMode(BuilderMode::Text);
        } else {
            openTextBuilderDialog(false);
        }
    });
    auto* btnConstructor = new QToolButton(this);
    btnConstructor->setObjectName(QStringLiteral("btnUnifiedConstructor"));
    btnConstructor->setDefaultAction(actOpenUnified);
    btnConstructor->setPopupMode(QToolButton::MenuButtonPopup);
    btnConstructor->setToolButtonStyle(ctorIconPath.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
    btnConstructor->setIconSize(QSize(24, 24));
    btnConstructor->setStyleSheet(QStringLiteral(
        "QToolButton#btnUnifiedConstructor { background: #1e3a5f; border: 1px solid #3b82f6; color: #eff6ff; font-weight: 600; padding: 1px 6px 1px 4px; }"
        "QToolButton#btnUnifiedConstructor:hover { background: #2563eb; border-color: #93c5fd; }"));

    auto* mCtor = new QMenu(btnConstructor);
    auto* actEditAny = mCtor->addAction(
        toolbarIcon(QStringLiteral("edit-selection"), 16),
        QStringLiteral("Editar selección (texto, fórmula, tabla o plano)…"),
        this, &MainWindow::openEditSelectedAny);
    actEditAny->setObjectName(QStringLiteral("actEditSelectedAny"));
    mCtor->addSeparator();
    mCtor->addAction(registerToolAction(QStringLiteral("Pedazo Isométrico"), ToolKind::IsoPatch,
                                        QStringLiteral("Coloca un pedacito isométrico sobre hoja blanca"), {}, false, QStringLiteral("patch-iso")));
    mCtor->addAction(registerToolAction(QStringLiteral("Pedazo Cuadriculado"), ToolKind::GridPatch,
                                        QStringLiteral("Coloca un pedacito cuadriculado sobre hoja blanca"), {}, false, QStringLiteral("patch-grid")));
    auto* actSnap = mCtor->addAction(toolbarIcon(QStringLiteral("snap-grid"), 16), QStringLiteral("Imán a cuadrícula (18 pt)"));
    actSnap->setCheckable(true);
    connect(actSnap, &QAction::toggled, m_canvas, &CanvasWidget::setSnapToGrid);

    btnConstructor->setMenu(mCtor);
    installStylusSafeMenuButton(btnConstructor);
    tbTools->addWidget(btnConstructor);

    registerToolAction(QStringLiteral("Libre"), ToolKind::FreePen,
                       QStringLiteral("Pluma Libre (2): trazo libre con lápiz Huion sin convertir"), QStringLiteral("2"),
                       true, QStringLiteral("free-pen"));

    tbTools->addSeparator();
    auto* actWordHl = registerToolAction(QStringLiteral("Palabra"), ToolKind::WordHighlighter,
                                         QStringLiteral("Resaltar Palabra (3): resalta el contorno de cada letra sin hacer bloque"),
                                         QStringLiteral("3"), false, QStringLiteral("word-highlight"));
    actWordHl->setObjectName(QStringLiteral("actWordHighlight"));
    auto* actRemoveHl = registerToolAction(
        QStringLiteral("Sin resalt."), ToolKind::HighlightEraser,
        QStringLiteral("Quitar resaltado: arrastra o toca sobre palabras/trazos resaltados para quitar solo el resaltado sin borrar el texto"),
        {}, false, QStringLiteral("unhighlight"));
    actRemoveHl->setObjectName(QStringLiteral("actHighlightEraser"));
    auto* btnWordHl = new QToolButton(this);
    btnWordHl->setObjectName(QStringLiteral("btnWordHighlight"));
    btnWordHl->setDefaultAction(actWordHl);
    btnWordHl->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnWordHl->setIconSize(QSize(18, 18));
    btnWordHl->setPopupMode(QToolButton::MenuButtonPopup);
    auto* mWordHlMenu = new QMenu(btnWordHl);
    mWordHlMenu->addAction(actWordHl);
    mWordHlMenu->addAction(actRemoveHl);
    connect(mWordHlMenu, &QMenu::triggered, this, [btnWordHl](QAction* chosen) {
        btnWordHl->setDefaultAction(chosen);
    });
    btnWordHl->setMenu(mWordHlMenu);
    tbTools->addWidget(btnWordHl);

    registerToolAction(QStringLiteral("Libre"), ToolKind::Highlighter,
                       QStringLiteral("Resaltador Libre (4): trazo libre transparente debajo del texto"), QStringLiteral("4"),
                       true, QStringLiteral("free-highlight"));

    // Eraser button + stable size selector menu (`InstantPopup` / `MenuButtonPopup`).
    auto* actEraser = registerToolAction(QStringLiteral("Borrar"), ToolKind::Eraser,
                                         QStringLiteral("Borrador por letra/segmento (5). Usa [ y ] para tamaño."), QStringLiteral("5"),
                                         false, QStringLiteral("eraser"));
    auto* btnEraser = new QToolButton(this);
    btnEraser->setDefaultAction(actEraser);
    btnEraser->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnEraser->setIconSize(QSize(18, 18));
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
        aSize->setObjectName(QStringLiteral("actEraserSize_%1").arg(idx));
        aSize->setCheckable(true);
        if (idx == 0) {
            aSize->setChecked(true);
        }
        eraserSizeGroup->addAction(aSize);
        connect(aSize, &QAction::triggered, this, [this, r = es.second, actEraser]() {
            m_canvas->setEraserRadius(r);
            actEraser->trigger();
            showFooterMessage(QStringLiteral("Borrador ajustado a %1 pt.").arg(QString::number(r, 'g', 3)), 2500);
        });
    }
    btnEraser->setMenu(mEraserMenu);
    tbTools->addWidget(btnEraser);

    auto* actSelectTool = registerToolAction(
        QStringLiteral("Selec."), ToolKind::Lasso,
        QStringLiteral("Seleccionar marco rectangular o lazo para mover, escalar y recolorear (6). Arrastra para seleccionar todo lo incluido."),
        QStringLiteral("6"), false, QStringLiteral("select-rect"));
    auto* btnSelect = new QToolButton(this);
    btnSelect->setDefaultAction(actSelectTool);
    btnSelect->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnSelect->setIconSize(QSize(18, 18));
    btnSelect->setPopupMode(QToolButton::MenuButtonPopup);
    auto* mSelectMenu = new QMenu(btnSelect);
    auto* selModeGroup = new QActionGroup(mSelectMenu);
    selModeGroup->setExclusive(true);
    auto* actSelRect = mSelectMenu->addAction(toolbarIcon(QStringLiteral("select-rect"), 16),
                                              QStringLiteral("Marco rectangular (Tablas, bloques y resaltados)"));
    actSelRect->setCheckable(true);
    actSelRect->setChecked(true);
    auto* actSelLasso = mSelectMenu->addAction(toolbarIcon(QStringLiteral("select-lasso"), 16),
                                               QStringLiteral("Lazo libre"));
    actSelLasso->setCheckable(true);
    selModeGroup->addAction(actSelRect);
    selModeGroup->addAction(actSelLasso);
    connect(actSelRect, &QAction::triggered, this, [this, actSelectTool, toolbarIcon]() {
        m_canvas->setSelectionMode(CanvasWidget::SelectionMode::Rect);
        actSelectTool->setText(QStringLiteral("Selec."));
        actSelectTool->setIcon(toolbarIcon(QStringLiteral("select-rect"), 18));
        actSelectTool->trigger();
    });
    connect(actSelLasso, &QAction::triggered, this, [this, actSelectTool, toolbarIcon]() {
        m_canvas->setSelectionMode(CanvasWidget::SelectionMode::Lasso);
        actSelectTool->setText(QStringLiteral("Lazo"));
        actSelectTool->setIcon(toolbarIcon(QStringLiteral("select-lasso"), 18));
        actSelectTool->trigger();
    });
    btnSelect->setMenu(mSelectMenu);
    tbTools->addWidget(btnSelect);
    const QString moveIconPath = findBundledIcon(QStringLiteral("move-hand.png"));
    auto* actHand = registerToolAction(moveIconPath.isEmpty() ? QStringLiteral("✋ Mover") : QStringLiteral("Mover"),
                                       ToolKind::Hand,
                                       QStringLiteral("Mover hoja (7)"), QStringLiteral("7"), false);
    actHand->setObjectName(QStringLiteral("actMoveTool"));
    if (!moveIconPath.isEmpty()) {
        actHand->setIcon(QIcon(moveIconPath));
    }
    auto* btnMove = new QToolButton(this);
    btnMove->setObjectName(QStringLiteral("btnMoveTool"));
    btnMove->setDefaultAction(actHand);
    btnMove->setToolButtonStyle(moveIconPath.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
    btnMove->setIconSize(QSize(22, 22));
    tbTools->addWidget(btnMove);
    registerToolAction(QStringLiteral("Texto"), ToolKind::Text,
                       QStringLiteral("Escribir o editar texto por teclado (8)"), QStringLiteral("8"),
                       true, QStringLiteral("text-tool"));

    tbTools->addSeparator();

    // Shapes compact dropdown (short labels keep toolbar width stable even when Rect/Ellipse is active).
    auto* btnShapes = new QToolButton(this);
    btnShapes->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnShapes->setIconSize(QSize(18, 18));
    btnShapes->setPopupMode(QToolButton::MenuButtonPopup);
    btnShapes->setToolTip(QStringLiteral("Figuras geométricas (Línea, Flechas, Rectángulo, Elipse)"));
    auto* mShapes = new QMenu(btnShapes);
    auto* actLine = registerToolAction(QStringLiteral("Línea"), ToolKind::Line, QStringLiteral("Línea recta (Shift = 15°)"), {}, false, QStringLiteral("shape-line"));
    auto* actArrow = registerToolAction(QStringLiteral("Flecha"), ToolKind::Arrow, QStringLiteral("Flecha"), {}, false, QStringLiteral("shape-arrow"));
    auto* actDArrow = registerToolAction(QStringLiteral("Doble"), ToolKind::DoubleArrow, QStringLiteral("Flecha doble"), {}, false, QStringLiteral("shape-darrow"));
    auto* actRect = registerToolAction(QStringLiteral("Rect."), ToolKind::Rect, QStringLiteral("Rectángulo (Shift = cuadrado)"), {}, false, QStringLiteral("shape-rect"));
    auto* actEllipse = registerToolAction(QStringLiteral("Elipse"), ToolKind::Ellipse, QStringLiteral("Elipse / Círculo (Shift = círculo)"), {}, false, QStringLiteral("shape-ellipse"));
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

    tbTools->addSeparator();

    const auto& studyColors = studyColorPalette();
    const QList<QPair<QString, QColor>> quickInkColors = {
        {studyColors[0].name + QStringLiteral(" — ") + studyColors[0].roleHint, studyColors[0].color},
        {studyColors[1].name + QStringLiteral(" — ") + studyColors[1].roleHint, studyColors[1].color},
        {studyColors[2].name + QStringLiteral(" — ") + studyColors[2].roleHint, studyColors[2].color},
        {studyColors[5].name + QStringLiteral(" — ") + studyColors[5].roleHint, studyColors[5].color},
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

    auto addPaletteSection = [&](const QString& heading, StudyColorCategory wantCat) {
        auto* lblSec = new QLabel(heading, popHost);
        lblSec->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px; font-weight: bold;"));
        popLay->addWidget(lblSec);

        auto* row = new QHBoxLayout();
        row->setSpacing(6);
        for (const auto& sp : studyColors) {
            if (sp.category != wantCat) {
                continue;
            }
            auto* sw = new QToolButton(popHost);
            sw->setFixedSize(26, 26);
            sw->setToolTip(QStringLiteral("[%1] %2\nUso recomendado: %3").arg(sp.badge, sp.name, sp.roleHint));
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
        row->addStretch(1);
        popLay->addLayout(row);
    };
    addPaletteSection(QStringLiteral("Tintas · Notas por nivel"), StudyColorCategory::Ink);
    addPaletteSection(QStringLiteral("Resaltadores · Títulos (H1–H4)"), StudyColorCategory::TitleHighlighter);
    addPaletteSection(QStringLiteral("Formas · Diagramas (F1–F3)"), StudyColorCategory::Shape);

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
        const QColor c = QColorDialog::getColor(
            m_canvas->color(), this, QStringLiteral("Elegir color personalizado"),
            QColorDialog::DontUseNativeDialog);
        if (c.isValid()) {
            applySelectedColor(c);
        }
    });
    popLay->addWidget(btnCustomPop);

    auto* lblWidthPop = new QLabel(QStringLiteral("Grosor de pluma y figuras"), popHost);
    lblWidthPop->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px; font-weight: bold; margin-top: 2px;"));
    popLay->addWidget(lblWidthPop);

    m_cmbWidth = new QComboBox(this);
    m_cmbWidth->setMaximumWidth(68);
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
    installStylusSafeMenuButton(m_btnActiveColor);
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

    tbTools->addSeparator();
    auto* mPin = new QMenu(this);
    m_pinMenu = mPin;
    auto* actPinStart = mPin->addAction(toolbarIcon(QStringLiteral("pin"), 16),
                                        QStringLiteral("Capturar y fijar fragmento…"), this, &MainWindow::startPinRegionCapture);
    actPinStart->setObjectName(QStringLiteral("actPinRegion"));
    actPinStart->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    m_actTogglePinsVis = mPin->addAction(toolbarIcon(QStringLiteral("pin-hide"), 16),
                                         QStringLiteral("Ocultar flotantes"), this, &MainWindow::toggleFloatingPinsVisible);
    m_actTogglePinsVis->setObjectName(QStringLiteral("actTogglePinsVisible"));
    m_actClearPins = mPin->addAction(toolbarIcon(QStringLiteral("pin-close"), 16),
                                     QStringLiteral("Cerrar todos los flotantes"), this, &MainWindow::clearAllFloatingPins);
    m_actClearPins->setObjectName(QStringLiteral("actClearAllPins"));
    m_actPinListSep = mPin->addSeparator();
    m_actPinListSep->setVisible(false);

    m_btnPinSnippet = new QToolButton(this);
    m_btnPinSnippet->setObjectName(QStringLiteral("btnPinSnippet"));
    m_btnPinSnippet->setIcon(toolbarIcon(QStringLiteral("pin"), 18));
    m_btnPinSnippet->setText(QStringLiteral("Fijar"));
    m_btnPinSnippet->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnPinSnippet->setIconSize(QSize(18, 18));
    m_btnPinSnippet->setCheckable(true);
    m_btnPinSnippet->setPopupMode(QToolButton::MenuButtonPopup);
    m_btnPinSnippet->setMenu(mPin);
    m_btnPinSnippet->setToolTip(QStringLiteral("Seleccionar un fragmento de la hoja para dejarlo flotando en pantalla (Ctrl+Shift+P)"));
    connect(m_btnPinSnippet, &QToolButton::clicked, this, [this]() {
        if (m_canvas && m_canvas->tool() == ToolKind::PinRegion) {
            m_canvas->cancelPinRegion();
            m_canvas->setTool(m_toolBeforePin);
            syncToolButton(m_toolBeforePin);
            m_btnPinSnippet->setChecked(false);
            showFooterMessage(QStringLiteral("Captura de recorte cancelada."), 1800);
        } else {
            startPinRegionCapture();
        }
    });
    tbTools->addWidget(m_btnPinSnippet);
    updatePinMenuState();

    // Extended horizontal JuDa Notes brand banner filling the open space right of 📌 Fijar (below Buscar / Reglas).
    const QString bannerSvgPath = findBundledIcon(QStringLiteral("judanotes-banner.svg"));
    if (!bannerSvgPath.isEmpty()) {
        QSvgRenderer svg(bannerSvgPath);
        if (svg.isValid()) {
            auto* spacer = new QWidget(tbTools);
            spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            tbTools->addWidget(spacer);

            const int bh = 33;
            const int bw = 190;
            const qreal dpr = 2.0;
            QPixmap bannerPix(static_cast<int>(bw * dpr), static_cast<int>(bh * dpr));
            bannerPix.setDevicePixelRatio(dpr);
            bannerPix.fill(Qt::transparent);
            QPainter bp(&bannerPix);
            bp.setRenderHint(QPainter::Antialiasing, true);
            bp.setRenderHint(QPainter::SmoothPixmapTransform, true);
            svg.render(&bp, QRectF(0, 0, bw, bh));
            bp.end();

            auto* lblBanner = new QLabel(tbTools);
            lblBanner->setObjectName(QStringLiteral("lblToolbarBrandBanner"));
            lblBanner->setPixmap(bannerPix);
            lblBanner->setFixedSize(bw, bh);
            lblBanner->setToolTip(QStringLiteral("JuDa Notes"));
            lblBanner->setStyleSheet(QStringLiteral("background: transparent; border: none; padding: 0px; margin-right: 4px;"));
            tbTools->addWidget(lblBanner);
        }
    }
    if (m_canvas) {
        m_canvas->setTool(ToolKind::Lasso);
    }
    syncToolButton(ToolKind::Lasso);
}

void MainWindow::startPinRegionCapture() {
    if (!m_canvas) {
        return;
    }
    if (m_canvas->tool() != ToolKind::PinRegion) {
        m_toolBeforePin = m_canvas->tool();
    }
    m_canvas->setTool(ToolKind::PinRegion);
    if (m_btnPinSnippet) {
        m_btnPinSnippet->setChecked(true);
    }
    showFooterMessage(
        QStringLiteral("📌 Arrastra un recuadro sobre la fórmula o apunte para fijarlo flotando (Esc para cancelar)."),
        5000);
}

void MainWindow::addFloatingPin(const QPixmap& pixmap, const QRectF& pageRect, int pageIdx) {
    if (m_canvas) {
        m_canvas->setTool(m_toolBeforePin);
    }
    syncToolButton(m_toolBeforePin);
    if (m_btnPinSnippet) {
        m_btnPinSnippet->setChecked(false);
    }
    if (pixmap.isNull()) {
        return;
    }
    QString nbName = QStringLiteral("Hoja");
    if (const auto* tab = activeTab()) {
        if (tab->notebook && !tab->notebook->title.trimmed().isEmpty()) {
            nbName = tab->notebook->title.trimmed();
        } else if (!tab->filePath.isEmpty()) {
            nbName = QFileInfo(tab->filePath).completeBaseName();
        }
    }
    if (nbName.size() > 14) {
        nbName = nbName.left(13) + QStringLiteral("…");
    }
    const QString label = QStringLiteral("%1 · P.%2").arg(nbName).arg(pageIdx + 1);
    auto* pin = new FloatingPinWidget(pixmap, pageRect.size(), label, this);
    const int offset = (m_floatingPins.size() % 5) * 24;
    const int startX = std::max(12, width() - pin->width() - 28 - offset);
    const int startY = 82 + offset;
    pin->move(startX, startY);
    pin->clampToParent();
    pin->show();
    pin->raise();

    connect(pin, &FloatingPinWidget::closeRequested, this, [this](FloatingPinWidget* self) {
        m_floatingPins.removeAll(self);
        self->deleteLater();
        updatePinMenuState();
    });
    m_floatingPins.push_back(pin);
    m_pinsHidden = false;
    updatePinMenuState();
    showFooterMessage(
        QStringLiteral("Recorte fijado flotando (arrastra para mover · rueda para zoom · ✕ para cerrar)."),
        3500);
}

void MainWindow::toggleFloatingPinsVisible() {
    if (m_floatingPins.isEmpty()) {
        return;
    }
    m_pinsHidden = !m_pinsHidden;
    for (auto* pin : m_floatingPins) {
        if (!pin) continue;
        pin->setVisible(!m_pinsHidden);
        if (!m_pinsHidden) {
            pin->clampToParent();
            pin->raise();
        }
    }
    updatePinMenuState();
}

void MainWindow::clearAllFloatingPins() {
    for (auto* pin : m_floatingPins) {
        if (pin) {
            pin->deleteLater();
        }
    }
    m_floatingPins.clear();
    m_pinsHidden = false;
    updatePinMenuState();
    showFooterMessage(QStringLiteral("Recortes flotantes cerrados."), 1800);
}

void MainWindow::updatePinMenuState() {
    const int count = m_floatingPins.size();
    if (m_actTogglePinsVis) {
        m_actTogglePinsVis->setEnabled(count > 0);
        m_actTogglePinsVis->setText(m_pinsHidden
                                        ? QStringLiteral("Mostrar flotantes (%1)").arg(count)
                                        : QStringLiteral("Ocultar flotantes (%1)").arg(count));
    }
    if (m_actClearPins) {
        m_actClearPins->setEnabled(count > 0);
        m_actClearPins->setText(count > 0
                                    ? QStringLiteral("Cerrar todos (%1)").arg(count)
                                    : QStringLiteral("Cerrar todos los flotantes"));
    }
    if (m_btnPinSnippet) {
        m_btnPinSnippet->setText(
            count > 0 ? QStringLiteral("Fijar (%1)").arg(count) : QStringLiteral("Fijar"));
        m_btnPinSnippet->setToolTip(
            count > 0
                ? QStringLiteral("Fijar otro fragmento flotando · %1 activo(s) (Ctrl+Shift+P)").arg(count)
                : QStringLiteral("Seleccionar un fragmento de la hoja para dejarlo flotando en pantalla (Ctrl+Shift+P)"));
    }
    if (m_pinMenu) {
        for (QAction* act : m_pinItemActions) {
            m_pinMenu->removeAction(act);
            act->deleteLater();
        }
        m_pinItemActions.clear();
        if (m_actPinListSep) {
            m_actPinListSep->setVisible(count > 0);
        }
        for (int i = 0; i < m_floatingPins.size(); ++i) {
            FloatingPinWidget* pin = m_floatingPins[i];
            if (!pin) continue;
            auto* sub = new QMenu(QStringLiteral("%1. %2").arg(i + 1).arg(pin->sourceLabel()), m_pinMenu);
            auto* actShow = sub->addAction(QStringLiteral("Traer al frente"), this, [this, pin]() {
                if (!m_floatingPins.contains(pin)) return;
                m_pinsHidden = false;
                pin->setCollapsed(false);
                pin->setVisible(true);
                pin->clampToParent();
                pin->raise();
                updatePinMenuState();
            });
            Q_UNUSED(actShow);
            sub->addAction(QStringLiteral("✕ Cerrar este fragmento"), this, [this, pin]() {
                if (!m_floatingPins.contains(pin)) return;
                m_floatingPins.removeAll(pin);
                pin->deleteLater();
                updatePinMenuState();
            });
            QAction* menuAct = m_pinMenu->addMenu(sub);
            m_pinItemActions.push_back(menuAct);
        }
    }
}

void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (m_startupScrollToEndPending) {
        m_startupScrollToEndPending = false;
        const int expectedTab = m_activeTab;
        const uint64_t expectedEpoch = m_tabSwitchEpoch;
        Notebook* expectedNb = m_canvas ? m_canvas->notebook() : nullptr;
        QPointer<MainWindow> self(this);
        QTimer::singleShot(40, this, [self, expectedTab, expectedEpoch, expectedNb]() {
            if (!self || !self->m_canvas || !self->m_scrollArea) return;
            const bool stillInitialView = (self->m_tabSwitchEpoch == expectedEpoch &&
                                           self->m_activeTab == expectedTab &&
                                           self->m_canvas->notebook() == expectedNb &&
                                           expectedTab >= 0 && expectedTab < self->m_tabs.size() &&
                                           !self->m_tabs[expectedTab].isLauncher);
            self->m_canvas->applyFitToViewport(self->m_scrollArea->viewport()->size());
            if (!stillInitialView) return;
            self->m_canvas->scrollToNotebookEnd();
        });
    }
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    for (auto* pin : m_floatingPins) {
        if (pin) {
            pin->clampToParent();
        }
    }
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
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_formulaBuilderBar->selectFontSizePreset(pointSize);
        showFooterMessage(QStringLiteral("Tamaño fórmula: %1 pt").arg(QString::number(pointSize, 'g', 3)), 2000);
        return;
    }
    if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        m_textBuilderBar->selectFontSizePreset(pointSize);
        showFooterMessage(QStringLiteral("Tamaño texto: %1 pt").arg(QString::number(pointSize, 'g', 3)), 2000);
        return;
    }
    if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        m_tableBuilderBar->selectFontSizePreset(pointSize);
        showFooterMessage(QStringLiteral("Tamaño tabla: %1 pt").arg(QString::number(pointSize, 'g', 3)), 2000);
        return;
    }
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
                showFooterMessage(QStringLiteral("Tamaño: %1").arg(m_cmbFontSize->itemText(i)), 2500);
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
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_formulaBuilderBar->cycleFontSizeGroup(presetsPt);
        showFooterMessage(QStringLiteral("Tamaño fórmula: %1 pt").arg(QString::number(m_formulaBuilderBar->selectedFontSize(), 'g', 3)), 2000);
        return;
    }
    if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        m_textBuilderBar->cycleFontSizeGroup(presetsPt);
        showFooterMessage(QStringLiteral("Tamaño texto: %1 pt").arg(QString::number(m_textBuilderBar->selectedFontSize(), 'g', 3)), 2000);
        return;
    }
    if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        m_tableBuilderBar->cycleFontSizeGroup(presetsPt);
        showFooterMessage(QStringLiteral("Tamaño tabla: %1 pt").arg(QString::number(m_tableBuilderBar->selectedFontSize(), 'g', 3)), 2000);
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
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_formulaBuilderBar->openColorGuideDialog();
        return;
    }
    if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        m_textBuilderBar->openColorGuideDialog();
        return;
    }
    if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        m_tableBuilderBar->openColorGuideDialog();
        return;
    }
    QColor picked;
    QString pickedName;
    QString pickedHint;
    const QColor activeColor = m_canvas ? m_canvas->color() : QColor(18, 22, 32);
    if (execHarmonicColorPaletteDialog(this, activeColor, picked, &pickedName, &pickedHint, &m_activeColorDlg)) {
        applySelectedColor(picked);
        showFooterMessage(QStringLiteral("Color: %1 — %2").arg(pickedName, pickedHint), 3500);
    }
}

void MainWindow::selectBlackColor() {
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_formulaBuilderBar->applyPartColor(QColor(18, 22, 32));
        showFooterMessage(QStringLiteral("Color fórmula: Negro tinta"), 2000);
        return;
    }
    if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        m_textBuilderBar->applySelectionOrCursorColor(QColor(18, 22, 32));
        showFooterMessage(QStringLiteral("Color texto: Negro tinta"), 2000);
        return;
    }
    if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        m_tableBuilderBar->applyColor(QColor(18, 22, 32));
        showFooterMessage(QStringLiteral("Color tabla: Negro tinta"), 2000);
        return;
    }
    applySelectedColor(QColor(18, 22, 32));
    showFooterMessage(QStringLiteral("Color: Negro tinta"), 2500);
}

void MainWindow::onPasteAction() {
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_formulaBuilderBar->pasteIntoEditor();
        return;
    }
    if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        m_textBuilderBar->pasteIntoEditor();
        return;
    }
    if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        m_tableBuilderBar->pasteIntoActiveCell();
        return;
    }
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
        showFooterMessage(QStringLiteral("Símbolo insertado en texto: %1").arg(displayName.trimmed()), 2500);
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
    showFooterMessage(
        QStringLiteral("Símbolo %1 insertado (%2 pt). Arrástralo donde lo necesites.")
            .arg(unicodeGlyph, QString::number(targetSize, 'g', 3)),
        3000);
}

void MainWindow::setSpellLanguageAndPersist(SpellLanguage lang) {
    QString err;
    const bool ok = m_recognizer.setSpellLanguage(lang, &err);
    const bool isEn = (lang == SpellLanguage::EnglishUS);
    QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"))
        .setValue(QStringLiteral("spellLanguage"), isEn ? QStringLiteral("en") : QStringLiteral("es"));
    if (m_btnSpellLang) {
        m_btnSpellLang->setText(isEn ? QStringLiteral("EN") : QStringLiteral("ES"));
        m_btnSpellLang->setToolTip(
            ok ? QStringLiteral("Diccionario activo: %1 (clic para alternar ES / EN)").arg(m_recognizer.spellLanguageCode())
               : err);
    }
    if (m_actSpellEs) m_actSpellEs->setChecked(!isEn);
    if (m_actSpellEn) m_actSpellEn->setChecked(isEn);
    if (m_textBuilderBar) m_textBuilderBar->rehighlightSpelling();
    showFooterMessage(
        ok ? QStringLiteral("Corrector ortográfico: %1 (%2)")
                 .arg(isEn ? QStringLiteral("Inglés") : QStringLiteral("Español Latinoamérica"),
                      m_recognizer.spellLanguageCode())
           : err,
        2800);
}

void MainWindow::syncToolButton(ToolKind kind) {
    if (auto* act = m_toolActions.value(static_cast<int>(kind), nullptr)) {
        act->setChecked(true);
    }
}

void MainWindow::setupSidebar() {
    m_dock = new QDockWidget(QStringLiteral("Organizador"), this);
    m_dock->setMinimumWidth(256);
    m_dock->setMaximumWidth(340);
    m_dock->setStyleSheet(QStringLiteral(
        "QDockWidget { background: #141923; color: #e2e8f0; }"
        "QDockWidget::title { background: #18202e; color: #dbeafe; font-weight: 700; font-size: 11.5px; "
        "  padding: 5px 8px; border-bottom: 1px solid #263246; }"));

    m_sidebarTabs = new QTabWidget(m_dock);
    m_sidebarTabs->setObjectName(QStringLiteral("sidebarTabs"));
    m_sidebarTabs->setIconSize(QSize(14, 14));
    m_sidebarTabs->tabBar()->setUsesScrollButtons(false);
    m_sidebarTabs->tabBar()->setExpanding(true);
    m_sidebarTabs->tabBar()->setElideMode(Qt::ElideRight);
    m_sidebarTabs->setStyleSheet(QStringLiteral(
        "QTabWidget::pane { background: #141923; border: none; border-top: 1px solid #263246; }"
        "QTabBar { background: #11161f; qproperty-drawBase: 0; }"
        "QTabBar::tab { background: #171e2b; color: #94a3b8; border: none; "
        "  border-bottom: 2px solid transparent; padding: 6px 2px; margin: 0px; "
        "  font-size: 10.5px; font-weight: 600; min-width: 0px; }"
        "QTabBar::tab:hover { background: #1f293b; color: #e2e8f0; }"
        "QTabBar::tab:selected { background: #1c2940; color: #eff6ff; border-bottom: 2px solid #3b82f6; }"
        "QPushButton, QToolButton { background: #1e2738; color: #e2e8f0; border: 1px solid #303d54; "
        "  border-radius: 5px; padding: 4px 6px; font-size: 11px; font-weight: 600; }"
        "QPushButton:hover, QToolButton:hover { background: #29364d; border-color: #60a5fa; color: #ffffff; }"
        "QToolButton#btnDeleteTreeItem:hover, QPushButton#btnDeletePageSide:hover { "
        "  background: #451c23; border-color: #f87171; color: #fecaca; }"
        "QLineEdit { background: #0f141e; color: #f1f5f9; border: 1px solid #2f3c52; "
        "  border-radius: 5px; padding: 4px 7px; font-size: 11px; }"
        "QLineEdit:focus { border-color: #3b82f6; }"
        "QComboBox { background: #1a2232; color: #f1f5f9; border: 1px solid #2f3c52; "
        "  border-radius: 5px; padding: 3px 7px; font-size: 11px; }"
        "QComboBox:hover { border-color: #60a5fa; }"
        "QCheckBox { color: #cbd5e1; font-size: 11px; spacing: 5px; }"
        "QTreeView, QListWidget { background: #10151f; color: #e2e8f0; border: 1px solid #253145; "
        "  border-radius: 6px; outline: none; font-size: 11.5px; padding: 3px; }"
        "QTreeView::item { padding: 3px 4px; border-radius: 4px; margin: 1px 0px; }"
        "QTreeView::item:hover, QListWidget::item:hover { background: #1e293b; }"
        "QTreeView::item:selected, QListWidget::item:selected { "
        "  background: #1e3a6e; color: #ffffff; border: 1px solid #3b82f6; }"
        "QListWidget::item { border-radius: 5px; padding: 3px; }"
        "QScrollBar:vertical { background: #10151f; width: 10px; padding: 2px; border: none; }"
        "QScrollBar::handle:vertical { background: #334155; min-height: 28px; border: none; border-radius: 3px; }"
        "QScrollBar::handle:vertical:hover { background: #60a5fa; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; border: none; background: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"));

    // Tab 1: Notebooks per Subject.
    auto* tabNotebooks = new QWidget(m_sidebarTabs);
    auto* nbLayout = new QVBoxLayout(tabNotebooks);
    nbLayout->setContentsMargins(7, 7, 7, 7);
    nbLayout->setSpacing(6);

    auto* rowFolder = new QHBoxLayout();
    rowFolder->setSpacing(4);
    m_btnTreeRoot = new QToolButton(tabNotebooks);
    m_btnTreeRoot->setObjectName(QStringLiteral("btnTreeRoot"));
    m_btnTreeRoot->setCheckable(true);
    m_btnTreeRoot->setChecked(true);
    m_treeRootSelected = true;
    m_btnTreeRoot->setIcon(loadToolbarIcon(QStringLiteral("folder-root"), 16));
    m_btnTreeRoot->setIconSize(QSize(15, 15));
    m_btnTreeRoot->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnTreeRoot->setText(QStringLiteral("%1 (Raíz)").arg(QFileInfo(m_workspaceDir).fileName()));
    m_btnTreeRoot->setToolTip(QStringLiteral("Seleccionar la carpeta raíz (%1) para crear nuevas materias o cuadernos allí").arg(m_workspaceDir));
    m_btnTreeRoot->setStyleSheet(QStringLiteral(
        "QToolButton { background: #1c2638; color: #e2e8f0; border: 1px solid #334155; "
        "border-radius: 5px; padding: 4px 7px; font-weight: 600; text-align: left; }"
        "QToolButton:checked { background: #1d4ed8; color: #ffffff; border-color: #60a5fa; }"));
    connect(m_btnTreeRoot, &QToolButton::clicked, this, &MainWindow::selectTreeRoot);

    auto* btnFolder = new QToolButton(tabNotebooks);
    btnFolder->setObjectName(QStringLiteral("btnBrowseWorkspace"));
    btnFolder->setIcon(loadToolbarIcon(QStringLiteral("folder-open"), 16));
    btnFolder->setIconSize(QSize(16, 16));
    btnFolder->setFixedSize(28, 26);
    btnFolder->setToolTip(QStringLiteral("Cambiar carpeta de materias…"));
    connect(btnFolder, &QToolButton::clicked, this, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Elegir carpeta de materias"), m_workspaceDir);
        if (!dir.isEmpty()) {
            m_workspaceDir = dir;
            QSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes")).setValue(QStringLiteral("workspaceDir"), dir);
            m_fsModel->setRootPath(dir);
            m_treeView->setRootIndex(m_fsModel->index(dir));
            selectTreeRoot();
        }
    });
    rowFolder->addWidget(m_btnTreeRoot, 1);
    rowFolder->addWidget(btnFolder);
    nbLayout->addLayout(rowFolder);

    auto* rowNbBtns = new QHBoxLayout();
    rowNbBtns->setSpacing(4);
    auto* btnSub = new QPushButton(loadToolbarIcon(QStringLiteral("folder-add"), 15), QStringLiteral("Materia"), tabNotebooks);
    btnSub->setObjectName(QStringLiteral("btnNewSubject"));
    btnSub->setIconSize(QSize(15, 15));
    btnSub->setToolTip(QStringLiteral("Crear subcarpeta de materia dentro de la carpeta seleccionada (o en la raíz)"));
    auto* btnNb = new QPushButton(loadToolbarIcon(QStringLiteral("notebook-add"), 15), QStringLiteral("Cuaderno"), tabNotebooks);
    btnNb->setObjectName(QStringLiteral("btnNewNotebook"));
    btnNb->setIconSize(QSize(15, 15));
    btnNb->setToolTip(QStringLiteral("Crear cuaderno dentro de la carpeta seleccionada (o en la raíz)"));
    auto* btnRename = new QToolButton(tabNotebooks);
    btnRename->setObjectName(QStringLiteral("btnRenameTreeItem"));
    btnRename->setIcon(loadToolbarIcon(QStringLiteral("rename"), 15));
    btnRename->setIconSize(QSize(15, 15));
    btnRename->setFixedSize(28, 26);
    btnRename->setToolTip(QStringLiteral("Renombrar materia o cuaderno seleccionado"));
    auto* btnDelete = new QToolButton(tabNotebooks);
    btnDelete->setObjectName(QStringLiteral("btnDeleteTreeItem"));
    btnDelete->setIcon(loadToolbarIcon(QStringLiteral("trash"), 15));
    btnDelete->setIconSize(QSize(15, 15));
    btnDelete->setFixedSize(28, 26);
    btnDelete->setToolTip(QStringLiteral("Eliminar materia o cuaderno seleccionado"));
    connect(btnSub, &QPushButton::clicked, this, &MainWindow::onNewSubject);
    connect(btnNb, &QPushButton::clicked, this, &MainWindow::onNewNotebook);
    connect(btnRename, &QToolButton::clicked, this, &MainWindow::onRenameSelectedTreeItem);
    connect(btnDelete, &QToolButton::clicked, this, &MainWindow::onDeleteSelectedTreeItem);
    rowNbBtns->addWidget(btnSub, 1);
    rowNbBtns->addWidget(btnNb, 1);
    rowNbBtns->addWidget(btnRename);
    rowNbBtns->addWidget(btnDelete);
    nbLayout->addLayout(rowNbBtns);

    m_fsModel = new QFileSystemModel(this);
    m_fsModel->setNameFilters({QStringLiteral("*.jdnote"), QStringLiteral("*.tnota")});
    m_fsModel->setNameFilterDisables(false);
    m_fsModel->setRootPath(m_workspaceDir);

    m_treeView = new QTreeView(tabNotebooks);
    m_treeView->setObjectName(QStringLiteral("notebooksTreeView"));
    m_treeView->setModel(m_fsModel);
    m_treeView->setRootIndex(m_fsModel->index(m_workspaceDir));
    m_treeView->setIndentation(14);
    m_treeView->setUniformRowHeights(true);
    m_treeView->setContextMenuPolicy(Qt::CustomContextMenu);
    for (int col = 1; col < 4; ++col) {
        m_treeView->hideColumn(col);
    }
    m_treeView->setHeaderHidden(true);
    connect(m_treeView->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& cur, const QModelIndex&) {
                if (cur.isValid()) {
                    m_treeRootSelected = false;
                    syncTreeTargetLabel();
                }
            });
    connect(m_treeView, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) {
            m_treeRootSelected = false;
        } else {
            m_treeRootSelected = true;
        }
        syncTreeTargetLabel();
    });
    connect(m_treeView, &QTreeView::doubleClicked, this, [this](const QModelIndex& idx) {
        const QString p = m_fsModel->filePath(idx);
        if (QFileInfo(p).isFile() && (p.endsWith(QStringLiteral(".jdnote")) || p.endsWith(QStringLiteral(".tnota")))) {
            openNotebookFile(p);
        }
    });
    connect(m_treeView, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex idx = m_treeView->indexAt(pos);
        if (idx.isValid()) {
            m_treeView->setCurrentIndex(idx);
            m_treeRootSelected = false;
        } else {
            selectTreeRoot();
        }
        syncTreeTargetLabel();
        QMenu ctx(m_treeView);
        ctx.addAction(loadToolbarIcon(QStringLiteral("folder-add"), 15), QStringLiteral("Nueva materia aquí"), this, &MainWindow::onNewSubject);
        ctx.addAction(loadToolbarIcon(QStringLiteral("notebook-add"), 15), QStringLiteral("Nuevo cuaderno aquí"), this, &MainWindow::onNewNotebook);
        if (!m_treeRootSelected && idx.isValid()) {
            ctx.addSeparator();
            ctx.addAction(loadToolbarIcon(QStringLiteral("rename"), 15), QStringLiteral("Renombrar…"), this, &MainWindow::onRenameSelectedTreeItem);
            ctx.addAction(loadToolbarIcon(QStringLiteral("trash"), 15), QStringLiteral("Eliminar…"), this, &MainWindow::onDeleteSelectedTreeItem);
        }
        ctx.exec(m_treeView->viewport()->mapToGlobal(pos));
    });
    nbLayout->addWidget(m_treeView, 1);
    const int idxTabNb = m_sidebarTabs->addTab(tabNotebooks, loadToolbarIcon(QStringLiteral("folder-root"), 14), QStringLiteral("Materias"));
    m_sidebarTabs->setTabToolTip(idxTabNb, QStringLiteral("Explorar carpetas de materias y cuadernos"));

    // Tab 2: Page Thumbnails & Background.
    auto* tabPages = new QWidget(m_sidebarTabs);
    auto* pgLayout = new QVBoxLayout(tabPages);
    pgLayout->setContentsMargins(7, 7, 7, 7);
    pgLayout->setSpacing(6);

    auto* rowBg = new QHBoxLayout();
    rowBg->setSpacing(5);
    auto* lblBg = new QLabel(QStringLiteral("Fondo:"), tabPages);
    lblBg->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 11px; font-weight: 600;"));
    rowBg->addWidget(lblBg);
    m_cmbBg = new QComboBox(tabPages);
    m_cmbBg->addItem(QStringLiteral("Carta Blanca"), static_cast<int>(BackgroundKind::Blank));
    m_cmbBg->addItem(QStringLiteral("Carta Cuadriculada"), static_cast<int>(BackgroundKind::Grid));
    m_cmbBg->addItem(QStringLiteral("Carta Rayada"), static_cast<int>(BackgroundKind::Ruled));
    m_cmbBg->addItem(QStringLiteral("Carta Isométrica"), static_cast<int>(BackgroundKind::Isometric));
    connect(m_cmbBg, qOverload<int>(&QComboBox::currentIndexChanged), this, &MainWindow::onChangePageBackground);
    rowBg->addWidget(m_cmbBg, 1);
    pgLayout->addLayout(rowBg);

    auto* rowPgBtns = new QHBoxLayout();
    rowPgBtns->setSpacing(4);
    auto* btnAddPg = new QToolButton(tabPages);
    btnAddPg->setObjectName(QStringLiteral("btnInsertPageSide"));
    btnAddPg->setIcon(loadToolbarIcon(QStringLiteral("page-add"), 15));
    btnAddPg->setIconSize(QSize(15, 15));
    btnAddPg->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnAddPg->setText(QStringLiteral("Insertar"));
    btnAddPg->setToolTip(QStringLiteral("Insertar nueva hoja después de la actual (usa ▾ para elegir Antes / Después / Final)"));
    btnAddPg->setPopupMode(QToolButton::MenuButtonPopup);
    btnAddPg->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* mSideAdd = new QMenu(btnAddPg);
    mSideAdd->addAction(QStringLiteral("Insertar hoja antes de la actual"), this, &MainWindow::onAddPageBefore);
    mSideAdd->addAction(QStringLiteral("Insertar hoja después de la actual"), this, &MainWindow::onAddPageAfter);
    mSideAdd->addSeparator();
    mSideAdd->addAction(QStringLiteral("Añadir hoja al final"), this, &MainWindow::onAddPage);
    btnAddPg->setMenu(mSideAdd);
    installStylusSafeMenuButton(btnAddPg);
    connect(btnAddPg, &QToolButton::clicked, this, &MainWindow::onAddPageAfter);

    auto* btnDelPg = new QPushButton(loadToolbarIcon(QStringLiteral("page-remove"), 15), QStringLiteral("Eliminar"), tabPages);
    btnDelPg->setObjectName(QStringLiteral("btnDeletePageSide"));
    btnDelPg->setIconSize(QSize(15, 15));
    connect(btnDelPg, &QPushButton::clicked, this, &MainWindow::onDeletePage);
    rowPgBtns->addWidget(btnAddPg, 1);
    rowPgBtns->addWidget(btnDelPg, 1);
    pgLayout->addLayout(rowPgBtns);

    auto* rowPgMove = new QHBoxLayout();
    rowPgMove->setSpacing(4);
    m_btnMovePageUp = new QPushButton(QStringLiteral("↑ Subir"), tabPages);
    m_btnMovePageUp->setObjectName(QStringLiteral("btnMovePageUp"));
    m_btnMovePageUp->setToolTip(QStringLiteral("Mover la hoja actual una posición antes en el cuaderno"));
    m_btnMovePageDown = new QPushButton(QStringLiteral("↓ Bajar"), tabPages);
    m_btnMovePageDown->setObjectName(QStringLiteral("btnMovePageDown"));
    m_btnMovePageDown->setToolTip(QStringLiteral("Mover la hoja actual una posición después en el cuaderno"));
    connect(m_btnMovePageUp, &QPushButton::clicked, this, &MainWindow::onMovePageUp);
    connect(m_btnMovePageDown, &QPushButton::clicked, this, &MainWindow::onMovePageDown);
    rowPgMove->addWidget(m_btnMovePageUp, 1);
    rowPgMove->addWidget(m_btnMovePageDown, 1);
    pgLayout->addLayout(rowPgMove);

    m_thumbList = new PageThumbnailListWidget(tabPages, [this](int fromIdx, int toIdx) {
        movePage(fromIdx, toIdx);
    });
    m_thumbList->setObjectName(QStringLiteral("pageThumbnailList"));
    m_thumbList->setIconSize(QSize(130, 168));
    m_thumbList->setViewMode(QListView::IconMode);
    m_thumbList->setResizeMode(QListView::Adjust);
    m_thumbList->setSpacing(8);
    m_thumbList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_thumbList->setToolTip(QStringLiteral("Arrastra una hoja para reordenarla o haz clic derecho para insertar en medio"));
    connect(m_thumbList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const int idx = item->data(Qt::UserRole).toInt();
        m_canvas->jumpToPage(idx);
    });
    connect(m_thumbList, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        Notebook* nb = currentNotebookPtr();
        if (!nb) return;
        QListWidgetItem* item = m_thumbList->itemAt(pos);
        const int targetIdx = item ? item->data(Qt::UserRole).toInt() : m_canvas->currentPageIndex();
        const int count = nb->pages.size();
        QMenu ctx(m_thumbList);
        ctx.addAction(loadToolbarIcon(QStringLiteral("page-add"), 14),
                      QStringLiteral("Insertar hoja antes de Pág %1").arg(targetIdx + 1),
                      this, [this, targetIdx]() { insertPageAt(targetIdx); });
        ctx.addAction(loadToolbarIcon(QStringLiteral("page-add"), 14),
                      QStringLiteral("Insertar hoja después de Pág %1").arg(targetIdx + 1),
                      this, [this, targetIdx]() { insertPageAt(targetIdx + 1); });
        ctx.addAction(loadToolbarIcon(QStringLiteral("page-add"), 14),
                      QStringLiteral("Añadir hoja al final"),
                      this, &MainWindow::onAddPage);
        ctx.addSeparator();
        auto* actUp = ctx.addAction(QStringLiteral("↑ Mover arriba"), this, [this, targetIdx]() {
            movePage(targetIdx, targetIdx - 1);
        });
        actUp->setEnabled(targetIdx > 0);
        auto* actDn = ctx.addAction(QStringLiteral("↓ Mover abajo"), this, [this, targetIdx]() {
            movePage(targetIdx, targetIdx + 1);
        });
        actDn->setEnabled(targetIdx < count - 1);
        ctx.addSeparator();
        auto* actDel = ctx.addAction(loadToolbarIcon(QStringLiteral("page-remove"), 14),
                                     QStringLiteral("Eliminar Pág %1").arg(targetIdx + 1),
                                     this, [this, targetIdx]() { deletePageAt(targetIdx); });
        actDel->setEnabled(count > 1);
        ctx.exec(m_thumbList->viewport()->mapToGlobal(pos));
    });
    pgLayout->addWidget(m_thumbList, 1);
    const int idxTabPg = m_sidebarTabs->addTab(tabPages, loadToolbarIcon(QStringLiteral("pages-tab"), 14), QStringLiteral("Páginas"));
    m_sidebarTabs->setTabToolTip(idxTabPg, QStringLiteral("Ver miniaturas y cambiar el fondo de cada hoja"));

    // Tab 3: Full-text Search + Bookmarks & Tags (concise tab label ensures all 3 tabs fit without scrolling!).
    auto* tabSearch = new QWidget(m_sidebarTabs);
    m_tabSearch = tabSearch;
    auto* sLayout = new QVBoxLayout(tabSearch);
    sLayout->setContentsMargins(7, 7, 7, 7);
    sLayout->setSpacing(6);

    auto* lblSearchHdr = new QLabel(QStringLiteral("Buscar apuntes o fórmulas"), tabSearch);
    lblSearchHdr->setStyleSheet(QStringLiteral("color: #dbeafe; font-size: 11px; font-weight: 700;"));
    sLayout->addWidget(lblSearchHdr);

    auto* rowSearch = new QHBoxLayout();
    rowSearch->setSpacing(4);
    m_editSearch = new QLineEdit(tabSearch);
    m_editSearch->setObjectName(QStringLiteral("editNotebookSearch"));
    m_editSearch->setClearButtonEnabled(true);
    m_editSearch->setPlaceholderText(QStringLiteral("Ej: vector, ángulo, #parcial…"));
    m_searchDebounceTimer.setSingleShot(true);
    m_searchDebounceTimer.setInterval(180);
    connect(&m_searchDebounceTimer, &QTimer::timeout, this, &MainWindow::onRunSearch);
    connect(m_editSearch, &QLineEdit::textChanged, this, [this]() {
        m_searchDebounceTimer.start();
    });
    connect(m_editSearch, &QLineEdit::returnPressed, this, &MainWindow::onRunSearch);
    auto* btnSearch = new QToolButton(tabSearch);
    btnSearch->setObjectName(QStringLiteral("btnRunSearch"));
    btnSearch->setIcon(loadToolbarIcon(QStringLiteral("search"), 15));
    btnSearch->setIconSize(QSize(15, 15));
    btnSearch->setFixedSize(28, 26);
    btnSearch->setToolTip(QStringLiteral("Ejecutar búsqueda ahora"));
    connect(btnSearch, &QToolButton::clicked, this, &MainWindow::onRunSearch);
    rowSearch->addWidget(m_editSearch, 1);
    rowSearch->addWidget(btnSearch);
    sLayout->addLayout(rowSearch);

    m_chkSearchCurrentOnly = new QCheckBox(QStringLiteral("Solo en este cuaderno"), tabSearch);
    m_chkSearchCurrentOnly->setObjectName(QStringLiteral("chkSearchCurrentOnly"));
    connect(m_chkSearchCurrentOnly, &QCheckBox::toggled, this, &MainWindow::onRunSearch);
    sLayout->addWidget(m_chkSearchCurrentOnly);

    m_lblSearchStatus = new QLabel(QStringLiteral("Escribe para buscar en tus apuntes."), tabSearch);
    m_lblSearchStatus->setObjectName(QStringLiteral("lblSearchStatus"));
    m_lblSearchStatus->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10px;"));
    sLayout->addWidget(m_lblSearchStatus);

    m_searchResults = new QListWidget(tabSearch);
    m_searchResults->setObjectName(QStringLiteral("listSearchResults"));
    m_searchResults->setWordWrap(true);
    connect(m_searchResults, &QListWidget::itemClicked, this, &MainWindow::navigateToSearchMatch);
    connect(m_searchResults, &QListWidget::itemActivated, this, &MainWindow::navigateToSearchMatch);
    sLayout->addWidget(m_searchResults, 1);

    auto* marksCard = new QFrame(tabSearch);
    marksCard->setStyleSheet(QStringLiteral(
        "QFrame { background: #182030; border: 1px solid #28354c; border-radius: 7px; }"
        "QLabel, QCheckBox { border: none; background: transparent; }"));
    auto* marksLay = new QVBoxLayout(marksCard);
    marksLay->setContentsMargins(8, 7, 8, 8);
    marksLay->setSpacing(5);

    auto* marksHdr = new QHBoxLayout();
    marksHdr->setSpacing(4);
    auto* bmIcon = new QLabel(marksCard);
    bmIcon->setPixmap(loadToolbarIcon(QStringLiteral("bookmark"), 14).pixmap(14, 14));
    bmIcon->setFixedSize(15, 15);
    auto* lblMarks = new QLabel(QStringLiteral("Marcas y etiquetas"), marksCard);
    lblMarks->setStyleSheet(QStringLiteral("color: #fde68a; font-size: 11px; font-weight: 700;"));
    marksHdr->addWidget(bmIcon);
    marksHdr->addWidget(lblMarks, 1);
    marksLay->addLayout(marksHdr);

    m_chkBookmarked = new QCheckBox(QStringLiteral("Marcar esta página"), marksCard);
    marksLay->addWidget(m_chkBookmarked);

    m_editBookmarkTitle = new QLineEdit(marksCard);
    m_editBookmarkTitle->setPlaceholderText(QStringLiteral("Título (ej. Teorema Stokes)"));
    marksLay->addWidget(m_editBookmarkTitle);

    m_editPageTags = new QLineEdit(marksCard);
    m_editPageTags->setPlaceholderText(QStringLiteral("Etiquetas: #parcial, #formula"));
    marksLay->addWidget(m_editPageTags);

    auto* btnSaveMarks = new QPushButton(loadToolbarIcon(QStringLiteral("bookmark"), 14), QStringLiteral("Guardar marca"), marksCard);
    btnSaveMarks->setIconSize(QSize(14, 14));
    btnSaveMarks->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e3a8a; color: #eff6ff; border: 1px solid #3b82f6; border-radius: 5px; padding: 4px 8px; }"
        "QPushButton:hover { background: #2563eb; border-color: #93c5fd; }"));
    connect(btnSaveMarks, &QPushButton::clicked, this, &MainWindow::onUpdateCurrentBookmark);
    marksLay->addWidget(btnSaveMarks);
    sLayout->addWidget(marksCard);

    const int idxTabSrch = m_sidebarTabs->addTab(tabSearch, loadToolbarIcon(QStringLiteral("search"), 14), QStringLiteral("Buscar"));
    m_sidebarTabs->setTabToolTip(idxTabSrch, QStringLiteral("Buscar palabras, frases, fórmulas, marcadores y etiquetas (Ctrl+F)"));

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

void MainWindow::showFooterMessage(const QString& msg, int timeoutMs) {
    if (!m_lblStatusPill) {
        return;
    }
    const QString clean = msg.simplified();
    if (clean.isEmpty()) {
        m_statusClearTimer.stop();
        m_lblStatusPill->clear();
        m_lblStatusPill->setVisible(false);
        return;
    }
    const QString elided = m_lblStatusPill->fontMetrics().elidedText(clean, Qt::ElideRight, 245);
    m_lblStatusPill->setText(elided);
    m_lblStatusPill->setToolTip(clean);
    m_lblStatusPill->setVisible(true);
    if (timeoutMs > 0) {
        m_statusClearTimer.start(timeoutMs);
    } else {
        m_statusClearTimer.stop();
    }
}

MainWindow::OpenNotebookTab* MainWindow::activeTab() {
    if (m_activeTab < 0 || m_activeTab >= m_tabs.size()) {
        return nullptr;
    }
    return &m_tabs[m_activeTab];
}

const MainWindow::OpenNotebookTab* MainWindow::activeTab() const {
    if (m_activeTab < 0 || m_activeTab >= m_tabs.size()) {
        return nullptr;
    }
    return &m_tabs[m_activeTab];
}

Notebook* MainWindow::currentNotebookPtr() {
    if (m_canvas && m_canvas->notebook()) {
        return m_canvas->notebook();
    }
    if (auto* tab = activeTab()) {
        return tab->notebook.get();
    }
    return nullptr;
}

const Notebook* MainWindow::currentNotebookPtr() const {
    if (m_canvas && m_canvas->notebook()) {
        return m_canvas->notebook();
    }
    if (const auto* tab = activeTab()) {
        return tab->notebook.get();
    }
    return nullptr;
}

int MainWindow::findTabByPath(const QString& path) const {
    const QString target = normalizeTabPath(path);
    if (target.isEmpty()) {
        return -1;
    }
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (normalizeTabPath(m_tabs[i].filePath) == target) {
            return i;
        }
    }
    return -1;
}

QString MainWindow::formatTabTitle(int index) const {
    if (index < 0 || index >= m_tabs.size()) {
        return {};
    }
    const OpenNotebookTab& tab = m_tabs[index];
    if (tab.isLauncher) {
        return QStringLiteral("Nueva pestaña");
    }
    QString title = (tab.notebook && !tab.notebook->title.trimmed().isEmpty())
                        ? tab.notebook->title.trimmed()
                        : QFileInfo(tab.filePath).completeBaseName();
    if (title.isEmpty()) {
        title = QStringLiteral("Cuaderno");
    }
    // Disambiguate with parent subject folder if another open tab has the same title.
    bool duplicateTitle = false;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (i == index || m_tabs[i].isLauncher) {
            continue;
        }
        const QString other = (m_tabs[i].notebook && !m_tabs[i].notebook->title.trimmed().isEmpty())
                                  ? m_tabs[i].notebook->title.trimmed()
                                  : QFileInfo(m_tabs[i].filePath).completeBaseName();
        if (other.compare(title, Qt::CaseInsensitive) == 0) {
            duplicateTitle = true;
            break;
        }
    }
    if (duplicateTitle && !tab.filePath.isEmpty()) {
        const QString folder = QFileInfo(QFileInfo(tab.filePath).absolutePath()).fileName();
        if (!folder.isEmpty()) {
            title += QStringLiteral(" · %1").arg(folder);
        }
    }
    if (tab.dirty) {
        title += QStringLiteral(" *");
    }
    return title;
}

QString MainWindow::formatTabTooltip(int index) const {
    if (index < 0 || index >= m_tabs.size()) {
        return {};
    }
    const OpenNotebookTab& tab = m_tabs[index];
    if (tab.isLauncher) {
        return QStringLiteral("Nueva pestaña: elige un cuaderno existente o crea uno nuevo");
    }
    const int pages = tab.notebook ? static_cast<int>(tab.notebook->pages.size()) : 0;
    const QString pathStr = tab.filePath.isEmpty() ? QStringLiteral("Sin guardar") : tab.filePath;
    QString builderNote;
    switch (tab.builderState.mode) {
    case BuilderMode::Formula: builderNote = QStringLiteral(" · Borrador: Fórmulas"); break;
    case BuilderMode::Text:    builderNote = QStringLiteral(" · Borrador: Texto"); break;
    case BuilderMode::Plane:   builderNote = QStringLiteral(" · Borrador: Planos"); break;
    case BuilderMode::Table:   builderNote = QStringLiteral(" · Borrador: Tablas"); break;
    case BuilderMode::None:    break;
    }
    return QStringLiteral("%1\n%2 página(s)%3%4")
        .arg(pathStr)
        .arg(pages)
        .arg(tab.dirty ? QStringLiteral(" · Cambios sin guardar") : QString())
        .arg(builderNote);
}

void MainWindow::syncTabBarSizing() {
    if (!m_tabBar || !m_btnNewTab) {
        return;
    }
    const int hostW = m_bottomTabHost ? m_bottomTabHost->width() : 0;
    const int avail = (hostW > 80) ? std::max(100, hostW - m_btnNewTab->width() - 16) : 720;
    const int wanted = std::max(96, m_tabBar->sizeHint().width() + 16);
    m_tabBar->setFixedWidth(std::min(wanted, avail));
    m_tabBar->setFixedHeight(28);
    m_tabBar->updateGeometry();
}

void MainWindow::updateTabPresentation(int index) {
    if (m_tabBar && index >= 0 && index < m_tabs.size() && index < m_tabBar->count()) {
        const QString text = formatTabTitle(index);
        if (m_tabBar->tabText(index) != text) {
            m_tabBar->setTabText(index, text);
        }
        const OpenNotebookTab& tab = m_tabs[index];
        const QString iconStem = tab.isLauncher
                                     ? QStringLiteral("notebook-launcher")
                                     : (tab.dirty
                                            ? QStringLiteral("notebook-tab-dirty")
                                            : (index == m_activeTab ? QStringLiteral("notebook-tab-active")
                                                                    : QStringLiteral("notebook-tab")));
        m_tabBar->setTabIcon(index, loadToolbarIcon(iconStem, 13));
        m_tabBar->setTabToolTip(index, formatTabTooltip(index));
    }
    if (index == m_activeTab) {
        updateWindowTitle();
    }
}

void MainWindow::updateAllTabPresentations() {
    for (int i = 0; i < m_tabs.size(); ++i) {
        updateTabPresentation(i);
    }
    syncTabBarSizing();
}

void MainWindow::updateTabClosableState() {
    if (m_tabBar) {
        m_tabBar->setTabsClosable(m_tabs.size() > 1);
    }
}

void MainWindow::captureActiveTabViewState() {
    if (!m_canvas) {
        return;
    }
    if (auto* tab = activeTab()) {
        tab->viewState = m_canvas->captureViewState();
    }
}

void MainWindow::saveSessionTabs() {
    if (!m_sessionPersistenceEnabled) {
        return;
    }
    QSettings settings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    QStringList paths;
    int savedActiveIdx = 0;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (!m_tabs[i].filePath.isEmpty()) {
            if (i == m_activeTab) {
                savedActiveIdx = static_cast<int>(paths.size());
            }
            paths.push_back(m_tabs[i].filePath);
        }
    }
    settings.setValue(QStringLiteral("openTabs"), paths);
    settings.setValue(QStringLiteral("activeTabIndex"), savedActiveIdx);
    if (const auto* tab = activeTab()) {
        if (!tab->filePath.isEmpty()) {
            settings.setValue(QStringLiteral("lastFile"), tab->filePath);
        }
    }
}

void MainWindow::setupNewTabHub() {
    m_newTabHub = new QWidget(m_centralStack);
    m_newTabHub->setObjectName(QStringLiteral("newTabLauncherPage"));
    m_newTabHub->setStyleSheet(QStringLiteral("QWidget#newTabLauncherPage { background: #1e222b; color: #f1f5f9; }"));

    auto* outer = new QVBoxLayout(m_newTabHub);
    outer->setContentsMargins(24, 22, 24, 22);
    outer->setAlignment(Qt::AlignHCenter);

    auto* card = new QFrame(m_newTabHub);
    card->setObjectName(QStringLiteral("hubCard"));
    card->setMaximumWidth(820);
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    card->setStyleSheet(QStringLiteral(
        "QFrame#hubCard { background: #171b24; border: 1px solid #2e3646; border-radius: 10px; }"));
    auto* cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(20, 18, 20, 16);
    cardLay->setSpacing(12);

    auto* lblHead = new QLabel(QStringLiteral("Nueva pestaña — Elige o crea un cuaderno"), card);
    lblHead->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: #f8fafc; border: none;"));
    cardLay->addWidget(lblHead);

    auto* lblSub = new QLabel(
        QStringLiteral("Selecciona cualquiera de tus cuadernos para abrirlo aquí o crea uno nuevo cuando quieras. Puedes cambiar entre pestañas abajo."),
        card);
    lblSub->setWordWrap(true);
    lblSub->setStyleSheet(QStringLiteral("font-size: 12px; color: #94a3b8; border: none;"));
    cardLay->addWidget(lblSub);

    auto* actionsRow = new QHBoxLayout();
    actionsRow->setSpacing(8);
    const QString hubActionCss = QStringLiteral(
        "QPushButton { background: #232c3d; color: #e2e8f0; border: 1px solid #3a4861; "
        "border-radius: 6px; padding: 7px 13px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background: #2d394f; border-color: #60a5fa; color: #ffffff; }");

    auto* btnNewNb = new QPushButton(QStringLiteral("＋ Crear nuevo cuaderno..."), card);
    btnNewNb->setObjectName(QStringLiteral("btnHubNewNotebook"));
    btnNewNb->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1f4f9c; color: #ffffff; border: 1px solid #4c8dff; "
        "border-radius: 6px; padding: 7px 14px; font-size: 12px; font-weight: bold; }"
        "QPushButton:hover { background: #2961bd; }"));
    connect(btnNewNb, &QPushButton::clicked, this, &MainWindow::onNewNotebook);

    auto* btnOpenFile = new QPushButton(loadToolbarIcon(QStringLiteral("folder-open"), 15), QStringLiteral("Abrir otro archivo (.jdnote)..."), card);
    btnOpenFile->setObjectName(QStringLiteral("btnHubOpenFile"));
    btnOpenFile->setStyleSheet(hubActionCss);
    connect(btnOpenFile, &QPushButton::clicked, this, &MainWindow::onOpenNotebookDialog);

    auto* btnNewSubj = new QPushButton(loadToolbarIcon(QStringLiteral("folder-add"), 15), QStringLiteral("Nueva materia"), card);
    btnNewSubj->setObjectName(QStringLiteral("btnHubNewSubject"));
    btnNewSubj->setStyleSheet(hubActionCss);
    connect(btnNewSubj, &QPushButton::clicked, this, [this]() {
        onNewSubject();
        rebuildNewTabLauncherList();
    });

    actionsRow->addWidget(btnNewNb);
    actionsRow->addWidget(btnOpenFile);
    actionsRow->addWidget(btnNewSubj);
    actionsRow->addStretch(1);
    cardLay->addLayout(actionsRow);

    m_editHubFilter = new QLineEdit(card);
    m_editHubFilter->setObjectName(QStringLiteral("editHubFilter"));
    m_editHubFilter->setPlaceholderText(QStringLiteral("Buscar cuaderno o materia..."));
    m_editHubFilter->setClearButtonEnabled(true);
    m_editHubFilter->setStyleSheet(QStringLiteral(
        "QLineEdit { background: #10141c; color: #f1f5f9; border: 1px solid #323c4e; "
        "border-radius: 6px; padding: 6px 10px; font-size: 12px; }"
        "QLineEdit:focus { border-color: #4c8dff; }"));
    connect(m_editHubFilter, &QLineEdit::textChanged, this, [this](const QString&) {
        rebuildNewTabLauncherList();
    });
    cardLay->addWidget(m_editHubFilter);

    auto* scroll = new QScrollArea(card);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    m_hubListContainer = new QWidget(scroll);
    scroll->setWidget(m_hubListContainer);
    cardLay->addWidget(scroll, 1);

    outer->addWidget(card, 1);
}

void MainWindow::rebuildNewTabLauncherList() {
    if (!m_hubListContainer) {
        return;
    }
    delete m_hubListContainer->layout();
    for (QObject* ch : m_hubListContainer->children()) {
        if (auto* w = qobject_cast<QWidget*>(ch)) {
            w->deleteLater();
        }
    }

    auto* listLay = new QVBoxLayout(m_hubListContainer);
    listLay->setContentsMargins(0, 2, 4, 4);
    listLay->setSpacing(10);

    const QString needle = m_editHubFilter ? m_editHubFilter->text().trimmed().toLower() : QString();

    struct Entry {
        QString filePath;
        QString displayName;
        QString folderRel;
        bool alreadyOpen = false;
    };
    QMap<QString, QVector<Entry>> grouped;

    if (!m_workspaceDir.isEmpty()) {
        QDirIterator it(m_workspaceDir,
                        {QStringLiteral("*.jdnote"), QStringLiteral("*.tnota")},
                        QDir::Files,
                        QDirIterator::Subdirectories);
        const QDir rootDir(m_workspaceDir);
        while (it.hasNext()) {
            const QString fp = it.next();
            const QFileInfo fi(fp);
            QString relFolder = rootDir.relativeFilePath(fi.absolutePath());
            if (relFolder == QStringLiteral(".") || relFolder.isEmpty()) {
                relFolder = QStringLiteral("Raíz");
            }
            const QString base = fi.completeBaseName();
            if (!needle.isEmpty() &&
                !base.toLower().contains(needle) &&
                !relFolder.toLower().contains(needle)) {
                continue;
            }
            grouped[relFolder].push_back({fp, base, relFolder, findTabByPath(fp) >= 0});
        }
    }

    if (grouped.isEmpty()) {
        auto* emptyLbl = new QLabel(
            needle.isEmpty() ? QStringLiteral("No hay cuadernos todavía en tu carpeta de materias. Crea uno arriba con «＋ Crear nuevo cuaderno...».")
                             : QStringLiteral("Ningún cuaderno coincide con «%1».").arg(needle),
            m_hubListContainer);
        emptyLbl->setWordWrap(true);
        emptyLbl->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 12px; padding: 14px;"));
        listLay->addWidget(emptyLbl);
        listLay->addStretch(1);
        return;
    }

    const QString itemCss = QStringLiteral(
        "QPushButton { background: #1f2634; color: #e2e8f0; border: 1px solid #303a4d; "
        "border-radius: 6px; padding: 6px 10px; text-align: left; font-size: 12px; }"
        "QPushButton:hover { background: #283449; border-color: #60a5fa; color: #ffffff; }");

    for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
        auto* grpHdr = new QHBoxLayout();
        grpHdr->setSpacing(5);
        auto* grpIco = new QLabel(m_hubListContainer);
        grpIco->setPixmap(loadToolbarIcon(QStringLiteral("folder-root"), 14).pixmap(14, 14));
        grpIco->setFixedSize(15, 15);
        auto* lblGrp = new QLabel(it.key(), m_hubListContainer);
        lblGrp->setStyleSheet(QStringLiteral("font-size: 11.5px; font-weight: bold; color: #93c5fd;"));
        grpHdr->addWidget(grpIco);
        grpHdr->addWidget(lblGrp, 1);
        listLay->addLayout(grpHdr);

        auto* grid = new QGridLayout();
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(6);
        for (int c = 0; c < 3; ++c) {
            grid->setColumnStretch(c, 1);
        }
        auto sorted = it.value();
        std::sort(sorted.begin(), sorted.end(), [](const Entry& a, const Entry& b) {
            return a.displayName.compare(b.displayName, Qt::CaseInsensitive) < 0;
        });
        int col = 0;
        int row = 0;
        for (const Entry& e : sorted) {
            const QString label = e.alreadyOpen
                                      ? QStringLiteral("%1  (Abierto)").arg(e.displayName)
                                      : e.displayName;
            auto* b = new QPushButton(label, m_hubListContainer);
            b->setObjectName(QStringLiteral("hubOpenFile_") + e.displayName);
            b->setToolTip(e.filePath);
            b->setCursor(Qt::PointingHandCursor);
            b->setMinimumSize(0, 30);
            b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            b->setStyleSheet(itemCss);
            const QString targetPath = e.filePath;
            connect(b, &QPushButton::clicked, this, [this, targetPath]() {
                openNotebookFile(targetPath);
            });
            grid->addWidget(b, row, col);
            if (++col >= 3) {
                col = 0;
                ++row;
            }
        }
        listLay->addLayout(grid);
    }
    listLay->addStretch(1);
}

void MainWindow::openNewLauncherTab() {
    OpenNotebookTab tab;
    tab.isLauncher = true;
    tab.undoStack = std::make_shared<QUndoStack>(nullptr);
    if (m_undoGroup && tab.undoStack) {
        m_undoGroup->addStack(tab.undoStack.get());
    }

    const int newIdx = static_cast<int>(m_tabs.size());
    m_tabs.push_back(std::move(tab));
    if (m_tabBar) {
        const QSignalBlocker blocker(m_tabBar);
        m_tabBar->addTab(formatTabTitle(newIdx));
    }
    updateTabClosableState();
    updateAllTabPresentations();
    switchToTab(newIdx);
}

int MainWindow::addOrFocusTab(const QString& path, std::shared_ptr<Notebook> notebook, bool activate) {
    if (!path.isEmpty()) {
        const int existing = findTabByPath(path);
        if (existing >= 0) {
            const int prevIdx = m_activeTab;
            const bool prevWasLauncher = (prevIdx >= 0 && prevIdx < m_tabs.size() &&
                                          m_tabs[prevIdx].isLauncher && prevIdx != existing);
            if (activate) {
                switchToTab(existing);
                if (prevWasLauncher && m_tabs.size() > 1) {
                    const int adjustedLauncher = (prevIdx < existing || prevIdx < m_tabs.size()) ? prevIdx : -1;
                    if (adjustedLauncher >= 0 && adjustedLauncher < m_tabs.size() && m_tabs[adjustedLauncher].isLauncher) {
                        closeTab(adjustedLauncher);
                    }
                }
            }
            return findTabByPath(path);
        }
    }

    // If current tab is a blank 'Nueva pestaña' launcher, fill that tab in place instead of adding an extra tab.
    if (activate) {
        if (auto* cur = activeTab()) {
            if (cur->isLauncher) {
                cur->isLauncher = false;
                cur->filePath = path;
                cur->notebook = std::move(notebook);
                cur->dirty = false;
                cur->thumbsValid = false;
                cur->cachedThumbnails.clear();
                cur->viewState = CanvasWidget::NotebookViewState{};
                cur->viewState.zoomMode = CanvasWidget::ZoomMode::FitWidth;
                cur->viewState.zoom = m_canvas ? m_canvas->zoom() : 1.05;
                if (cur->undoStack) {
                    cur->undoStack->clear();
                }
                const int curIdx = m_activeTab;
                m_activeTab = -1;  // force full re-activation onto canvas stack
                switchToTab(curIdx);
                if (m_canvas) {
                    m_canvas->scrollToNotebookEnd();
                }
                updateTabClosableState();
                return curIdx;
            }
        }
    }

    OpenNotebookTab tab;
    tab.filePath = path;
    tab.notebook = std::move(notebook);
    tab.undoStack = std::make_shared<QUndoStack>(nullptr);
    tab.viewState.zoomMode = CanvasWidget::ZoomMode::FitWidth;
    tab.viewState.zoom = m_canvas ? m_canvas->zoom() : 1.05;
    tab.dirty = false;
    tab.isLauncher = false;
    tab.openAtEndPending = true;

    if (m_undoGroup && tab.undoStack) {
        m_undoGroup->addStack(tab.undoStack.get());
    }

    const int newIdx = static_cast<int>(m_tabs.size());
    m_tabs.push_back(std::move(tab));
    if (m_tabBar) {
        const QSignalBlocker blocker(m_tabBar);
        m_tabBar->addTab(formatTabTitle(newIdx));
    }
    updateTabClosableState();
    updateAllTabPresentations();

    if (activate) {
        switchToTab(newIdx);
        if (m_canvas) {
            m_canvas->scrollToNotebookEnd();
            // Re-apply once layout/viewport settles on cold startup maximize.
            QPointer<CanvasWidget> cPtr(m_canvas);
            QTimer::singleShot(0, this, [cPtr]() {
                if (cPtr) {
                    cPtr->scrollToNotebookEnd();
                }
            });
        }
    }
    return newIdx;
}

void MainWindow::switchToTab(int index) {
    if (index < 0 || index >= m_tabs.size() || !m_canvas) {
        return;
    }
    if (m_switchingTabs) {
        return;
    }
    const OpenNotebookTab& targetTab = m_tabs[index];
    if (index == m_activeTab &&
        ((targetTab.isLauncher && m_centralStack && m_centralStack->currentWidget() == m_newTabHub) ||
         (!targetTab.isLauncher && m_centralStack && m_centralStack->currentWidget() == m_scrollArea &&
          m_canvas->notebook() == targetTab.notebook.get()))) {
        if (m_tabBar && m_tabBar->currentIndex() != index) {
            const QSignalBlocker blocker(m_tabBar);
            m_tabBar->setCurrentIndex(index);
        }
        return;
    }

    m_switchingTabs = true;
    ++m_tabSwitchEpoch;
    m_thumbRefreshTimer.stop();
    const bool hadBuilderUi = (m_builderDockContainer && m_builderDockContainer->isVisible()) ||
                              (m_builderDrawer && m_builderDrawer->isVisible());
    if (m_activeTab >= 0 && m_activeTab < m_tabs.size() && m_activeTab != index && !m_tabs[m_activeTab].isLauncher) {
        m_canvas->flushPendingEdits();
        // Capture exact scroll/viewport anchor BEFORE hiding builder dock/drawer so viewport size matches.
        captureActiveTabViewState();
        captureActiveTabBuilderState(m_tabs[m_activeTab]);
        if (m_tabs[m_activeTab].dirty && !m_tabs[m_activeTab].filePath.isEmpty()) {
            saveTab(m_activeTab, false, false);
        }
    } else if (m_builderMode != BuilderMode::None) {
        // Hide current overlay/dock cleanly without mutating the target tab's saved draft.
        m_builderMode = BuilderMode::None;
        clearBuilderReplaceIds();
        m_builderStagedPieces.clear();
        syncBuilderSnippetRouting();
        closeBuilderDrawer();
        if (m_builderDockContainer) m_builderDockContainer->setVisible(false);
        m_canvas->clearBuilderOverlay();
    }

    m_activeTab = index;
    OpenNotebookTab& nextTab = m_tabs[index];
    if (m_tabBar && m_tabBar->currentIndex() != index) {
        const QSignalBlocker blocker(m_tabBar);
        m_tabBar->setCurrentIndex(index);
    }
    if (nextTab.undoStack) {
        nextTab.undoStack->setActive(true);
    }

    if (nextTab.isLauncher) {
        m_canvas->setNotebookSession(nullptr, nextTab.undoStack.get(), CanvasWidget::NotebookViewState{});
        rebuildNewTabLauncherList();
        if (m_centralStack && m_newTabHub) {
            m_centralStack->setCurrentWidget(m_newTabHub);
        }
    } else {
        if (m_centralStack && m_scrollArea) {
            m_centralStack->setCurrentWidget(m_scrollArea);
        }
        m_canvas->setNotebookSession(nextTab.notebook.get(), nextTab.undoStack.get(), nextTab.viewState);
        if (nextTab.openAtEndPending) {
            nextTab.openAtEndPending = false;
            m_canvas->scrollToNotebookEnd();
        }
        restoreActiveTabBuilderState(nextTab, hadBuilderUi);
        if (m_fsModel && m_treeView && !nextTab.filePath.isEmpty()) {
            const QModelIndex fileIdx = m_fsModel->index(nextTab.filePath);
            if (fileIdx.isValid()) {
                m_treeView->setCurrentIndex(fileIdx);
                m_treeView->scrollTo(fileIdx);
            }
        }
    }

    refreshThumbnails();
    syncPageInspector();
    updateAllTabPresentations();
    saveSessionTabs();
    m_switchingTabs = false;
}

void MainWindow::markActiveTabModified() {
    if (auto* tab = activeTab()) {
        tab->dirty = true;
        tab->thumbsValid = false;
        updateTabPresentation(m_activeTab);
    } else {
        updateWindowTitle();
    }
    m_thumbRefreshTimer.start();
    m_autosaveDebounceTimer.start();
}

void MainWindow::autosaveDirtyTabs(bool flushActive) {
    int savedCount = 0;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (!m_tabs[i].dirty || m_tabs[i].isLauncher || m_tabs[i].filePath.isEmpty()) {
            continue;
        }
        if (i == m_activeTab && !flushActive && m_canvas && m_canvas->hasActiveInputInProgress()) {
            m_autosaveDebounceTimer.start();
            continue;
        }
        if (saveTab(i, false, flushActive)) {
            ++savedCount;
        }
    }
    if (savedCount > 0) {
        showFooterMessage(QStringLiteral("Guardado automático"), 1800);
    }
}

bool MainWindow::saveTab(int index, bool showFeedback, bool flushActive) {
    if (index < 0 || index >= m_tabs.size()) {
        return false;
    }
    if (flushActive && index == m_activeTab && m_canvas) {
        m_canvas->flushPendingEdits();
    }
    OpenNotebookTab& tab = m_tabs[index];
    if (!tab.notebook) {
        return false;
    }
    if (tab.filePath.isEmpty()) {
        if (index != m_activeTab) {
            switchToTab(index);
        }
        onSaveNotebookAs();
        return !activeTab() ? false : !activeTab()->dirty;
    }
    QString err;
    if (NotebookIO::saveNotebook(tab.filePath, *tab.notebook, &err)) {
        tab.dirty = false;
        updateTabPresentation(index);
        if (showFeedback) {
            showFooterMessage(QStringLiteral("Guardado en %1").arg(QFileInfo(tab.filePath).fileName()), 2500);
        }
        return true;
    }
    QMessageBox::warning(this, QStringLiteral("Error al guardar"), err);
    return false;
}

bool MainWindow::closeTab(int index) {
    if (index < 0 || index >= m_tabs.size()) {
        return false;
    }
    if (m_tabs.size() <= 1) {
        showFooterMessage(QStringLiteral("Debe quedar al menos un cuaderno abierto."), 2500);
        return false;
    }
    if (m_tabs[index].dirty) {
        if (!saveTab(index, false, true)) {
            return false;
        }
    }

    const int nextActiveAfterSwitch = (index + 1 < m_tabs.size()) ? (index + 1) : (index - 1);
    if (index == m_activeTab) {
        switchToTab(nextActiveAfterSwitch);
    }

    if (m_undoGroup && m_tabs[index].undoStack) {
        m_undoGroup->removeStack(m_tabs[index].undoStack.get());
    }
    if (m_tabBar) {
        const QSignalBlocker blocker(m_tabBar);
        m_tabBar->removeTab(index);
    }
    m_tabs.removeAt(index);
    if (m_activeTab > index) {
        --m_activeTab;
    } else if (m_activeTab >= m_tabs.size()) {
        m_activeTab = static_cast<int>(m_tabs.size()) - 1;
    }
    if (m_tabBar && m_tabBar->currentIndex() != m_activeTab) {
        const QSignalBlocker blocker(m_tabBar);
        m_tabBar->setCurrentIndex(m_activeTab);
    }
    updateTabClosableState();
    updateAllTabPresentations();
    saveSessionTabs();
    return true;
}

void MainWindow::closeOtherTabs(int keepIndex) {
    if (keepIndex < 0 || keepIndex >= m_tabs.size() || m_tabs.size() <= 1) {
        return;
    }
    if (m_activeTab != keepIndex) {
        switchToTab(keepIndex);
    }
    for (int i = static_cast<int>(m_tabs.size()) - 1; i >= 0; --i) {
        if (i == m_activeTab) {
            continue;
        }
        if (!closeTab(i)) {
            break;
        }
    }
}

void MainWindow::onSaveAllNotebooks() {
    int saved = 0;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].dirty) {
            if (saveTab(i, false)) {
                ++saved;
            }
        }
    }
    showFooterMessage(
        saved > 0 ? QStringLiteral("Guardados %1 cuaderno(s).").arg(saved)
                  : QStringLiteral("Todos los cuadernos ya están al día."),
        2500);
}

void MainWindow::loadOrCreateInitialNotebook(const QString& initialFile) {
    QSettings settings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    if (!initialFile.isEmpty()) {
        if (openNotebookFile(initialFile)) {
            return;
        }
    } else {
        const QStringList savedTabs = settings.value(QStringLiteral("openTabs")).toStringList();
        const int savedActiveIdx = settings.value(QStringLiteral("activeTabIndex"), 0).toInt();
        for (const QString& path : savedTabs) {
            if (path.isEmpty() || !QFileInfo::exists(path)) {
                continue;
            }
            auto loaded = std::make_shared<Notebook>();
            QString err;
            if (NotebookIO::loadNotebook(path, *loaded, &err)) {
                addOrFocusTab(path, loaded, false);
            }
        }
        if (!m_tabs.isEmpty()) {
            const int targetIdx = std::clamp(savedActiveIdx, 0, static_cast<int>(m_tabs.size()) - 1);
            m_startupScrollToEndPending = true;
            switchToTab(targetIdx);
            return;
        }
    }

    const QString lastFile = settings.value(QStringLiteral("lastFile")).toString();
    if (!lastFile.isEmpty() && QFileInfo::exists(lastFile) && openNotebookFile(lastFile)) {
        return;
    }
    const QString starterPath = m_workspaceDir + QStringLiteral("/General/Apuntes_1.jdnote");
    if (QFileInfo::exists(starterPath) && openNotebookFile(starterPath)) {
        return;
    }

    auto starterNb = std::make_shared<Notebook>();
    starterNb->title = QStringLiteral("Apuntes 1");
    Page starter;
    starter.background = BackgroundKind::Blank;
    starterNb->pages = {starter};
    NotebookIO::saveNotebook(starterPath, *starterNb);
    addOrFocusTab(starterPath, starterNb, true);
}

bool MainWindow::openNotebookFile(const QString& path) {
    const int existing = findTabByPath(path);
    if (existing >= 0) {
        const int prevIdx = m_activeTab;
        const bool prevWasLauncher = (prevIdx >= 0 && prevIdx < m_tabs.size() &&
                                      m_tabs[prevIdx].isLauncher && prevIdx != existing);
        switchToTab(existing);
        if (prevWasLauncher && m_tabs.size() > 1) {
            const int launcherNow = findTabByPath(QString());
            Q_UNUSED(launcherNow);
            if (prevIdx >= 0 && prevIdx < m_tabs.size() && m_tabs[prevIdx].isLauncher) {
                closeTab(prevIdx);
            }
        }
        return true;
    }
    auto loaded = std::make_shared<Notebook>();
    QString err;
    if (!NotebookIO::loadNotebook(path, *loaded, &err)) {
        QMessageBox::warning(this, QStringLiteral("Error al abrir"), err);
        return false;
    }
    addOrFocusTab(path, loaded, true);
    showFooterMessage(QStringLiteral("Abierto en pestaña: %1").arg(QFileInfo(path).completeBaseName()), 2500);
    return true;
}

bool MainWindow::maybeSaveCurrent() {
    if (m_activeTab >= 0 && m_activeTab < m_tabs.size() && m_tabs[m_activeTab].dirty) {
        return saveTab(m_activeTab, false);
    }
    return true;
}

QString MainWindow::selectedTreePath() const {
    if (m_treeRootSelected || !m_treeView || !m_fsModel) {
        return m_workspaceDir;
    }
    const QModelIndex sel = m_treeView->currentIndex();
    if (!sel.isValid()) {
        return m_workspaceDir;
    }
    const QString p = m_fsModel->filePath(sel);
    return p.isEmpty() ? m_workspaceDir : QDir::cleanPath(p);
}

QString MainWindow::selectedTreeDirectory() const {
    const QString p = selectedTreePath();
    const QFileInfo fi(p);
    if (fi.isDir()) {
        return QDir::cleanPath(fi.absoluteFilePath());
    }
    if (fi.exists() || !fi.suffix().isEmpty()) {
        return QDir::cleanPath(fi.absolutePath());
    }
    return QDir::cleanPath(m_workspaceDir);
}

void MainWindow::selectTreeRoot() {
    m_treeRootSelected = true;
    if (m_treeView) {
        m_treeView->clearSelection();
        m_treeView->setCurrentIndex(QModelIndex());
    }
    syncTreeTargetLabel();
}

void MainWindow::syncTreeTargetLabel() {
    if (!m_btnTreeRoot) {
        return;
    }
    m_btnTreeRoot->blockSignals(true);
    m_btnTreeRoot->setChecked(m_treeRootSelected);
    m_btnTreeRoot->setText(QStringLiteral("%1 (Raíz)").arg(QFileInfo(m_workspaceDir).fileName()));
    m_btnTreeRoot->setToolTip(QStringLiteral("Crear en raíz: %1").arg(m_workspaceDir));
    m_btnTreeRoot->blockSignals(false);
}

bool MainWindow::renameTreePath(const QString& oldPath, const QString& newBaseName, QString* errorOut) {
    const QString cleanOld = QDir::cleanPath(QFileInfo(oldPath).absoluteFilePath());
    const QString cleanRoot = QDir::cleanPath(QFileInfo(m_workspaceDir).absoluteFilePath());
    if (cleanOld.isEmpty() || cleanOld == cleanRoot) {
        if (errorOut) *errorOut = QStringLiteral("No puedes renombrar la carpeta raíz.");
        return false;
    }
    const QString cleanName = newBaseName.trimmed();
    if (cleanName.isEmpty() || cleanName.contains(QLatin1Char('/')) || cleanName.contains(QLatin1Char('\\'))) {
        if (errorOut) *errorOut = QStringLiteral("Nombre inválido.");
        return false;
    }
    const QFileInfo fi(cleanOld);
    if (!fi.exists()) {
        if (errorOut) *errorOut = QStringLiteral("El elemento no existe.");
        return false;
    }
    QString finalName = cleanName;
    if (fi.isFile()) {
        const QString ext = fi.suffix();
        if (!ext.isEmpty() && !finalName.endsWith(QLatin1Char('.') + ext, Qt::CaseInsensitive)) {
            finalName += QLatin1Char('.') + ext;
        }
    }
    const QString newPath = QDir::cleanPath(fi.absolutePath() + QLatin1Char('/') + finalName);
    if (newPath == cleanOld) {
        return true;
    }
    if (QFileInfo::exists(newPath)) {
        if (errorOut) *errorOut = QStringLiteral("Ya existe un elemento llamado '%1'.").arg(finalName);
        return false;
    }
    if (!QFile::rename(cleanOld, newPath)) {
        if (errorOut) *errorOut = QStringLiteral("No se pudo renombrar '%1'.").arg(fi.fileName());
        return false;
    }

    // Update any open tab whose filePath matches or resides inside the renamed directory.
    const QString oldPrefix = cleanOld + QLatin1Char('/');
    const QString newPrefix = newPath + QLatin1Char('/');
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].filePath.isEmpty()) continue;
        const QString tabClean = QDir::cleanPath(QFileInfo(m_tabs[i].filePath).absoluteFilePath());
        if (tabClean == cleanOld) {
            m_tabs[i].filePath = newPath;
            if (fi.isFile() && m_tabs[i].notebook) {
                m_tabs[i].notebook->title = QFileInfo(newPath).completeBaseName();
            }
            updateTabPresentation(i);
        } else if (fi.isDir() && tabClean.startsWith(oldPrefix)) {
            m_tabs[i].filePath = newPrefix + tabClean.mid(oldPrefix.size());
            updateTabPresentation(i);
        }
    }
    updateWindowTitle();
    saveSessionTabs();
    return true;
}

bool MainWindow::deleteTreePath(const QString& targetPath, QString* errorOut) {
    const QString cleanTarget = QDir::cleanPath(QFileInfo(targetPath).absoluteFilePath());
    const QString cleanRoot = QDir::cleanPath(QFileInfo(m_workspaceDir).absoluteFilePath());
    if (cleanTarget.isEmpty() || cleanTarget == cleanRoot) {
        if (errorOut) *errorOut = QStringLiteral("No puedes eliminar la carpeta raíz.");
        return false;
    }
    const QFileInfo fi(cleanTarget);
    if (!fi.exists()) {
        if (errorOut) *errorOut = QStringLiteral("El elemento no existe.");
        return false;
    }

    // Close matching open tabs first without re-saving onto the path being deleted.
    const QString dirPrefix = cleanTarget + QLatin1Char('/');
    for (int i = m_tabs.size() - 1; i >= 0; --i) {
        if (m_tabs[i].filePath.isEmpty()) continue;
        const QString tabClean = QDir::cleanPath(QFileInfo(m_tabs[i].filePath).absoluteFilePath());
        if (tabClean == cleanTarget || (fi.isDir() && tabClean.startsWith(dirPrefix))) {
            m_tabs[i].dirty = false;
            m_tabs[i].filePath.clear();
            if (m_tabs.size() == 1) {
                m_tabs[i].isLauncher = true;
                m_tabs[i].notebook.reset();
                m_centralStack->setCurrentWidget(m_newTabHub);
                updateTabPresentation(i);
            } else {
                closeTab(i);
            }
        }
    }

    const bool ok = fi.isDir() ? QDir(cleanTarget).removeRecursively() : QFile::remove(cleanTarget);
    if (!ok && errorOut) {
        *errorOut = QStringLiteral("No se pudo eliminar '%1'.").arg(fi.fileName());
    }
    if (ok) {
        selectTreeRoot();
        saveSessionTabs();
    }
    return ok;
}

void MainWindow::onNewSubject() {
    const QString baseDir = selectedTreeDirectory();
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, QStringLiteral("Nueva materia"),
        QStringLiteral("Nombre de la materia (se creará en '%1'):").arg(QFileInfo(baseDir).fileName()),
        QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    QString safeName = name;
    safeName.replace(QLatin1Char('/'), QLatin1Char('_'));
    const QString newDir = QDir::cleanPath(baseDir + QLatin1Char('/') + safeName);
    QDir(baseDir).mkpath(safeName);
    if (m_fsModel && m_treeView) {
        const QModelIndex parentIdx = m_fsModel->index(baseDir);
        if (parentIdx.isValid()) m_treeView->expand(parentIdx);
        const QModelIndex newIdx = m_fsModel->index(newDir);
        if (newIdx.isValid()) {
            m_treeView->setCurrentIndex(newIdx);
            m_treeRootSelected = false;
            syncTreeTargetLabel();
        }
    }
    showFooterMessage(QStringLiteral("Materia '%1' creada en %2.").arg(safeName, QFileInfo(baseDir).fileName()), 3000);
}

void MainWindow::onNewNotebook() {
    const QString targetDir = selectedTreeDirectory();

    bool ok = false;
    const QString title = QInputDialog::getText(
        this, QStringLiteral("Nuevo cuaderno Carta"),
        QStringLiteral("Nombre del cuaderno (se creará en '%1'):").arg(QFileInfo(targetDir).fileName()),
        QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || title.isEmpty()) {
        return;
    }

    QString safeName = title;
    safeName.replace(QLatin1Char('/'), QLatin1Char('_'));
    QDir().mkpath(targetDir);
    const QString path = QDir::cleanPath(targetDir + QLatin1Char('/') + safeName + QStringLiteral(".jdnote"));
    if (findTabByPath(path) >= 0) {
        switchToTab(findTabByPath(path));
        return;
    }

    auto created = std::make_shared<Notebook>();
    created->title = title;
    Page first;
    first.background = BackgroundKind::Blank;
    created->pages = {first};
    NotebookIO::saveNotebook(path, *created);
    addOrFocusTab(path, created, true);
    showFooterMessage(QStringLiteral("Cuaderno '%1' creado en %2.").arg(title, QFileInfo(targetDir).fileName()), 3000);
}

void MainWindow::onRenameSelectedTreeItem() {
    const QString target = selectedTreePath();
    const QString cleanRoot = QDir::cleanPath(QFileInfo(m_workspaceDir).absoluteFilePath());
    if (QDir::cleanPath(QFileInfo(target).absoluteFilePath()) == cleanRoot) {
        QMessageBox::information(this, QStringLiteral("Renombrar"),
                                 QStringLiteral("Selecciona una materia o un cuaderno dentro de la raíz para renombrar."));
        return;
    }
    const QFileInfo fi(target);
    const QString initial = fi.isFile() ? fi.completeBaseName() : fi.fileName();
    bool ok = false;
    const QString newName = QInputDialog::getText(
        this, QStringLiteral("Renombrar"),
        QStringLiteral("Nuevo nombre para '%1':").arg(initial),
        QLineEdit::Normal, initial, &ok).trimmed();
    if (!ok || newName.isEmpty() || newName == initial) {
        return;
    }
    QString err;
    if (!renameTreePath(target, newName, &err)) {
        QMessageBox::warning(this, QStringLiteral("Error al renombrar"), err);
    } else {
        showFooterMessage(QStringLiteral("Renombrado a '%1'.").arg(newName), 2800);
    }
}

void MainWindow::onDeleteSelectedTreeItem() {
    const QString target = selectedTreePath();
    const QString cleanRoot = QDir::cleanPath(QFileInfo(m_workspaceDir).absoluteFilePath());
    if (QDir::cleanPath(QFileInfo(target).absoluteFilePath()) == cleanRoot) {
        QMessageBox::information(this, QStringLiteral("Eliminar"),
                                 QStringLiteral("Selecciona una materia o un cuaderno dentro de la raíz para eliminar."));
        return;
    }
    const QFileInfo fi(target);
    const QString kind = fi.isDir() ? QStringLiteral("la materia '%1' y todo su contenido").arg(fi.fileName())
                                    : QStringLiteral("el cuaderno '%1'").arg(fi.fileName());
    const auto reply = QMessageBox::question(
        this, QStringLiteral("Confirmar eliminación"),
        QStringLiteral("¿Eliminar %1? Esta acción no se puede deshacer.").arg(kind),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) {
        return;
    }
    QString err;
    if (!deleteTreePath(target, &err)) {
        QMessageBox::warning(this, QStringLiteral("Error al eliminar"), err);
    } else {
        showFooterMessage(QStringLiteral("Eliminado: %1").arg(fi.fileName()), 2800);
    }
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
    if (m_activeTab >= 0) {
        saveTab(m_activeTab, true);
    }
}

void MainWindow::onSaveNotebookAs() {
    auto* tab = activeTab();
    if (!tab || !tab->notebook) {
        return;
    }
    const QString defaultPath = tab->filePath.isEmpty() ? m_workspaceDir : tab->filePath;
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Guardar cuaderno editable"),
        defaultPath,
        QStringLiteral("JuDa Notes (*.jdnote)"));
    if (path.isEmpty()) {
        return;
    }
    if (!path.endsWith(QStringLiteral(".jdnote"))) {
        path += QStringLiteral(".jdnote");
    }

    // If overwriting another already-open tab's file on disk, close that stale duplicate tab first.
    const int dupIdx = findTabByPath(path);
    if (dupIdx >= 0 && dupIdx != m_activeTab) {
        m_tabs[dupIdx].dirty = false;
        closeTab(dupIdx);
        tab = activeTab();
    }
    if (!tab || !tab->notebook) {
        return;
    }
    tab->filePath = path;
    tab->notebook->title = QFileInfo(path).completeBaseName();
    saveTab(m_activeTab, true);
    updateAllTabPresentations();
    saveSessionTabs();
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

    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const int insertPos = std::clamp(m_canvas->currentPageIndex() + 1, 0, static_cast<int>(nb->pages.size()));
    for (int i = 0; i < imported.size(); ++i) {
        nb->pages.insert(insertPos + i, std::move(imported[i]));
    }
    m_canvas->invalidatePdfCache(pdfPath);
    markActiveTabModified();
    if (auto* tab = activeTab()) {
        tab->thumbsValid = false;
    }
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(insertPos);
    syncPageInspector();
    if (m_thumbList && insertPos >= 0 && insertPos < m_thumbList->count()) {
        const QSignalBlocker blocker(m_thumbList);
        m_thumbList->setCurrentRow(insertPos);
        m_thumbList->scrollToItem(m_thumbList->item(insertPos));
    }
    showFooterMessage(QStringLiteral("Insertadas %1 página(s) del PDF después de la hoja actual.").arg(imported.size()), 4500);
}

void MainWindow::onExportPdf() {
    m_canvas->commitInlineTextEdit();
    const Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const auto* tab = activeTab();
    const QString base = (tab && !tab->filePath.isEmpty()) ? QFileInfo(tab->filePath).completeBaseName() : nb->title;
    const QString outPdf = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar a PDF"),
                                                        m_workspaceDir + QStringLiteral("/") + base + QStringLiteral(".pdf"),
                                                        QStringLiteral("PDF (*.pdf)"));
    if (outPdf.isEmpty()) {
        return;
    }
    QString err;
    if (NotebookIO::exportPdf(outPdf, *nb, &err)) {
        showFooterMessage(QStringLiteral("PDF exportado correctamente."), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Error al exportar PDF"), err);
    }
}

void MainWindow::insertPageAt(int insertIndex) {
    m_canvas->commitInlineTextEdit();
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const int oldCount = nb->pages.size();
    const int clamped = std::clamp(insertIndex, 0, oldCount);
    Page pg;
    pg.background = BackgroundKind::Blank;
    if (oldCount > 0) {
        const int refIdx = std::clamp(clamped > 0 ? clamped - 1 : 0, 0, oldCount - 1);
        pg.background = nb->pages[refIdx].background;
    }
    if (m_builderMode != BuilderMode::None && m_builderPageIdx >= clamped) {
        ++m_builderPageIdx;
    }
    nb->pages.insert(clamped, std::move(pg));
    if (clamped < oldCount) {
        if (auto* tab = activeTab(); tab && tab->undoStack) {
            tab->undoStack->clear();
        }
    }
    if (auto* tab = activeTab(); tab && tab->notebook.get() == nb && tab->thumbsValid &&
        tab->cachedThumbnails.size() == oldCount) {
        tab->cachedThumbnails.insert(clamped, m_canvas->renderThumbnail(clamped, QSize(128, 165)));
    } else if (auto* tab = activeTab()) {
        tab->thumbsValid = false;
    }
    markActiveTabModified();
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(clamped);
    refreshThumbnails();
    syncPageInspector();
    showFooterMessage(QStringLiteral("Nueva hoja insertada en Pág %1.").arg(clamped + 1), 2600);
}

void MainWindow::deletePageAt(int index) {
    m_canvas->commitInlineTextEdit();
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    if (nb->pages.size() <= 1) {
        QMessageBox::information(this, QStringLiteral("Aviso"), QStringLiteral("El cuaderno debe tener al menos una hoja."));
        return;
    }
    if (index < 0 || index >= nb->pages.size()) {
        return;
    }
    if (m_builderMode != BuilderMode::None && m_builderPageIdx > index) {
        --m_builderPageIdx;
    } else if (m_builderMode != BuilderMode::None && m_builderPageIdx == index) {
        exitBuilderMode();
    }
    nb->pages.removeAt(index);
    if (auto* tab = activeTab(); tab && tab->undoStack) {
        tab->undoStack->clear();
    }
    if (auto* tab = activeTab(); tab && tab->notebook.get() == nb && tab->thumbsValid &&
        index < tab->cachedThumbnails.size()) {
        tab->cachedThumbnails.removeAt(index);
    } else if (auto* tab = activeTab()) {
        tab->thumbsValid = false;
    }
    markActiveTabModified();
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(std::min(index, static_cast<int>(nb->pages.size()) - 1));
    refreshThumbnails();
    syncPageInspector();
}

void MainWindow::movePage(int fromIndex, int toIndex) {
    m_canvas->commitInlineTextEdit();
    Notebook* nb = currentNotebookPtr();
    if (!nb || nb->pages.size() <= 1) {
        return;
    }
    const int n = nb->pages.size();
    if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n || fromIndex == toIndex) {
        return;
    }
    nb->pages.move(fromIndex, toIndex);
    if (m_builderMode != BuilderMode::None) {
        if (m_builderPageIdx == fromIndex) {
            m_builderPageIdx = toIndex;
        } else if (fromIndex < m_builderPageIdx && toIndex >= m_builderPageIdx) {
            --m_builderPageIdx;
        } else if (fromIndex > m_builderPageIdx && toIndex <= m_builderPageIdx) {
            ++m_builderPageIdx;
        }
    }
    if (auto* tab = activeTab(); tab && tab->undoStack) {
        tab->undoStack->clear();
    }
    if (auto* tab = activeTab(); tab && tab->notebook.get() == nb && tab->thumbsValid &&
        tab->cachedThumbnails.size() == n) {
        tab->cachedThumbnails.move(fromIndex, toIndex);
    } else if (auto* tab = activeTab()) {
        tab->thumbsValid = false;
    }
    markActiveTabModified();
    m_canvas->refreshAllPages();
    m_canvas->jumpToPage(toIndex);
    refreshThumbnails();
    syncPageInspector();
    showFooterMessage(QStringLiteral("Hoja movida a posición %1 de %2.").arg(toIndex + 1).arg(n), 2600);
}

void MainWindow::onAddPage() {
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    insertPageAt(nb->pages.size());
}

void MainWindow::onAddPageBefore() {
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const int cur = std::clamp(m_canvas->currentPageIndex(), 0, static_cast<int>(nb->pages.size()));
    insertPageAt(cur);
}

void MainWindow::onAddPageAfter() {
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const int cur = nb->pages.isEmpty()
                        ? 0
                        : std::clamp(m_canvas->currentPageIndex(), 0, static_cast<int>(nb->pages.size()) - 1) + 1;
    insertPageAt(cur);
}

void MainWindow::onMovePageUp() {
    const int cur = m_canvas->currentPageIndex();
    if (cur > 0) {
        movePage(cur, cur - 1);
    }
}

void MainWindow::onMovePageDown() {
    Notebook* nb = currentNotebookPtr();
    if (!nb) return;
    const int cur = m_canvas->currentPageIndex();
    if (cur >= 0 && cur < nb->pages.size() - 1) {
        movePage(cur, cur + 1);
    }
}

void MainWindow::onDeletePage() {
    deletePageAt(m_canvas->currentPageIndex());
}

void MainWindow::onChangePageBackground(int idx) {
    if (m_updatingUi) {
        return;
    }
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const int pgIdx = m_canvas->currentPageIndex();
    if (pgIdx < 0 || pgIdx >= nb->pages.size()) {
        return;
    }
    nb->pages[pgIdx].background = static_cast<BackgroundKind>(m_cmbBg->itemData(idx).toInt());
    markActiveTabModified();
    m_canvas->invalidatePageCache(pgIdx);
    m_canvas->update();
    refreshThumbnails();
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
    Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    const int pgIdx = m_canvas->currentPageIndex();
    if (pgIdx < 0 || pgIdx >= nb->pages.size()) {
        return;
    }
    Page& pg = nb->pages[pgIdx];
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
    if (auto* tab = activeTab()) {
        tab->dirty = true;
        tab->thumbsValid = false;
    }
    onSaveNotebook();
    refreshThumbnails();
    onRunSearch();
    showFooterMessage(QStringLiteral("Marca y etiquetas guardadas en página %1.").arg(pgIdx + 1), 3000);
}

void MainWindow::openSearchPanel() {
    if (m_dock) {
        m_dock->show();
        m_dock->raise();
    }
    if (m_sidebarTabs && m_tabSearch) {
        m_sidebarTabs->setCurrentWidget(m_tabSearch);
    }
    if (m_editSearch) {
        m_editSearch->setFocus();
        m_editSearch->selectAll();
    }
    onRunSearch();
}

void MainWindow::navigateToSearchMatch(QListWidgetItem* item) {
    if (!item || !m_canvas) {
        return;
    }
    const QString path = item->data(Qt::UserRole).toString();
    const int pgIdx = item->data(Qt::UserRole + 1).toInt();
    const QPointF matchPos = item->data(Qt::UserRole + 2).toPointF();
    const bool hasPos = item->data(Qt::UserRole + 3).toBool();
    const auto* tab = activeTab();
    const bool sameTab = (tab && normalizeTabPath(path) == normalizeTabPath(tab->filePath));
    if (sameTab || openNotebookFile(path)) {
        if (hasPos) {
            m_canvas->jumpToPagePoint(pgIdx, matchPos, true);
        } else {
            m_canvas->jumpToPage(pgIdx);
        }
    }
}

void MainWindow::onRunSearch() {
    if (!m_searchResults || !m_editSearch) {
        return;
    }
    m_searchDebounceTimer.stop();
    QHash<QString, std::shared_ptr<Notebook>> openOverrides;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (!m_tabs[i].isLauncher && !m_tabs[i].filePath.isEmpty() && m_tabs[i].notebook) {
            openOverrides.insert(m_tabs[i].filePath, m_tabs[i].notebook);
        }
    }

    m_searchResults->clear();
    const QString query = m_editSearch->text().trimmed();
    const bool currentOnly = (m_chkSearchCurrentOnly && m_chkSearchCurrentOnly->isChecked());
    const auto* curTab = activeTab();
    const QString curCanon = (curTab && !curTab->filePath.isEmpty()) ? normalizeTabPath(curTab->filePath) : QString();

    const QVector<SearchMatch> allMatches = NotebookIO::searchNotebooks(m_workspaceDir, query, openOverrides);
    QVector<SearchMatch> matches;
    matches.reserve(allMatches.size());
    for (const auto& m : allMatches) {
        if (currentOnly && !curCanon.isEmpty() && normalizeTabPath(m.filePath) != curCanon) {
            continue;
        }
        matches.push_back(m);
    }
    if (!curCanon.isEmpty()) {
        std::stable_sort(matches.begin(), matches.end(), [&curCanon](const SearchMatch& a, const SearchMatch& b) {
            const bool aCur = (normalizeTabPath(a.filePath) == curCanon);
            const bool bCur = (normalizeTabPath(b.filePath) == curCanon);
            return aCur && !bCur;
        });
    }

    for (const auto& m : matches) {
        QString label = QStringLiteral("%1 · Pág %2").arg(m.notebookTitle).arg(m.pageIndex + 1);
        if (!m.matchKind.isEmpty() && m.matchKind != QStringLiteral("Marca")) {
            label.prepend(QStringLiteral("[%1] ").arg(m.matchKind));
        }
        if (m.bookmarked) {
            label.prepend(QStringLiteral("★ "));
        }
        if (!m.bookmarkTitle.isEmpty()) {
            label += QStringLiteral(" · %1").arg(m.bookmarkTitle);
        }
        if (!m.tags.isEmpty()) {
            label += QStringLiteral(" (%1)").arg(m.tags.join(QStringLiteral(" ")));
        }
        if (!m.snippet.isEmpty()) {
            label += QStringLiteral(" — «%1»").arg(m.snippet);
        }
        auto* item = new QListWidgetItem(label, m_searchResults);
        item->setData(Qt::UserRole, m.filePath);
        item->setData(Qt::UserRole + 1, m.pageIndex);
        item->setData(Qt::UserRole + 2, m.matchPos);
        item->setData(Qt::UserRole + 3, m.hasMatchPos);
        item->setToolTip(QStringLiteral("%1\n%2").arg(m.filePath, m.snippet.isEmpty() ? m.bookmarkTitle : m.snippet));
    }

    if (m_lblSearchStatus) {
        if (query.isEmpty()) {
            m_lblSearchStatus->setText(matches.isEmpty()
                                           ? QStringLiteral("Sin páginas marcadas aún. Escribe para buscar contenido.")
                                           : QStringLiteral("%1 página(s) marcada(s).").arg(matches.size()));
        } else {
            m_lblSearchStatus->setText(matches.isEmpty()
                                           ? QStringLiteral("Sin coincidencias para «%1».").arg(query)
                                           : QStringLiteral("%1 coincidencia(s) encontrada(s) — clic para ir.").arg(matches.size()));
        }
    }
}

void MainWindow::onPageJumpSpinChanged(int pageOneBased) {
    if (m_updatingUi) {
        return;
    }
    m_canvas->jumpToPage(pageOneBased - 1);
}

void MainWindow::onScrollBarMoved() {
    const Notebook* nb = currentNotebookPtr();
    if (nb && !nb->pages.isEmpty()) {
        m_canvas->syncCurrentPageToViewport();
    }
}

void MainWindow::refreshThumbnails() {
    m_thumbList->clear();
    const Notebook* nb = currentNotebookPtr();
    if (!nb) {
        return;
    }
    OpenNotebookTab* tab = activeTab();
    const bool canReuseCache = (tab && tab->notebook.get() == nb && tab->thumbsValid &&
                                tab->cachedThumbnails.size() == nb->pages.size());
    if (!canReuseCache && tab && tab->notebook.get() == nb) {
        tab->cachedThumbnails.clear();
        tab->cachedThumbnails.reserve(nb->pages.size());
    }
    for (int i = 0; i < nb->pages.size(); ++i) {
        const Page& pg = nb->pages[i];
        QString title = QStringLiteral("Pág %1").arg(i + 1);
        if (pg.bookmarked) {
            title.prepend(QStringLiteral("★ "));
        }
        if (!pg.tags.isEmpty()) {
            title += QStringLiteral("\n") + pg.tags.join(' ');
        }
        const QPixmap thumb = canReuseCache ? tab->cachedThumbnails[i] : m_canvas->renderThumbnail(i, QSize(128, 165));
        if (!canReuseCache && tab && tab->notebook.get() == nb) {
            tab->cachedThumbnails.push_back(thumb);
        }
        auto* item = new QListWidgetItem(QIcon(thumb), title, m_thumbList);
        item->setData(Qt::UserRole, i);
    }
    if (tab && tab->notebook.get() == nb) {
        tab->thumbsValid = true;
    }
    if (m_thumbList && m_thumbList->count() > 0 && m_canvas) {
        const int cur = std::clamp(m_canvas->currentPageIndex(), 0, m_thumbList->count() - 1);
        const QSignalBlocker blocker(m_thumbList);
        m_thumbList->setCurrentRow(cur);
    }
}

void MainWindow::syncPageInspector() {
    m_updatingUi = true;
    const Notebook* nb = currentNotebookPtr();
    const int total = nb ? std::max(1, static_cast<int>(nb->pages.size())) : 1;
    const int cur = std::clamp(m_canvas->currentPageIndex(), 0, total - 1);
    m_spinPage->setMaximum(total);
    m_spinPage->setValue(cur + 1);
    m_lblPageTotal->setText(QStringLiteral(" / %1 ").arg(total));

    if (nb && cur < nb->pages.size()) {
        const Page& pg = nb->pages[cur];
        const int bgIdx = m_cmbBg->findData(static_cast<int>(pg.background));
        if (bgIdx >= 0) {
            m_cmbBg->setCurrentIndex(bgIdx);
        }
        m_chkBookmarked->setChecked(pg.bookmarked);
        m_editBookmarkTitle->setText(pg.bookmarkTitle);
        m_editPageTags->setText(pg.tags.join(QStringLiteral(", ")));
    }
    if (m_thumbList && cur >= 0 && cur < m_thumbList->count() && m_thumbList->currentRow() != cur) {
        const QSignalBlocker blocker(m_thumbList);
        m_thumbList->setCurrentRow(cur);
    }
    if (m_btnMovePageUp) {
        m_btnMovePageUp->setEnabled(nb && cur > 0);
    }
    if (m_btnMovePageDown) {
        m_btnMovePageDown->setEnabled(nb && cur < total - 1);
    }
    m_updatingUi = false;
}

void MainWindow::updateWindowTitle() {
    const auto* tab = activeTab();
    if (tab && tab->isLauncher) {
        setWindowTitle(QStringLiteral("Nueva pestaña — JuDa Notes"));
        return;
    }
    const Notebook* nb = currentNotebookPtr();
    const QString title = nb ? nb->title : QStringLiteral("JuDa Notes");
    const bool isDirty = (tab && tab->dirty);
    setWindowTitle(QStringLiteral("%1%2 — JuDa Notes").arg(title, isDirty ? QStringLiteral(" *") : QString()));
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_bottomTabHost && event->type() == QEvent::Resize) {
        syncTabBarSizing();
    } else if (m_scrollArea && watched == m_scrollArea->viewport() && event->type() == QEvent::Resize) {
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

void MainWindow::presentSheetAnchoredDialog(QDialog& dlg,
                                              const QPixmap& sheetSnapshot,
                                              int minW,
                                              int maxW,
                                              int maxHWithSnap,
                                              int maxHNoSnap) {
    const QRect winGeo = geometry();
    const int targetW = std::clamp(winGeo.width() - 28, minW, maxW);
    const int targetH = std::clamp(winGeo.height() - 24, 520, sheetSnapshot.isNull() ? maxHNoSnap : maxHWithSnap);
    dlg.resize(targetW, targetH);
    dlg.move(winGeo.center().x() - targetW / 2,
             std::max(winGeo.top() + 8, winGeo.bottom() - targetH - 8));
}

void MainWindow::openFreeformFormulaDialog(const QString& initialLatex) {
    enterFormulaBuilderMode(initialLatex, false);
}

void MainWindow::openEditSelectedMathDialog() {
    if (!m_canvas) {
        return;
    }
    int pgIdx = -1;
    QVector<MathItem> selected;
    if (!m_canvas->selectedMathCopy(pgIdx, selected)) {
        Notebook* nb = currentNotebookPtr();
        const int curPg = std::clamp(m_canvas->currentPageIndex(), 0,
                                     nb && !nb->pages.isEmpty() ? static_cast<int>(nb->pages.size()) - 1 : 0);
        if (nb && curPg < nb->pages.size() && nb->pages[curPg].maths.size() == 1) {
            openEditMathDialog(curPg, nb->pages[curPg].maths.first().id);
            return;
        }
        showFooterMessage(QStringLiteral("Selecciona una fórmula (o haz doble clic sobre ella) para editarla."), 3500);
        return;
    }
    if (selected.size() == 1) {
        openEditMathDialog(pgIdx, selected.first().id);
        return;
    }
    enterMultiPieceEditMode(pgIdx, {}, selected, {}, {});
}

void MainWindow::openTextBuilderDialog(bool editSelected) {
    enterTextBuilderMode(editSelected);
}

void MainWindow::openEditMathDialog(int pageIdx, uint64_t mathId) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || pageIdx < 0 || pageIdx >= nb->pages.size()) {
        return;
    }
    for (const auto& m : nb->pages[pageIdx].maths) {
        if (m.id == mathId) {
            enterFormulaBuilderMode(m.latex, true, pageIdx, {mathId}, m.pos,
                                    m.fontSize > 0.0 ? m.fontSize : 15.0,
                                    m.color.isValid() ? m.color : m_canvas->color());
            return;
        }
    }
}

void MainWindow::openMathTemplateDialog(const QString& templateId) {
    if (!m_canvas) {
        return;
    }
    double initialSize = m_canvas->preferredFontSize();
    if (initialSize <= 0.0) {
        initialSize = 15.0;
    }

    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const QPixmap sheetSnapshot = m_canvas->grabVisibleSheetFragment();

    MathTemplateDialog dlg(templateId,
                           m_canvas->textFontFamily(),
                           m_canvas->color(),
                           initialSize,
                           &m_recognizer,
                           this);
    dlg.setSheetSnapshot(sheetSnapshot);
    presentSheetAnchoredDialog(dlg, sheetSnapshot, 740, 1020, 660, 520);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    const double chosenSize = dlg.selectedFontSize();
    syncToolbarFontSizeCombo(chosenSize);
    m_canvas->insertMathLatex(dlg.resultLatex(), chosenSize);
    showFooterMessage(
        QStringLiteral("Fórmula insertada (%1 pt). Si dejaste cuadros [ ], rellénalos con tu lápiz.")
            .arg(QString::number(chosenSize, 'g', 3)),
        4000);
}

void MainWindow::openCreatePlaneDialog(bool is3D) {
    enterPlaneBuilderMode(is3D, false);
}

void MainWindow::openEditSelectedPlaneDialog() {
    if (!m_canvas) {
        return;
    }
    int pgIdx = -1;
    PlaneItem existing;
    if (!m_canvas->selectedPlaneCopy(pgIdx, existing)) {
        Notebook* nb = currentNotebookPtr();
        const int curPg = std::clamp(m_canvas->currentPageIndex(), 0,
                                     nb && !nb->pages.isEmpty() ? static_cast<int>(nb->pages.size()) - 1 : 0);
        if (nb && curPg < nb->pages.size() && nb->pages[curPg].planes.size() == 1) {
            pgIdx = curPg;
            existing = nb->pages[curPg].planes.first();
        } else {
            showFooterMessage(QStringLiteral("Selecciona un plano (o haz doble clic sobre él) para editarlo."), 3500);
            return;
        }
    }
    enterPlaneBuilderMode(existing.is3D, true, pgIdx, existing.id);
}

void MainWindow::openEditPlaneDialog(int pageIdx, uint64_t planeId) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || pageIdx < 0 || pageIdx >= nb->pages.size()) {
        return;
    }
    for (const auto& pl : nb->pages[pageIdx].planes) {
        if (pl.id == planeId) {
            enterPlaneBuilderMode(pl.is3D, true, pageIdx, planeId);
            return;
        }
    }
}

void MainWindow::openCreateTableBuilder() {
    enterTableBuilderMode(false);
}

void MainWindow::openEditSelectedTableDialog() {
    if (!m_canvas) return;
    int pgIdx = -1;
    TableItem existing;
    if (!m_canvas->selectedTableCopy(pgIdx, existing)) {
        Notebook* nb = currentNotebookPtr();
        const int curPg = std::clamp(m_canvas->currentPageIndex(), 0,
                                     nb && !nb->pages.isEmpty() ? static_cast<int>(nb->pages.size()) - 1 : 0);
        if (nb && curPg < nb->pages.size() && nb->pages[curPg].tables.size() == 1) {
            pgIdx = curPg;
            existing = nb->pages[curPg].tables.first();
        } else {
            showFooterMessage(QStringLiteral("Selecciona una tabla (o haz doble clic sobre ella) para editarla."), 3500);
            return;
        }
    }
    enterTableBuilderMode(true, pgIdx, existing.id);
}

void MainWindow::openEditTableDialog(int pageIdx, uint64_t tableId) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || pageIdx < 0 || pageIdx >= nb->pages.size()) {
        return;
    }
    for (const auto& tbl : nb->pages[pageIdx].tables) {
        if (tbl.id == tableId) {
            enterTableBuilderMode(true, pageIdx, tableId);
            return;
        }
    }
}

void MainWindow::openEditSelectedAny() {
    if (!m_canvas) return;
    int pgTexts = -1;
    int pgMaths = -1;
    int pgTables = -1;
    int pgPlanes = -1;
    QVector<TextItem> selTexts;
    QVector<MathItem> selMaths;
    QVector<TableItem> selTables;
    QVector<PlaneItem> selPlanes;
    m_canvas->selectedTextsCopy(pgTexts, selTexts);
    m_canvas->selectedMathCopy(pgMaths, selMaths);
    m_canvas->selectedTablesCopy(pgTables, selTables);
    m_canvas->selectedPlanesCopy(pgPlanes, selPlanes);

    const int total = static_cast<int>(selTexts.size() + selMaths.size() + selTables.size() + selPlanes.size());
    if (total == 0) {
        showFooterMessage(QStringLiteral("Primero selecciona un texto, fórmula, tabla o plano con ⬚ Selec. (o haz doble clic sobre él)."), 4000);
        return;
    }
    if (total == 1) {
        if (!selTables.isEmpty()) {
            openEditTableDialog(pgTables, selTables.first().id);
            return;
        }
        if (!selPlanes.isEmpty()) {
            openEditPlaneDialog(pgPlanes, selPlanes.first().id);
            return;
        }
        if (!selMaths.isEmpty()) {
            openEditMathDialog(pgMaths, selMaths.first().id);
            return;
        }
        openTextBuilderDialog(true);
        return;
    }

    int pageIdx = pgTexts;
    if (pageIdx < 0) pageIdx = pgMaths;
    if (pageIdx < 0) pageIdx = pgTables;
    if (pageIdx < 0) pageIdx = pgPlanes;
    enterMultiPieceEditMode(pageIdx, selTexts, selMaths, selTables, selPlanes);
}

void MainWindow::setupBuilderWorkspace() {
    m_workspaceContainer = new QWidget(this);
    m_workspaceContainer->setObjectName(QStringLiteral("workspaceContainer"));
    auto* outerLay = new QVBoxLayout(m_workspaceContainer);
    outerLay->setContentsMargins(0, 0, 0, 0);
    outerLay->setSpacing(0);

    m_workspaceSplitter = new QSplitter(Qt::Horizontal, m_workspaceContainer);
    m_workspaceSplitter->setObjectName(QStringLiteral("workspaceSplitter"));
    m_workspaceSplitter->setChildrenCollapsible(false);
    m_workspaceSplitter->addWidget(m_centralStack);

    // Pinnable side drawer hosting Templates, Symbols, or Plane Inspector right beside the FULL live sheet!
    m_builderDrawer = new QFrame(m_workspaceSplitter);
    m_builderDrawer->setObjectName(QStringLiteral("builderSideDrawer"));
    m_builderDrawer->setMinimumSize(258, 100);
    m_builderDrawer->setMaximumWidth(460);
    m_builderDrawer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    m_builderDrawer->setStyleSheet(QStringLiteral(
        "QFrame#builderSideDrawer { background: #171c26; border-left: 2px solid #2d6cdf; }"));
    auto* drLay = new QVBoxLayout(m_builderDrawer);
    drLay->setContentsMargins(0, 0, 0, 0);
    drLay->setSpacing(0);

    auto* drHeader = new QWidget(m_builderDrawer);
    drHeader->setStyleSheet(QStringLiteral("background: #1d2433; border-bottom: 1px solid #303b50;"));
    auto* drHLay = new QHBoxLayout(drHeader);
    drHLay->setContentsMargins(8, 4, 6, 4);
    m_lblBuilderDrawerTitle = new QLabel(QStringLiteral("Herramientas"), drHeader);
    m_lblBuilderDrawerTitle->setStyleSheet(QStringLiteral("color: #f1f5f9; font-weight: bold; font-size: 11.5px; border: none;"));
    auto* btnCloseDrawer = new QToolButton(drHeader);
    btnCloseDrawer->setText(QStringLiteral("✕"));
    btnCloseDrawer->setToolTip(QStringLiteral("Ocultar panel lateral para ver la hoja al 100% de ancho"));
    btnCloseDrawer->setFocusPolicy(Qt::NoFocus);
    btnCloseDrawer->setStyleSheet(QStringLiteral(
        "QToolButton { background: transparent; color: #94a3b8; border: none; font-weight: bold; padding: 2px 6px; }"
        "QToolButton:hover { color: #ffffff; background: #334155; border-radius: 4px; }"));
    connect(btnCloseDrawer, &QToolButton::clicked, this, &MainWindow::closeBuilderDrawer);
    drHLay->addWidget(m_lblBuilderDrawerTitle, 1);
    drHLay->addWidget(btnCloseDrawer);
    drLay->addWidget(drHeader);

    m_builderDrawerStack = new ActivePageStackedWidget(m_builderDrawer);
    m_builderDrawerStack->setMinimumHeight(80);
    m_builderDrawerStack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    drLay->addWidget(m_builderDrawerStack, 1);
    m_builderDrawer->setVisible(false);
    m_workspaceSplitter->addWidget(m_builderDrawer);
    m_workspaceSplitter->setStretchFactor(0, 1);
    m_workspaceSplitter->setStretchFactor(1, 0);
    outerLay->addWidget(m_workspaceSplitter, 1);

    // Bottom docked unified builder container: slim 26px mode-switcher strip + active builder bar.
    m_builderDockContainer = new QWidget(m_workspaceContainer);
    m_builderDockContainer->setObjectName(QStringLiteral("builderDockContainer"));
    m_builderDockContainer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* dockContainerLay = new QVBoxLayout(m_builderDockContainer);
    dockContainerLay->setContentsMargins(0, 0, 0, 0);
    dockContainerLay->setSpacing(0);

    m_builderModeStrip = new QWidget(m_builderDockContainer);
    m_builderModeStrip->setObjectName(QStringLiteral("builderModeStrip"));
    m_builderModeStrip->setFixedHeight(28);
    m_builderModeStrip->setStyleSheet(QStringLiteral(
        "QWidget#builderModeStrip { background: #101520; border-top: 2px solid #2d6cdf; border-bottom: 1px solid #263144; }"
        "QToolButton { background: #1b2434; color: #cbd5e1; border: 1px solid #2e3b52; border-radius: 5px; "
        "  padding: 1px 9px 1px 6px; font-size: 11px; font-weight: 600; min-height: 21px; }"
        "QToolButton:hover { background: #26334a; color: #ffffff; border-color: #60a5fa; }"
        "QToolButton:checked { background: #2563eb; color: #ffffff; border-color: #93c5fd; }"));
    auto* stripLay = new QHBoxLayout(m_builderModeStrip);
    stripLay->setContentsMargins(8, 2, 8, 2);
    stripLay->setSpacing(4);

    auto* lblSwitch = new QLabel(QStringLiteral("Modo:"), m_builderModeStrip);
    lblSwitch->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 10.5px; font-weight: 600; border: none; padding-right: 2px;"));
    stripLay->addWidget(lblSwitch);

    auto makeModePill = [&](const QIcon& icon, const QString& label, const QString& objName, const QString& tip, BuilderMode mode, int iconPx = 15) {
        auto* b = new QToolButton(m_builderModeStrip);
        b->setObjectName(objName);
        b->setIcon(icon);
        b->setIconSize(QSize(iconPx, iconPx));
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setText(label);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        connect(b, &QToolButton::clicked, this, [this, mode]() { switchBuilderMode(mode); });
        stripLay->addWidget(b);
        return b;
    };
    const QIcon handStylusIcon = loadBundledRasterIcon(QStringLiteral("constructor-hand.png"));
    m_btnModeTextTab = makeModePill(
        handStylusIcon, QStringLiteral("Texto"), QStringLiteral("btnBuilderModeText"),
        QStringLiteral("Cambiar a Escritura / Texto (conserva el bloque actual fijado en la hoja)"), BuilderMode::Text, 18);
    m_btnModeFormulaTab = makeModePill(
        loadToolbarIcon(QStringLiteral("mode-formula"), 15), QStringLiteral("Fórmula"), QStringLiteral("btnBuilderModeFormula"),
        QStringLiteral("Cambiar a Fórmulas y Símbolos (conserva el bloque actual fijado en la hoja)"), BuilderMode::Formula, 15);
    m_btnModeTableTab = makeModePill(
        loadToolbarIcon(QStringLiteral("mode-table"), 15), QStringLiteral("Tabla"), QStringLiteral("btnBuilderModeTable"),
        QStringLiteral("Cambiar a Constructor de Tablas con texto y fórmulas (conserva el bloque actual)"), BuilderMode::Table, 15);
    m_btnModePlaneTab = makeModePill(
        loadToolbarIcon(QStringLiteral("mode-plane"), 15), QStringLiteral("Plano"), QStringLiteral("btnBuilderModePlane"),
        QStringLiteral("Cambiar a Planos 2D / 3D (conserva el bloque actual fijado en la hoja)"), BuilderMode::Plane, 15);

    stripLay->addSpacing(8);
    m_lblBuilderSessionInfo = new QLabel(QStringLiteral("Cambia de modo sin perder lo escrito"), m_builderModeStrip);
    m_lblBuilderSessionInfo->setObjectName(QStringLiteral("lblBuilderSessionInfo"));
    m_lblBuilderSessionInfo->setStyleSheet(QStringLiteral("color: #93c5fd; font-size: 10px; border: none;"));
    stripLay->addWidget(m_lblBuilderSessionInfo, 1);

    dockContainerLay->addWidget(m_builderModeStrip, 0);

    m_builderDockHost = new ActivePageStackedWidget(m_builderDockContainer);
    m_builderDockHost->setObjectName(QStringLiteral("builderDockHost"));
    m_builderDockHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    m_formulaBuilderBar = new FormulaBuilderBar(&m_recognizer, &m_mathRecognizer, m_builderDockHost);
    m_textBuilderBar = new TextBuilderBar(&m_recognizer, m_builderDockHost);
    m_planeBuilderBar = new PlaneBuilderBar(m_builderDockHost);
    m_tableBuilderBar = new TableBuilderBar(&m_recognizer, &m_mathRecognizer,
                                            m_formulaBuilderBar->templatesWidget(),
                                            m_formulaBuilderBar->symbolsWidget(),
                                            m_textBuilderBar->symbolsWidget(),
                                            m_builderDockHost);

    m_builderDrawerStack->addWidget(m_formulaBuilderBar->templatesWidget());
    m_builderDrawerStack->addWidget(m_formulaBuilderBar->symbolsWidget());
    m_builderDrawerStack->addWidget(m_textBuilderBar->symbolsWidget());
    m_builderDrawerStack->addWidget(m_planeBuilderBar->inspectorWidget());

    m_builderDockHost->addWidget(m_formulaBuilderBar);
    m_builderDockHost->addWidget(m_textBuilderBar);
    m_builderDockHost->addWidget(m_planeBuilderBar);
    m_builderDockHost->addWidget(m_tableBuilderBar);
    dockContainerLay->addWidget(m_builderDockHost, 0);

    m_builderDockContainer->setVisible(false);
    outerLay->addWidget(m_builderDockContainer, 0);

    // Live overlay wiring
    connect(m_formulaBuilderBar, &FormulaBuilderBar::activeLatexChanged, this,
            [this](const QString& cleanLatex, const QColor& baseCol, double sz, const QString& fam) {
                if (m_builderMode != BuilderMode::Formula || !m_canvas) return;
                CanvasWidget::BuilderOverlayPiece piece;
                piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
                piece.mathItem.latex = cleanLatex;
                piece.mathItem.color = baseCol;
                piece.mathItem.fontSize = sz;
                piece.mathItem.fontFamily = fam;
                piece.mathItem.pos = m_canvas->builderOverlayAnchor();
                piece.hasContent = !cleanLatex.trimmed().isEmpty();
                piece.isModified = piece.hasContent;
                m_canvas->setBuilderActivePiece(piece);
            });
    connect(m_textBuilderBar, &TextBuilderBar::activeTextChanged, this,
            [this](const TextItem& item, bool hasContent) {
                if (m_builderMode != BuilderMode::Text || !m_canvas) return;
                CanvasWidget::BuilderOverlayPiece piece;
                piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
                piece.textItem = item;
                piece.textItem.pos = m_canvas->builderOverlayAnchor();
                piece.hasContent = hasContent;
                piece.isModified = hasContent;
                m_canvas->setBuilderActivePiece(piece);
            });
    connect(m_planeBuilderBar, &PlaneBuilderBar::planeChanged, this,
            [this](const PlaneItem& plane) {
                if (m_builderMode != BuilderMode::Plane || !m_canvas) return;
                CanvasWidget::BuilderOverlayPiece piece;
                piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Plane;
                piece.planeItem = plane;
                piece.planeItem.originPage = m_canvas->builderOverlayAnchor();
                piece.hasContent = true;
                piece.isModified = m_planeBuilderBar->isModified();
                m_canvas->setBuilderActivePiece(piece);
            });
    connect(m_tableBuilderBar, &TableBuilderBar::activeTableChanged, this,
            [this](const TableItem& table, int activeRow, int activeCol, bool hasContent) {
                if (m_builderMode != BuilderMode::Table || !m_canvas) return;
                CanvasWidget::BuilderOverlayPiece piece;
                piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Table;
                piece.tableItem = table;
                piece.tableItem.pos = m_canvas->builderOverlayAnchor();
                piece.hasContent = true;
                piece.isModified = hasContent;
                m_canvas->setBuilderActiveTableCell(activeRow, activeCol);
                m_canvas->setBuilderActivePiece(piece);
            });

    connect(m_formulaBuilderBar, &FormulaBuilderBar::drawerToggleRequested, this, &MainWindow::toggleBuilderDrawer);
    connect(m_textBuilderBar, &TextBuilderBar::drawerToggleRequested, this, &MainWindow::toggleBuilderDrawer);
    connect(m_planeBuilderBar, &PlaneBuilderBar::drawerToggleRequested, this, &MainWindow::toggleBuilderDrawer);
    connect(m_tableBuilderBar, &TableBuilderBar::drawerToggleRequested, this, &MainWindow::toggleBuilderDrawer);

    connect(m_formulaBuilderBar, &FormulaBuilderBar::commitAndNewRequested, this, &MainWindow::commitAndNewBuilderPiece);
    connect(m_textBuilderBar, &TextBuilderBar::commitAndNewRequested, this, &MainWindow::commitAndNewBuilderPiece);
    connect(m_planeBuilderBar, &PlaneBuilderBar::commitAndNewRequested, this, &MainWindow::commitAndNewBuilderPiece);
    connect(m_tableBuilderBar, &TableBuilderBar::commitAndNewRequested, this, &MainWindow::commitAndNewBuilderPiece);

    connect(m_formulaBuilderBar, &FormulaBuilderBar::acceptRequested, this, &MainWindow::acceptBuilderMode);
    connect(m_textBuilderBar, &TextBuilderBar::acceptRequested, this, &MainWindow::acceptBuilderMode);
    connect(m_planeBuilderBar, &PlaneBuilderBar::acceptRequested, this, &MainWindow::acceptBuilderMode);
    connect(m_tableBuilderBar, &TableBuilderBar::acceptRequested, this, &MainWindow::acceptBuilderMode);

    connect(m_formulaBuilderBar, &FormulaBuilderBar::cancelRequested, this, &MainWindow::exitBuilderMode);
    connect(m_textBuilderBar, &TextBuilderBar::cancelRequested, this, &MainWindow::exitBuilderMode);
    connect(m_planeBuilderBar, &PlaneBuilderBar::cancelRequested, this, &MainWindow::exitBuilderMode);
    connect(m_tableBuilderBar, &TableBuilderBar::cancelRequested, this, &MainWindow::exitBuilderMode);

    auto relayoutDock = [this](bool) {
        if (m_builderDockHost) {
            m_builderDockHost->updateGeometry();
        }
        if (m_builderDockContainer) {
            m_builderDockContainer->updateGeometry();
        }
        if (m_workspaceContainer && m_workspaceContainer->layout()) {
            m_workspaceContainer->layout()->activate();
        }
    };
    connect(m_formulaBuilderBar, &FormulaBuilderBar::inkPadVisibilityChanged, this, relayoutDock);
    connect(m_textBuilderBar, &TextBuilderBar::inkPadVisibilityChanged, this, relayoutDock);
    connect(m_tableBuilderBar, &TableBuilderBar::inkPadVisibilityChanged, this, relayoutDock);

    auto* escBuilder = new QShortcut(QKeySequence(Qt::Key_Escape), m_workspaceContainer);
    escBuilder->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escBuilder, &QShortcut::activated, this, [this]() {
        if (m_canvas && m_canvas->tool() == ToolKind::PinRegion) {
            m_canvas->cancelPinRegion();
            m_canvas->setTool(m_toolBeforePin);
            syncToolButton(m_toolBeforePin);
            if (m_btnPinSnippet) m_btnPinSnippet->setChecked(false);
            showFooterMessage(QStringLiteral("Captura de recorte cancelada."), 1800);
            return;
        }
        if (m_builderMode != BuilderMode::None) {
            exitBuilderMode();
        }
    });
}

void MainWindow::syncBuilderModeStrip() {
    auto setTab = [](QToolButton* b, bool on) {
        if (!b) return;
        const QSignalBlocker blk(b);
        b->setChecked(on);
    };
    setTab(m_btnModeTextTab, m_builderMode == BuilderMode::Text);
    setTab(m_btnModeFormulaTab, m_builderMode == BuilderMode::Formula);
    setTab(m_btnModeTableTab, m_builderMode == BuilderMode::Table);
    setTab(m_btnModePlaneTab, m_builderMode == BuilderMode::Plane);

    if (m_lblBuilderSessionInfo) {
        const int n = static_cast<int>(m_builderStagedPieces.size());
        const bool isReplacing = !m_builderReplaceTextIds.isEmpty() || !m_builderReplaceMathIds.isEmpty() ||
                                 !m_builderReplacePlaneIds.isEmpty() || !m_builderReplaceTableIds.isEmpty();
        if (n > 0 && isReplacing) {
            m_lblBuilderSessionInfo->setText(
                QStringLiteral("Edición: %1 bloque%2 separado%2 · clic en cualquiera de la hoja para editarlo")
                    .arg(n)
                    .arg(n == 1 ? QString() : QStringLiteral("s")));
        } else if (n > 0) {
            m_lblBuilderSessionInfo->setText(
                QStringLiteral("En sesión: %1 bloque%2 fijado%2 · clic en cualquiera de la hoja para editarlo")
                    .arg(n)
                    .arg(n == 1 ? QString() : QStringLiteral("s")));
        } else {
            m_lblBuilderSessionInfo->setText(
                QStringLiteral("Cambia entre Texto / Fórmula / Tabla / Plano sin perder lo escrito"));
        }
    }
}

void MainWindow::syncBuilderSnippetRouting() {
    if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        if (m_formulaBuilderBar) {
            m_formulaBuilderBar->setExternalSnippetSink([this](const QString& snip) {
                if (m_tableBuilderBar) m_tableBuilderBar->insertFormulaSnippet(snip);
            });
        }
        if (m_textBuilderBar) {
            m_textBuilderBar->setExternalSnippetSink([this](const QString& tok) {
                if (m_tableBuilderBar) m_tableBuilderBar->insertTextToken(tok);
            });
        }
    } else {
        if (m_formulaBuilderBar) m_formulaBuilderBar->setExternalSnippetSink({});
        if (m_textBuilderBar) m_textBuilderBar->setExternalSnippetSink({});
    }
}

void MainWindow::clearBuilderReplaceIds() {
    m_builderReplaceTextIds.clear();
    m_builderReplaceMathIds.clear();
    m_builderReplacePlaneIds.clear();
    m_builderReplaceTableIds.clear();
}

QSet<uint64_t> MainWindow::combinedBuilderReplaceIds() const {
    QSet<uint64_t> out;
    out.unite(m_builderReplaceTextIds);
    out.unite(m_builderReplaceMathIds);
    out.unite(m_builderReplacePlaneIds);
    out.unite(m_builderReplaceTableIds);
    return out;
}

bool MainWindow::stageCurrentActiveDraft(QPointF* nextAnchorOut) {
    if (!m_canvas || m_builderMode == BuilderMode::None) {
        return false;
    }
    const QPointF curAnchor = m_canvas->builderOverlayAnchor();
    const Notebook* nb = currentNotebookPtr();
    const double pgW = (nb && m_builderPageIdx >= 0 && m_builderPageIdx < nb->pages.size())
                           ? nb->pages[m_builderPageIdx].width
                           : kLetterWidthPt;
    if (nextAnchorOut) {
        *nextAnchorOut = curAnchor;
    }
    bool staged = false;
    double stepY = 0.0;

    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        const QString lx = m_formulaBuilderBar->resultLatex();
        if (!lx.trimmed().isEmpty()) {
            CanvasWidget::BuilderOverlayPiece piece;
            piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
            piece.mathItem.latex = lx;
            piece.mathItem.color = m_formulaBuilderBar->baseInkColor();
            piece.mathItem.fontSize = m_formulaBuilderBar->selectedFontSize();
            piece.mathItem.fontFamily = m_formulaBuilderBar->fontFamily().isEmpty()
                                            ? m_canvas->textFontFamily()
                                            : m_formulaBuilderBar->fontFamily();
            piece.mathItem.pos = curAnchor;
            piece.hasContent = true;
            piece.isModified = true;
            m_builderStagedPieces.push_back(piece);
            stepY = std::max(28.0, MathLayout::bounds(piece.mathItem).height() + 12.0);
            staged = true;
        }
    } else if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        const TextItem item = m_textBuilderBar->resultTextItem(curAnchor);
        if (!item.text.trimmed().isEmpty()) {
            CanvasWidget::BuilderOverlayPiece piece;
            piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
            piece.textItem = item;
            piece.hasContent = true;
            piece.isModified = true;
            m_builderStagedPieces.push_back(piece);
            stepY = std::max(28.0, item.fontSize * 1.9 + 8.0);
            staged = true;
        }
    } else if (m_builderMode == BuilderMode::Plane && m_planeBuilderBar) {
        if (m_planeBuilderBar->isModified() || m_planeBuilderBar->isEditMode()) {
            CanvasWidget::BuilderOverlayPiece piece;
            piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Plane;
            piece.planeItem = m_planeBuilderBar->resultPlane();
            piece.planeItem.originPage = curAnchor;
            piece.hasContent = true;
            piece.isModified = true;
            m_builderStagedPieces.push_back(piece);
            const QRectF b = PlaneRenderer::bounds(piece.planeItem);
            stepY = std::max(40.0, b.bottom() - curAnchor.y() + 16.0);
            staged = true;
        }
    } else if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        if (m_tableBuilderBar->isModified() || m_tableBuilderBar->isEditMode()) {
            CanvasWidget::BuilderOverlayPiece piece;
            piece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Table;
            piece.tableItem = m_tableBuilderBar->resultTable();
            piece.tableItem.pos = curAnchor;
            piece.hasContent = true;
            piece.isModified = true;
            m_builderStagedPieces.push_back(piece);
            stepY = std::max(40.0, TableRenderer::bounds(piece.tableItem, pgW).height() + 14.0);
            staged = true;
        }
    }

    if (staged) {
        m_canvas->setBuilderStagedPieces(m_builderStagedPieces);
        if (nextAnchorOut) {
            const double pgH = (nb && m_builderPageIdx >= 0 && m_builderPageIdx < nb->pages.size())
                                   ? nb->pages[m_builderPageIdx].height
                                   : kLetterHeightPt;
            *nextAnchorOut = QPointF(std::max(kLeftBindingMarginPt, curAnchor.x()),
                                     std::min(pgH - 60.0, curAnchor.y() + stepY));
        }
    }
    return staged;
}

void MainWindow::switchBuilderMode(BuilderMode targetMode) {
    if (!m_canvas || targetMode == BuilderMode::None) {
        return;
    }
    if (m_builderMode == BuilderMode::None) {
        if (targetMode == BuilderMode::Text) enterTextBuilderMode(false);
        else if (targetMode == BuilderMode::Formula) enterFormulaBuilderMode();
        else if (targetMode == BuilderMode::Table) enterTableBuilderMode(false);
        else if (targetMode == BuilderMode::Plane) enterPlaneBuilderMode(false, false);
        return;
    }
    if (m_builderMode == targetMode) {
        syncBuilderModeStrip();
        return;
    }

    // Preserve any live staged moves from the canvas before staging the current active draft.
    const auto liveStaged = m_canvas->builderStagedPieces();
    if (!liveStaged.isEmpty() || !m_builderStagedPieces.isEmpty()) {
        m_builderStagedPieces = liveStaged;
    }
    QPointF nextAnchor = m_canvas->builderOverlayAnchor();
    stageCurrentActiveDraft(&nextAnchor);

    const double baseFs = (m_canvas->preferredFontSize() > 0.0) ? m_canvas->preferredFontSize() : 15.0;
    m_builderMode = targetMode;
    m_canvas->setBuilderActiveTableCell(-1, -1);
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, nextAnchor);
    syncBuilderSnippetRouting();
    closeBuilderDrawer();

    if (targetMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_formulaBuilderBar);
        m_formulaBuilderBar->beginSession(m_canvas->textFontFamily(), m_canvas->color(), baseFs, QString(), false);
    } else if (targetMode == BuilderMode::Text && m_textBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_textBuilderBar);
        m_textBuilderBar->beginSession(m_canvas->textFontFamily(), m_canvas->color(), baseFs, TextItem{}, false);
    } else if (targetMode == BuilderMode::Table && m_tableBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_tableBuilderBar);
        const TableItem tbl = TableRenderer::makeDefaultTable(
            2, 2, nextAnchor, m_canvas->color(), std::min(15.0, baseFs), m_canvas->textFontFamily());
        m_tableBuilderBar->beginSession(tbl, false, 0, 0);
        m_tableBuilderBar->setInkPadVisible(true);
    } else if (targetMode == BuilderMode::Plane && m_planeBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_planeBuilderBar);
        PlaneItem pl = PlaneRenderer::makeDefaultPlane(
            false, nextAnchor, m_canvas->color(), std::max(1.3, m_canvas->strokeWidth()), m_canvas->textFontFamily());
        m_planeBuilderBar->beginSession(pl, false);
        showBuilderDrawer(m_planeBuilderBar->inspectorWidget(), QStringLiteral("Ejes, Líneas y Puntos"));
    }

    if (m_builderDockHost) m_builderDockHost->updateGeometry();
    if (m_builderDockContainer) {
        m_builderDockContainer->setVisible(true);
        m_builderDockContainer->updateGeometry();
    }
    syncBuilderModeStrip();
}

void MainWindow::showBuilderDrawer(QWidget* content, const QString& title) {
    if (!m_builderDrawer || !m_builderDrawerStack || !content) {
        return;
    }
    m_activeDrawerContent = content;
    m_lblBuilderDrawerTitle->setText(title);
    m_builderDrawerStack->setCurrentWidget(content);
    m_builderDrawer->setVisible(true);
    if (m_workspaceSplitter) {
        const int totalW = std::max(800, m_workspaceSplitter->width());
        const bool isPlaneInspector = (m_planeBuilderBar && content == m_planeBuilderBar->inspectorWidget());
        const int drW = isPlaneInspector ? 302 : 268;
        m_workspaceSplitter->setSizes({std::max(400, totalW - drW), drW});
    }
    auto syncBtn = [this, content](const QString& objName, QWidget* matchWidget) {
        if (auto* btn = findChild<QToolButton*>(objName)) {
            const QSignalBlocker blk(btn);
            btn->setChecked(matchWidget && content == matchWidget);
        }
    };
    syncBtn(QStringLiteral("btnFbTemplatesDrawer"), m_formulaBuilderBar ? m_formulaBuilderBar->templatesWidget() : nullptr);
    syncBtn(QStringLiteral("btnFbSymbolsDrawer"), m_formulaBuilderBar ? m_formulaBuilderBar->symbolsWidget() : nullptr);
    syncBtn(QStringLiteral("btnTbSymbolsDrawer"), m_textBuilderBar ? m_textBuilderBar->symbolsWidget() : nullptr);
    syncBtn(QStringLiteral("btnPbInspectorDrawer"), m_planeBuilderBar ? m_planeBuilderBar->inspectorWidget() : nullptr);
    syncBtn(QStringLiteral("btnTbCellTemplates"), m_formulaBuilderBar ? m_formulaBuilderBar->templatesWidget() : nullptr);
    syncBtn(QStringLiteral("btnTbCellMathSymbols"), m_formulaBuilderBar ? m_formulaBuilderBar->symbolsWidget() : nullptr);
    syncBtn(QStringLiteral("btnTbCellTextSymbols"), m_textBuilderBar ? m_textBuilderBar->symbolsWidget() : nullptr);
}

void MainWindow::toggleBuilderDrawer(QWidget* content, const QString& title) {
    if (!m_builderDrawer || !m_builderDrawerStack || !content) {
        return;
    }
    if (m_builderDrawer->isVisible() && m_activeDrawerContent == content) {
        closeBuilderDrawer();
        return;
    }
    showBuilderDrawer(content, title);
}

void MainWindow::captureActiveTabBuilderState(OpenNotebookTab& tab) {
    BuilderSessionState st;
    if (m_builderMode == BuilderMode::None || !m_canvas) {
        tab.builderState = st;
        return;
    }
    st.mode = m_builderMode;
    st.pageIdx = m_builderPageIdx;
    st.replaceTextIds = m_builderReplaceTextIds;
    st.replaceMathIds = m_builderReplaceMathIds;
    st.replacePlaneIds = m_builderReplacePlaneIds;
    st.replaceTableIds = m_builderReplaceTableIds;
    st.anchor = m_canvas->builderOverlayAnchor();
    const auto liveStaged = m_canvas->builderStagedPieces();
    st.stagedPieces = liveStaged.isEmpty() ? m_builderStagedPieces : liveStaged;
    if (m_builderDrawer && m_builderDrawer->isVisible() && m_activeDrawerContent) {
        st.drawerContent = m_activeDrawerContent;
        st.drawerTitle = m_lblBuilderDrawerTitle ? m_lblBuilderDrawerTitle->text() : QString();
    }

    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        st.editMode = m_formulaBuilderBar->isEditMode();
        st.formulaLatex = m_formulaBuilderBar->rawLatexText();
        st.formulaCursorPos = m_formulaBuilderBar->cursorPosition();
        st.formulaFontFamily = m_formulaBuilderBar->fontFamily();
        st.formulaBaseColor = m_formulaBuilderBar->baseInkColor();
        st.formulaFontSizePt = m_formulaBuilderBar->selectedFontSize();
        st.formulaInkVisible = m_formulaBuilderBar->isInkPadVisible();
    } else if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        st.editMode = m_textBuilderBar->isEditMode();
        st.textDraft = m_textBuilderBar->resultTextItem(st.anchor);
        st.textCursorPos = m_textBuilderBar->cursorPosition();
        st.textBaseColor = m_textBuilderBar->baseInkColor();
        st.textActiveColor = m_textBuilderBar->activeColor();
        st.textFontSizePt = m_textBuilderBar->selectedFontSize();
        st.textInkVisible = m_textBuilderBar->isInkPadVisible();
    } else if (m_builderMode == BuilderMode::Plane && m_planeBuilderBar) {
        st.editMode = m_planeBuilderBar->isEditMode();
        st.planeDraft = m_planeBuilderBar->resultPlane();
        st.planeDraft.originPage = st.anchor;
        st.planeTargetSpanPt = m_planeBuilderBar->targetSpanPt();
        for (int i = 0; i < 3; ++i) {
            st.planeCustomTicks[i] = m_planeBuilderBar->hasCustomTicks(i);
        }
    } else if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        st.editMode = m_tableBuilderBar->isEditMode();
        st.tableDraft = m_tableBuilderBar->resultTable();
        st.tableDraft.pos = st.anchor;
        st.tableActiveRow = m_tableBuilderBar->activeRow();
        st.tableActiveCol = m_tableBuilderBar->activeCol();
        st.tableCursorPos = m_tableBuilderBar->activeCursorPosition();
        st.tableInkVisible = m_tableBuilderBar->isInkPadVisible();
    }

    tab.builderState = std::move(st);

    // Hide live UI & overlay while leaving tab.builderState intact for instant restore.
    m_builderMode = BuilderMode::None;
    clearBuilderReplaceIds();
    m_builderStagedPieces.clear();
    syncBuilderSnippetRouting();
    closeBuilderDrawer();
    if (m_builderDockContainer) {
        m_builderDockContainer->setVisible(false);
    }
    m_canvas->clearBuilderOverlay();
}

void MainWindow::restoreActiveTabBuilderState(const OpenNotebookTab& tab, bool hadBuilderUi) {
    const BuilderSessionState& st = tab.builderState;
    if (st.mode == BuilderMode::None || !m_canvas || !tab.notebook || tab.notebook->pages.isEmpty()) {
        m_builderMode = BuilderMode::None;
        clearBuilderReplaceIds();
        m_builderStagedPieces.clear();
        syncBuilderSnippetRouting();
        closeBuilderDrawer();
        if (m_builderDockContainer) {
            m_builderDockContainer->setVisible(false);
        }
        if (m_canvas) {
            m_canvas->clearBuilderOverlay();
        }
        if (hadBuilderUi) {
            if (m_workspaceContainer && m_workspaceContainer->layout()) {
                m_workspaceContainer->layout()->activate();
            }
            if (m_canvas && !tab.openAtEndPending) {
                m_canvas->reapplyViewStateAnchor(tab.viewState);
                const uint64_t epoch = m_tabSwitchEpoch;
                const CanvasWidget::NotebookViewState vs = tab.viewState;
                QPointer<MainWindow> self(this);
                QTimer::singleShot(0, this, [self, epoch, vs]() {
                    if (!self || !self->m_canvas || self->m_tabSwitchEpoch != epoch) return;
                    self->m_canvas->reapplyViewStateAnchor(vs);
                });
            }
        }
        return;
    }

    const int maxPg = static_cast<int>(tab.notebook->pages.size()) - 1;
    m_builderMode = st.mode;
    m_builderPageIdx = std::clamp(st.pageIdx, 0, maxPg);
    m_builderReplaceTextIds = st.replaceTextIds;
    m_builderReplaceMathIds = st.replaceMathIds;
    m_builderReplacePlaneIds = st.replacePlaneIds;
    m_builderReplaceTableIds = st.replaceTableIds;
    m_builderStagedPieces = st.stagedPieces;

    m_canvas->setBuilderOverlayActive(true);
    m_canvas->setBuilderExcludedItemIds(combinedBuilderReplaceIds());
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, st.anchor);
    m_canvas->setBuilderStagedPieces(m_builderStagedPieces);
    syncBuilderSnippetRouting();

    if (st.mode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_formulaBuilderBar);
        m_builderDockContainer->setVisible(true);
        m_builderDockHost->updateGeometry();
        m_formulaBuilderBar->beginSession(
            st.formulaFontFamily.isEmpty() ? m_canvas->textFontFamily() : st.formulaFontFamily,
            st.formulaBaseColor.isValid() ? st.formulaBaseColor : m_canvas->color(),
            st.formulaFontSizePt > 0.0 ? st.formulaFontSizePt : 15.0,
            st.formulaLatex,
            st.editMode);
        m_formulaBuilderBar->setInkPadVisible(st.formulaInkVisible);
        m_formulaBuilderBar->restoreCursorPosition(st.formulaCursorPos);
    } else if (st.mode == BuilderMode::Text && m_textBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_textBuilderBar);
        m_builderDockContainer->setVisible(true);
        m_builderDockHost->updateGeometry();
        m_textBuilderBar->beginSession(
            !st.textDraft.fontFamily.isEmpty() ? st.textDraft.fontFamily : m_canvas->textFontFamily(),
            st.textBaseColor.isValid() ? st.textBaseColor : m_canvas->color(),
            st.textFontSizePt > 0.0 ? st.textFontSizePt : 15.0,
            st.textDraft,
            st.editMode);
        m_textBuilderBar->setActiveColor(st.textActiveColor);
        m_textBuilderBar->setInkPadVisible(st.textInkVisible);
        m_textBuilderBar->restoreCursorPosition(st.textCursorPos);
    } else if (st.mode == BuilderMode::Plane && m_planeBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_planeBuilderBar);
        m_builderDockContainer->setVisible(true);
        m_builderDockHost->updateGeometry();
        m_planeBuilderBar->beginSession(st.planeDraft, st.editMode);
        m_planeBuilderBar->restoreSessionMeta(st.planeTargetSpanPt, st.planeCustomTicks);
    } else if (st.mode == BuilderMode::Table && m_tableBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_tableBuilderBar);
        m_builderDockContainer->setVisible(true);
        m_builderDockHost->updateGeometry();
        m_tableBuilderBar->beginSession(st.tableDraft, st.editMode, st.tableActiveRow, st.tableActiveCol);
        m_tableBuilderBar->restoreSessionCursor(st.tableActiveRow, st.tableActiveCol, st.tableCursorPos, st.tableInkVisible);
    }
    syncBuilderModeStrip();

    if (st.drawerContent) {
        showBuilderDrawer(st.drawerContent, st.drawerTitle);
    } else {
        closeBuilderDrawer();
    }

    // Re-sync layout and re-apply exact page-space viewport anchor after dock/drawer resized the viewport.
    if (m_workspaceContainer && m_workspaceContainer->layout()) {
        m_workspaceContainer->layout()->activate();
    }
    if (m_canvas && !tab.openAtEndPending) {
        m_canvas->reapplyViewStateAnchor(tab.viewState);
        const uint64_t epoch = m_tabSwitchEpoch;
        const CanvasWidget::NotebookViewState vs = tab.viewState;
        QPointer<MainWindow> self(this);
        QTimer::singleShot(0, this, [self, epoch, vs]() {
            if (!self || !self->m_canvas || self->m_tabSwitchEpoch != epoch) return;
            self->m_canvas->reapplyViewStateAnchor(vs);
        });
    }
}

void MainWindow::closeBuilderDrawer() {
    if (m_builderDrawer) {
        m_builderDrawer->setVisible(false);
    }
    m_activeDrawerContent = nullptr;
    for (const QString& obj : {QStringLiteral("btnFbTemplatesDrawer"),
                               QStringLiteral("btnFbSymbolsDrawer"),
                               QStringLiteral("btnTbSymbolsDrawer"),
                               QStringLiteral("btnPbInspectorDrawer"),
                               QStringLiteral("btnTbCellTemplates"),
                               QStringLiteral("btnTbCellMathSymbols"),
                               QStringLiteral("btnTbCellTextSymbols")}) {
        if (auto* btn = findChild<QToolButton*>(obj)) {
            const QSignalBlocker blk(btn);
            btn->setChecked(false);
        }
    }
}

void MainWindow::scrollCanvasToPagePoint(int pageIdx, const QPointF& pagePos) {
    if (!m_canvas || !m_scrollArea) {
        return;
    }
    const QPointF wPt = m_canvas->pageToWidget(pageIdx, pagePos);
    const int vpH = m_scrollArea->viewport()->height();
    m_scrollArea->verticalScrollBar()->setValue(std::max(0, static_cast<int>(wPt.y() - vpH * 0.42)));
}

void MainWindow::syncToolbarFontSizeCombo(double ptSize) {
    if (!m_cmbFontSize || !m_canvas || m_canvas->preferredFontSize() <= 0.0) {
        return;
    }
    constexpr int kFontSizeDynamicRole = Qt::UserRole + 1;
    for (int i = 0; i < m_cmbFontSize->count(); ++i) {
        if (m_cmbFontSize->itemData(i, kFontSizeDynamicRole).toBool()) {
            continue;
        }
        if (std::abs(m_cmbFontSize->itemData(i).toDouble() - ptSize) < 0.25) {
            QSignalBlocker block(m_cmbFontSize);
            m_cmbFontSize->setCurrentIndex(i);
            m_canvas->setPreferredFontSize(ptSize);
            break;
        }
    }
}

void MainWindow::syncToolbarFontSizeForSelection() {
    if (!m_cmbFontSize || !m_canvas) {
        return;
    }
    constexpr int kFontSizeDynamicRole = Qt::UserRole + 1;
    static const QString kDefaultTip = QStringLiteral(
        "Tamaño para Pluma Escritura, Plantillas Matemáticas, Texto por teclado y selección actual");

    int pgTexts = -1;
    QVector<TextItem> selTexts;
    m_canvas->selectedTextsCopy(pgTexts, selTexts);
    int pgMaths = -1;
    QVector<MathItem> selMaths;
    m_canvas->selectedMathCopy(pgMaths, selMaths);

    bool hasSize = false;
    double minPt = 0.0;
    double maxPt = 0.0;
    auto accumulate = [&](double pt) {
        if (pt <= 0.0) {
            return;
        }
        if (!hasSize) {
            minPt = maxPt = pt;
            hasSize = true;
        } else {
            minPt = std::min(minPt, pt);
            maxPt = std::max(maxPt, pt);
        }
    };
    for (const auto& t : selTexts) {
        accumulate(t.fontSize);
    }
    for (const auto& m : selMaths) {
        accumulate(m.fontSize);
    }

    auto findDynamicIndex = [this]() -> int {
        for (int i = m_cmbFontSize->count() - 1; i >= 0; --i) {
            if (m_cmbFontSize->itemData(i, kFontSizeDynamicRole).toBool()) {
                return i;
            }
        }
        return -1;
    };
    auto removeDynamicItems = [this]() {
        for (int i = m_cmbFontSize->count() - 1; i >= 0; --i) {
            if (m_cmbFontSize->itemData(i, kFontSizeDynamicRole).toBool()) {
                m_cmbFontSize->removeItem(i);
            }
        }
    };
    auto setDynamicItem = [this, &findDynamicIndex](const QString& label, double data) {
        int dynIdx = findDynamicIndex();
        if (dynIdx < 0) {
            m_cmbFontSize->addItem(label, data);
            dynIdx = m_cmbFontSize->count() - 1;
            m_cmbFontSize->setItemData(dynIdx, true, kFontSizeDynamicRole);
        } else {
            m_cmbFontSize->setItemText(dynIdx, label);
            m_cmbFontSize->setItemData(dynIdx, data, Qt::UserRole);
        }
        m_cmbFontSize->setCurrentIndex(dynIdx);
    };

    if (!hasSize) {
        const double prefPt = m_canvas->preferredFontSize();
        const int dynIdx = findDynamicIndex();
        int targetIdx = -1;
        for (int i = 0; i < m_cmbFontSize->count(); ++i) {
            if (m_cmbFontSize->itemData(i, kFontSizeDynamicRole).toBool()) {
                continue;
            }
            if (std::abs(m_cmbFontSize->itemData(i).toDouble() - prefPt) < 0.25) {
                targetIdx = i;
                break;
            }
        }
        if (dynIdx >= 0 || (targetIdx >= 0 && m_cmbFontSize->currentIndex() != targetIdx)) {
            QSignalBlocker block(m_cmbFontSize);
            removeDynamicItems();
            if (targetIdx >= 0) {
                m_cmbFontSize->setCurrentIndex(targetIdx);
            }
        }
        if (m_cmbFontSize->toolTip() != kDefaultTip) {
            m_cmbFontSize->setToolTip(kDefaultTip);
        }
        return;
    }

    if (std::abs(maxPt - minPt) < 0.25) {
        const double pt = minPt;
        int presetIdx = -1;
        for (int i = 0; i < m_cmbFontSize->count(); ++i) {
            if (m_cmbFontSize->itemData(i, kFontSizeDynamicRole).toBool()) {
                continue;
            }
            const double d = m_cmbFontSize->itemData(i).toDouble();
            if (d > 0.0 && std::abs(d - pt) < 0.25) {
                presetIdx = i;
                break;
            }
        }
        QSignalBlocker block(m_cmbFontSize);
        if (presetIdx >= 0) {
            removeDynamicItems();
            m_cmbFontSize->setCurrentIndex(presetIdx);
        } else {
            const double rounded = std::round(pt * 10.0) / 10.0;
            const QString label = QStringLiteral("%1 pt").arg(QString::number(rounded, 'g', 4));
            setDynamicItem(label, rounded);
        }
        if (m_cmbFontSize->toolTip() != kDefaultTip) {
            m_cmbFontSize->setToolTip(kDefaultTip);
        }
        return;
    }

    QSignalBlocker block(m_cmbFontSize);
    setDynamicItem(QStringLiteral("Varios"), -1.0);
    const double minR = std::round(minPt * 10.0) / 10.0;
    const double maxR = std::round(maxPt * 10.0) / 10.0;
    m_cmbFontSize->setToolTip(
        QStringLiteral("Varios tamaños seleccionados (%1–%2 pt)")
            .arg(QString::number(minR, 'g', 4), QString::number(maxR, 'g', 4)));
}

void MainWindow::enterFormulaBuilderMode(const QString& initialLatex,
                                         bool editMode,
                                         int editPage,
                                         const QVector<uint64_t>& replaceIds,
                                         const QPointF& seedAnchor,
                                         double seedFontSize,
                                         const QColor& seedColor) {
    if (!m_canvas || !currentNotebookPtr() || !m_formulaBuilderBar) {
        return;
    }
    if (m_builderMode != BuilderMode::None) {
        exitBuilderMode();
    }
    if (m_centralStack && m_scrollArea && m_centralStack->currentWidget() != m_scrollArea) {
        m_centralStack->setCurrentWidget(m_scrollArea);
    }

    int pgIdx = editPage;
    QPointF anchor = seedAnchor;
    if (!editMode || pgIdx < 0) {
        anchor = m_canvas->suggestedBuilderAnchor(pgIdx);
    }
    m_builderMode = BuilderMode::Formula;
    m_builderPageIdx = pgIdx;
    clearBuilderReplaceIds();
    if (editMode) {
        m_builderReplaceMathIds = QSet<uint64_t>(replaceIds.begin(), replaceIds.end());
    }
    m_builderStagedPieces.clear();

    m_canvas->setBuilderOverlayActive(true);
    m_canvas->setBuilderExcludedItemIds(combinedBuilderReplaceIds());
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, anchor);
    m_canvas->setBuilderStagedPieces({});
    m_canvas->setBuilderActiveTableCell(-1, -1);
    syncBuilderSnippetRouting();

    const double fs = (seedFontSize > 0.0) ? seedFontSize
                                           : (m_canvas->preferredFontSize() > 0.0 ? m_canvas->preferredFontSize() : 15.0);
    const QColor col = seedColor.isValid() ? seedColor : m_canvas->color();

    m_builderDockHost->setCurrentWidget(m_formulaBuilderBar);
    m_builderDockContainer->setVisible(true);
    m_builderDockHost->updateGeometry();
    closeBuilderDrawer();
    syncBuilderModeStrip();
    m_formulaBuilderBar->beginSession(m_canvas->textFontFamily(), col, fs, initialLatex, editMode);
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    scrollCanvasToPagePoint(m_builderPageIdx, m_canvas->builderOverlayAnchor());
    showFooterMessage(QStringLiteral("Modo Fórmulas: clic/arrastra «Aquí» directamente en tu hoja · Tab sale a la línea central · Esc cancela"), 5000);
}

void MainWindow::enterTextBuilderMode(bool editSelected) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || !m_textBuilderBar) {
        return;
    }
    if (m_builderMode != BuilderMode::None) {
        exitBuilderMode();
    }
    if (m_centralStack && m_scrollArea && m_centralStack->currentWidget() != m_scrollArea) {
        m_centralStack->setCurrentWidget(m_scrollArea);
    }

    int pgIdx = -1;
    QVector<uint64_t> replaceIds;
    TextItem seed;
    const double initialSize = (m_canvas->preferredFontSize() > 0.0) ? m_canvas->preferredFontSize() : 15.0;
    if (editSelected) {
        QVector<TextItem> selected;
        if (!m_canvas->selectedTextsCopy(pgIdx, selected)) {
            const int curPg = std::clamp(m_canvas->currentPageIndex(), 0,
                                         !nb->pages.isEmpty() ? static_cast<int>(nb->pages.size()) - 1 : 0);
            if (curPg < nb->pages.size() && nb->pages[curPg].texts.size() == 1) {
                pgIdx = curPg;
                selected.push_back(nb->pages[curPg].texts.first());
            } else {
                showFooterMessage(QStringLiteral("Selecciona el texto que quieres editar con Marco/Lazo."), 3500);
                return;
            }
        }
        if (selected.size() >= 2) {
            enterMultiPieceEditMode(pgIdx, selected, {}, {}, {});
            return;
        }
        for (const auto& t : selected) replaceIds.push_back(t.id);
        seed = TextBuilderDialog::combineTextItemsSeed(selected, m_canvas->textFontFamily(), m_canvas->color(), initialSize);
    }

    QPointF anchor = seed.pos;
    if (!editSelected || pgIdx < 0 || anchor.isNull()) {
        anchor = m_canvas->suggestedBuilderAnchor(pgIdx);
    }

    m_builderMode = BuilderMode::Text;
    m_builderPageIdx = pgIdx;
    clearBuilderReplaceIds();
    if (editSelected) {
        m_builderReplaceTextIds = QSet<uint64_t>(replaceIds.begin(), replaceIds.end());
    }
    m_builderStagedPieces.clear();

    m_canvas->setBuilderOverlayActive(true);
    m_canvas->setBuilderExcludedItemIds(combinedBuilderReplaceIds());
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, anchor);
    m_canvas->setBuilderStagedPieces({});
    m_canvas->setBuilderActiveTableCell(-1, -1);
    syncBuilderSnippetRouting();

    m_builderDockHost->setCurrentWidget(m_textBuilderBar);
    m_builderDockContainer->setVisible(true);
    m_builderDockHost->updateGeometry();
    closeBuilderDrawer();
    syncBuilderModeStrip();
    m_textBuilderBar->beginSession(
        editSelected && !seed.fontFamily.isEmpty() ? seed.fontFamily : m_canvas->textFontFamily(),
        editSelected && seed.color.isValid() ? seed.color : m_canvas->color(),
        editSelected && seed.fontSize > 0.0 ? seed.fontSize : initialSize,
        seed,
        editSelected);
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    scrollCanvasToPagePoint(m_builderPageIdx, m_canvas->builderOverlayAnchor());
    showFooterMessage(QStringLiteral("Modo Texto: clic/arrastra «Aquí» en tu hoja · Fijar y nueva para varios bloques · Esc cancela"), 5000);
}

void MainWindow::enterPlaneBuilderMode(bool is3D, bool editMode, int editPage, uint64_t replacePlaneId) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || !m_planeBuilderBar) {
        return;
    }
    if (m_builderMode != BuilderMode::None) {
        exitBuilderMode();
    }
    if (m_centralStack && m_scrollArea && m_centralStack->currentWidget() != m_scrollArea) {
        m_centralStack->setCurrentWidget(m_scrollArea);
    }

    int pgIdx = editPage;
    PlaneItem initial;
    if (editMode && pgIdx >= 0 && pgIdx < nb->pages.size() && replacePlaneId != 0) {
        bool found = false;
        for (const auto& pl : nb->pages[pgIdx].planes) {
            if (pl.id == replacePlaneId) {
                initial = pl;
                found = true;
                break;
            }
        }
        if (!found) return;
    } else {
        const QPointF origin = m_canvas->suggestedNewPlaneOrigin(pgIdx);
        initial = PlaneRenderer::makeDefaultPlane(
            is3D, origin, m_canvas->color(), std::max(1.3, m_canvas->strokeWidth()), m_canvas->textFontFamily());
    }

    m_builderMode = BuilderMode::Plane;
    m_builderPageIdx = pgIdx;
    clearBuilderReplaceIds();
    if (editMode && replacePlaneId != 0) {
        m_builderReplacePlaneIds.insert(replacePlaneId);
    }
    m_builderStagedPieces.clear();

    m_canvas->setBuilderOverlayActive(true);
    m_canvas->setBuilderExcludedItemIds(combinedBuilderReplaceIds());
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, initial.originPage);
    m_canvas->setBuilderStagedPieces({});
    m_canvas->setBuilderActiveTableCell(-1, -1);
    syncBuilderSnippetRouting();

    m_builderDockHost->setCurrentWidget(m_planeBuilderBar);
    m_builderDockContainer->setVisible(true);
    m_builderDockHost->updateGeometry();
    m_planeBuilderBar->beginSession(initial, editMode);
    syncBuilderModeStrip();
    toggleBuilderDrawer(m_planeBuilderBar->inspectorWidget(), QStringLiteral("Ejes, Líneas y Puntos"));
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    scrollCanvasToPagePoint(m_builderPageIdx, m_canvas->builderOverlayAnchor());
    showFooterMessage(QStringLiteral("Modo Planos: arrastra el plano en la hoja · edita ejes y puntos a la derecha · Esc cancela"), 5000);
}

void MainWindow::enterTableBuilderMode(bool editMode, int editPage, uint64_t replaceTableId) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || !m_tableBuilderBar) {
        return;
    }
    if (m_builderMode != BuilderMode::None) {
        exitBuilderMode();
    }
    if (m_centralStack && m_scrollArea && m_centralStack->currentWidget() != m_scrollArea) {
        m_centralStack->setCurrentWidget(m_scrollArea);
    }

    int pgIdx = editPage;
    TableItem initial;
    if (editMode && pgIdx >= 0 && pgIdx < nb->pages.size() && replaceTableId != 0) {
        bool found = false;
        for (const auto& tbl : nb->pages[pgIdx].tables) {
            if (tbl.id == replaceTableId) {
                initial = tbl;
                found = true;
                break;
            }
        }
        if (!found) return;
    } else {
        const QPointF anchor = m_canvas->suggestedBuilderAnchor(pgIdx);
        const double fs = (m_canvas->preferredFontSize() > 0.0) ? std::min(15.0, m_canvas->preferredFontSize()) : 12.0;
        initial = TableRenderer::makeDefaultTable(2, 2, anchor, m_canvas->color(), fs, m_canvas->textFontFamily());
    }

    m_builderMode = BuilderMode::Table;
    m_builderPageIdx = pgIdx;
    clearBuilderReplaceIds();
    if (editMode && replaceTableId != 0) {
        m_builderReplaceTableIds.insert(replaceTableId);
    }
    m_builderStagedPieces.clear();

    m_canvas->setBuilderOverlayActive(true);
    m_canvas->setBuilderExcludedItemIds(combinedBuilderReplaceIds());
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, initial.pos);
    m_canvas->setBuilderStagedPieces({});
    syncBuilderSnippetRouting();

    m_builderDockHost->setCurrentWidget(m_tableBuilderBar);
    m_builderDockContainer->setVisible(true);
    m_builderDockHost->updateGeometry();
    closeBuilderDrawer();
    m_tableBuilderBar->beginSession(initial, editMode, 0, 0);
    m_tableBuilderBar->setInkPadVisible(true);
    syncBuilderModeStrip();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    scrollCanvasToPagePoint(m_builderPageIdx, m_canvas->builderOverlayAnchor());
    showFooterMessage(QStringLiteral("Modo Tablas: clic en cualquier celda de la hoja para editarla · alterna Texto/Fórmula · cambia de modo arriba sin perder nada"), 5000);
}

void MainWindow::enterMultiPieceEditMode(int pageIdx,
                                         const QVector<TextItem>& texts,
                                         const QVector<MathItem>& maths,
                                         const QVector<TableItem>& tables,
                                         const QVector<PlaneItem>& planes) {
    Notebook* nb = currentNotebookPtr();
    if (!m_canvas || !nb || pageIdx < 0 || pageIdx >= nb->pages.size()) {
        return;
    }

    QVector<CanvasWidget::BuilderOverlayPiece> allPieces;
    allPieces.reserve(texts.size() + maths.size() + tables.size() + planes.size());
    for (const auto& t : texts) {
        CanvasWidget::BuilderOverlayPiece p;
        p.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
        p.textItem = t;
        p.hasContent = true;
        p.isModified = true;
        allPieces.push_back(p);
    }
    for (const auto& m : maths) {
        CanvasWidget::BuilderOverlayPiece p;
        p.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
        p.mathItem = m;
        p.hasContent = true;
        p.isModified = true;
        allPieces.push_back(p);
    }
    for (const auto& tbl : tables) {
        CanvasWidget::BuilderOverlayPiece p;
        p.kind = CanvasWidget::BuilderOverlayPiece::Kind::Table;
        p.tableItem = tbl;
        TableRenderer::ensureGridShape(p.tableItem);
        p.hasContent = true;
        p.isModified = true;
        allPieces.push_back(p);
    }
    for (const auto& pl : planes) {
        CanvasWidget::BuilderOverlayPiece p;
        p.kind = CanvasWidget::BuilderOverlayPiece::Kind::Plane;
        p.planeItem = pl;
        p.hasContent = true;
        p.isModified = true;
        allPieces.push_back(p);
    }
    if (allPieces.isEmpty()) {
        return;
    }

    auto piecePos = [](const CanvasWidget::BuilderOverlayPiece& p) -> QPointF {
        if (p.kind == CanvasWidget::BuilderOverlayPiece::Kind::Text) return p.textItem.pos;
        if (p.kind == CanvasWidget::BuilderOverlayPiece::Kind::Math) return p.mathItem.pos;
        if (p.kind == CanvasWidget::BuilderOverlayPiece::Kind::Table) return p.tableItem.pos;
        return p.planeItem.originPage;
    };
    auto pieceFs = [](const CanvasWidget::BuilderOverlayPiece& p) -> double {
        if (p.kind == CanvasWidget::BuilderOverlayPiece::Kind::Text) return p.textItem.fontSize > 0.0 ? p.textItem.fontSize : 15.0;
        if (p.kind == CanvasWidget::BuilderOverlayPiece::Kind::Math) return p.mathItem.fontSize > 0.0 ? p.mathItem.fontSize : 15.0;
        if (p.kind == CanvasWidget::BuilderOverlayPiece::Kind::Table) return p.tableItem.fontSize > 0.0 ? p.tableItem.fontSize : 12.0;
        return 12.0;
    };

    std::stable_sort(allPieces.begin(), allPieces.end(), [&](const auto& a, const auto& b) {
        const QPointF pa = piecePos(a);
        const QPointF pb = piecePos(b);
        const double rowTol = std::max(pieceFs(a), pieceFs(b)) * 0.65;
        if (std::abs(pa.y() - pb.y()) > rowTol) {
            return pa.y() < pb.y();
        }
        return pa.x() < pb.x();
    });

    // Preserve Table > Plane initial activation when mixed with Text/Math; otherwise open the first block in reading order.
    int activeIdx = 0;
    bool foundTable = false;
    for (int i = 0; i < allPieces.size(); ++i) {
        if (allPieces[i].kind == CanvasWidget::BuilderOverlayPiece::Kind::Table) {
            activeIdx = i;
            foundTable = true;
            break;
        }
    }
    if (!foundTable) {
        for (int i = 0; i < allPieces.size(); ++i) {
            if (allPieces[i].kind == CanvasWidget::BuilderOverlayPiece::Kind::Plane) {
                activeIdx = i;
                break;
            }
        }
    }

    if (m_builderMode != BuilderMode::None) {
        exitBuilderMode();
    }
    if (m_centralStack && m_scrollArea && m_centralStack->currentWidget() != m_scrollArea) {
        m_centralStack->setCurrentWidget(m_scrollArea);
    }

    m_builderPageIdx = pageIdx;
    clearBuilderReplaceIds();
    for (const auto& t : texts) m_builderReplaceTextIds.insert(t.id);
    for (const auto& m : maths) m_builderReplaceMathIds.insert(m.id);
    for (const auto& tbl : tables) m_builderReplaceTableIds.insert(tbl.id);
    for (const auto& pl : planes) m_builderReplacePlaneIds.insert(pl.id);

    const CanvasWidget::BuilderOverlayPiece picked = allPieces.takeAt(activeIdx);
    m_builderStagedPieces = allPieces;

    if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Math) {
        m_builderMode = BuilderMode::Formula;
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Text) {
        m_builderMode = BuilderMode::Text;
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Plane) {
        m_builderMode = BuilderMode::Plane;
    } else {
        m_builderMode = BuilderMode::Table;
    }

    m_canvas->setBuilderOverlayActive(true);
    m_canvas->setBuilderExcludedItemIds(combinedBuilderReplaceIds());
    m_canvas->setBuilderStagedPieces(m_builderStagedPieces);
    m_canvas->setBuilderActivePiece(picked);
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, piecePos(picked));
    m_canvas->setBuilderActiveTableCell(-1, -1);
    syncBuilderSnippetRouting();
    closeBuilderDrawer();

    if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Math && m_formulaBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_formulaBuilderBar);
        m_formulaBuilderBar->beginSession(
            picked.mathItem.fontFamily.isEmpty() ? m_canvas->textFontFamily() : picked.mathItem.fontFamily,
            picked.mathItem.color.isValid() ? picked.mathItem.color : m_canvas->color(),
            picked.mathItem.fontSize > 0.0 ? picked.mathItem.fontSize : 15.0,
            picked.mathItem.latex,
            false);
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Text && m_textBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_textBuilderBar);
        m_textBuilderBar->beginSession(
            picked.textItem.fontFamily.isEmpty() ? m_canvas->textFontFamily() : picked.textItem.fontFamily,
            picked.textItem.color.isValid() ? picked.textItem.color : m_canvas->color(),
            picked.textItem.fontSize > 0.0 ? picked.textItem.fontSize : 15.0,
            picked.textItem,
            false);
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Plane && m_planeBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_planeBuilderBar);
        m_planeBuilderBar->beginSession(picked.planeItem, false);
        m_planeBuilderBar->markModified();
        showBuilderDrawer(m_planeBuilderBar->inspectorWidget(), QStringLiteral("Ejes, Líneas y Puntos"));
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Table && m_tableBuilderBar) {
        m_builderDockHost->setCurrentWidget(m_tableBuilderBar);
        m_tableBuilderBar->beginSession(picked.tableItem, false, 0, 0);
        m_tableBuilderBar->markModified();
        m_tableBuilderBar->setInkPadVisible(true);
    }

    if (m_builderDockHost) m_builderDockHost->updateGeometry();
    if (m_builderDockContainer) {
        m_builderDockContainer->setVisible(true);
        m_builderDockContainer->updateGeometry();
    }
    syncBuilderModeStrip();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    scrollCanvasToPagePoint(m_builderPageIdx, m_canvas->builderOverlayAnchor());
    const int totalCount = static_cast<int>(m_builderStagedPieces.size() + 1);
    showFooterMessage(
        QStringLiteral("Edición por partes: %1 bloques separados · clic en cualquier caja verde para editarlo · Insertar aplica todo (Esc cancela)")
            .arg(totalCount),
        5500);
}

void MainWindow::commitAndNewBuilderPiece() {
    if (!m_canvas || m_builderMode == BuilderMode::None) {
        return;
    }
    const auto liveStaged = m_canvas->builderStagedPieces();
    if (!liveStaged.isEmpty() || !m_builderStagedPieces.isEmpty()) {
        m_builderStagedPieces = liveStaged;
    }
    QPointF nextAnchor = m_canvas->builderOverlayAnchor();
    if (m_builderMode == BuilderMode::Plane && m_planeBuilderBar) {
        m_planeBuilderBar->markModified();
    } else if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        m_tableBuilderBar->markModified();
    }
    if (!stageCurrentActiveDraft(&nextAnchor)) {
        return;
    }
    m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, nextAnchor);
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        m_formulaBuilderBar->clearEditor();
    } else if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        m_textBuilderBar->clearEditor();
    } else if (m_builderMode == BuilderMode::Plane && m_planeBuilderBar) {
        const PlaneItem pl = PlaneRenderer::makeDefaultPlane(
            false, nextAnchor, m_canvas->color(), std::max(1.3, m_canvas->strokeWidth()), m_canvas->textFontFamily());
        m_planeBuilderBar->beginSession(pl, false);
    } else if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        const double fs = (m_canvas->preferredFontSize() > 0.0) ? std::min(15.0, m_canvas->preferredFontSize()) : 12.0;
        const TableItem tbl = TableRenderer::makeDefaultTable(2, 2, nextAnchor, m_canvas->color(), fs, m_canvas->textFontFamily());
        m_tableBuilderBar->beginSession(tbl, false, 0, 0);
    }
    syncBuilderModeStrip();
}

void MainWindow::swapStagedBuilderPiece(int idx) {
    if (!m_canvas || idx < 0 || idx >= m_builderStagedPieces.size()) {
        return;
    }
    const auto liveStaged = m_canvas->builderStagedPieces();
    if (idx < liveStaged.size()) {
        m_builderStagedPieces = liveStaged;
    }
    const CanvasWidget::BuilderOverlayPiece picked = m_builderStagedPieces.takeAt(idx);
    // Stage whatever is currently active (if non-empty / modified), even if it's a DIFFERENT builder kind!
    stageCurrentActiveDraft(nullptr);
    m_canvas->setBuilderStagedPieces(m_builderStagedPieces);
    closeBuilderDrawer();

    if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Math && m_formulaBuilderBar) {
        m_builderMode = BuilderMode::Formula;
        m_canvas->setBuilderActiveTableCell(-1, -1);
        syncBuilderSnippetRouting();
        m_builderDockHost->setCurrentWidget(m_formulaBuilderBar);
        m_canvas->setBuilderActivePiece(picked);
        m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, picked.mathItem.pos);
        m_formulaBuilderBar->beginSession(
            picked.mathItem.fontFamily.isEmpty() ? m_canvas->textFontFamily() : picked.mathItem.fontFamily,
            picked.mathItem.color.isValid() ? picked.mathItem.color : m_canvas->color(),
            picked.mathItem.fontSize > 0.0 ? picked.mathItem.fontSize : 15.0,
            picked.mathItem.latex,
            false);
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Text && m_textBuilderBar) {
        m_builderMode = BuilderMode::Text;
        m_canvas->setBuilderActiveTableCell(-1, -1);
        syncBuilderSnippetRouting();
        m_builderDockHost->setCurrentWidget(m_textBuilderBar);
        m_canvas->setBuilderActivePiece(picked);
        m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, picked.textItem.pos);
        m_textBuilderBar->beginSession(
            picked.textItem.fontFamily.isEmpty() ? m_canvas->textFontFamily() : picked.textItem.fontFamily,
            picked.textItem.color.isValid() ? picked.textItem.color : m_canvas->color(),
            picked.textItem.fontSize > 0.0 ? picked.textItem.fontSize : 15.0,
            picked.textItem,
            false);
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Plane && m_planeBuilderBar) {
        m_builderMode = BuilderMode::Plane;
        m_canvas->setBuilderActiveTableCell(-1, -1);
        syncBuilderSnippetRouting();
        m_builderDockHost->setCurrentWidget(m_planeBuilderBar);
        m_canvas->setBuilderActivePiece(picked);
        m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, picked.planeItem.originPage);
        m_planeBuilderBar->beginSession(picked.planeItem, false);
        m_planeBuilderBar->markModified();
        showBuilderDrawer(m_planeBuilderBar->inspectorWidget(), QStringLiteral("Ejes, Líneas y Puntos"));
    } else if (picked.kind == CanvasWidget::BuilderOverlayPiece::Kind::Table && m_tableBuilderBar) {
        m_builderMode = BuilderMode::Table;
        syncBuilderSnippetRouting();
        m_builderDockHost->setCurrentWidget(m_tableBuilderBar);
        m_canvas->setBuilderActivePiece(picked);
        m_canvas->setBuilderOverlayAnchor(m_builderPageIdx, picked.tableItem.pos);
        m_tableBuilderBar->beginSession(picked.tableItem, false, 0, 0);
        m_tableBuilderBar->markModified();
    }
    if (m_builderDockHost) m_builderDockHost->updateGeometry();
    if (m_builderDockContainer) {
        m_builderDockContainer->setVisible(true);
        m_builderDockContainer->updateGeometry();
    }
    syncBuilderModeStrip();
}

void MainWindow::acceptBuilderMode() {
    if (!m_canvas || m_builderMode == BuilderMode::None) {
        return;
    }
    const auto liveStaged = m_canvas->builderStagedPieces();
    if (!liveStaged.isEmpty() || !m_builderStagedPieces.isEmpty()) {
        m_builderStagedPieces = liveStaged;
    }
    const int pg = m_builderPageIdx;
    const QPointF anchor = m_canvas->builderOverlayAnchor();
    const QSet<uint64_t> repTexts = m_builderReplaceTextIds;
    const QSet<uint64_t> repMaths = m_builderReplaceMathIds;
    const QSet<uint64_t> repPlanes = m_builderReplacePlaneIds;
    const QSet<uint64_t> repTables = m_builderReplaceTableIds;

    QVector<TextItem> texts;
    QVector<MathItem> maths;
    QVector<PlaneItem> planes;
    QVector<TableItem> tables;

    auto collectPiece = [&](const CanvasWidget::BuilderOverlayPiece& sp) {
        if (sp.kind == CanvasWidget::BuilderOverlayPiece::Kind::Text && !sp.textItem.text.trimmed().isEmpty()) {
            texts.push_back(sp.textItem);
        } else if (sp.kind == CanvasWidget::BuilderOverlayPiece::Kind::Math && !sp.mathItem.latex.trimmed().isEmpty()) {
            maths.push_back(sp.mathItem);
        } else if (sp.kind == CanvasWidget::BuilderOverlayPiece::Kind::Plane) {
            planes.push_back(sp.planeItem);
        } else if (sp.kind == CanvasWidget::BuilderOverlayPiece::Kind::Table) {
            tables.push_back(sp.tableItem);
        }
    };
    for (const auto& sp : m_builderStagedPieces) {
        collectPiece(sp);
    }

    double syncFs = -1.0;
    if (m_builderMode == BuilderMode::Formula && m_formulaBuilderBar) {
        syncFs = m_formulaBuilderBar->selectedFontSize();
        const QString activeLx = m_formulaBuilderBar->resultLatex();
        if (!activeLx.trimmed().isEmpty()) {
            MathItem active;
            active.latex = activeLx;
            active.color = m_formulaBuilderBar->baseInkColor();
            active.fontSize = syncFs;
            active.fontFamily = m_formulaBuilderBar->fontFamily().isEmpty()
                                    ? m_canvas->textFontFamily()
                                    : m_formulaBuilderBar->fontFamily();
            active.pos = anchor;
            maths.push_back(active);
        }
    } else if (m_builderMode == BuilderMode::Text && m_textBuilderBar) {
        syncFs = m_textBuilderBar->selectedFontSize();
        const TextItem active = m_textBuilderBar->resultTextItem(anchor);
        if (!active.text.trimmed().isEmpty()) {
            texts.push_back(active);
        }
    } else if (m_builderMode == BuilderMode::Plane && m_planeBuilderBar) {
        if (m_planeBuilderBar->isModified() || m_planeBuilderBar->isEditMode() || m_builderStagedPieces.isEmpty()) {
            PlaneItem plane = m_planeBuilderBar->resultPlane();
            plane.originPage = anchor;
            planes.push_back(plane);
        }
    } else if (m_builderMode == BuilderMode::Table && m_tableBuilderBar) {
        syncFs = m_tableBuilderBar->selectedFontSize();
        if (m_tableBuilderBar->isModified() || m_tableBuilderBar->isEditMode() || m_builderStagedPieces.isEmpty()) {
            TableItem tbl = m_tableBuilderBar->resultTable();
            tbl.pos = anchor;
            tables.push_back(tbl);
        }
    }

    if (syncFs > 0.0) {
        syncToolbarFontSizeCombo(syncFs);
    }
    const int totalItems = static_cast<int>(texts.size() + maths.size() + planes.size() + tables.size());
    exitBuilderMode();
    if (totalItems > 0 || !repTexts.isEmpty() || !repMaths.isEmpty() || !repPlanes.isEmpty() || !repTables.isEmpty()) {
        m_canvas->commitBuilderSession(pg, texts, maths, planes, tables, repTexts, repMaths, repPlanes, repTables);
        showFooterMessage(
            totalItems > 1
                ? QStringLiteral("%1 bloques aplicados en un solo paso (Ctrl+Z deshace todo).").arg(totalItems)
                : (!tables.isEmpty()
                       ? QStringLiteral("Tabla aplicada.")
                       : (!planes.isEmpty()
                              ? QStringLiteral("Plano aplicado.")
                              : (!maths.isEmpty() ? QStringLiteral("Fórmula aplicada.") : QStringLiteral("Texto aplicado.")))),
            3500);
    }
}

void MainWindow::exitBuilderMode() {
    if (auto* tab = activeTab()) {
        tab->builderState = BuilderSessionState{};
    }
    m_builderMode = BuilderMode::None;
    clearBuilderReplaceIds();
    m_builderStagedPieces.clear();
    syncBuilderSnippetRouting();
    closeBuilderDrawer();
    if (m_builderDockContainer) {
        m_builderDockContainer->setVisible(false);
    }
    if (m_canvas) {
        m_canvas->setBuilderActiveTableCell(-1, -1);
        m_canvas->clearBuilderOverlay();
        m_canvas->setTool(ToolKind::Lasso);
    }
    if (m_btnPinSnippet) {
        m_btnPinSnippet->setChecked(false);
    }
    syncToolButton(ToolKind::Lasso);
    if (m_tabBar && m_activeTab >= 0 && m_activeTab < m_tabs.size()) {
        updateTabPresentation(m_activeTab);
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_builderMode != BuilderMode::None) {
        exitBuilderMode();
    }
    captureActiveTabViewState();
    saveSessionTabs();
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].dirty && !m_tabs[i].filePath.isEmpty()) {
            saveTab(i, false);
        }
    }
    event->accept();
}

}  // namespace judanotes
