#pragma once

#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "model/Beautifier.h"
#include "model/NoteTypes.h"

#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QUndoStack>
#include <QWidget>
#include <atomic>

class QTextEdit;
#include <memory>

namespace Poppler {
class Document;
}

namespace judanotes {

class CanvasWidget : public QWidget {
    Q_OBJECT
public:
    enum class ZoomMode { FitPage, FitWidth, Manual };

    explicit CanvasWidget(QWidget* parent = nullptr);
    ~CanvasWidget() override;

    void setNotebook(Notebook* nb);
    Notebook* notebook() const { return m_notebook; }
    QUndoStack* undoStack() { return &m_undoStack; }
    void setRecognizer(HandwritingRecognizer* recognizer) { m_recognizer = recognizer; }
    void setMathRecognizer(MathRecognizer* recognizer) { m_mathRecognizer = recognizer; }

    void setTool(ToolKind tool);
    ToolKind tool() const { return m_tool; }

    void setColor(const QColor& c);
    QColor color() const { return m_color; }
    void recolorSelection(const QColor& c);

    void setStrokeWidth(double w);
    double strokeWidth() const { return m_strokeWidth; }

    void setEraserRadius(double r);
    double eraserRadius() const { return m_eraserRadius; }

    void setTextFontFamily(const QString& family);
    QString textFontFamily() const { return m_textFontFamily; }

    void setPreferredFontSize(double ptSize);
    double preferredFontSize() const { return m_preferredFontSize; }
    void resizeSelectionFontSize(double ptSize);
    void commitInlineTextEdit();
    bool isInlineTextEditing() const { return m_inlineEditor != nullptr; }

    void setZoom(double z);
    double zoom() const { return m_zoom; }

    void setZoomMode(ZoomMode mode, QSize viewportSize = {});
    ZoomMode zoomMode() const { return m_zoomMode; }
    void applyFitToViewport(QSize viewportSize);

    void setSnapToGrid(bool enabled) { m_snapToGrid = enabled; }
    bool snapToGrid() const { return m_snapToGrid; }

    void setLiveSmoothing(int level) { m_liveSmoothing = level; }
    int liveSmoothing() const { return m_liveSmoothing; }

    int currentPageIndex() const { return m_currentPage; }
    void jumpToPage(int pageIndex);
    void syncCurrentPageToViewport();

    void refreshAllPages();
    void invalidatePageCache(int pageIndex);
    QPixmap renderThumbnail(int pageIndex, const QSize& maxSize);

    /// Inserts an image onto the visible center of the current page and selects it.
    void insertImage(const QImage& img);

    /// Converts selected ink (or all ink on current page) to aligned text in the chosen font.
    void convertHandwritingToText();

    /// Converts selected math strokes (or current page ink) into formatted 2D math in the chosen font.
    void convertHandwritingToMath();
    void insertMathLatex(const QString& latex);

    /// Beautifies & aligns strokes without converting them into a font.
    void beautifySelectionOrPage(const BeautifyOptions& opts = {});

    void insertCartesian2D();
    void insertCartesian3D();

    void eraseAtPoint(int pageIdx, const QPointF& pagePos, bool includeLayer0AndImages = false);

    void deleteSelection();
    void copySelection();
    void pasteClipboard();

signals:
    void currentPageChanged(int pageIndex);
    void documentModified();
    void zoomChanged(double newZoom);
    void zoomModeChanged(ZoomMode mode);
    void selectionChanged(bool hasSelection);
    void pageCountChanged();
    void statusMessage(const QString& msg);
    void toolChangedExternally(ToolKind newTool);

protected:
    void paintEvent(QPaintEvent* event) override;
    void tabletEvent(QTabletEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class PageSnapshotCommand;

    struct PageLayout {
        QRectF rect;
    };

    void updateLayout();
    QRectF pageRectWidget(int idx) const;
    QPointF widgetToPage(int pageIdx, const QPointF& widgetPos) const;
    QPointF pageToWidget(int pageIdx, const QPointF& pagePos) const;
    int hitTestPage(const QPointF& widgetPos) const;
    int visibleCenterPage() const;

    void ensurePageCache(int pageIdx);
    void patchPageCacheArea(int pageIdx, const QRectF& pageArea);
    void renderBackground(QPainter& p, const Page& pg, const QRectF& targetRect);
    void renderPageItems(QPainter& p, const Page& pg, bool onlySelected, bool excludeSelected,
                         const QRectF* clipPageRect = nullptr) const;
    void prepareSelectionDragCache(int pageIdx);
    QRectF pageRectToWidgetRect(int pageIdx, const QRectF& pageRect) const;
    QRectF cachedSelectionBounds(int pageIdx) const;
    void renderStroke(QPainter& p, const Stroke& s) const;
    void renderTextItem(QPainter& p, const TextItem& t, double pageWidth) const;
    QRectF textItemBounds(const TextItem& t, double pageWidth) const;
    QImage getPdfBackgroundImage(const QString& path, int pageIdx, double scale);

    QColor effectiveHighlightColor() const;
    void applyWordHighlight(int pageIdx, QPointF startPos, QPointF endPos);

    void beginPointer(int pageIdx, const QPointF& pagePos, float pressure, ToolKind effectiveTool);
    void movePointer(const QPointF& pagePos, float pressure);
    void endPointer();

    bool eraseAt(int pageIdx, const QPointF& pagePos, bool includeLayer0AndImages, bool allowDeleteSlot = true);
    void editOrCreateText(int pageIdx, const QPointF& pagePos);
    void updateInlineEditorGeometry();
    void refreshInlineEditorStyle();
    void editMathItem(int pageIdx, int mathIdx, const QPointF& pagePos = QPointF());
    void pushPageSnapshot(int pageIdx, const QString& label, const Page& beforeState);
    void updateHoverCursor(const QPointF& widgetPos, bool isEraser);

    QRectF selectionBounds(int pageIdx) const;
    void commitPendingWriting();
    void commitPendingMath();
    bool tryFillMathSlot(Page& pg, const QRectF& targetBounds, const QString& replacementLatex, double expandMargin = 26.0);
    int applyRecognizedLinesToPage(int pageIdx, const QVector<RecognizedLine>& lines, const QSet<uint64_t>* limitToIds);
    int applyRecognizedMathsToPage(int pageIdx, const QVector<RecognizedMath>& maths, const QSet<uint64_t>* limitToIds);

    Notebook* m_notebook = nullptr;
    HandwritingRecognizer* m_recognizer = nullptr;
    MathRecognizer* m_mathRecognizer = nullptr;
    QUndoStack m_undoStack;

    ToolKind m_tool = ToolKind::WritingPen;
    ToolKind m_activeEffectiveTool = ToolKind::WritingPen;
    QColor m_color = QColor(18, 22, 32);
    double m_strokeWidth = 1.55;
    double m_eraserRadius = 10.0;
    QString m_textFontFamily = QStringLiteral("Coming Soon");
    double m_preferredFontSize = 15.0;  // <= 0 enables proportional auto-sizing; > 0 enforces chosen preset
    double m_zoom = 1.05;
    ZoomMode m_zoomMode = ZoomMode::FitPage;
    QSize m_lastViewportSize;
    bool m_snapToGrid = false;
    int m_liveSmoothing = 2;

    int m_currentPage = 0;
    QVector<PageLayout> m_layouts;
    QHash<int, QPixmap> m_pageCache;
    double m_cachedDpr = 1.0;

    QHash<QString, std::shared_ptr<Poppler::Document>> m_pdfDocs;
    QHash<QString, QImage> m_pdfImageCache;

    bool m_drawing = false;
    bool m_panning = false;
    bool m_eraseDirty = false;
    bool m_hoverVisible = false;
    bool m_hoverEraser = false;
    QPointF m_hoverWidgetPos;
    int m_activePage = -1;
    Stroke m_activeStroke;
    QPointF m_shapeStart;
    QPointF m_shapeEnd;
    QPointF m_lastErasePagePos;
    QPointF m_lastPanGlobal;
    qint64 m_lastTabletMs = 0;

    int m_selectionPage = -1;
    QSet<uint64_t> m_selectedStrokeIds;
    QSet<uint64_t> m_selectedTextIds;
    QSet<uint64_t> m_selectedMathIds;
    QSet<uint64_t> m_selectedImageIds;
    QVector<QPointF> m_lassoPoly;
    bool m_draggingSelection = false;
    bool m_scalingSelection = false;
    bool m_excludeSelectionFromCache = false;
    QPointF m_dragStartPage;
    QPointF m_dragTotalDelta;
    QPointF m_dragCacheOrigin;
    QPixmap m_selectionDragCache;
    QRectF m_origSelBox;
    QRectF m_lassoBoundsPage;
    mutable QRectF m_cachedSelBox;
    mutable bool m_selBoxDirty = true;
    Page m_beforeEditSnapshot;

    QVector<Stroke> m_clipboardStrokes;
    QVector<TextItem> m_clipboardTexts;
    QVector<MathItem> m_clipboardMaths;
    QVector<ImageItem> m_clipboardImages;

    QTimer m_writingConvertTimer;
    int m_writingConvertPage = -1;
    QVector<uint64_t> m_pendingWritingIds;

    QTimer m_mathConvertTimer;
    int m_mathConvertPage = -1;
    QVector<uint64_t> m_pendingMathIds;
    std::atomic<uint64_t> m_mathGeneration{0};

    QTextEdit* m_inlineEditor = nullptr;
    int m_inlineEditPage = -1;
    uint64_t m_editingTextId = 0;
    QPointF m_inlineEditPagePos;
    double m_inlineEditFontSize = 15.0;
    QString m_inlineEditFontFamily = QStringLiteral("Coming Soon");
    QColor m_inlineEditColor = QColor(18, 22, 32);
};

}  // namespace judanotes
