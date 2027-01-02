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

class QScrollArea;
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
    enum class SelectionMode { Rect = 0, Lasso };
    enum class RulerUnit { Centimeters = 0, Points };

    struct VisualGuide {
        uint64_t id = 0;
        int pageIdx = 0;
        Qt::Orientation orientation = Qt::Horizontal;
        double pagePos = 0.0;
    };
    struct NotebookViewState {
        int currentPage = 0;
        ZoomMode zoomMode = ZoomMode::FitWidth;
        double zoom = 1.05;
        int scrollX = 0;
        int scrollY = 0;
        bool hasScrollPos = false;
        bool hasAnchor = false;
        int anchorPageIdx = 0;
        double anchorPageX = 0.0;
        double anchorPageY = 0.0;
        bool guidesVisible = true;
        QVector<VisualGuide> guides;
    };

    explicit CanvasWidget(QWidget* parent = nullptr);
    ~CanvasWidget() override;

    void setNotebook(Notebook* nb);
    void setNotebookSession(Notebook* nb, QUndoStack* externalUndoStack, const NotebookViewState& viewState);
    NotebookViewState captureViewState() const;
    void reapplyViewStateAnchor(const NotebookViewState& viewState);
    void flushPendingEdits();
    bool hasActiveInputInProgress() const {
        return m_drawing || m_inlineEditor != nullptr ||
               m_writingConvertTimer.isActive() || m_mathConvertTimer.isActive() ||
               m_draggingSelection || m_scalingSelection || m_draggingGuide;
    }
    Notebook* notebook() const { return m_notebook; }
    QUndoStack* undoStack() { return m_activeUndoStack ? m_activeUndoStack : &m_undoStack; }
    void setRecognizer(HandwritingRecognizer* recognizer) { m_recognizer = recognizer; }
    void setMathRecognizer(MathRecognizer* recognizer) { m_mathRecognizer = recognizer; }

    void setTool(ToolKind tool);
    ToolKind tool() const { return m_tool; }

    void setSelectionMode(SelectionMode mode);
    SelectionMode selectionMode() const { return m_selectionMode; }

    void setRulersVisible(bool visible);
    bool rulersVisible() const { return m_showRulers; }
    void setGuidesVisible(bool visible);
    bool guidesVisible() const { return m_guidesVisible; }
    void setSnapToGuides(bool enabled) { m_snapToGuides = enabled; }
    bool snapToGuides() const { return m_snapToGuides; }
    void setRulerUnit(RulerUnit unit);
    RulerUnit rulerUnit() const { return m_rulerUnit; }
    void addGuide(int pageIndex, Qt::Orientation orientation, double pageCoordPt);
    void clearGuides(int pageIndex = -1);
    int guideCount(int pageIndex = -1) const;
    void onScrollChanged();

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
    /// Returns the left binding margin (1 cm in 72 DPI page points).
    static constexpr double leftMarginPt() { return kLeftBindingMarginPt; }
    /// Returns the horizontal center X of the printable region [leftMarginPt, pageWidth].
    static double printableCenterX(double pageWidth) {
        const double m = leftMarginPt();
        return m + 0.5 * std::max(0.0, pageWidth - m);
    }
    /// Moves the currently selected items onto dstPage applying delta (clamped to printable bounds).
    bool moveSelectionToPage(int dstPage, const QPointF& delta);
    QPointF pageToWidget(int pageIdx, const QPointF& pagePos) const;
    void jumpToPagePoint(int pageIndex, const QPointF& pagePos, bool highlight = true);
    void scrollToNotebookEnd();
    void syncCurrentPageToViewport();

    void refreshAllPages();
    void invalidatePageCache(int pageIndex);
    void invalidatePdfCache(const QString& pdfPath = {});
    QPixmap renderThumbnail(int pageIndex, const QSize& maxSize);
    QPixmap grabVisibleSheetFragment();
    QPixmap renderPageComposeSnapshot(int targetWidthPx,
                                      QSizeF* pageSizePtOut = nullptr,
                                      QPointF* initialAnchorPtOut = nullptr,
                                      const QSet<uint64_t>& excludeItemIds = {});
    /// Captures an exact rectangular region of a page at high resolution (zero UI chrome/selection).
    QPixmap capturePageRegion(int pageIdx, const QRectF& pageRect, double scale = 3.0);
    void cancelPinRegion();

    /// Inserts an image onto the visible center of the current page and selects it.
    void insertImage(const QImage& img);

    /// Converts selected ink (or all ink on current page) to aligned text in the chosen font.
    void convertHandwritingToText();

    /// Converts selected math strokes (or current page ink) into formatted 2D math in the chosen font.
    void convertHandwritingToMath();
    void insertMathLatex(const QString& latex, double fontSizePt = -1.0);
    void insertComposedMathItems(QVector<MathItem> items, bool preserveLineX);
    bool wrapSelectedMathInDelimiters(const QString& openDelim = QStringLiteral("\\left("),
                                      const QString& closeDelim = QStringLiteral("\\right)"));
    void insertPastedText(const QString& text);
    void insertRichTextItem(const TextItem& item);
    void insertComposedTextItems(QVector<TextItem> items, bool preserveLineX);
    bool replaceSelectedTextsWithItem(int pageIdx, const QVector<uint64_t>& idsToReplace, const TextItem& replacement);

    /// Beautifies & aligns strokes without converting them into a font.
    void beautifySelectionOrPage(const BeautifyOptions& opts = {});

    void insertCartesian2D();
    void insertCartesian3D();
    void insertPlane(PlaneItem plane);
    bool updatePlane(int pageIdx, uint64_t planeId, const PlaneItem& updated);
    bool updateMathItem(int pageIdx, uint64_t mathId, const QString& newLatex, double fontSize);
    bool replaceSelectedMathsWithLatex(int pageIdx, const QVector<uint64_t>& idsToReplace, const QString& newLatex, double fontSize);
    bool hasSelectedMath() const;
    bool selectedMathCopy(int& pageIdxOut, QVector<MathItem>& itemsOut) const;
    bool hasSelectedText() const;
    bool selectedTextsCopy(int& pageIdxOut, QVector<TextItem>& itemsOut) const;
    bool hasSelectedPlane() const;
    bool selectedPlaneCopy(int& pageIdxOut, PlaneItem& planeOut) const;
    bool selectedPlanesCopy(int& pageIdxOut, QVector<PlaneItem>& planesOut) const;
    bool hasSelectedTable() const;
    bool selectedTableCopy(int& pageIdxOut, TableItem& tableOut) const;
    bool selectedTablesCopy(int& pageIdxOut, QVector<TableItem>& tablesOut) const;
    QPointF suggestedNewPlaneOrigin(int& pageIdxOut) const;
    QRectF pageRectToWidgetRect(int pageIdx, const QRectF& pageRect) const;
    QRectF cachedSelectionBounds(int pageIdx) const;

    /// Live in-window builder overlay pieces rendered directly on top of the real notebook page.
    struct BuilderOverlayPiece {
        enum class Kind { Text, Math, Plane, Table };
        Kind kind = Kind::Math;
        TextItem textItem;
        MathItem mathItem;
        PlaneItem planeItem;
        TableItem tableItem;
        bool hasContent = false;
        bool isModified = false;
    };

    void setBuilderOverlayActive(bool active);
    bool isBuilderOverlayActive() const { return m_builderOverlayActive; }
    void setBuilderOverlayAnchor(int pageIdx, const QPointF& pagePos);
    int builderOverlayPage() const { return m_builderOverlayPage; }
    QPointF builderOverlayAnchor() const { return m_builderOverlayAnchor; }
    void setBuilderActivePiece(const BuilderOverlayPiece& piece);
    void setBuilderActiveTableCell(int row, int col);
    void setBuilderStagedPieces(const QVector<BuilderOverlayPiece>& pieces);
    const QVector<BuilderOverlayPiece>& builderStagedPieces() const { return m_builderStaged; }
    void setBuilderExcludedItemIds(const QSet<uint64_t>& ids);
    void clearBuilderOverlay();
    QPointF suggestedBuilderAnchor(int& pageIdxOut) const;
    void commitBuilderTexts(int pageIdx, const QVector<TextItem>& items, const QVector<uint64_t>& replaceIds = {});
    void commitBuilderMaths(int pageIdx, const QVector<MathItem>& items, const QVector<uint64_t>& replaceIds = {});
    void commitBuilderPlane(int pageIdx, const PlaneItem& plane, uint64_t replaceId = 0);
    void commitBuilderSession(int pageIdx,
                              const QVector<TextItem>& texts,
                              const QVector<MathItem>& maths,
                              const QVector<PlaneItem>& planes,
                              const QVector<TableItem>& tables,
                              const QSet<uint64_t>& replaceTextIds = {},
                              const QSet<uint64_t>& replaceMathIds = {},
                              const QSet<uint64_t>& replacePlaneIds = {},
                              const QSet<uint64_t>& replaceTableIds = {});

    void eraseAtPoint(int pageIdx, const QPointF& pagePos, bool includeLayer0AndImages = false);

    void deleteSelection();
    void copySelection();
    void pasteClipboard();
    void selectAllOnCurrentPage();

signals:
    void currentPageChanged(int pageIndex);
    void documentModified();
    void zoomChanged(double newZoom);
    void zoomModeChanged(ZoomMode mode);
    void selectionChanged(bool hasSelection);
    void rulersVisibilityChanged(bool visible);
    void guidesCountChanged(int count);
    void pageCountChanged();
    void statusMessage(const QString& msg);
    void toolChangedExternally(ToolKind newTool);
    void editPlaneRequested(int pageIdx, uint64_t planeId);
    void editTableRequested(int pageIdx, uint64_t tableId);
    void editMathRequested(int pageIdx, uint64_t mathId);
    void builderAnchorMoved(int pageIdx, QPointF pagePos);
    void builderStagedPieceClicked(int index);
    void builderTableCellClicked(int row, int col);
    void regionPinned(const QPixmap& pixmap, const QRectF& pageRect, int pageIdx);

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
    friend class TwoPageSnapshotCommand;

    struct PageLayout {
        QRectF rect;
    };

    void updateLayout();
    QRectF pageRectWidget(int idx) const;
    QPointF widgetToPage(int pageIdx, const QPointF& widgetPos) const;
    int hitTestPage(const QPointF& widgetPos) const;
    int visibleCenterPage() const;

    void ensurePageCache(int pageIdx);
    void patchPageCacheArea(int pageIdx, const QRectF& pageArea);
    void renderBackground(QPainter& p, const Page& pg, const QRectF& targetRect, bool preferFallback = false);
    void renderPageItems(QPainter& p, const Page& pg, bool onlySelected, bool excludeSelected,
                         const QRectF* clipPageRect = nullptr,
                         const QSet<uint64_t>* extraSkipIds = nullptr) const;
    QPixmap renderThumbnailImpl(int pageIndex, const QSize& maxSize, const QSet<uint64_t>* skipIds);
    void prepareSelectionDragCache(int pageIdx);
    void renderStroke(QPainter& p, const Stroke& s) const;
    void renderTextItem(QPainter& p, const TextItem& t, double pageWidth) const;
    QRectF textItemBounds(const TextItem& t, double pageWidth) const;
    QImage getPdfBackgroundImage(const QString& path, int pageIdx, double scale);

    QColor effectiveHighlightColor() const;
    void applyWordHighlight(int pageIdx, QPointF startPos, QPointF endPos);
    void removeHighlightsInRect(int pageIdx, QPointF startPos, QPointF endPos);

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
    bool hasSelection() const;
    void clearSelection(bool emitSignal = true);
    void selectItemsByShape(int pageIdx,
                            const QRectF& rectShape,
                            const QPolygonF& polyShape,
                            bool isRectMode,
                            bool clickOnly,
                            QPointF clickPt);
    void attachOverlappingHighlightsToSelection(int pageIdx, bool clickOnly);
    void replaceOverlappedHighlighterStrokes(Page& pg, const Stroke& newHlStroke);
    QRect viewportBoundsInWidget() const;
    QPointF preferredPageInsertionCenter(int pgIdx,
                                         const QRectF& origBounds = QRectF(),
                                         int origPage = -1,
                                         bool* shouldCascadeOut = nullptr) const;
    int hitTestGuide(const QPointF& widgetPos) const;
    int targetGuidePageForWidgetPos(const QPointF& widgetPos) const;
    QPointF snapPointToGuides(int pageIdx, QPointF pt) const;
    QString formatRulerCoord(double pagePt) const;
    void drawRulersAndGuides(QPainter& p);
    struct BuilderSnapInfo {
        bool center = false;
        bool bottom = false;
        double bottomY = 0.0;
        double bottomX0 = 0.0;
        double bottomX1 = 0.0;
    };

    void drawBuilderOverlay(QPainter& p, int pageIdx, const QRectF& pageWidgetRect) const;
    QRectF builderPieceBounds(int pageIdx, const BuilderOverlayPiece& piece) const;
    QPointF clampBuilderPiecePos(int pageIdx,
                                 const BuilderOverlayPiece& piece,
                                 QPointF desiredPos,
                                 BuilderSnapInfo* snapOut = nullptr,
                                 int ignoreStagedIdx = -1) const;
    bool beginBuilderOverlayPointer(int pageIdx, const QPointF& widgetPos, const QPointF& globalPos);
    void moveBuilderOverlayPointer(const QPointF& widgetPos, const QPointF& globalPos);
    void endBuilderOverlayPointer();
    bool beginRulerOrGuideDrag(const QPointF& widgetPos, ToolKind effective, bool allowExistingGuideDrag = true);
    void moveRulerOrGuideDrag(const QPointF& widgetPos);
    void endRulerOrGuideDrag(const QPointF& widgetPos);

    struct ViewportAnchor {
        bool valid = false;
        int pageIdx = 0;
        double pageX = 0.0;
        double pageY = 0.0;
        bool centerWholePage = false;
    };
    QScrollArea* findParentScrollArea() const;
    ViewportAnchor captureViewportAnchor() const;
    void restoreViewportAnchor(const ViewportAnchor& anchor, bool allowDefer = true);
    void commitPendingWriting();
    void commitPendingMath();
    bool tryFillMathSlot(Page& pg, const QRectF& targetBounds, const QString& replacementLatex, double expandMargin = 26.0);
    int applyRecognizedLinesToPage(int pageIdx, const QVector<RecognizedLine>& lines, const QSet<uint64_t>* limitToIds);
    int applyRecognizedMathsToPage(int pageIdx, const QVector<RecognizedMath>& maths, const QSet<uint64_t>* limitToIds);

    Notebook* m_notebook = nullptr;
    HandwritingRecognizer* m_recognizer = nullptr;
    MathRecognizer* m_mathRecognizer = nullptr;
    QUndoStack m_undoStack;
    QUndoStack* m_activeUndoStack = nullptr;

    ToolKind m_tool = ToolKind::Lasso;
    ToolKind m_activeEffectiveTool = ToolKind::Lasso;
    QColor m_color = QColor(18, 22, 32);
    double m_strokeWidth = 1.55;
    double m_eraserRadius = 1.5;
    QString m_textFontFamily = QStringLiteral("Coming Soon");
    double m_preferredFontSize = 15.0;  // <= 0 enables proportional auto-sizing; > 0 enforces chosen preset
    double m_zoom = 1.05;
    ZoomMode m_zoomMode = ZoomMode::FitWidth;
    QSize m_lastViewportSize;
    bool m_suppressScrollSync = false;
    ViewportAnchor m_preFitAnchor;
    ViewportAnchor m_pendingScrollAnchor;
    bool m_snapToGrid = false;
    int m_liveSmoothing = 2;

    int m_currentPage = 0;
    QVector<PageLayout> m_layouts;
    QHash<int, QPixmap> m_pageCache;
    double m_cachedDpr = 1.0;

    struct PdfDocCacheEntry {
        std::shared_ptr<Poppler::Document> doc;
        qint64 mtimeMs = 0;
        qint64 fileSize = -1;
    };
    QHash<QString, PdfDocCacheEntry> m_pdfDocs;
    QHash<QString, QImage> m_pdfImageCache;
    struct ScaledImageCacheEntry {
        QSize targetPx;
        QPixmap pixmap;
    };
    mutable QHash<uint64_t, ScaledImageCacheEntry> m_scaledImageCache;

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
    QPointF m_panAccum;
    qint64 m_lastTabletMs = 0;

    int m_selectionPage = -1;
    SelectionMode m_selectionMode = SelectionMode::Rect;
    QSet<uint64_t> m_selectedStrokeIds;
    QSet<uint64_t> m_selectedWordHighlightIds;
    QSet<uint64_t> m_selectedTextIds;
    QSet<uint64_t> m_selectedMathIds;
    QSet<uint64_t> m_selectedImageIds;
    QSet<uint64_t> m_selectedPlaneIds;
    QSet<uint64_t> m_selectedTableIds;
    QVector<QPointF> m_lassoPoly;
    QPointF m_selRectStart;
    QPointF m_selRectEnd;
    QPointF m_pinRectStart;
    QPointF m_pinRectEnd;
    bool m_draggingSelection = false;
    bool m_dragSnappedToCenter = false;
    int m_dragTargetPage = -1;
    QPointF m_dragTargetOffset;
    bool m_scalingSelection = false;
    int m_scaleCorner = 0;  // 0=BottomRight, 1=BottomLeft, 2=TopRight, 3=TopLeft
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
    QVector<WordHighlight> m_clipboardWordHighlights;
    QVector<TextItem> m_clipboardTexts;
    QVector<MathItem> m_clipboardMaths;
    QVector<ImageItem> m_clipboardImages;
    QVector<PlaneItem> m_clipboardPlanes;
    QVector<TableItem> m_clipboardTables;
    QRectF m_clipboardBounds;
    int m_clipboardSourcePage = -1;
    bool m_internalClipboardActive = false;
    int m_lastTapPage = -1;
    QPointF m_lastTapPagePos;
    bool m_hasTapSinceCopy = false;
    int m_pasteCascadeCount = 0;

    int m_lastWrittenPage = -1;
    QRectF m_lastWrittenRect;

    int m_searchFlashPage = -1;
    QPointF m_searchFlashPagePos;
    QTimer m_searchFlashTimer;

    bool m_showRulers = true;
    bool m_guidesVisible = true;
    bool m_snapToGuides = true;
    RulerUnit m_rulerUnit = RulerUnit::Centimeters;
    QVector<VisualGuide> m_guides;
    bool m_draggingGuide = false;
    bool m_creatingNewGuide = false;
    Qt::Orientation m_dragGuideOrientation = Qt::Horizontal;
    int m_dragGuidePage = -1;
    int m_dragGuideIndex = -1;
    double m_dragGuidePagePos = 0.0;
    QPointF m_dragGuideWidgetPos;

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

    bool m_builderOverlayActive = false;
    int m_builderOverlayPage = 0;
    QPointF m_builderOverlayAnchor = QPointF(kLeftBindingMarginPt + 12.0, 96.0);
    BuilderOverlayPiece m_builderActivePiece;
    QVector<BuilderOverlayPiece> m_builderStaged;
    QSet<uint64_t> m_builderExcludedItemIds;
    bool m_builderPointerDown = false;
    bool m_builderDraggingActive = false;
    bool m_builderDraggingStaged = false;
    bool m_builderPendingPanOrPlace = false;
    bool m_builderSnappedCenter = false;
    bool m_builderSnappedBottom = false;
    double m_builderSnapBottomY = 0.0;
    double m_builderSnapBottomX0 = 0.0;
    double m_builderSnapBottomX1 = 0.0;
    int m_builderPressedPage = -1;
    int m_builderStagedIdx = -1;
    QPointF m_builderDragOffset;
    QPointF m_builderPressPagePos;
    QPointF m_builderPressGlobalPos;
    QPointF m_builderLastPanGlobal;
    bool m_builderDragMoved = false;
    int m_builderTableActiveRow = -1;
    int m_builderTableActiveCol = -1;
    int m_builderPressedTableRow = -1;
    int m_builderPressedTableCol = -1;
};

}  // namespace judanotes
