#pragma once

#include "model/NoteTypes.h"

#include <QColor>
#include <QDialog>
#include <QPixmap>
#include <QRect>
#include <QString>
#include <QVector>

class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QToolButton;

namespace judanotes {

class HandwritingRecognizer;

struct MathTemplateField {
    QString id;
    QString label;
    QString placeholder;
    QString exampleValue;
    bool optionalSlotIfEmpty = false;  // If true and blank, omit subscript/superscript instead of emitting \slot
    int colSpan = 1;                   // Columns spanned inside the dialog's QGridLayout
};

struct MathFormulaTemplate {
    QString id;
    QString category;
    QString name;
    QString description;
    QString pattern;  // Uses {0}, {1}, ... field tokens
    QVector<MathTemplateField> fields;
    int gridColumns = 1;
};

struct MathSymbolItem {
    QString glyph;
    QString label;
    QString latex;
};

struct MathSymbolCategory {
    QString title;
    QVector<MathSymbolItem> items;
};

class MathFormulaCatalog {
public:
    static const QVector<QString>& categories();
    static const QVector<MathFormulaTemplate>& templates();
    static const MathFormulaTemplate* findById(const QString& id);
    static const QVector<MathSymbolItem>& quickSymbols();
    static const QVector<MathSymbolCategory>& symbolCategories();

    /// Converts everyday math text (e.g. "pi", "inf", "sqrt(x)", "theta", "->") into MathLayout LaTeX.
    static QString normalizeHumanFieldInput(const QString& raw);

    /// Substitutes field values into tmpl.pattern, inserting \slot for empty required fields.
    static QString buildLatex(const MathFormulaTemplate& tmpl, const QStringList& rawFieldValues);
};

class MiniInkPadWidget;
class MathPreviewWidget;
class SheetReferencePanel;

/// Interactive dialog to fill math template fields (by keyboard, symbol palette, or stylus mini-pad)
/// with live 2D sheet preview at the selected font family, color, and font size.
class MathTemplateDialog : public QDialog {
    Q_OBJECT
public:
    explicit MathTemplateDialog(const QString& initialTemplateId,
                                const QString& fontFamily,
                                const QColor& inkColor,
                                double initialFontSizePt,
                                HandwritingRecognizer* recognizer = nullptr,
                                QWidget* parent = nullptr);

    QString resultLatex() const { return m_resultLatex; }
    double selectedFontSize() const { return m_fontSizePt; }
    QString selectedTemplateId() const;

    /// Supplies a snapshot of the visible sheet area so the user can read values while editing.
    void setSheetSnapshot(const QPixmap& snapshot);
    bool hasSheetSnapshot() const;
    QRect sheetInkCropRect() const;
    double previewScale() const;

    /// Configures a lighter nested dialog to build a sub-formula inside an active parent field.
    void setNestedInsertMode(bool nested, const QString& targetFieldLabel = QString());
    bool isNestedInsertMode() const { return m_nestedMode; }

    // Accessors helpful for testing and inspection
    void setFieldValues(const QStringList& values);
    QStringList fieldValues() const;
    void setTemplateById(const QString& templateId);
    void setSelectedFontSize(double ptSize);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onTemplateComboChanged(int index);
    void onSizeComboChanged(int index);
    void onFieldsEdited();
    void onClearToSlots();
    void onFillExample();
    void onRecognizeInkClicked();

private:
    void rebuildFieldEditors(const MathFormulaTemplate* tmpl);
    void updatePreview();
    void insertSnippetIntoActiveField(const QString& text, int cursorBackOffset = 0);
    void openNestedFormulaPickerDialog();
    void openSymbolPickerDialog();
    void openNestedFormulaDialog(const QString& initialSubTemplateId);
    const MathFormulaTemplate* currentTemplate() const;

    QString m_fontFamily;
    QColor m_inkColor;
    double m_fontSizePt = 15.0;
    HandwritingRecognizer* m_recognizer = nullptr;
    QString m_resultLatex;
    bool m_nestedMode = false;

    QComboBox* m_cmbTemplate = nullptr;
    QLabel* m_lblSize = nullptr;
    QComboBox* m_cmbFontSize = nullptr;
    QLabel* m_lblDescription = nullptr;
    QScrollArea* m_fieldsScroll = nullptr;
    QVector<QLineEdit*> m_fieldEdits;
    QStringList m_fieldLabels;
    int m_activeFieldIndex = 0;
    QPushButton* m_btnAccept = nullptr;

    MiniInkPadWidget* m_inkPad = nullptr;
    QPushButton* m_btnRecognizeInk = nullptr;
    QLabel* m_lblInkHint = nullptr;
    QFrame* m_grpInk = nullptr;
    QToolButton* m_btnToggleInk = nullptr;
    QToolButton* m_btnWrapParens = nullptr;
    QToolButton* m_btnWrapBrackets = nullptr;
    QToolButton* m_btnWrapAngles = nullptr;

    SheetReferencePanel* m_sheetPanel = nullptr;
    QToolButton* m_btnToggleSheet = nullptr;

    MathPreviewWidget* m_previewWidget = nullptr;
    QLabel* m_lblScaleInfo = nullptr;
};

}  // namespace judanotes
