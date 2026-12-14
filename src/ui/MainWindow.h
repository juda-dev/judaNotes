#pragma once

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "model/NoteTypes.h"

#include <QMainWindow>
#include <QPair>
#include <QPointer>
#include <QTimer>
#include <QVector>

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
class QPushButton;
class QScrollArea;
class QSpinBox;
class QTabWidget;
class QToolButton;
class QTreeView;

namespace judanotes {

class CanvasWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString& initialFile = QString(), QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onNewSubject();
    void onNewNotebook();
    void onOpenNotebookDialog();
    void onSaveNotebook();
    void onSaveNotebookAs();
    void onInsertImageFromFile();
    void onInsertPdfPages();
    void onExportPdf();
    void onAddPage();
    void onDeletePage();
    void onChangePageBackground(int idx);
    void onConvertTextClicked();
    void onBeautifyInkClicked();
    void onUpdateCurrentBookmark();
    void onRunSearch();
    void onPageJumpSpinChanged(int pageOneBased);
    void onScrollBarMoved();

private:
    void initRecognizer();
    void setupUi();
    void setupMenuAndToolbars();
    void setupSidebar();
    void loadOrCreateInitialNotebook(const QString& initialFile);
    bool openNotebookFile(const QString& path);
    bool maybeSaveCurrent();
    void refreshThumbnails();
    void syncPageInspector();
    void updateWindowTitle();
    void applySelectedColor(const QColor& c);
    void selectFontSizePreset(double pointSize);
    void cycleFontSizeGroup(const QVector<double>& presetsPt);
    void openColorPaletteDialog();
    void selectBlackColor();
    void onPasteAction();
    void insertMathSymbol(const QString& unicodeGlyph, const QString& latexToken, const QString& displayName);
    void syncToolButton(ToolKind kind);
    void openMathTemplateDialog(const QString& templateId);

    QString m_workspaceDir;
    QString m_currentFilePath;
    Notebook m_notebook;
    HandwritingRecognizer m_recognizer;
    MathRecognizer m_mathRecognizer;
    bool m_dirty = false;
    bool m_updatingUi = false;

    CanvasWidget* m_canvas = nullptr;
    QScrollArea* m_scrollArea = nullptr;
    QDockWidget* m_dock = nullptr;
    QAction* m_actToggleSidebar = nullptr;

    QTabWidget* m_sidebarTabs = nullptr;
    QFileSystemModel* m_fsModel = nullptr;
    QTreeView* m_treeView = nullptr;
    QListWidget* m_thumbList = nullptr;

    QCheckBox* m_chkBookmarked = nullptr;
    QLineEdit* m_editBookmarkTitle = nullptr;
    QLineEdit* m_editPageTags = nullptr;
    QLineEdit* m_editSearch = nullptr;
    QListWidget* m_searchResults = nullptr;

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

    struct StudyColorSpec {
        QString name;
        QColor color;
        QString roleHint;
        bool isHighlighter = false;
    };
    QVector<StudyColorSpec> m_studyColors;
    QPointer<QDialog> m_activeColorDlg;

    QTimer m_autosaveTimer;
    QTimer m_thumbRefreshTimer;
};

}  // namespace judanotes
