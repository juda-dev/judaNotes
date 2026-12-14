#pragma once

#include "model/NoteTypes.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QToolButton;

namespace judanotes {

class PlanePreviewWidget;

/// Interactive dialog to create or edit a parametric 2D/3D `PlaneItem`
/// with customizable axes (+X/-X/+Y/-Y/+Z/-Z), irregular or uniform ticks,
/// custom labels/units (or numbers only), uniform scale, and plotted points/vectors.
class PlaneEditorDialog : public QDialog {
    Q_OBJECT
public:
    explicit PlaneEditorDialog(const PlaneItem& initialPlane,
                               bool editingExisting = false,
                               QWidget* parent = nullptr);

    PlaneItem resultPlane() const { return m_plane; }

    // Helpers exposed cleanly for interactive usage & automated testing
    void applyQuickTickList(int axisIdx, const QString& csvValues);
    void addCoordinatePoint(double x, double y, double z = 0.0,
                            const QString& label = QString(),
                            bool drawVector = false,
                            const QColor& color = QColor(200, 90, 72));
    int addCoordinatePointsFromText(const QString& batchText, bool drawVector = false);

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

    void setupUi(bool editingExisting);
    void buildAxisTab(QTabWidget* axisTabs, int axisIdx, const QString& title);
    void loadPlaneIntoUi();
    void syncUiToPlane();
    void rebuildTicksTable(int axisIdx);
    void rebuildPointsTable();
    void refreshAxisBoundsFromTicks(int axisIdx);
    void recomputeScaleFromTargetSize();
    void onAxisRangeEdited(int axisIdx);
    void updateLivePreview();

    PlaneItem m_plane;
    double m_targetSpanPt = 104.0;
    bool m_customTicks[3] = {false, false, false};
    bool m_updatingUi = false;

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

    PlanePreviewWidget* m_preview = nullptr;
    QLabel* m_lblPreviewInfo = nullptr;
    QPushButton* m_btnAccept = nullptr;
};

}  // namespace judanotes
