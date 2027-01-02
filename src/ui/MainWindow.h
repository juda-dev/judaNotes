#pragma once

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "model/NoteTypes.h"
#include "ui/CanvasWidget.h"

#include <QMainWindow>
#include <QPair>
#include <QPixmap>
#include <QPointer>
#include <QTimer>
#include <QVector>
#include <memory>

class QAction;
class QActionGroup;
class QCheckBox;
class QComboBox;
class QDialog;
class QDockWidget;
class QEvent;
class QFileSystemModel;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QToolButton;
class QTreeView;
class QUndoGroup;
class QUndoStack;

namespace judanotes {

class FloatingPinWidget;
class FormulaBuilderBar;
class PlaneBuilderBar;
class TableBuilderBar;
class TextBuilderBar;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString& initialFile = QString(), QWidget* parent = nullptr);
    ~MainWindow() override;

    bool openNotebookFile(const QString& path);
    void openNewLauncherTab();
    void switchToTab(int index);
    bool closeTab(int index);
    int tabCount() const { return static_cast<int>(m_tabs.size()); }
    int activeTabIndex() const { return m_activeTab; }
    QString selectedTreeDirectory() const;
    void selectTreeRoot();
    bool renameTreePath(const QString& oldPath, const QString& newBaseName, QString* errorOut = nullptr);
    bool deleteTreePath(const QString& targetPath, QString* errorOut = nullptr);

    bool hasActiveBuilderMode() const { return m_builderMode != BuilderMode::None; }
    int activeBuilderModeInt() const { return static_cast<int>(m_builderMode); }
    FormulaBuilderBar* formulaBuilderBar() const { return m_formulaBuilderBar; }
    TextBuilderBar* textBuilderBar() const { return m_textBuilderBar; }
    PlaneBuilderBar* planeBuilderBar() const { return m_planeBuilderBar; }
    TableBuilderBar* tableBuilderBar() const { return m_tableBuilderBar; }
    QWidget* builderDrawerWidget() const { return m_builderDrawer; }
    const QVector<FloatingPinWidget*>& floatingPins() const { return m_floatingPins; }
    void startPinRegionCapture();
    void toggleFloatingPinsVisible();
    void clearAllFloatingPins();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onNewSubject();
    void onNewNotebook();
    void onRenameSelectedTreeItem();
    void onDeleteSelectedTreeItem();
    void onOpenNotebookDialog();
    void onSaveNotebook();
    void onSaveNotebookAs();
    void onSaveAllNotebooks();
    void onInsertImageFromFile();
    void onInsertPdfPages();
    void onExportPdf();
    void onAddPage();
    void onAddPageBefore();
    void onAddPageAfter();
    void onMovePageUp();
    void onMovePageDown();
    void onDeletePage();
    void onChangePageBackground(int idx);
    void onConvertTextClicked();
    void onBeautifyInkClicked();
    void onUpdateCurrentBookmark();
    void onRunSearch();
    void openSearchPanel();
    void onPageJumpSpinChanged(int pageOneBased);
    void onScrollBarMoved();

private:
    enum class BuilderMode { None = 0, Formula = 1, Text = 2, Plane = 3, Table = 4 };

    struct BuilderSessionState {
        BuilderMode mode = BuilderMode::None;
        int pageIdx = 0;
        QSet<uint64_t> replaceTextIds;
        QSet<uint64_t> replaceMathIds;
        QSet<uint64_t> replacePlaneIds;
        QSet<uint64_t> replaceTableIds;
        QPointF anchor;
        QVector<CanvasWidget::BuilderOverlayPiece> stagedPieces;
        bool editMode = false;

        // Drawer state (Templates / Symbols / Plane Inspector)
        QPointer<QWidget> drawerContent;
        QString drawerTitle;

        // Formula Builder draft
        QString formulaLatex;
        int formulaCursorPos = 0;
        QString formulaFontFamily;
        QColor formulaBaseColor;
        double formulaFontSizePt = 15.0;
        bool formulaInkVisible = true;

        // Text Builder draft
        TextItem textDraft;
        int textCursorPos = 0;
        QColor textBaseColor;
        QColor textActiveColor;
        double textFontSizePt = 15.0;
        bool textInkVisible = true;

        // Plane Builder draft
        PlaneItem planeDraft;
        double planeTargetSpanPt = 104.0;
        bool planeCustomTicks[3] = {false, false, false};

        // Table Builder draft
        TableItem tableDraft;
        int tableActiveRow = 0;
        int tableActiveCol = 0;
        int tableCursorPos = 0;
        bool tableInkVisible = true;
    };

    struct OpenNotebookTab {
        QString filePath;
        std::shared_ptr<Notebook> notebook;
        std::shared_ptr<QUndoStack> undoStack;
        CanvasWidget::NotebookViewState viewState;
        BuilderSessionState builderState;
        QVector<QPixmap> cachedThumbnails;
        bool thumbsValid = false;
        bool dirty = false;
        bool isLauncher = false;
        bool openAtEndPending = false;
    };

    void initRecognizer();
    void setupUi();
    void setupNewTabHub();
    void rebuildNewTabLauncherList();
    void syncTabBarSizing();
    void setupMenuAndToolbars();
    void setupSidebar();
    void loadOrCreateInitialNotebook(const QString& initialFile);
    int addOrFocusTab(const QString& path, std::shared_ptr<Notebook> notebook, bool activate = true);
    void closeOtherTabs(int keepIndex);
    bool saveTab(int index, bool showFeedback = true, bool flushActive = true);
    void markActiveTabModified();
    void autosaveDirtyTabs(bool flushActive = false);
    bool maybeSaveCurrent();
    void saveSessionTabs();
    void captureActiveTabViewState();
    int findTabByPath(const QString& path) const;
    QString formatTabTitle(int index) const;
    QString formatTabTooltip(int index) const;
    void updateTabPresentation(int index);
    void updateAllTabPresentations();
    void updateTabClosableState();
    void showFooterMessage(const QString& msg, int timeoutMs = 3500);

    OpenNotebookTab* activeTab();
    const OpenNotebookTab* activeTab() const;
    Notebook* currentNotebookPtr();
    const Notebook* currentNotebookPtr() const;

    void insertPageAt(int insertIndex);
    void deletePageAt(int index);
    void movePage(int fromIndex, int toIndex);
    void refreshThumbnails();
    void syncPageInspector();
    void navigateToSearchMatch(QListWidgetItem* item);
    void updateWindowTitle();
    void applySelectedColor(const QColor& c);
    void selectFontSizePreset(double pointSize);
    void cycleFontSizeGroup(const QVector<double>& presetsPt);
    void openColorPaletteDialog();
    void selectBlackColor();
    void onPasteAction();
    void insertMathSymbol(const QString& unicodeGlyph, const QString& latexToken, const QString& displayName);
    void setSpellLanguageAndPersist(SpellLanguage lang);
    void syncToolButton(ToolKind kind);
    QString selectedTreePath() const;
    void syncTreeTargetLabel();
    void presentSheetAnchoredDialog(QDialog& dlg, const QPixmap& sheetSnapshot, int minW, int maxW, int maxHWithSnap, int maxHNoSnap);
    void openFreeformFormulaDialog(const QString& initialLatex = QString());
    void openEditSelectedMathDialog();
    void openEditMathDialog(int pageIdx, uint64_t mathId);
    void openTextBuilderDialog(bool editSelected);
    void openMathTemplateDialog(const QString& templateId);
    void openCreatePlaneDialog(bool is3D);
    void openEditSelectedPlaneDialog();
    void openEditPlaneDialog(int pageIdx, uint64_t planeId);
    void openCreateTableBuilder();
    void openEditSelectedTableDialog();
    void openEditTableDialog(int pageIdx, uint64_t tableId);
    void openEditSelectedAny();

    void setupBuilderWorkspace();
    void captureActiveTabBuilderState(OpenNotebookTab& tab);
    void restoreActiveTabBuilderState(const OpenNotebookTab& tab, bool hadBuilderUi);
    void showBuilderDrawer(QWidget* content, const QString& title);
    void syncBuilderModeStrip();
    void syncBuilderSnippetRouting();
    void clearBuilderReplaceIds();
    QSet<uint64_t> combinedBuilderReplaceIds() const;
    bool stageCurrentActiveDraft(QPointF* nextAnchorOut = nullptr);
    void switchBuilderMode(BuilderMode targetMode);
    void enterFormulaBuilderMode(const QString& initialLatex = QString(),
                                 bool editMode = false,
                                 int editPage = -1,
                                 const QVector<uint64_t>& replaceIds = {},
                                 const QPointF& seedAnchor = QPointF(),
                                 double seedFontSize = -1.0,
                                 const QColor& seedColor = QColor());
    void enterTextBuilderMode(bool editSelected = false);
    void enterPlaneBuilderMode(bool is3D,
                               bool editMode = false,
                               int editPage = -1,
                               uint64_t replacePlaneId = 0);
    void enterTableBuilderMode(bool editMode = false,
                               int editPage = -1,
                               uint64_t replaceTableId = 0);
    void enterMultiPieceEditMode(int pageIdx,
                                 const QVector<TextItem>& texts,
                                 const QVector<MathItem>& maths,
                                 const QVector<TableItem>& tables,
                                 const QVector<PlaneItem>& planes);
    void toggleBuilderDrawer(QWidget* content, const QString& title);
    void closeBuilderDrawer();
    void commitAndNewBuilderPiece();
    void swapStagedBuilderPiece(int idx);
    void acceptBuilderMode();
    void exitBuilderMode();
    void scrollCanvasToPagePoint(int pageIdx, const QPointF& pagePos);
    void syncToolbarFontSizeCombo(double ptSize);
    void syncToolbarFontSizeForSelection();

    QString m_workspaceDir;
    QVector<OpenNotebookTab> m_tabs;
    int m_activeTab = -1;
    bool m_sessionPersistenceEnabled = true;
    HandwritingRecognizer m_recognizer;
    MathRecognizer m_mathRecognizer;
    bool m_updatingUi = false;
    bool m_switchingTabs = false;

    QUndoGroup* m_undoGroup = nullptr;
    QWidget* m_workspaceContainer = nullptr;
    QSplitter* m_workspaceSplitter = nullptr;
    QStackedWidget* m_centralStack = nullptr;
    CanvasWidget* m_canvas = nullptr;
    QScrollArea* m_scrollArea = nullptr;
    QWidget* m_builderDrawer = nullptr;
    QLabel* m_lblBuilderDrawerTitle = nullptr;
    QStackedWidget* m_builderDrawerStack = nullptr;
    QWidget* m_builderDockContainer = nullptr;
    QWidget* m_builderModeStrip = nullptr;
    QToolButton* m_btnModeTextTab = nullptr;
    QToolButton* m_btnModeFormulaTab = nullptr;
    QToolButton* m_btnModeTableTab = nullptr;
    QToolButton* m_btnModePlaneTab = nullptr;
    QLabel* m_lblBuilderSessionInfo = nullptr;
    QStackedWidget* m_builderDockHost = nullptr;
    FormulaBuilderBar* m_formulaBuilderBar = nullptr;
    TextBuilderBar* m_textBuilderBar = nullptr;
    PlaneBuilderBar* m_planeBuilderBar = nullptr;
    TableBuilderBar* m_tableBuilderBar = nullptr;
    BuilderMode m_builderMode = BuilderMode::None;
    int m_builderPageIdx = 0;
    QSet<uint64_t> m_builderReplaceTextIds;
    QSet<uint64_t> m_builderReplaceMathIds;
    QSet<uint64_t> m_builderReplacePlaneIds;
    QSet<uint64_t> m_builderReplaceTableIds;
    QVector<CanvasWidget::BuilderOverlayPiece> m_builderStagedPieces;
    QPointer<QWidget> m_activeDrawerContent;
    QWidget* m_newTabHub = nullptr;
    QLineEdit* m_editHubFilter = nullptr;
    QWidget* m_hubListContainer = nullptr;
    QDockWidget* m_dock = nullptr;
    QAction* m_actToggleSidebar = nullptr;

    QWidget* m_bottomTabHost = nullptr;
    QTabBar* m_tabBar = nullptr;
    QToolButton* m_btnNewTab = nullptr;
    QLabel* m_lblStatusPill = nullptr;
    QTimer m_statusClearTimer;

    QTabWidget* m_sidebarTabs = nullptr;
    QFileSystemModel* m_fsModel = nullptr;
    QTreeView* m_treeView = nullptr;
    QToolButton* m_btnTreeRoot = nullptr;
    bool m_treeRootSelected = false;
    QListWidget* m_thumbList = nullptr;
    QPushButton* m_btnMovePageUp = nullptr;
    QPushButton* m_btnMovePageDown = nullptr;

    QCheckBox* m_chkBookmarked = nullptr;
    QLineEdit* m_editBookmarkTitle = nullptr;
    QLineEdit* m_editPageTags = nullptr;
    QWidget* m_tabSearch = nullptr;
    QLineEdit* m_editSearch = nullptr;
    QCheckBox* m_chkSearchCurrentOnly = nullptr;
    QLabel* m_lblSearchStatus = nullptr;
    QListWidget* m_searchResults = nullptr;
    QTimer m_searchDebounceTimer;

    QActionGroup* m_toolGroup = nullptr;
    QHash<int, QAction*> m_toolActions;
    QToolButton* m_btnActiveColor = nullptr;
    QComboBox* m_cmbFontSize = nullptr;
    QComboBox* m_cmbWidth = nullptr;
    QComboBox* m_cmbBg = nullptr;
    QSpinBox* m_spinPage = nullptr;
    QLabel* m_lblPageTotal = nullptr;
    QComboBox* m_cmbZoom = nullptr;
    QToolButton* m_btnFitPage = nullptr;
    QToolButton* m_btnFitWidth = nullptr;
    QToolButton* m_btnSpellLang = nullptr;
    QAction* m_actSpellEs = nullptr;
    QAction* m_actSpellEn = nullptr;

    QPointer<QDialog> m_activeColorDlg;
    ToolKind m_toolBeforePin = ToolKind::Lasso;
    QToolButton* m_btnPinSnippet = nullptr;
    QMenu* m_pinMenu = nullptr;
    QAction* m_actTogglePinsVis = nullptr;
    QAction* m_actClearPins = nullptr;
    QVector<QAction*> m_pinItemActions;
    QAction* m_actPinListSep = nullptr;
    QVector<FloatingPinWidget*> m_floatingPins;
    bool m_pinsHidden = false;
    bool m_startupScrollToEndPending = true;
    uint64_t m_tabSwitchEpoch = 0;
    void updatePinMenuState();
    void addFloatingPin(const QPixmap& pixmap, const QRectF& pageRect, int pageIdx);

    QTimer m_autosaveTimer;
    QTimer m_autosaveDebounceTimer;
    QTimer m_thumbRefreshTimer;
};

}  // namespace judanotes
