#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QDialog>
#include <QPointer>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QPixmap;
class QPushButton;
class QShowEvent;
class QSplitter;
class QTextEdit;
class QToolButton;

namespace judanotes {

class HandwritingRecognizer;
class MiniInkPadWidget;
class SheetReferencePanel;

/// Focused note-text builder and rich color editor launched from the Writing Pen dropdown.
/// Supports typing, handwriting pad input, wrapping in common text delimiters, punctuation/symbols,
/// per-selection coloring via study palette or Button 5/6, and editing existing selected sheet text.
class TextBuilderDialog final : public QDialog {
    Q_OBJECT
public:
    explicit TextBuilderDialog(const QString& fontFamily,
                               const QColor& baseInkColor,
                               double initialFontSizePt,
                               HandwritingRecognizer* handwritingRecognizer = nullptr,
                               const TextItem& initialItem = TextItem(),
                               bool editExistingMode = false,
                               QWidget* parent = nullptr);

    /// Merges one or more selected sheet TextItems (preserving line bands and per-item colors) into one TextItem seed.
    static TextItem combineTextItemsSeed(const QVector<TextItem>& items,
                                         const QString& fallbackFontFamily,
                                         const QColor& fallbackColor,
                                         double fallbackFontSize);

    TextItem resultTextItem() const;
    QVector<TextItem> resultTextItems() const;
    bool usedHorizontalComposerLayout() const;
    double selectedFontSize() const { return m_fontSizePt; }

    void commitActivePieceAndStartNew();

    void setSheetSnapshot(const QPixmap& snapshot);
    void setSheetPageContext(const QPixmap& fullPageSnapshot,
                             const QSizeF& pageSizePt,
                             const QPointF& initialAnchorPt);
    bool hasSheetSnapshot() const;

    void applySelectionOrCursorColor(const QColor& color);
    void openColorGuideDialog();
    void insertPairOrWrap(const QString& openStr, const QString& closeStr);
    void insertTextToken(const QString& token);

protected:
    void showEvent(QShowEvent* event) override;

private slots:
    void onRecognizeInkClicked();

private:
    void setupUi(const TextItem& initialItem, bool editExistingMode);
    void populateEditorFromItem(const TextItem& item);
    void refreshEditorFont();
    void updateActiveColorBadge();
    void syncComposerFromActive();
    void swapActiveWithCommitted(int committedIdx);

    QString m_fontFamily;
    QColor m_baseInkColor = QColor(18, 22, 32);
    QColor m_activeColor = QColor(18, 22, 32);
    double m_fontSizePt = 15.0;
    HandwritingRecognizer* m_hwRecognizer = nullptr;

    QComboBox* m_cmbFontSize = nullptr;
    QToolButton* m_btnToggleSheet = nullptr;
    QSplitter* m_vSplitter = nullptr;
    SheetReferencePanel* m_sheetPanel = nullptr;

    QTextEdit* m_textEdit = nullptr;
    QLabel* m_lblActiveColorChip = nullptr;
    QLabel* m_lblCharInfo = nullptr;

    MiniInkPadWidget* m_inkPad = nullptr;
    QLabel* m_lblInkHint = nullptr;
    QPointer<QDialog> m_activeColorDlg;
    bool m_initialSplitterApplied = false;
};

}  // namespace judanotes
