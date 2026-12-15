#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QDialog>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QPixmap;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QSplitter;
class QToolButton;
class QVBoxLayout;

namespace judanotes {

class HandwritingRecognizer;
class MathPreviewWidget;
class MathRecognizer;
class MiniInkPadWidget;
class SheetComposerWidget;
class SheetReferencePanel;

/// Unlimited multi-term math expression builder with inline per-part colors,
/// N-component vectors/fractions, calculus operators, inline symbols,
/// integrated handwriting ink pad, live sheet preview, and document fragment view.
class FreeformFormulaDialog final : public QDialog {
    Q_OBJECT
public:
    explicit FreeformFormulaDialog(const QString& fontFamily,
                                   const QColor& baseInkColor,
                                   double initialFontSizePt,
                                   HandwritingRecognizer* handwritingRecognizer = nullptr,
                                   MathRecognizer* mathRecognizer = nullptr,
                                   const QString& initialLatex = QString(),
                                   QWidget* parent = nullptr);

    QString resultLatex() const;
    QVector<MathItem> resultMathItems() const;
    bool usedHorizontalComposerLayout() const;
    double selectedFontSize() const { return m_fontSizePt; }

    void commitActivePieceAndStartNew();
    void addComposerLine();
    void removeComposerLine();

    void setSheetSnapshot(const QPixmap& snapshot);
    bool hasSheetSnapshot() const;
    QRect sheetInkCropRect() const;

    void insertSnippet(const QString& snippet);
    void insertVectorOfSlots(int count, bool squareBrackets = false);
    void insertVectorOfSlots(int count, const QString& openDelim, const QString& closeDelim);
    void insertVectorOfFractions(int count, bool squareBrackets = false);
    void insertVectorOfFractions(int count, const QString& openDelim, const QString& closeDelim);
    void applyPartColor(const QColor& color);
    void openColorGuideDialog();
    bool exitCurrentBlock();
    bool eraseBlockOrSelection();
    void undoLastEdit();
    bool selectNextSlot(bool backwards = false);
    QString currentCursorContextLabel() const;
    void wrapSelectionOrAllInParens();
    void wrapSelectionOrAllInDelimiters(const QString& openDelim, const QString& closeDelim);
    void setLatexText(const QString& latex);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onRecognizeInkClicked();
    void updatePreview();

private:
    void setupUi(const QString& initialLatex);
    void buildTemplatesTabs(QWidget* parent, QVBoxLayout* leftCol);
    void insertMatrixOrCases(bool isPiecewise, const QString& envName);
    void jumpCursorFromPreviewHit(int cleanStart, int cleanEnd, bool isSlot, bool rightEdge);
    void selectRangeInPreviewCoords(int cleanStart, int cleanEnd);
    void syncComposerFromActive();
    void swapActiveWithCommitted(int committedIdx);
    void refreshComposerBarControls();

    QString m_fontFamily;
    QColor m_baseInkColor = QColor(18, 22, 32);
    double m_fontSizePt = 15.0;
    HandwritingRecognizer* m_hwRecognizer = nullptr;
    MathRecognizer* m_mathRecognizer = nullptr;

    QComboBox* m_cmbFontSize = nullptr;
    QToolButton* m_btnToggleSheet = nullptr;
    QSplitter* m_vSplitter = nullptr;
    SheetReferencePanel* m_sheetPanel = nullptr;

    QScrollArea* m_composerScroll = nullptr;
    SheetComposerWidget* m_composer = nullptr;
    QToolButton* m_btnComposerAddLine = nullptr;
    QToolButton* m_btnComposerRemLine = nullptr;
    QPushButton* m_btnComposerCommit = nullptr;
    QToolButton* m_btnComposerClear = nullptr;
    QLabel* m_lblComposerInfo = nullptr;

    QPlainTextEdit* m_latexEdit = nullptr;
    QSpinBox* m_spinVecCount = nullptr;
    QSpinBox* m_spinMatRows = nullptr;
    QSpinBox* m_spinMatCols = nullptr;

    MathPreviewWidget* m_preview = nullptr;
    QLabel* m_lblCursorContext = nullptr;
    QLabel* m_lblScaleInfo = nullptr;
    MiniInkPadWidget* m_inkPad = nullptr;
    QLabel* m_lblInkHint = nullptr;
    QPointer<QDialog> m_activeColorDlg;
};

}  // namespace judanotes
