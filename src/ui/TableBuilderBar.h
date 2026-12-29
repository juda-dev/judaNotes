#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QPointer>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDialog;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTextEdit;
class QToolButton;

namespace judanotes {

class HandwritingRecognizer;
class MathPreviewWidget;
class MathRecognizer;
class MiniInkPadWidget;

/// In-window Table Builder bar docked at the bottom of MainWindow.
/// Allows dynamically adding/removing rows & columns, auto-sizing and downward wrapping
/// inside the printable page width, and editing any cell in either rich Text mode
/// (with colors + spell check + handwriting pad) or Math mode (with LaTeX + live preview
/// + shared Templates/Symbols drawers + smart Sig./Ant. navigation).
class TableBuilderBar final : public QWidget {
    Q_OBJECT
public:
    explicit TableBuilderBar(HandwritingRecognizer* hwRec,
                             MathRecognizer* mathRec,
                             QWidget* templatesDrawer,
                             QWidget* mathSymbolsDrawer,
                             QWidget* textSymbolsDrawer,
                             QWidget* parent = nullptr);

    void beginSession(const TableItem& initialTable, bool editMode, int startRow = 0, int startCol = 0);
    void setPositionPage(const QPointF& posPage);
    TableItem resultTable() const;
    bool isEditMode() const { return m_editMode; }
    bool isModified() const;
    void markModified() { m_userModified = true; }

    int activeRow() const { return m_activeRow; }
    int activeCol() const { return m_activeCol; }
    TableCellKind activeCellKind() const;
    void selectCell(int row, int col, bool focusEditor = true);
    void setActiveCellKind(TableCellKind kind);
    void moveCellBy(int dRow, int dCol);
    void moveCellSequential(bool backwards);

    void addRow(int insertAt = -1);
    void removeRow(int rowIdx);
    void addColumn(int insertAt = -1);
    void removeColumn(int colIdx);

    double selectedFontSize() const { return m_fontSizePt; }
    void selectFontSizePreset(double ptSize);
    void cycleFontSizeGroup(const QVector<double>& presetsPt);
    void applyColor(const QColor& color);
    void openColorGuideDialog();
    void pasteIntoActiveCell();
    void insertFormulaSnippet(const QString& snippet);
    void insertTextToken(const QString& token);
    bool isInkPadVisible() const;
    void setInkPadVisible(bool visible);
    void restoreSessionCursor(int row, int col, int cursorPos, bool inkVisible);
    int activeCursorPosition() const;

    QTextEdit* textCellEdit() const { return m_textEdit; }
    QPlainTextEdit* mathCellEdit() const { return m_mathEdit; }
    MiniInkPadWidget* inkPad() const { return m_inkPad; }

signals:
    void activeTableChanged(const TableItem& table, int activeRow, int activeCol, bool hasContent);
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
    void updateMathPreview();

private:
    void flushActiveEditorToCell();
    void loadActiveCellIntoEditor(bool focusEditor);
    void syncStyleControlsFromTable();
    void syncRowColLabels();
    void emitTableChanged();
    void setActiveCellAlignment(Qt::AlignmentFlag align);
    void applyTextColorToSelection(const QColor& color);
    void toggleBoldOnActiveCell();
    void syncBoldButtonState();
    void updateActiveTextColorChip();
    void onCorrectTextCell();

    HandwritingRecognizer* m_hwRec = nullptr;
    MathRecognizer* m_mathRec = nullptr;
    QWidget* m_templatesDrawer = nullptr;
    QWidget* m_mathSymbolsDrawer = nullptr;
    QWidget* m_textSymbolsDrawer = nullptr;

    TableItem m_table;
    int m_activeRow = 0;
    int m_activeCol = 0;
    bool m_editMode = false;
    bool m_userModified = false;
    bool m_loadingCell = false;
    double m_fontSizePt = 12.0;
    QColor m_activeTextColor = QColor(18, 22, 32);

    // Row 1: Table structure & style
    QLabel* m_lblRowCount = nullptr;
    QLabel* m_lblColCount = nullptr;
    QCheckBox* m_chkHeader = nullptr;
    QCheckBox* m_chkBorders = nullptr;
    QCheckBox* m_chkZebra = nullptr;
    QComboBox* m_cmbFontSize = nullptr;
    QPushButton* m_btnCommitNew = nullptr;
    QPushButton* m_btnAccept = nullptr;

    // Row 2: Active cell mode & tools
    QLabel* m_lblCellBadge = nullptr;
    QToolButton* m_btnModeText = nullptr;
    QToolButton* m_btnModeMath = nullptr;
    QToolButton* m_btnBold = nullptr;
    QLabel* m_lblActiveColorChip = nullptr;
    QWidget* m_textToolsHost = nullptr;
    QWidget* m_mathToolsHost = nullptr;
    QToolButton* m_btnTemplates = nullptr;
    QToolButton* m_btnMathSymbols = nullptr;
    QToolButton* m_btnTextSymbols = nullptr;
    QToolButton* m_btnInkToggle = nullptr;

    // Active cell editor stack (Text | Math)
    QStackedWidget* m_editorStack = nullptr;
    QTextEdit* m_textEdit = nullptr;
    QPlainTextEdit* m_mathEdit = nullptr;
    MathPreviewWidget* m_mathPreview = nullptr;
    QLabel* m_lblMathContext = nullptr;

    // Optional collapsible handwriting pad (shared for both Text and Math cells)
    QWidget* m_inkCard = nullptr;
    MiniInkPadWidget* m_inkPad = nullptr;
    QLabel* m_lblInkHint = nullptr;

    QPointer<QDialog> m_activeColorDlg;
};

}  // namespace judanotes
