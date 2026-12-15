#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QDialog>
#include <QPointer>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QPixmap;
class QPushButton;
class QScrollArea;
class QSplitter;
class QTextEdit;
class QToolButton;

namespace judanotes {

class HandwritingRecognizer;
class MiniInkPadWidget;
class SheetComposerWidget;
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
    void addComposerLine();
    void removeComposerLine();

    void setSheetSnapshot(const QPixmap& snapshot);
    bool hasSheetSnapshot() const;

    void applySelectionOrCursorColor(const QColor& color);
    void openColorGuideDialog();
    void insertPairOrWrap(const QString& openStr, const QString& closeStr);
    void insertTextToken(const QString& token);

private slots:
    void onRecognizeInkClicked();

private:
    void setupUi(const TextItem& initialItem, bool editExistingMode);
    void populateEditorFromItem(const TextItem& item);
    void refreshEditorFont();
    void updateActiveColorBadge();
    void syncComposerFromActive();
    void swapActiveWithCommitted(int committedIdx);
    void refreshComposerBarControls();

    QString m_fontFamily;
    QColor m_baseInkColor = QColor(18, 22, 32);
    QColor m_activeColor = QColor(18, 22, 32);
    double m_fontSizePt = 15.0;
    HandwritingRecognizer* m_hwRecognizer = nullptr;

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

    QTextEdit* m_textEdit = nullptr;
    QLabel* m_lblActiveColorChip = nullptr;
    QLabel* m_lblCharInfo = nullptr;

    MiniInkPadWidget* m_inkPad = nullptr;
    QLabel* m_lblInkHint = nullptr;
    QPointer<QDialog> m_activeColorDlg;
};

}  // namespace judanotes
