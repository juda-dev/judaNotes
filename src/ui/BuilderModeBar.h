#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QPointer>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QSyntaxHighlighter;
class QTabWidget;
class QTableWidget;
class QTextEdit;
class QToolButton;

namespace judanotes {

class HandwritingRecognizer;
class MathPreviewWidget;
class MathRecognizer;
class MiniInkPadWidget;

/// Reusable compact in-window Formula Builder bar docked at the bottom of MainWindow.
/// Provides live LaTeX editing + MathPreviewWidget, smart Sig. [ ] navigation,
/// per-part colors, collapsible full-width handwriting ink pad, and floating/pinnable
/// Templates & Symbols drawer widgets.
class FormulaBuilderBar final : public QWidget {
    Q_OBJECT
public:
    explicit FormulaBuilderBar(HandwritingRecognizer* hwRec,
                               MathRecognizer* mathRec,
                               QWidget* parent = nullptr);

    void beginSession(const QString& fontFamily,
                      const QColor& baseInkColor,
                      double fontSizePt,
                      const QString& initialLatex,
                      bool editMode);

    QString resultLatex() const;
    QString rawLatexText() const;
    int cursorPosition() const;
    void restoreCursorPosition(int pos);
    QString fontFamily() const { return m_fontFamily; }
    QColor baseInkColor() const { return m_baseInkColor; }
    double selectedFontSize() const { return m_fontSizePt; }
    bool isEditMode() const { return m_editMode; }
    bool isInkPadVisible() const;
    void setInkPadVisible(bool visible);

    void applyPartColor(const QColor& color);
    void openColorGuideDialog();
    void cycleFontSizeGroup(const QVector<double>& presetsPt);
    void selectFontSizePreset(double ptSize);
    void pasteIntoEditor();
    void setLatexText(const QString& latex);
    void insertSnippet(const QString& snippet);
    bool selectNextSlot(bool backwards = false);
    bool exitCurrentBlock();
    bool eraseBlockOrSelection();
    void clearEditor();

    QWidget* templatesWidget() const { return m_templatesPanel; }
    QWidget* symbolsWidget() const { return m_symbolsPanel; }
    QPlainTextEdit* latexEdit() const { return m_latexEdit; }
    MiniInkPadWidget* inkPad() const { return m_inkPad; }
    void setExternalSnippetSink(std::function<void(const QString&)> sink) { m_externalSnippetSink = std::move(sink); }

signals:
    void activeLatexChanged(const QString& cleanLatex, const QColor& baseColor, double fontSizePt, const QString& fontFamily);
    void fontSizeChanged(double ptSize);
    void commitAndNewRequested();
    void acceptRequested();
    void cancelRequested();
    void drawerToggleRequested(QWidget* content, const QString& title);
    void inkPadVisibilityChanged(bool visible);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onRecognizeInkClicked();
    void updatePreview();

private:
    void buildTemplatesPanel();
    void buildSymbolsPanel();
    void insertVectorOfSlots(int count, const QString& openDelim, const QString& closeDelim);
    void insertVectorOfFractions(int count, const QString& openDelim, const QString& closeDelim);
    void insertMatrixOrCases(bool isPiecewise, const QString& envName);

    HandwritingRecognizer* m_hwRec = nullptr;
    MathRecognizer* m_mathRec = nullptr;
    QString m_fontFamily = QStringLiteral("Coming Soon");
    QColor m_baseInkColor = QColor(18, 22, 32);
    double m_fontSizePt = 15.0;
    bool m_editMode = false;

    QComboBox* m_cmbFontSize = nullptr;
    QPushButton* m_btnAccept = nullptr;
    QPushButton* m_btnCommitNew = nullptr;
    QPushButton* m_btnUndo = nullptr;
    QToolButton* m_btnInkToggle = nullptr;
    QToolButton* m_btnTemplates = nullptr;
    QToolButton* m_btnSymbols = nullptr;
    QToolButton* m_btnBold = nullptr;

    QPlainTextEdit* m_latexEdit = nullptr;
    MathPreviewWidget* m_preview = nullptr;
    QLabel* m_lblCursorContext = nullptr;

    QWidget* m_inkCard = nullptr;
    MiniInkPadWidget* m_inkPad = nullptr;
    QLabel* m_lblInkHint = nullptr;

    QWidget* m_templatesPanel = nullptr;
    QWidget* m_symbolsPanel = nullptr;
    QSpinBox* m_spinVecCount = nullptr;
    QSpinBox* m_spinMatRows = nullptr;
    QSpinBox* m_spinMatCols = nullptr;
    QPointer<QDialog> m_activeColorDlg;
    std::function<void(const QString&)> m_externalSnippetSink;
};

/// Reusable compact in-window Text Builder bar docked at the bottom of MainWindow.
/// Provides rich per-selection color editing, text wrapping/punctuation,
/// collapsible full-width handwriting ink pad, and pinnable Symbols drawer.
class TextBuilderBar final : public QWidget {
    Q_OBJECT
public:
    explicit TextBuilderBar(HandwritingRecognizer* hwRec, QWidget* parent = nullptr);

    void beginSession(const QString& fontFamily,
                      const QColor& baseInkColor,
                      double fontSizePt,
                      const TextItem& initialItem,
                      bool editMode);

    TextItem resultTextItem(const QPointF& anchorPos = QPointF()) const;
    int cursorPosition() const;
    void restoreCursorPosition(int pos);
    QString fontFamily() const { return m_fontFamily; }
    QColor baseInkColor() const { return m_baseInkColor; }
    QColor activeColor() const { return m_activeColor; }
    void setActiveColor(const QColor& col);
    double selectedFontSize() const { return m_fontSizePt; }
    bool isEditMode() const { return m_editMode; }
    bool isInkPadVisible() const;
    void setInkPadVisible(bool visible);

    void applySelectionOrCursorColor(const QColor& color);
    void toggleBoldOnSelectionOrCursor();
    void openColorGuideDialog();
    void cycleFontSizeGroup(const QVector<double>& presetsPt);
    void selectFontSizePreset(double ptSize);
    void pasteIntoEditor();
    void insertPairOrWrap(const QString& openStr, const QString& closeStr);
    void insertTextToken(const QString& token);
    void setFromTextItem(const TextItem& item);
    void clearEditor();
    void rehighlightSpelling();

    QWidget* symbolsWidget() const { return m_symbolsPanel; }
    QTextEdit* textEdit() const { return m_textEdit; }
    MiniInkPadWidget* inkPad() const { return m_inkPad; }
    void setExternalSnippetSink(std::function<void(const QString&)> sink) { m_externalSnippetSink = std::move(sink); }

signals:
    void activeTextChanged(const TextItem& item, bool hasContent);
    void fontSizeChanged(double ptSize);
    void commitAndNewRequested();
    void acceptRequested();
    void cancelRequested();
    void drawerToggleRequested(QWidget* content, const QString& title);
    void inkPadVisibilityChanged(bool visible);

private slots:
    void onRecognizeInkClicked();
    void onCorrectTextClicked();
    void showSpellContextMenu(const QPoint& pos);

private:
    void buildSymbolsPanel();
    void refreshEditorFont();
    void updateActiveColorBadge();
    void syncBoldButtonState();
    void emitCurrentText();

    HandwritingRecognizer* m_hwRec = nullptr;
    QString m_fontFamily = QStringLiteral("Coming Soon");
    QColor m_baseInkColor = QColor(18, 22, 32);
    QColor m_activeColor = QColor(18, 22, 32);
    double m_fontSizePt = 15.0;
    bool m_editMode = false;

    QComboBox* m_cmbFontSize = nullptr;
    QPushButton* m_btnAccept = nullptr;
    QPushButton* m_btnCommitNew = nullptr;
    QPushButton* m_btnUndo = nullptr;
    QPushButton* m_btnRedo = nullptr;
    QToolButton* m_btnInkToggle = nullptr;
    QToolButton* m_btnSymbols = nullptr;
    QToolButton* m_btnBold = nullptr;
    QLabel* m_lblActiveColorChip = nullptr;
    QLabel* m_lblCharInfo = nullptr;
    QTextEdit* m_textEdit = nullptr;

    QWidget* m_inkCard = nullptr;
    MiniInkPadWidget* m_inkPad = nullptr;
    QToolButton* m_btnAutoLower = nullptr;
    QPushButton* m_btnCorrect = nullptr;
    QLabel* m_lblInkHint = nullptr;
    QSyntaxHighlighter* m_spellHighlighter = nullptr;
    QWidget* m_symbolsPanel = nullptr;
    QPointer<QDialog> m_activeColorDlg;
    std::function<void(const QString&)> m_externalSnippetSink;
};

/// Compact single-row in-window Plane Builder bar docked at the bottom of MainWindow
/// paired with a pinnable right-side inspector drawer for axes, custom ticks, units, and plotted points.
class PlaneBuilderBar final : public QWidget {
    Q_OBJECT
public:
    explicit PlaneBuilderBar(QWidget* parent = nullptr);

    void beginSession(const PlaneItem& initialPlane, bool editMode);
    void setOriginPage(const QPointF& originPage);
    PlaneItem resultPlane() const { return m_plane; }
    bool isEditMode() const { return m_editMode; }
    bool isModified() const { return m_modified; }
    void markModified() { m_modified = true; }
    double targetSpanPt() const { return m_targetSpanPt; }
    bool hasCustomTicks(int axisIdx) const { return (axisIdx >= 0 && axisIdx < 3) ? m_customTicks[axisIdx] : false; }
    void restoreSessionMeta(double targetSpanPt, const bool customTicks[3]);
    QWidget* inspectorWidget() const { return m_inspectorPanel; }

    void applyQuickTickList(int axisIdx, const QString& csvValues);
    void addCoordinatePoint(double x, double y, double z = 0.0,
                            const QString& label = QString(),
                            bool drawVector = false,
                            const QColor& color = QColor(200, 90, 72));
    int addCoordinatePointsFromText(const QString& batchText, bool drawVector = false);

signals:
    void planeChanged(const PlaneItem& plane);
    void commitAndNewRequested();
    void acceptRequested();
    void cancelRequested();
    void drawerToggleRequested(QWidget* content, const QString& title);

private:
    struct AxisEditor {
        QLineEdit* editName = nullptr;
        QComboBox* cmbUnit = nullptr;
        QCheckBox* chkUnitOnTicks = nullptr;
        QDoubleSpinBox* spinMin = nullptr;
        QDoubleSpinBox* spinMax = nullptr;
        QDoubleSpinBox* spinStep = nullptr;
        QLineEdit* editQuickList = nullptr;
        QTableWidget* tblTicks = nullptr;
    };

    void buildInspectorPanel();
    void buildAxisTab(QTabWidget* axisTabs, int axisIdx, const QString& title);
    void loadPlaneIntoUi();
    void syncUiToPlane();
    void rebuildTicksTable(int axisIdx);
    void rebuildPointsTable();
    void refreshAxisBoundsFromTicks(int axisIdx);
    void recomputeScaleFromTargetSize();
    void onAxisRangeEdited(int axisIdx);

    PlaneItem m_plane;
    double m_targetSpanPt = 104.0;
    bool m_customTicks[3] = {false, false, false};
    bool m_updatingUi = false;
    bool m_editMode = false;
    bool m_modified = false;

    QToolButton* m_btnMode2D = nullptr;
    QToolButton* m_btnMode3D = nullptr;
    QDoubleSpinBox* m_spinScale = nullptr;
    QCheckBox* m_chkGrid = nullptr;
    QCheckBox* m_chkZero = nullptr;
    QCheckBox* m_chkPosX = nullptr;
    QCheckBox* m_chkNegX = nullptr;
    QCheckBox* m_chkPosY = nullptr;
    QCheckBox* m_chkNegY = nullptr;
    QCheckBox* m_chkPosZ = nullptr;
    QCheckBox* m_chkNegZ = nullptr;
    QToolButton* m_btnInspector = nullptr;
    QPushButton* m_btnCommitNew = nullptr;
    QPushButton* m_btnAccept = nullptr;

    QWidget* m_inspectorPanel = nullptr;
    QTabWidget* m_mainTabs = nullptr;
    QTabWidget* m_axisTabs = nullptr;
    AxisEditor m_axes[3];

    QDoubleSpinBox* m_spinPtX = nullptr;
    QDoubleSpinBox* m_spinPtY = nullptr;
    QDoubleSpinBox* m_spinPtZ = nullptr;
    QLineEdit* m_editPtLabel = nullptr;
    QCheckBox* m_chkPtVector = nullptr;
    QToolButton* m_btnPtColor = nullptr;
    QColor m_activePointColor = QColor(200, 90, 72);
    QLineEdit* m_editBatchPoints = nullptr;
    QTableWidget* m_tblPoints = nullptr;
};

}  // namespace judanotes
