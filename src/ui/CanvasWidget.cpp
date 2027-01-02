#include "ui/CanvasWidget.h"
#include "io/NotebookIO.h"
#include "model/MathLayout.h"
#include "model/PlaneRenderer.h"
#include "model/TableRenderer.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineF>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabletEvent>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
#include <QTextOption>
#include <QUndoCommand>
#include <QWheelEvent>
#include <poppler/qt6/poppler-qt6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace judanotes {

namespace {

constexpr double kPageGapPx = 22.0;
constexpr double kOuterMarginPx = 28.0;
constexpr int kMaxCachedPages = 14;
constexpr double kRulerSizePx = 20.0;
constexpr double kPtPerCm = 72.0 / 2.54;

/// Reference 72-DPI paint device so QFontMetricsF always measures in US Letter page coordinates.
const QImage& dpi72ReferenceDevice() {
    static const QImage ref = []() {
        QImage img(1, 1, QImage::Format_RGB32);
        // 72 DPI = 72 / 0.0254 ≈ 2835 dots per meter.
        img.setDotsPerMeterX(2835);
        img.setDotsPerMeterY(2835);
        return img;
    }();
    return ref;
}

QFont makeFontAtPageScale(const QString& family, double fontSizePt, const QPaintDevice* dev) {
    QFont f(family.isEmpty() ? QStringLiteral("Coming Soon") : family);
    const double dpiY = dev ? std::max(72.0, static_cast<double>(dev->logicalDpiY())) : 72.0;
    f.setPointSizeF(std::max(4.5, fontSizePt * 72.0 / dpiY));
    f.setWeight(QFont::Light);
    return f;
}

QFont makeFontInPageCoords(const QString& family, double fontSizePt) {
    QFont f(family.isEmpty() ? QStringLiteral("Coming Soon") : family);
    f.setPointSizeF(std::max(4.5, fontSizePt));
    f.setWeight(QFont::Light);
    return f;
}

QFontMetricsF metricsInPageCoords(const QString& family, double fontSizePt) {
    return QFontMetricsF(makeFontInPageCoords(family, fontSizePt), &dpi72ReferenceDevice());
}

bool rectHitsCircle(const QRectF& r, QPointF c, double radius) {
    const double cx = std::clamp(c.x(), r.left(), r.right());
    const double cy = std::clamp(c.y(), r.top(), r.bottom());
    const double dx = c.x() - cx;
    const double dy = c.y() - cy;
    return (dx * dx + dy * dy) <= radius * radius;
}

bool segmentIntersectsRect(QPointF a, QPointF b, const QRectF& r) {
    if (std::max(a.x(), b.x()) < r.left() || std::min(a.x(), b.x()) > r.right() ||
        std::max(a.y(), b.y()) < r.top() || std::min(a.y(), b.y()) > r.bottom()) {
        return false;
    }
    if (r.contains(a) || r.contains(b)) {
        return true;
    }
    const QLineF seg(a, b);
    QPointF hit;
    if (seg.intersects(QLineF(r.topLeft(), r.topRight()), &hit) == QLineF::BoundedIntersection) return true;
    if (seg.intersects(QLineF(r.topRight(), r.bottomRight()), &hit) == QLineF::BoundedIntersection) return true;
    if (seg.intersects(QLineF(r.bottomRight(), r.bottomLeft()), &hit) == QLineF::BoundedIntersection) return true;
    if (seg.intersects(QLineF(r.bottomLeft(), r.topLeft()), &hit) == QLineF::BoundedIntersection) return true;
    return false;
}

bool strokeIntersectsRect(const Stroke& s, const QRectF& r) {
    if (s.points.isEmpty() || !s.boundingBox().intersects(r)) {
        return false;
    }
    if (s.isHighlightRect) {
        return true;
    }
    if (s.points.size() == 1) {
        const double pad = std::max(2.0, s.baseWidth * 0.5);
        return r.adjusted(-pad, -pad, pad, pad).contains(s.points[0].x, s.points[0].y);
    }
    for (int i = 0; i + 1 < s.points.size(); ++i) {
        if (segmentIntersectsRect({s.points[i].x, s.points[i].y}, {s.points[i + 1].x, s.points[i + 1].y}, r)) {
            return true;
        }
    }
    return false;
}

bool strokeIntersectsPolygon(const Stroke& s, const QPolygonF& poly, const QRectF& polyBounds) {
    if (s.points.isEmpty() || poly.size() < 3 || !s.boundingBox().intersects(polyBounds)) {
        return false;
    }
    if (s.isHighlightRect) {
        return QPolygonF(s.boundingBox()).intersects(poly);
    }
    const int ptStep = (s.points.size() > 160) ? 2 : 1;
    for (int i = 0; i < s.points.size(); i += ptStep) {
        if (poly.containsPoint({s.points[i].x, s.points[i].y}, Qt::OddEvenFill)) {
            return true;
        }
    }
    const int n = poly.size();
    QPointF hit;
    for (int i = 0; i + 1 < s.points.size(); ++i) {
        const QPointF a(s.points[i].x, s.points[i].y);
        const QPointF b(s.points[i + 1].x, s.points[i + 1].y);
        if (!QRectF(a, b).normalized().intersects(polyBounds)) {
            continue;
        }
        const QLineF seg(a, b);
        for (int k = 0; k < n; ++k) {
            const QPointF p0 = poly[k];
            const QPointF p1 = poly[(k + 1) % n];
            if (std::max(a.x(), b.x()) < std::min(p0.x(), p1.x()) ||
                std::min(a.x(), b.x()) > std::max(p0.x(), p1.x()) ||
                std::max(a.y(), b.y()) < std::min(p0.y(), p1.y()) ||
                std::min(a.y(), b.y()) > std::max(p0.y(), p1.y())) {
                continue;
            }
            if (seg.intersects(QLineF(p0, p1), &hit) == QLineF::BoundedIntersection) {
                return true;
            }
        }
    }
    return false;
}

double rectOverlapFraction(const QRectF& target, const QRectF& region) {
    const QRectF inter = target.intersected(region);
    if (inter.isEmpty()) {
        return 0.0;
    }
    const double area = std::max(1.0, target.width() * target.height());
    return (inter.width() * inter.height()) / area;
}

double pointToSegmentDist(QPointF p, QPointF a, QPointF b) {
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double lenSq = dx * dx + dy * dy;
    if (lenSq < 1e-6) {
        return std::hypot(p.x() - a.x(), p.y() - a.y());
    }
    const double t = std::clamp(((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / lenSq, 0.0, 1.0);
    return std::hypot(p.x() - (a.x() + t * dx), p.y() - (a.y() + t * dy));
}

bool strokeHitsPoint(const Stroke& s, QPointF pt, double radius) {
    if (!s.boundingBox().adjusted(-radius, -radius, radius, radius).contains(pt)) {
        return false;
    }
    if (s.isHighlightRect && s.points.size() >= 4) {
        return rectHitsCircle(s.boundingBox(), pt, radius);
    }
    if (s.points.size() == 1) {
        return std::hypot(pt.x() - s.points[0].x, pt.y() - s.points[0].y) <= radius;
    }
    for (int i = 0; i + 1 < s.points.size(); ++i) {
        if (pointToSegmentDist(pt, {s.points[i].x, s.points[i].y}, {s.points[i + 1].x, s.points[i + 1].y}) <= radius) {
            return true;
        }
    }
    return false;
}

/// Splits a freehand/highlighter stroke by an eraser circle so only touched segments vanish.
bool eraseStrokeByCircle(const Stroke& s, QPointF center, double radius, QVector<Stroke>& outPieces) {
    outPieces.clear();
    if (!strokeHitsPoint(s, center, radius)) {
        return false;
    }
    // Shapes, rectangles, or 1-point dots erase as a single unit.
    if (s.isShape || s.isHighlightRect || s.points.size() <= 1) {
        return true;
    }

    const double rSq = radius * radius;
    auto inside = [&](const StrokePoint& pt) {
        const double dx = pt.x - center.x();
        const double dy = pt.y - center.y();
        return (dx * dx + dy * dy) <= rSq;
    };
    auto lerpPt = [](const StrokePoint& a, const StrokePoint& b, double t) -> StrokePoint {
        return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                static_cast<float>(a.pressure + (b.pressure - a.pressure) * t)};
    };

    QVector<QVector<StrokePoint>> runs;
    QVector<StrokePoint> curRun;
    auto flushRun = [&]() {
        if (curRun.size() >= 2) {
            runs.push_back(curRun);
        }
        curRun.clear();
    };

    for (int i = 0; i + 1 < s.points.size(); ++i) {
        const StrokePoint& a = s.points[i];
        const StrokePoint& b = s.points[i + 1];
        const bool aIn = inside(a);
        const bool bIn = inside(b);

        if (aIn && bIn) {
            flushRun();
            continue;
        }

        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double fx = a.x - center.x();
        const double fy = a.y - center.y();
        const double A = dx * dx + dy * dy;
        const double B = 2.0 * (fx * dx + fy * dy);
        const double C = fx * fx + fy * fy - rSq;
        const double disc = B * B - 4.0 * A * C;

        if (A < 1e-8 || disc <= 0.0) {
            // Segment strictly outside circle.
            if (curRun.isEmpty()) {
                curRun.push_back(a);
            }
            curRun.push_back(b);
            continue;
        }

        const double sqrtD = std::sqrt(disc);
        const double t1 = (-B - sqrtD) / (2.0 * A);
        const double t2 = (-B + sqrtD) / (2.0 * A);

        if (!aIn && bIn) {
            const double tCut = std::clamp(t1, 0.0, 1.0);
            if (curRun.isEmpty()) {
                curRun.push_back(a);
            }
            curRun.push_back(lerpPt(a, b, tCut));
            flushRun();
        } else if (aIn && !bIn) {
            const double tCut = std::clamp(t2, 0.0, 1.0);
            flushRun();
            curRun.push_back(lerpPt(a, b, tCut));
            curRun.push_back(b);
        } else {
            // Both outside: crosses through circle if 0 < t1 < t2 < 1.
            if (t2 > 0.0 && t1 < 1.0 && t1 < t2) {
                if (curRun.isEmpty()) {
                    curRun.push_back(a);
                }
                curRun.push_back(lerpPt(a, b, std::clamp(t1, 0.0, 1.0)));
                flushRun();
                curRun.push_back(lerpPt(a, b, std::clamp(t2, 0.0, 1.0)));
                curRun.push_back(b);
            } else {
                if (curRun.isEmpty()) {
                    curRun.push_back(a);
                }
                curRun.push_back(b);
            }
        }
    }
    flushRun();

    for (int k = 0; k < runs.size(); ++k) {
        Stroke piece = s;
        piece.id = (k == 0) ? s.id : nextItemId();
        piece.points = std::move(runs[k]);
        outPieces.push_back(std::move(piece));
    }
    return true;
}

/// Erases only the characters of a TextItem touched by the eraser circle, preserving remaining parts in place.
bool eraseTextCharacters(const TextItem& t, double pageWidth, QPointF center, double radius, QVector<TextItem>& outRemaining) {
    outRemaining.clear();
    const QFont f = makeFontInPageCoords(t.fontFamily, t.fontSize);
    const QFontMetricsF fm(f, &dpi72ReferenceDevice());
    const double maxW = std::max(40.0, pageWidth - t.pos.x() - 16.0);
    const double lineSpacing = fm.lineSpacing();
    const double glyphTopOffset = std::max(0.0, fm.ascent() - fm.capHeight() * 1.12);
    const double glyphBotOffset = fm.ascent() + fm.descent() * 0.55;

    struct CharSpan {
        QString ch;
        QRectF rect;
        int fullIdx = -1;
        bool erased = false;
    };
    struct VisualLine {
        double yTop = 0.0;
        QVector<CharSpan> chars;
    };

    QVector<VisualLine> visualLines;
    const QStringList paragraphs = t.text.split(QLatin1Char('\n'));
    double curY = t.pos.y();
    int paraBaseOffset = 0;
    bool anyErased = false;
    const bool singleCharMode = (radius <= 4.5);
    int bestLineIdx = -1;
    int bestCharIdx = -1;
    double bestScore = 1e18;

    for (const QString& para : paragraphs) {
        if (para.isEmpty()) {
            curY += lineSpacing;
            paraBaseOffset += 1;
            continue;
        }
        QTextLayout layout(para, f, &dpi72ReferenceDevice());
        QTextOption opt;
        opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(opt);
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) {
                break;
            }
            line.setLineWidth(maxW);
            line.setPosition(QPointF(0.0, curY - t.pos.y()));

            VisualLine vl;
            vl.yTop = curY;
            const int start = line.textStart();
            const int len = line.textLength();
            for (int k = 0; k < len; ++k) {
                const int idx = start + k;
                const double x0 = t.pos.x() + line.cursorToX(idx);
                const double x1 = t.pos.x() + line.cursorToX(idx + 1);
                const double left = std::min(x0, x1);
                const double width = std::max(1.2, std::abs(x1 - x0));
                const QRectF cRect(left, curY + glyphTopOffset, width, std::max(8.0, glyphBotOffset - glyphTopOffset));
                const QString chStr = para.mid(idx, 1);
                const bool isSpace = chStr.at(0).isSpace();
                bool hit = !isSpace && rectHitsCircle(cRect, center, radius);
                if (hit && singleCharMode) {
                    const double rx = std::clamp(center.x(), cRect.left(), cRect.right());
                    const double ry = std::clamp(center.y(), cRect.top(), cRect.bottom());
                    const double rectDist = std::hypot(center.x() - rx, center.y() - ry);
                    const double centerDist = std::hypot(center.x() - cRect.center().x(), (center.y() - cRect.center().y()) * 0.45);
                    const double score = rectDist * 100.0 + centerDist;
                    if (score < bestScore) {
                        bestScore = score;
                        bestLineIdx = visualLines.size();
                        bestCharIdx = vl.chars.size();
                    }
                    hit = false;
                } else if (hit) {
                    anyErased = true;
                }
                vl.chars.push_back({chStr, cRect, paraBaseOffset + idx, hit});
            }
            visualLines.push_back(std::move(vl));
            curY += lineSpacing;
        }
        layout.endLayout();
        paraBaseOffset += para.size() + 1;
    }

    if (singleCharMode && bestLineIdx >= 0 && bestCharIdx >= 0) {
        visualLines[bestLineIdx].chars[bestCharIdx].erased = true;
        anyErased = true;
    }

    if (!anyErased) {
        return false;
    }

    bool usedOrigId = false;
    for (const VisualLine& vl : visualLines) {
        int i = 0;
        const int n = vl.chars.size();
        while (i < n) {
            while (i < n && (vl.chars[i].erased || vl.chars[i].ch.at(0).isSpace())) {
                ++i;
            }
            if (i >= n) {
                break;
            }
            const double runX = vl.chars[i].rect.left();
            const int firstFullIdx = vl.chars[i].fullIdx;
            QString runText;
            int endIdx = i;
            while (endIdx < n && !vl.chars[endIdx].erased) {
                runText += vl.chars[endIdx].ch;
                ++endIdx;
            }
            while (!runText.isEmpty() && runText.back().isSpace()) {
                runText.chop(1);
            }
            if (!runText.isEmpty()) {
                TextItem piece = t;
                piece.id = usedOrigId ? nextItemId() : t.id;
                usedOrigId = true;
                piece.pos = QPointF(runX, vl.yTop);
                piece.text = runText;
                piece.colorSpans = (firstFullIdx >= 0)
                                       ? Beautifier::sliceColorSpans(t.colorSpans, firstFullIdx, runText.size())
                                       : QVector<TextColorSpan>{};
                piece.boldSpans = (firstFullIdx >= 0)
                                      ? Beautifier::sliceTextRanges(t.boldSpans, firstFullIdx, runText.size())
                                      : QVector<TextRange>{};
                outRemaining.push_back(std::move(piece));
            }
            i = endIdx;
        }
    }
    return true;
}

}  // namespace

class PageSnapshotCommand : public QUndoCommand {
public:
    PageSnapshotCommand(CanvasWidget* canvas, int pageIdx, Page before, Page after, const QString& text)
        : QUndoCommand(text), m_canvas(canvas), m_pageIdx(pageIdx), m_before(std::move(before)), m_after(std::move(after)) {}

    void undo() override { apply(m_before); }
    void redo() override {
        if (m_firstRedo) {
            m_firstRedo = false;
            return;
        }
        apply(m_after);
    }

private:
    void apply(const Page& state) {
        if (!m_canvas || !m_canvas->m_notebook || m_pageIdx < 0 || m_pageIdx >= m_canvas->m_notebook->pages.size()) {
            return;
        }
        m_canvas->m_notebook->pages[m_pageIdx] = state;
        m_canvas->clearSelection(true);
        m_canvas->invalidatePageCache(m_pageIdx);
        m_canvas->update();
        emit m_canvas->documentModified();
    }

    CanvasWidget* m_canvas;
    int m_pageIdx;
    Page m_before;
    Page m_after;
    bool m_firstRedo = true;
};

class TwoPageSnapshotCommand : public QUndoCommand {
public:
    TwoPageSnapshotCommand(CanvasWidget* canvas,
                           int srcIdx, Page srcBefore, Page srcAfter,
                           int dstIdx, Page dstBefore, Page dstAfter,
                           const QString& text)
        : QUndoCommand(text),
          m_canvas(canvas),
          m_srcIdx(srcIdx), m_srcBefore(std::move(srcBefore)), m_srcAfter(std::move(srcAfter)),
          m_dstIdx(dstIdx), m_dstBefore(std::move(dstBefore)), m_dstAfter(std::move(dstAfter)) {}

    void undo() override { apply(m_srcBefore, m_dstBefore); }
    void redo() override {
        if (m_firstRedo) {
            m_firstRedo = false;
            return;
        }
        apply(m_srcAfter, m_dstAfter);
    }

private:
    void apply(const Page& srcState, const Page& dstState) {
        if (!m_canvas || !m_canvas->m_notebook) {
            return;
        }
        const int n = m_canvas->m_notebook->pages.size();
        if (m_srcIdx >= 0 && m_srcIdx < n) {
            m_canvas->m_notebook->pages[m_srcIdx] = srcState;
            m_canvas->invalidatePageCache(m_srcIdx);
        }
        if (m_dstIdx >= 0 && m_dstIdx < n) {
            m_canvas->m_notebook->pages[m_dstIdx] = dstState;
            m_canvas->invalidatePageCache(m_dstIdx);
        }
        m_canvas->clearSelection(true);
        m_canvas->update();
        emit m_canvas->documentModified();
    }

    CanvasWidget* m_canvas;
    int m_srcIdx = -1;
    Page m_srcBefore;
    Page m_srcAfter;
    int m_dstIdx = -1;
    Page m_dstBefore;
    Page m_dstAfter;
    bool m_firstRedo = true;
};

CanvasWidget::CanvasWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TabletTracking, true);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);

    m_writingConvertTimer.setSingleShot(true);
    m_writingConvertTimer.setInterval(950);
    connect(&m_writingConvertTimer, &QTimer::timeout, this, &CanvasWidget::commitPendingWriting);

    m_mathConvertTimer.setSingleShot(true);
    m_mathConvertTimer.setInterval(1300);
    connect(&m_mathConvertTimer, &QTimer::timeout, this, &CanvasWidget::commitPendingMath);

    m_searchFlashTimer.setSingleShot(true);
    m_searchFlashTimer.setInterval(2200);
    connect(&m_searchFlashTimer, &QTimer::timeout, this, [this]() {
        m_searchFlashPage = -1;
        update();
    });

    if (const auto* cb = QApplication::clipboard()) {
        connect(cb, &QClipboard::dataChanged, this, [this]() {
            m_internalClipboardActive = false;
        });
    }
}

CanvasWidget::~CanvasWidget() = default;

void CanvasWidget::flushPendingEdits() {
    commitInlineTextEdit();
    if (m_writingConvertTimer.isActive()) {
        m_writingConvertTimer.stop();
        commitPendingWriting();
    }
}

CanvasWidget::NotebookViewState CanvasWidget::captureViewState() const {
    NotebookViewState st;
    st.currentPage = m_currentPage;
    st.zoomMode = m_zoomMode;
    st.zoom = m_zoom;
    st.guidesVisible = m_guidesVisible;
    st.guides = m_guides;
    if (QScrollArea* sa = findParentScrollArea()) {
        st.scrollX = sa->horizontalScrollBar()->value();
        st.scrollY = sa->verticalScrollBar()->value();
        st.hasScrollPos = true;
    }
    const ViewportAnchor a = captureViewportAnchor();
    if (a.valid) {
        st.hasAnchor = true;
        st.anchorPageIdx = a.pageIdx;
        st.anchorPageX = a.pageX;
        st.anchorPageY = a.pageY;
    }
    return st;
}

void CanvasWidget::reapplyViewStateAnchor(const NotebookViewState& viewState) {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    QScrollArea* sa = findParentScrollArea();
    if (viewState.hasAnchor) {
        ViewportAnchor a;
        a.valid = true;
        a.pageIdx = std::clamp(viewState.anchorPageIdx, 0, static_cast<int>(m_notebook->pages.size()) - 1);
        a.pageX = viewState.anchorPageX;
        a.pageY = viewState.anchorPageY;
        m_pendingScrollAnchor = a;
        if (m_zoomMode != ZoomMode::Manual && sa && sa->viewport()) {
            applyFitToViewport(sa->viewport()->size());
        } else {
            m_suppressScrollSync = true;
            restoreViewportAnchor(a, /*allowDefer=*/true);
            m_suppressScrollSync = false;
        }
        // When returning to the exact same zoom level, restore exact pixel scroll so even +/- 1 px never drifts.
        if (sa && viewState.hasScrollPos && std::abs(m_zoom - viewState.zoom) < 0.005) {
            m_suppressScrollSync = true;
            const int targetX = std::clamp(viewState.scrollX, sa->horizontalScrollBar()->minimum(), sa->horizontalScrollBar()->maximum());
            const int targetY = std::clamp(viewState.scrollY, sa->verticalScrollBar()->minimum(), sa->verticalScrollBar()->maximum());
            sa->horizontalScrollBar()->setValue(targetX);
            sa->verticalScrollBar()->setValue(targetY);
            if (viewState.currentPage >= 0 && viewState.currentPage < m_notebook->pages.size()) {
                m_currentPage = viewState.currentPage;
            }
            m_suppressScrollSync = false;
        }
    } else if (sa && viewState.hasScrollPos) {
        m_suppressScrollSync = true;
        sa->horizontalScrollBar()->setValue(viewState.scrollX);
        sa->verticalScrollBar()->setValue(viewState.scrollY);
        m_suppressScrollSync = false;
    }
}

void CanvasWidget::setNotebook(Notebook* nb) {
    m_undoStack.clear();
    NotebookViewState st;
    st.zoomMode = m_zoomMode;
    st.zoom = m_zoom;
    setNotebookSession(nb, &m_undoStack, st);
}

void CanvasWidget::setNotebookSession(Notebook* nb,
                                      QUndoStack* externalUndoStack,
                                      const NotebookViewState& viewState) {
    flushPendingEdits();
    m_writingConvertTimer.stop();
    m_mathConvertTimer.stop();
    m_pendingWritingIds.clear();
    m_pendingMathIds.clear();
    ++m_mathGeneration;

    m_notebook = nb;
    m_activeUndoStack = externalUndoStack ? externalUndoStack : &m_undoStack;
    m_guides = viewState.guides;
    m_guidesVisible = viewState.guidesVisible;
    m_selectionPage = -1;
    clearSelection(false);
    m_pageCache.clear();
    m_scaledImageCache.clear();
    // Preserve m_clipboardBounds across tab switches so cross-tab paste anchors at the destination viewport
    // instead of reusing source coordinates.
    m_clipboardSourcePage = -1;
    m_hasTapSinceCopy = false;
    m_pasteCascadeCount = 0;
    m_searchFlashPage = -1;
    m_searchFlashTimer.stop();
    m_preFitAnchor = ViewportAnchor{};
    m_pendingScrollAnchor = ViewportAnchor{};

    const int maxPage = (nb && !nb->pages.isEmpty()) ? static_cast<int>(nb->pages.size()) - 1 : 0;
    m_currentPage = std::clamp(viewState.currentPage, 0, maxPage);
    m_zoomMode = viewState.zoomMode;
    m_zoom = std::clamp(viewState.zoom, 0.35, 4.00);

    if (m_zoomMode != ZoomMode::Manual && nb && !nb->pages.isEmpty() &&
        m_lastViewportSize.width() >= 120 && m_lastViewportSize.height() >= 120) {
        const Page& pg = nb->pages[m_currentPage];
        const double pad = (m_zoomMode == ZoomMode::FitPage) ? 10.0 : 14.0;
        const double leftPad = m_showRulers ? std::max(pad, kRulerSizePx + 6.0) : pad;
        const double topPad = m_showRulers ? std::max(pad, kRulerSizePx + 6.0) : pad;
        const double availW = std::max(80.0, static_cast<double>(m_lastViewportSize.width()) - (leftPad + pad) - 2.0);
        const double availH = std::max(80.0, static_cast<double>(m_lastViewportSize.height()) - (topPad + pad) - 2.0);
        double fitZoom = availW / std::max(1.0, pg.width);
        if (m_zoomMode == ZoomMode::FitPage) {
            fitZoom = std::min(fitZoom, availH / std::max(1.0, pg.height));
        }
        m_zoom = std::clamp(fitZoom, 0.35, 4.00);
    }

    m_suppressScrollSync = true;
    updateLayout();
    emit zoomModeChanged(m_zoomMode);
    emit zoomChanged(m_zoom);

    if (QScrollArea* sa = findParentScrollArea()) {
        if (viewState.hasAnchor) {
            ViewportAnchor a;
            a.valid = true;
            a.pageIdx = std::clamp(viewState.anchorPageIdx, 0, maxPage);
            a.pageX = viewState.anchorPageX;
            a.pageY = viewState.anchorPageY;
            restoreViewportAnchor(a, /*allowDefer=*/true);
        } else if (viewState.hasScrollPos) {
            sa->horizontalScrollBar()->setValue(viewState.scrollX);
            sa->verticalScrollBar()->setValue(viewState.scrollY);
        } else if (m_currentPage > 0) {
            jumpToPage(m_currentPage);
        } else {
            sa->horizontalScrollBar()->setValue(0);
            sa->verticalScrollBar()->setValue(0);
        }
    }
    m_suppressScrollSync = false;

    emit selectionChanged(false);
    emit guidesCountChanged(static_cast<int>(m_guides.size()));
    emit currentPageChanged(m_currentPage);
    emit pageCountChanged();
    update();
}

void CanvasWidget::setTool(ToolKind tool) {
    commitInlineTextEdit();
    m_tool = tool;
    if (tool != ToolKind::Lasso && hasSelection()) {
        clearSelection(true);
    }
    switch (tool) {
        case ToolKind::Hand:
            setCursor(Qt::OpenHandCursor);
            break;
        case ToolKind::Text:
            setCursor(Qt::IBeamCursor);
            break;
        case ToolKind::Eraser:
            setCursor(Qt::BlankCursor);
            break;
        default:
            setCursor(Qt::CrossCursor);
            break;
    }
    update();
}

void CanvasWidget::setSelectionMode(SelectionMode mode) {
    m_selectionMode = mode;
    update();
}

void CanvasWidget::setRulersVisible(bool visible) {
    if (m_showRulers == visible) {
        return;
    }
    m_showRulers = visible;
    m_pageCache.clear();
    m_scaledImageCache.clear();
    if (m_zoomMode != ZoomMode::Manual && m_lastViewportSize.width() >= 120) {
        applyFitToViewport(m_lastViewportSize);
    } else {
        updateLayout();
    }
    if (m_inlineEditor) {
        updateInlineEditorGeometry();
    }
    emit rulersVisibilityChanged(m_showRulers);
    update();
}

void CanvasWidget::setGuidesVisible(bool visible) {
    if (m_guidesVisible == visible) {
        return;
    }
    m_guidesVisible = visible;
    update();
}

void CanvasWidget::setRulerUnit(RulerUnit unit) {
    if (m_rulerUnit == unit) {
        return;
    }
    m_rulerUnit = unit;
    update();
}

void CanvasWidget::addGuide(int pageIndex, Qt::Orientation orientation, double pageCoordPt) {
    if (!m_notebook || pageIndex < 0 || pageIndex >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[pageIndex];
    const double maxVal = (orientation == Qt::Horizontal) ? pg.height : pg.width;
    const double clamped = std::clamp(pageCoordPt, 0.0, maxVal);
    m_guides.push_back({nextItemId(), pageIndex, orientation, clamped});
    m_guidesVisible = true;
    if (!m_showRulers) {
        setRulersVisible(true);
    }
    emit guidesCountChanged(static_cast<int>(m_guides.size()));
    update();
}

void CanvasWidget::clearGuides(int pageIndex) {
    const int before = static_cast<int>(m_guides.size());
    if (pageIndex < 0) {
        m_guides.clear();
    } else {
        for (int i = m_guides.size() - 1; i >= 0; --i) {
            if (m_guides[i].pageIdx == pageIndex) {
                m_guides.removeAt(i);
            }
        }
    }
    if (m_guides.size() != before) {
        emit guidesCountChanged(static_cast<int>(m_guides.size()));
        update();
    }
}

int CanvasWidget::guideCount(int pageIndex) const {
    if (pageIndex < 0) {
        return static_cast<int>(m_guides.size());
    }
    int c = 0;
    for (const auto& g : m_guides) {
        if (g.pageIdx == pageIndex) {
            ++c;
        }
    }
    return c;
}

void CanvasWidget::onScrollChanged() {
    if (m_showRulers) {
        update();
    }
}

void CanvasWidget::setColor(const QColor& c) {
    m_color = c;
    if (m_inlineEditor) {
        m_inlineEditColor = c;
        refreshInlineEditorStyle();
        m_inlineEditor->setFocus();
    }
}

void CanvasWidget::setTextFontFamily(const QString& family) {
    m_textFontFamily = family;
    if (m_inlineEditor) {
        m_inlineEditFontFamily = family;
        refreshInlineEditorStyle();
        updateInlineEditorGeometry();
        m_inlineEditor->setFocus();
    }
}

void CanvasWidget::setPreferredFontSize(double ptSize) {
    m_preferredFontSize = ptSize;
    if (m_inlineEditor && ptSize > 0.0) {
        m_inlineEditFontSize = ptSize;
        refreshInlineEditorStyle();
        updateInlineEditorGeometry();
        m_inlineEditor->setFocus();
    }
}

void CanvasWidget::resizeSelectionFontSize(double ptSize) {
    if (!m_notebook || ptSize <= 0.0 || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size()) {
        return;
    }
    if (m_selectedTextIds.isEmpty() && m_selectedMathIds.isEmpty() && m_selectedWordHighlightIds.isEmpty()) {
        return;
    }
    Page& pg = m_notebook->pages[m_selectionPage];
    Page before = pg;
    bool changed = false;
    QVector<QPair<QRectF, double>> resizedTextRegions;
    for (auto& t : pg.texts) {
        if (m_selectedTextIds.contains(t.id) && std::abs(t.fontSize - ptSize) > 0.05) {
            resizedTextRegions.push_back({textItemBounds(t, pg.width).adjusted(-6, -6, 6, 6), t.fontSize});
            t.fontSize = std::clamp(ptSize, 6.0, 72.0);
            changed = true;
        }
    }
    for (auto& wh : pg.wordHighlights) {
        const bool explicitlySel = m_selectedWordHighlightIds.contains(wh.id);
        bool matchesText = false;
        const QRectF wb = Beautifier::wordHighlightBounds(wh);
        for (const auto& tr : resizedTextRegions) {
            if (tr.first.intersects(wb) && std::abs(wh.fontSize - tr.second) < 1.5) {
                matchesText = true;
                break;
            }
        }
        if ((explicitlySel || matchesText) && std::abs(wh.fontSize - ptSize) > 0.05) {
            const double newSz = std::clamp(ptSize, 6.0, 72.0);
            wh.fontSize = newSz;
            wh.thickness = std::clamp(newSz * 0.44, 6.0, 14.0);
            changed = true;
        }
    }
    for (auto& m : pg.maths) {
        if (m_selectedMathIds.contains(m.id) && std::abs(m.fontSize - ptSize) > 0.05) {
            m.fontSize = std::clamp(ptSize, 6.5, 64.0);
            changed = true;
        }
    }
    if (changed) {
        m_selBoxDirty = true;
        pushPageSnapshot(m_selectionPage, QStringLiteral("Cambiar tamaño de letra"), before);
    }
}

void CanvasWidget::recolorSelection(const QColor& c) {
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size()) {
        return;
    }
    if (m_selectedStrokeIds.isEmpty() && m_selectedWordHighlightIds.isEmpty() &&
        m_selectedTextIds.isEmpty() && m_selectedMathIds.isEmpty() &&
        m_selectedPlaneIds.isEmpty() && m_selectedTableIds.isEmpty()) {
        return;
    }
    Page& pg = m_notebook->pages[m_selectionPage];
    Page before = pg;
    bool changed = false;

    for (auto& s : pg.strokes) {
        if (m_selectedStrokeIds.contains(s.id) && s.layer != 0) {
            s.color = c;
            changed = true;
        }
    }
    for (auto& wh : pg.wordHighlights) {
        if (m_selectedWordHighlightIds.contains(wh.id)) {
            wh.color = c;
            changed = true;
        }
    }
    for (auto& t : pg.texts) {
        if (m_selectedTextIds.contains(t.id)) {
            t.color = c;
            changed = true;
        }
    }
    for (auto& m : pg.maths) {
        if (m_selectedMathIds.contains(m.id)) {
            m.color = c;
            changed = true;
        }
    }
    for (auto& pl : pg.planes) {
        if (m_selectedPlaneIds.contains(pl.id)) {
            pl.color = c;
            changed = true;
        }
    }
    for (auto& tbl : pg.tables) {
        if (m_selectedTableIds.contains(tbl.id)) {
            tbl.textColor = c;
            changed = true;
        }
    }
    if (changed) {
        pushPageSnapshot(m_selectionPage, QStringLiteral("Cambiar color"), before);
    }
}

void CanvasWidget::setStrokeWidth(double w) {
    m_strokeWidth = std::clamp(w, 0.5, 24.0);
}

void CanvasWidget::setEraserRadius(double r) {
    m_eraserRadius = std::clamp(r, 1.0, 48.0);
    if (m_hoverVisible) {
        update();
    }
}

void CanvasWidget::setZoom(double z) {
    const ViewportAnchor anchor = m_pendingScrollAnchor.valid ? m_pendingScrollAnchor : captureViewportAnchor();
    m_preFitAnchor.valid = false;
    m_suppressScrollSync = true;
    if (m_zoomMode != ZoomMode::Manual) {
        m_zoomMode = ZoomMode::Manual;
        emit zoomModeChanged(m_zoomMode);
    }
    const double clamped = std::clamp(z, 0.35, 4.00);
    if (std::abs(clamped - m_zoom) < 1e-4) {
        m_suppressScrollSync = false;
        return;
    }
    m_zoom = clamped;
    m_pageCache.clear();
    m_scaledImageCache.clear();
    updateLayout();
    restoreViewportAnchor(anchor);
    if (m_inlineEditor) {
        refreshInlineEditorStyle();
        updateInlineEditorGeometry();
    }
    m_suppressScrollSync = false;
    update();
    emit zoomChanged(m_zoom);
}

void CanvasWidget::setZoomMode(ZoomMode mode, QSize viewportSize) {
    if (viewportSize.isValid() && viewportSize.width() > 64 && viewportSize.height() > 64) {
        m_lastViewportSize = viewportSize;
    }
    if (m_zoomMode != mode && m_notebook && !m_notebook->pages.isEmpty()) {
        const ViewportAnchor curAnchor = captureViewportAnchor();
        ViewportAnchor targetAnchor = curAnchor;
        if (mode == ZoomMode::FitPage) {
            if (curAnchor.valid) {
                m_preFitAnchor = curAnchor;
                m_preFitAnchor.centerWholePage = false;
            }
            targetAnchor.valid = true;
            targetAnchor.pageIdx = curAnchor.valid
                                       ? curAnchor.pageIdx
                                       : std::clamp(m_currentPage, 0, static_cast<int>(m_notebook->pages.size()) - 1);
            targetAnchor.centerWholePage = true;
            targetAnchor.pageX = m_notebook->pages[targetAnchor.pageIdx].width * 0.5;
            targetAnchor.pageY = m_notebook->pages[targetAnchor.pageIdx].height * 0.5;
        } else if (m_zoomMode == ZoomMode::FitPage && m_preFitAnchor.valid &&
                   (!curAnchor.valid || m_preFitAnchor.pageIdx == curAnchor.pageIdx)) {
            targetAnchor = m_preFitAnchor;
            targetAnchor.centerWholePage = false;
            m_preFitAnchor.valid = false;
        } else {
            m_preFitAnchor.valid = false;
        }
        m_pendingScrollAnchor = targetAnchor;
    }
    if (m_zoomMode != mode) {
        m_suppressScrollSync = true;
        m_zoomMode = mode;
        emit zoomModeChanged(m_zoomMode);
        m_suppressScrollSync = false;
    }
    if (mode != ZoomMode::Manual) {
        applyFitToViewport(m_lastViewportSize);
    }
}

void CanvasWidget::applyFitToViewport(QSize viewportSize) {
    if (viewportSize.isValid() && viewportSize.width() >= 120 && viewportSize.height() >= 120) {
        m_lastViewportSize = viewportSize;
    }
    if (m_zoomMode == ZoomMode::Manual || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    if (m_lastViewportSize.width() < 120 || m_lastViewportSize.height() < 120) {
        return;
    }

    const ViewportAnchor anchor = m_pendingScrollAnchor.valid ? m_pendingScrollAnchor : captureViewportAnchor();
    m_suppressScrollSync = true;

    const int pgIdx = std::clamp(anchor.valid ? anchor.pageIdx : m_currentPage,
                                 0, static_cast<int>(m_notebook->pages.size()) - 1);
    const Page& pg = m_notebook->pages[pgIdx];
    const double pad = (m_zoomMode == ZoomMode::FitPage) ? 10.0 : 14.0;
    const double leftPad = m_showRulers ? std::max(pad, kRulerSizePx + 6.0) : pad;
    const double topPad = m_showRulers ? std::max(pad, kRulerSizePx + 6.0) : pad;
    const double availW = std::max(80.0, static_cast<double>(m_lastViewportSize.width()) - (leftPad + pad) - 2.0);
    const double availH = std::max(80.0, static_cast<double>(m_lastViewportSize.height()) - (topPad + pad) - 2.0);

    double fitZoom = availW / std::max(1.0, pg.width);
    if (m_zoomMode == ZoomMode::FitPage) {
        fitZoom = std::min(fitZoom, availH / std::max(1.0, pg.height));
    }
    fitZoom = std::clamp(fitZoom, 0.35, 4.00);

    const bool changed = std::abs(fitZoom - m_zoom) >= 1e-3;
    if (changed) {
        m_zoom = fitZoom;
        m_pageCache.clear();
    m_scaledImageCache.clear();
    }
    updateLayout();
    restoreViewportAnchor(anchor);
    if (m_inlineEditor) {
        refreshInlineEditorStyle();
        updateInlineEditorGeometry();
    }
    m_suppressScrollSync = false;
    update();
    if (changed) {
        emit zoomChanged(m_zoom);
    }
}

void CanvasWidget::refreshAllPages() {
    m_pageCache.clear();
    m_scaledImageCache.clear();
    if (m_zoomMode != ZoomMode::Manual && m_lastViewportSize.width() >= 120) {
        applyFitToViewport(m_lastViewportSize);
    } else {
        updateLayout();
        update();
    }
    emit pageCountChanged();
}

void CanvasWidget::invalidatePageCache(int pageIndex) {
    m_pageCache.remove(pageIndex);
    if (pageIndex == m_selectionPage || pageIndex < 0) {
        m_selBoxDirty = true;
    }
}

void CanvasWidget::invalidatePdfCache(const QString& pdfPath) {
    if (pdfPath.isEmpty()) {
        m_pdfDocs.clear();
        m_pdfImageCache.clear();
        return;
    }
    m_pdfDocs.remove(pdfPath);
    const QString prefix = pdfPath + QLatin1Char('#');
    for (auto it = m_pdfImageCache.begin(); it != m_pdfImageCache.end(); ) {
        if (it.key().startsWith(prefix)) {
            it = m_pdfImageCache.erase(it);
        } else {
            ++it;
        }
    }
}

bool CanvasWidget::moveSelectionToPage(int dstPage, const QPointF& rawDelta) {
    if (!m_notebook || !hasSelection()) {
        return false;
    }
    const int srcPage = m_selectionPage;
    const int n = m_notebook->pages.size();
    if (srcPage < 0 || srcPage >= n || dstPage < 0 || dstPage >= n || srcPage == dstPage) {
        return false;
    }
    Page& src = m_notebook->pages[srcPage];
    Page& dst = m_notebook->pages[dstPage];
    const Page srcBefore = src;
    const Page dstBefore = dst;

    QPointF delta = rawDelta;
    const QRectF origBox = selectionBounds(srcPage);
    if (!origBox.isNull()) {
        const QRectF moved = origBox.translated(delta);
        const double minX = leftMarginPt();
        if (moved.width() + minX + 4.0 <= dst.width) {
            if (moved.left() < minX) delta.rx() += (minX - moved.left());
            else if (moved.right() > dst.width - 4.0) delta.rx() -= (moved.right() - (dst.width - 4.0));
        }
        const QRectF moved2 = origBox.translated(delta);
        if (moved2.height() + 8.0 <= dst.height) {
            if (moved2.top() < 4.0) delta.ry() += (4.0 - moved2.top());
            else if (moved2.bottom() > dst.height - 4.0) delta.ry() -= (moved2.bottom() - (dst.height - 4.0));
        }
    }

    for (int i = src.strokes.size() - 1; i >= 0; --i) {
        if (m_selectedStrokeIds.contains(src.strokes[i].id)) {
            Stroke s = src.strokes.takeAt(i);
            for (auto& pt : s.points) {
                pt.x += delta.x();
                pt.y += delta.y();
            }
            dst.strokes.push_back(std::move(s));
        }
    }
    for (int i = src.wordHighlights.size() - 1; i >= 0; --i) {
        if (m_selectedWordHighlightIds.contains(src.wordHighlights[i].id)) {
            WordHighlight wh = src.wordHighlights.takeAt(i);
            wh.pos += delta;
            dst.wordHighlights.push_back(std::move(wh));
        }
    }
    for (int i = src.texts.size() - 1; i >= 0; --i) {
        if (m_selectedTextIds.contains(src.texts[i].id)) {
            TextItem t = src.texts.takeAt(i);
            t.pos += delta;
            dst.texts.push_back(std::move(t));
        }
    }
    for (int i = src.maths.size() - 1; i >= 0; --i) {
        if (m_selectedMathIds.contains(src.maths[i].id)) {
            MathItem m = src.maths.takeAt(i);
            m.pos += delta;
            dst.maths.push_back(std::move(m));
        }
    }
    for (int i = src.images.size() - 1; i >= 0; --i) {
        if (m_selectedImageIds.contains(src.images[i].id)) {
            ImageItem im = src.images.takeAt(i);
            im.rect.translate(delta);
            dst.images.push_back(std::move(im));
        }
    }
    for (int i = src.planes.size() - 1; i >= 0; --i) {
        if (m_selectedPlaneIds.contains(src.planes[i].id)) {
            PlaneItem pl = src.planes.takeAt(i);
            pl.originPage += delta;
            dst.planes.push_back(std::move(pl));
        }
    }
    for (int i = src.tables.size() - 1; i >= 0; --i) {
        if (m_selectedTableIds.contains(src.tables[i].id)) {
            TableItem tbl = src.tables.takeAt(i);
            tbl.pos += delta;
            dst.tables.push_back(std::move(tbl));
        }
    }

    m_selectionPage = dstPage;
    m_selBoxDirty = true;
    m_currentPage = dstPage;
    emit currentPageChanged(dstPage);
    invalidatePageCache(srcPage);
    invalidatePageCache(dstPage);
    undoStack()->push(new TwoPageSnapshotCommand(
        this, srcPage, srcBefore, src, dstPage, dstBefore, dst,
        QStringLiteral("Mover selección entre páginas")));
    update();
    emit documentModified();
    emit statusMessage(QStringLiteral("Elemento movido a la página %1.").arg(dstPage + 1));
    return true;
}

void CanvasWidget::updateLayout() {
    m_layouts.clear();
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        setMinimumSize(400, 400);
        return;
    }
    double maxWidth = 0.0;
    for (const auto& pg : m_notebook->pages) {
        maxWidth = std::max(maxWidth, pg.width * m_zoom);
    }
    const double margin = (m_zoomMode == ZoomMode::Manual) ? kOuterMarginPx : 10.0;
    const double leftPad = m_showRulers ? std::max(margin, kRulerSizePx + 6.0) : margin;
    const double topPad = m_showRulers ? std::max(margin, kRulerSizePx + 6.0) : margin;
    const int availW = m_lastViewportSize.width() > 64
                           ? m_lastViewportSize.width()
                           : (parentWidget() ? parentWidget()->width() : width());
    const double totalW = std::max<double>(availW, maxWidth + leftPad + margin);

    double y = topPad;
    if (m_zoomMode == ZoomMode::FitPage && m_notebook->pages.size() == 1 && m_lastViewportSize.height() > 64) {
        const double ph = m_notebook->pages[0].height * m_zoom;
        y = std::max(topPad, topPad + 0.5 * (static_cast<double>(m_lastViewportSize.height()) - topPad - margin - ph));
    }
    for (int i = 0; i < m_notebook->pages.size(); ++i) {
        const auto& pg = m_notebook->pages[i];
        const double pw = pg.width * m_zoom;
        const double ph = pg.height * m_zoom;
        const double x = std::max(leftPad, 0.5 * (totalW - pw));
        m_layouts.push_back({QRectF(x, y, pw, ph)});
        y += ph;
        if (i + 1 < m_notebook->pages.size()) {
            y += kPageGapPx;
        }
    }
    double totalH = y + margin;
    if (m_zoomMode == ZoomMode::FitPage && m_notebook->pages.size() == 1 && m_lastViewportSize.height() > 64) {
        totalH = std::max<double>(m_lastViewportSize.height(), totalH);
    }
    setMinimumSize(static_cast<int>(std::floor(totalW)), static_cast<int>(std::floor(totalH)));
    resize(minimumSize());
}

void CanvasWidget::updateHoverCursor(const QPointF& widgetPos, bool isEraser) {
    const bool showRing = isEraser || (m_tool == ToolKind::Eraser);
    const QRectF oldDirty = m_hoverVisible
                                ? QRectF(m_hoverWidgetPos.x() - m_eraserRadius * m_zoom - 6.0,
                                         m_hoverWidgetPos.y() - m_eraserRadius * m_zoom - 6.0,
                                         (m_eraserRadius * m_zoom + 6.0) * 2.0,
                                         (m_eraserRadius * m_zoom + 6.0) * 2.0)
                                : QRectF();
    m_hoverWidgetPos = widgetPos;
    m_hoverEraser = isEraser;
    m_hoverVisible = true;
    if (showRing) {
        const QRectF newDirty(widgetPos.x() - m_eraserRadius * m_zoom - 6.0,
                              widgetPos.y() - m_eraserRadius * m_zoom - 6.0,
                              (m_eraserRadius * m_zoom + 6.0) * 2.0,
                              (m_eraserRadius * m_zoom + 6.0) * 2.0);
        update(oldDirty.united(newDirty).toAlignedRect());
    } else if (m_showRulers && !m_drawing) {
        const QRect vp = viewportBoundsInWidget();
        update(QRect(vp.left(), vp.top(), vp.width(), static_cast<int>(kRulerSizePx) + 2));
        update(QRect(vp.left(), vp.top(), static_cast<int>(kRulerSizePx) + 2, vp.height()));
        const bool inTopRuler = (widgetPos.y() >= vp.top() && widgetPos.y() <= vp.top() + kRulerSizePx &&
                                 widgetPos.x() > vp.left() + kRulerSizePx);
        const bool inLeftRuler = (widgetPos.x() >= vp.left() && widgetPos.x() <= vp.left() + kRulerSizePx &&
                                  widgetPos.y() > vp.top() + kRulerSizePx);
        if (!m_draggingGuide && inTopRuler) {
            setCursor(Qt::SizeVerCursor);
        } else if (!m_draggingGuide && inLeftRuler) {
            setCursor(Qt::SizeHorCursor);
        } else if (!m_builderOverlayActive && m_guidesVisible &&
                   (m_tool == ToolKind::Lasso || m_tool == ToolKind::Hand) && !m_draggingGuide) {
            const int gi = hitTestGuide(widgetPos);
            if (gi >= 0) {
                setCursor(m_guides[gi].orientation == Qt::Horizontal ? Qt::SizeVerCursor : Qt::SizeHorCursor);
            } else {
                setCursor(m_tool == ToolKind::Hand ? Qt::OpenHandCursor : Qt::CrossCursor);
            }
        }
    }
    if (m_tool == ToolKind::Lasso && !m_drawing && !m_draggingGuide &&
        m_selectionPage >= 0 && m_selectionPage < m_layouts.size() && hasSelection()) {
        const QRectF sbox = cachedSelectionBounds(m_selectionPage);
        if (!sbox.isEmpty()) {
            const QPointF pPos = widgetToPage(m_selectionPage, widgetPos);
            const double hitR = std::clamp(9.0 / std::max(0.35, m_zoom), 4.0, std::min(sbox.width(), sbox.height()) * 0.28);
            const std::array<QPointF, 4> corners = {sbox.bottomRight(), sbox.bottomLeft(), sbox.topRight(), sbox.topLeft()};
            int hoverCorner = -1;
            for (int c = 0; c < 4; ++c) {
                if (QRectF(corners[c].x() - hitR, corners[c].y() - hitR, hitR * 2.0, hitR * 2.0).contains(pPos)) {
                    hoverCorner = c;
                    break;
                }
            }
            if (hoverCorner == 0 || hoverCorner == 3) {
                setCursor(Qt::SizeFDiagCursor);
            } else if (hoverCorner == 1 || hoverCorner == 2) {
                setCursor(Qt::SizeBDiagCursor);
            } else if (sbox.contains(pPos)) {
                setCursor(Qt::SizeAllCursor);
            } else {
                setCursor(Qt::CrossCursor);
            }
        }
    }
}

void CanvasWidget::leaveEvent(QEvent* event) {
    if (m_hoverVisible) {
        m_hoverVisible = false;
        m_hoverEraser = false;
        update();
    }
    QWidget::leaveEvent(event);
}

void CanvasWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
}

QRectF CanvasWidget::pageRectWidget(int idx) const {
    if (idx < 0 || idx >= m_layouts.size()) {
        return {};
    }
    return m_layouts[idx].rect;
}

QPointF CanvasWidget::widgetToPage(int pageIdx, const QPointF& widgetPos) const {
    const QRectF r = pageRectWidget(pageIdx);
    return {(widgetPos.x() - r.left()) / m_zoom, (widgetPos.y() - r.top()) / m_zoom};
}

QPointF CanvasWidget::pageToWidget(int pageIdx, const QPointF& pagePos) const {
    const QRectF r = pageRectWidget(pageIdx);
    return {r.left() + pagePos.x() * m_zoom, r.top() + pagePos.y() * m_zoom};
}

int CanvasWidget::hitTestPage(const QPointF& widgetPos) const {
    for (int i = 0; i < m_layouts.size(); ++i) {
        if (m_layouts[i].rect.adjusted(-16, -12, 16, 12).contains(widgetPos)) {
            return i;
        }
    }
    return -1;
}

void CanvasWidget::jumpToPage(int pageIndex) {
    if (!m_notebook || pageIndex < 0 || pageIndex >= m_layouts.size()) {
        return;
    }
    m_preFitAnchor.valid = false;
    m_pendingScrollAnchor.valid = false;
    m_currentPage = pageIndex;
    emit currentPageChanged(pageIndex);
    if (QScrollArea* sa = findParentScrollArea()) {
        const QRectF& r = m_layouts[pageIndex].rect;
        const double vpH = sa->viewport() ? sa->viewport()->height() : height();
        const double margin = (m_zoomMode == ZoomMode::Manual) ? kOuterMarginPx : 10.0;
        const double topReserve = m_showRulers ? std::max(margin, kRulerSizePx + 6.0) : 16.0;
        int targetY = static_cast<int>(std::round(r.top() - topReserve));
        if (m_zoomMode == ZoomMode::FitPage && r.height() + topReserve + margin <= vpH) {
            targetY = static_cast<int>(std::round(r.center().y() - vpH * 0.5 - (topReserve - margin) * 0.5));
        }
        sa->verticalScrollBar()->setValue(std::max(0, targetY));
    }
}

void CanvasWidget::jumpToPagePoint(int pageIndex, const QPointF& pagePos, bool highlight) {
    if (!m_notebook || pageIndex < 0 || pageIndex >= m_layouts.size()) {
        return;
    }
    m_preFitAnchor.valid = false;
    m_pendingScrollAnchor.valid = false;
    m_currentPage = pageIndex;
    emit currentPageChanged(pageIndex);

    if (QScrollArea* sa = findParentScrollArea()) {
        const double vpH = sa->viewport() ? sa->viewport()->height() : height();
        const double vpW = sa->viewport() ? sa->viewport()->width() : width();
        const double topReserve = m_showRulers ? std::max(14.0, kRulerSizePx + 8.0) : 16.0;
        const double leftReserve = m_showRulers ? std::max(14.0, kRulerSizePx + 8.0) : 16.0;
        const QPointF wPt = pageToWidget(pageIndex, pagePos);
        const int targetY = std::clamp(
            static_cast<int>(std::round(wPt.y() - topReserve - vpH * 0.24)),
            0, sa->verticalScrollBar()->maximum());
        const int targetX = std::clamp(
            static_cast<int>(std::round(wPt.x() - leftReserve - vpW * 0.35)),
            0, sa->horizontalScrollBar()->maximum());
        sa->verticalScrollBar()->setValue(targetY);
        sa->horizontalScrollBar()->setValue(targetX);
    }
    if (highlight) {
        m_searchFlashPage = pageIndex;
        m_searchFlashPagePos = pagePos;
        m_searchFlashTimer.start();
    }
    update();
}

void CanvasWidget::scrollToNotebookEnd() {
    if (!m_notebook || m_notebook->pages.isEmpty() || m_layouts.isEmpty()) {
        return;
    }
    const int lastIdx = static_cast<int>(m_notebook->pages.size()) - 1;
    const Page& pg = m_notebook->pages[lastIdx];

    double bottomY = 0.0;
    for (const auto& s : pg.strokes) {
        if (!s.points.isEmpty()) bottomY = std::max(bottomY, s.boundingBox().bottom());
    }
    for (const auto& t : pg.texts) {
        bottomY = std::max(bottomY, t.pos.y() + t.fontSize * 1.4);
    }
    for (const auto& m : pg.maths) {
        bottomY = std::max(bottomY, MathLayout::bounds(m).bottom());
    }
    for (const auto& im : pg.images) {
        bottomY = std::max(bottomY, im.rect.bottom());
    }
    for (const auto& pl : pg.planes) {
        bottomY = std::max(bottomY, PlaneRenderer::bounds(pl).bottom());
    }
    for (const auto& tbl : pg.tables) {
        bottomY = std::max(bottomY, TableRenderer::bounds(tbl, pg.width).bottom());
    }
    for (const auto& wh : pg.wordHighlights) {
        bottomY = std::max(bottomY, wh.pos.y() + wh.fontSize * 1.3);
    }

    m_preFitAnchor.valid = false;
    m_pendingScrollAnchor.valid = false;
    m_currentPage = lastIdx;
    emit currentPageChanged(lastIdx);

    if (QScrollArea* sa = findParentScrollArea()) {
        const QRectF& r = m_layouts[lastIdx].rect;
        const double vpH = sa->viewport() ? sa->viewport()->height() : height();
        const double margin = (m_zoomMode == ZoomMode::Manual) ? kOuterMarginPx : 10.0;
        const double topReserve = m_showRulers ? std::max(margin, kRulerSizePx + 6.0) : 16.0;
        if (bottomY <= 1.0) {
            const int targetY = std::max(0, static_cast<int>(std::round(r.top() - topReserve)));
            sa->verticalScrollBar()->setValue(std::min(targetY, sa->verticalScrollBar()->maximum()));
        } else {
            const double endWidgetY = r.top() + std::min(bottomY, pg.height) * m_zoom;
            // Place bottommost content ~55% down the viewport so user immediately has blank room below to write.
            const int targetY = static_cast<int>(std::round(endWidgetY - vpH * 0.55));
            const int pageTopMin = static_cast<int>(std::round(r.top() - topReserve));
            sa->verticalScrollBar()->setValue(
                std::clamp(std::max(pageTopMin, targetY), 0, sa->verticalScrollBar()->maximum()));
        }
        sa->horizontalScrollBar()->setValue(0);
    }
    update();
}

int CanvasWidget::visibleCenterPage() const {
    const QRect vis = viewportBoundsInWidget();
    const double cy = vis.center().y();
    int best = m_currentPage;
    double bestDist = 1e18;
    for (int i = 0; i < m_layouts.size(); ++i) {
        const QRectF& r = m_layouts[i].rect;
        const double d = (cy < r.top()) ? (r.top() - cy)
                                        : (cy > r.bottom() ? (cy - r.bottom()) : 0.0);
        if (d < bestDist) {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

void CanvasWidget::syncCurrentPageToViewport() {
    if (m_suppressScrollSync) {
        return;
    }
    const int visPage = visibleCenterPage();
    if (visPage != m_currentPage && visPage >= 0) {
        m_currentPage = visPage;
        if (m_preFitAnchor.valid && visPage != m_preFitAnchor.pageIdx) {
            m_preFitAnchor.valid = false;
        }
        emit currentPageChanged(m_currentPage);
    }
}

QScrollArea* CanvasWidget::findParentScrollArea() const {
    QWidget* p = parentWidget();
    while (p) {
        if (auto* sa = qobject_cast<QScrollArea*>(p)) {
            return sa;
        }
        p = p->parentWidget();
    }
    return nullptr;
}

CanvasWidget::ViewportAnchor CanvasWidget::captureViewportAnchor() const {
    ViewportAnchor a;
    if (!m_notebook || m_notebook->pages.isEmpty() || m_layouts.isEmpty()) {
        return a;
    }
    QScrollArea* sa = findParentScrollArea();
    const double vpLeft = sa ? sa->horizontalScrollBar()->value() : 0.0;
    const double vpTop = sa ? sa->verticalScrollBar()->value() : 0.0;
    const double vpW = (sa && sa->viewport()) ? sa->viewport()->width() : width();
    const double vpH = (sa && sa->viewport()) ? sa->viewport()->height() : height();
    const double vpCenterX = vpLeft + vpW * 0.5;
    const double vpCenterY = vpTop + vpH * 0.5;

    int pgIdx = std::clamp(m_currentPage, 0, static_cast<int>(m_layouts.size()) - 1);
    if (sa) {
        double bestDist = 1e18;
        for (int i = 0; i < m_layouts.size(); ++i) {
            const QRectF& r = m_layouts[i].rect;
            const double dy = (vpCenterY < r.top()) ? (r.top() - vpCenterY)
                                                    : (vpCenterY > r.bottom() ? (vpCenterY - r.bottom()) : 0.0);
            if (dy < bestDist) {
                bestDist = dy;
                pgIdx = i;
            }
        }
    }
    const Page& pg = m_notebook->pages[pgIdx];
    const QRectF& r = m_layouts[pgIdx].rect;
    a.valid = true;
    a.pageIdx = pgIdx;
    a.pageX = std::clamp((vpCenterX - r.left()) / std::max(0.1, m_zoom), 0.0, pg.width);
    a.pageY = std::clamp((vpCenterY - r.top()) / std::max(0.1, m_zoom), 0.0, pg.height);
    return a;
}

void CanvasWidget::restoreViewportAnchor(const ViewportAnchor& anchor, bool allowDefer) {
    if (!anchor.valid || !m_notebook || anchor.pageIdx < 0 || anchor.pageIdx >= m_layouts.size()) {
        return;
    }
    QScrollArea* sa = findParentScrollArea();
    if (!sa || !sa->viewport()) {
        return;
    }
    const QRectF& r = m_layouts[anchor.pageIdx].rect;
    const double vpW = std::max(1, sa->viewport()->width());
    const double vpH = std::max(1, sa->viewport()->height());

    int targetY = 0;
    if (anchor.centerWholePage) {
        const double margin = (m_zoomMode == ZoomMode::Manual) ? kOuterMarginPx : 10.0;
        const double topReserve = m_showRulers ? std::max(margin, kRulerSizePx + 6.0) : 16.0;
        if (r.height() + topReserve + margin <= vpH) {
            targetY = static_cast<int>(std::round(r.center().y() - vpH * 0.5 - (topReserve - margin) * 0.5));
        } else {
            targetY = static_cast<int>(std::round(r.top() - topReserve));
        }
    } else {
        targetY = static_cast<int>(std::round(r.top() + anchor.pageY * m_zoom - vpH * 0.5));
    }
    const int targetX = static_cast<int>(std::round(r.left() + anchor.pageX * m_zoom - vpW * 0.5));

    sa->verticalScrollBar()->setValue(std::clamp(targetY, sa->verticalScrollBar()->minimum(), sa->verticalScrollBar()->maximum()));
    sa->horizontalScrollBar()->setValue(std::clamp(targetX, sa->horizontalScrollBar()->minimum(), sa->horizontalScrollBar()->maximum()));
    if (anchor.pageIdx != m_currentPage) {
        m_currentPage = anchor.pageIdx;
        emit currentPageChanged(m_currentPage);
    }

    const bool yNeedsDeferred = allowDefer && (targetY > 0) &&
                                (std::abs(sa->verticalScrollBar()->value() - targetY) > 2);
    if (yNeedsDeferred) {
        m_pendingScrollAnchor = anchor;
        QPointer<CanvasWidget> self(this);
        QTimer::singleShot(0, this, [self]() {
            if (!self || !self->m_pendingScrollAnchor.valid) {
                return;
            }
            const ViewportAnchor pending = self->m_pendingScrollAnchor;
            self->m_pendingScrollAnchor.valid = false;
            self->m_suppressScrollSync = true;
            self->restoreViewportAnchor(pending, false);
            self->m_suppressScrollSync = false;
        });
    } else {
        m_pendingScrollAnchor.valid = false;
    }
}

static bool isEffectivelyBlankPdfImage(const QImage& img) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) {
        return true;
    }
    const int stepX = std::max(1, img.width() / 32);
    const int stepY = std::max(1, img.height() / 32);
    const bool direct32 = (img.format() == QImage::Format_RGB32 ||
                           img.format() == QImage::Format_ARGB32 ||
                           img.format() == QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); y += stepY) {
        if (direct32) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); x += stepX) {
                const QRgb px = row[x];
                if (qAlpha(px) >= 16 && (qRed(px) < 245 || qGreen(px) < 245 || qBlue(px) < 245)) {
                    return false;
                }
            }
        } else {
            for (int x = 0; x < img.width(); x += stepX) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() >= 16 && (c.red() < 245 || c.green() < 245 || c.blue() < 245)) {
                    return false;
                }
            }
        }
    }
    return true;
}

static QImage flattenPdfImageOpaque(const QImage& src) {
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        return {};
    }
    if (src.format() == QImage::Format_RGB32) {
        return src.copy();
    }
    QImage out(src.size(), QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter p(&out);
    p.drawImage(QPoint(0, 0), src);
    p.end();
    return out;
}

QImage CanvasWidget::getPdfBackgroundImage(const QString& path, int pageIdx, double scale) {
    if (path.isEmpty() || pageIdx < 0) {
        return {};
    }
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.size() <= 0) {
        return {};
    }
    const qint64 mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    const qint64 fsize = fi.size();
    const double dpi = std::clamp(72.0 * scale, 72.0, 220.0);
    const QString key = QStringLiteral("%1#%2@%3:%4:%5")
                            .arg(path)
                            .arg(pageIdx)
                            .arg(static_cast<int>(std::round(dpi)))
                            .arg(mtimeMs)
                            .arg(fsize);
    if (m_pdfImageCache.contains(key)) {
        return m_pdfImageCache.value(key);
    }

    auto entry = m_pdfDocs.value(path);
    if (!entry.doc || entry.mtimeMs != mtimeMs || entry.fileSize != fsize) {
        invalidatePdfCache(path);
        auto loaded = Poppler::Document::load(path);
        if (!loaded || loaded->isLocked()) {
            return {};
        }
        entry.doc.reset(loaded.release());
        entry.doc->setRenderHint(Poppler::Document::Antialiasing);
        entry.doc->setRenderHint(Poppler::Document::TextAntialiasing);
        entry.mtimeMs = mtimeMs;
        entry.fileSize = fsize;
        m_pdfDocs.insert(path, entry);
    }
    if (pageIdx >= entry.doc->numPages()) {
        return {};
    }
    auto p = entry.doc->page(pageIdx);
    if (!p) {
        return {};
    }
    QImage img = flattenPdfImageOpaque(p->renderToImage(dpi, dpi));
    if (img.isNull() || img.size().isEmpty()) {
        return {};
    }
    if (!isEffectivelyBlankPdfImage(img)) {
        if (m_pdfImageCache.size() > 24) {
            m_pdfImageCache.clear();
        }
        m_pdfImageCache.insert(key, img);
    }
    return img;
}

void CanvasWidget::renderBackground(QPainter& p, const Page& pg, const QRectF& targetRect, bool preferFallback) {
    p.fillRect(targetRect, Qt::white);
    const double zoomScale = std::max(0.05, targetRect.width() / std::max(1.0, pg.width));

    const bool hasFallback = !pg.pdfFallbackImage.isNull();
    const bool fallbackHasContent = hasFallback && !isEffectivelyBlankPdfImage(pg.pdfFallbackImage);

    // Thumbnails / compact previews: draw the embedded crisp fallback directly (instant & immune to Poppler issues).
    if (preferFallback && fallbackHasContent) {
        p.drawImage(targetRect, flattenPdfImageOpaque(pg.pdfFallbackImage));
        return;
    }

    if (!pg.pdfSourcePath.isEmpty() && pg.pdfPageIndex >= 0) {
        const QImage img = getPdfBackgroundImage(pg.pdfSourcePath, pg.pdfPageIndex, zoomScale * devicePixelRatioF());
        if (!img.isNull() && (!fallbackHasContent || !isEffectivelyBlankPdfImage(img))) {
            p.drawImage(targetRect, img);
            return;
        }
    }
    if (hasFallback) {
        p.drawImage(targetRect, flattenPdfImageOpaque(pg.pdfFallbackImage));
        return;
    }

    p.save();
    p.translate(targetRect.topLeft());
    p.scale(zoomScale, zoomScale);

    const double step = std::max(8.0, pg.gridSize);
    const QRectF vis = p.hasClipping() ? p.clipBoundingRect().adjusted(-2.0, -2.0, 2.0, 2.0)
                                       : QRectF(0.0, 0.0, pg.width, pg.height);
    const double xStart = std::max(0.0, vis.left());
    const double xEnd = std::min(pg.width, vis.right());
    const double yStart = std::max(0.0, vis.top());
    const double yEnd = std::min(pg.height, vis.bottom());

    if (pg.background == BackgroundKind::Grid) {
        p.setPen(QPen(QColor(214, 228, 245), 0.70 / std::max(0.75, zoomScale)));
        const double gx0 = std::max(step, std::ceil(xStart / step) * step);
        for (double x = gx0; x <= xEnd; x += step) {
            p.drawLine(QPointF(x, yStart), QPointF(x, yEnd));
        }
        const double gy0 = std::max(step, std::ceil(yStart / step) * step);
        for (double y = gy0; y <= yEnd; y += step) {
            p.drawLine(QPointF(xStart, y), QPointF(xEnd, y));
        }
        if (step * 3.0 >= xStart && step * 3.0 <= xEnd) {
            p.setPen(QPen(QColor(242, 168, 178), 0.85 / std::max(0.75, zoomScale)));
            p.drawLine(QPointF(step * 3.0, yStart), QPointF(step * 3.0, yEnd));
        }
    } else if (pg.background == BackgroundKind::Ruled) {
        p.setPen(QPen(QColor(208, 224, 244), 0.75 / std::max(0.75, zoomScale)));
        const double gy0 = std::max(step * 2.0, std::ceil(yStart / step) * step);
        for (double y = gy0; y <= yEnd; y += step) {
            p.drawLine(QPointF(xStart, y), QPointF(xEnd, y));
        }
        if (step * 3.0 >= xStart && step * 3.0 <= xEnd) {
            p.setPen(QPen(QColor(242, 168, 178), 0.85 / std::max(0.75, zoomScale)));
            p.drawLine(QPointF(step * 3.0, yStart), QPointF(step * 3.0, yEnd));
        }
    } else if (pg.background == BackgroundKind::Isometric) {
        p.setPen(QPen(QColor(214, 226, 240), 0.65 / std::max(0.75, zoomScale)));
        const double dx = step * std::cos(3.14159265358979323846 / 6.0);
        const double dy = step * std::sin(3.14159265358979323846 / 6.0);
        const double spanY = pg.width * (dy / dx);
        const double ix0 = std::max(dx, std::ceil(xStart / dx) * dx);
        for (double x = ix0; x <= xEnd; x += dx) {
            p.drawLine(QPointF(x, yStart), QPointF(x, yEnd));
        }
        for (double y = -spanY; y <= pg.height + spanY; y += step) {
            const double maxLineY = std::max({y, y + spanY});
            const double minLineY = std::min({y, y - spanY});
            if (maxLineY >= yStart && y - spanY <= yEnd) {
                p.drawLine(QPointF(0, y), QPointF(pg.width, y + spanY));
            }
            if (y >= yStart && minLineY <= yEnd) {
                p.drawLine(QPointF(0, y), QPointF(pg.width, y - spanY));
            }
        }
    }
    p.restore();
}

void CanvasWidget::renderStroke(QPainter& p, const Stroke& s) const {
    if (s.points.isEmpty()) {
        return;
    }
    struct PainterGuard {
        QPainter& p;
        explicit PainterGuard(QPainter& p) : p(p) { p.save(); }
        ~PainterGuard() { p.restore(); }
    } painterGuard(p);

    if (s.isHighlightRect && s.points.size() >= 4) {
        QColor hc = s.color;
        hc.setAlpha(115);
        QPainterPath fillPath;
        fillPath.moveTo(s.points[0].x, s.points[0].y);
        for (int i = 1; i < s.points.size(); ++i) {
            fillPath.lineTo(s.points[i].x, s.points[i].y);
        }
        fillPath.closeSubpath();
        p.fillPath(fillPath, hc);
        return;
    }

    if (s.isFillWhite && s.points.size() >= 4) {
        QPainterPath fillPath;
        fillPath.moveTo(s.points[0].x, s.points[0].y);
        for (int i = 1; i < s.points.size(); ++i) {
            fillPath.lineTo(s.points[i].x, s.points[i].y);
        }
        p.fillPath(fillPath, Qt::white);
    }

    QColor c = s.color;
    if (s.isHighlighter) {
        c.setAlpha(122);
    }
    QPen pen(c, s.baseWidth, s.isDashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

    if (s.points.size() == 1) {
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        const double r = std::max(0.65, s.baseWidth * 0.52 * (0.45 + 0.90 * s.points[0].pressure));
        p.drawEllipse(QPointF(s.points[0].x, s.points[0].y), r, r);
        return;
    }

    if (s.isShape || s.isHighlighter) {
        QPainterPath path;
        path.moveTo(s.points[0].x, s.points[0].y);
        for (int i = 1; i < s.points.size(); ++i) {
            path.lineTo(s.points[i].x, s.points[i].y);
        }
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        return;
    }

    p.setBrush(Qt::NoBrush);
    double minP = 1.0;
    double maxP = 0.0;
    for (const auto& pt : s.points) {
        minP = std::min(minP, static_cast<double>(pt.pressure));
        maxP = std::max(maxP, static_cast<double>(pt.pressure));
    }

    auto appendCurveSegment = [](QPainterPath& path, const QVector<StrokePoint>& pts, int i, bool startNew) {
        const auto& a = pts[i];
        const auto& b = pts[i + 1];
        if (i + 2 < pts.size()) {
            const auto& cPt = pts[i + 2];
            const QPointF p0 = (i == 0) ? QPointF(a.x, a.y) : QPointF(0.5 * (a.x + b.x), 0.5 * (a.y + b.y));
            const QPointF p1(b.x, b.y);
            const QPointF p2(0.5 * (b.x + cPt.x), 0.5 * (b.y + cPt.y));
            if (startNew) {
                path.moveTo(p0);
            }
            path.quadTo(p1, p2);
        } else if (i == 0) {
            if (startNew) {
                path.moveTo(a.x, a.y);
            }
            path.lineTo(b.x, b.y);
        } else {
            const auto& prev = pts[i - 1];
            const QPointF p0(0.5 * (prev.x + a.x), 0.5 * (prev.y + a.y));
            if (startNew) {
                path.moveTo(p0);
            }
            path.quadTo(QPointF(a.x, a.y), QPointF(b.x, b.y));
        }
    };

    if ((maxP - minP) < 0.08) {
        const double avgP = 0.5 * (minP + maxP);
        pen.setWidthF(std::max(0.45, s.baseWidth * (0.42 + 0.95 * avgP)));
        p.setPen(pen);
        QPainterPath fullPath;
        for (int i = 0; i + 1 < s.points.size(); ++i) {
            appendCurveSegment(fullPath, s.points, i, i == 0);
        }
        p.drawPath(fullPath);
        return;
    }

    QPainterPath batchPath;
    double batchW = -1.0;
    for (int i = 0; i + 1 < s.points.size(); ++i) {
        const auto& a = s.points[i];
        const auto& b = s.points[i + 1];
        const float avgP = 0.5f * (a.pressure + b.pressure);
        const double w = std::max(0.45, s.baseWidth * (0.42 + 0.95 * avgP));
        if (batchW < 0.0) {
            batchW = w;
            appendCurveSegment(batchPath, s.points, i, true);
        } else if (std::abs(w - batchW) <= 0.12) {
            appendCurveSegment(batchPath, s.points, i, false);
        } else {
            pen.setWidthF(batchW);
            p.setPen(pen);
            p.drawPath(batchPath);
            batchPath.clear();
            batchW = w;
            appendCurveSegment(batchPath, s.points, i, true);
        }
    }
    if (!batchPath.isEmpty() && batchW > 0.0) {
        pen.setWidthF(batchW);
        p.setPen(pen);
        p.drawPath(batchPath);
    }
}

void CanvasWidget::renderTextItem(QPainter& p, const TextItem& t, double pageWidth) const {
    const double maxW = std::max(40.0, pageWidth - t.pos.x() - 16.0);
    Beautifier::renderRichTextItem(p, t, makeFontAtPageScale(t.fontFamily, t.fontSize, p.device()), maxW);
}

QRectF CanvasWidget::textItemBounds(const TextItem& t, double pageWidth) const {
    const double maxW = std::max(40.0, pageWidth - t.pos.x() - 16.0);
    return Beautifier::richTextItemBounds(t, makeFontInPageCoords(t.fontFamily, t.fontSize), &dpi72ReferenceDevice(), maxW);
}

QColor CanvasWidget::effectiveHighlightColor() const {
    const double lum = 0.299 * m_color.red() + 0.587 * m_color.green() + 0.114 * m_color.blue();
    if (lum < 75.0) {
        return QColor(242, 193, 78);
    }
    return m_color;
}

void CanvasWidget::applyWordHighlight(int pageIdx, QPointF startPos, QPointF endPos) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const QRectF dragRect = QRectF(startPos, endPos).normalized().adjusted(-3.0, -3.0, 3.0, 3.0);
    const QColor hlColor = effectiveHighlightColor();
    QVector<WordHighlight> newWordHighlights;
    QVector<Stroke> newStrokeHighlights;

    for (const auto& t : pg.texts) {
        const QRectF tb = textItemBounds(t, pg.width);
        if (!tb.intersects(dragRect)) {
            continue;
        }
        const QFont f = makeFontInPageCoords(t.fontFamily, t.fontSize);
        const QFontMetricsF fm(f, &dpi72ReferenceDevice());
        const double maxW = std::max(40.0, pg.width - t.pos.x() - 16.0);
        const double lineSpacing = fm.lineSpacing();
        const double glyphTopOffset = std::max(0.0, fm.ascent() - fm.capHeight() * 1.12);
        const double glyphBotOffset = fm.ascent() + fm.descent() * 0.55;
        const QStringList paragraphs = t.text.split(QLatin1Char('\n'));
        double curY = t.pos.y();

        for (const QString& para : paragraphs) {
            if (para.isEmpty()) {
                curY += lineSpacing;
                continue;
            }
            QTextLayout layout(para, f, &dpi72ReferenceDevice());
            QTextOption opt;
            opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(opt);
            layout.beginLayout();
            while (true) {
                QTextLine line = layout.createLine();
                if (!line.isValid()) {
                    break;
                }
                line.setLineWidth(maxW);
                line.setPosition(QPointF(0.0, 0.0));
                const double lineTop = curY;
                curY += lineSpacing;

                const QRectF lineHitBox(t.pos.x(), lineTop, maxW, lineSpacing);
                if (!lineHitBox.intersects(dragRect)) {
                    continue;
                }
                const QString lineTxt = para.mid(line.textStart(), line.textLength());
                static const QRegularExpression wordRe(QStringLiteral("\\S+"));
                auto it = wordRe.globalMatch(lineTxt);
                while (it.hasNext()) {
                    const auto m = it.next();
                    const int sIdx = line.textStart() + m.capturedStart();
                    const int eIdx = sIdx + m.capturedLength();
                    const double wx0 = t.pos.x() + line.cursorToX(sIdx);
                    const double wx1 = t.pos.x() + line.cursorToX(eIdx);
                    const QRectF wRect(std::min(wx0, wx1), lineTop + glyphTopOffset,
                                       std::max(4.0, std::abs(wx1 - wx0)),
                                       std::max(8.0, glyphBotOffset - glyphTopOffset));
                    if (wRect.intersects(dragRect)) {
                        WordHighlight wh;
                        wh.id = nextItemId();
                        wh.pos = QPointF(std::min(wx0, wx1), lineTop);
                        wh.text = m.captured(0);
                        wh.fontFamily = t.fontFamily;
                        wh.fontSize = t.fontSize;
                        wh.color = hlColor;
                        wh.thickness = std::clamp(t.fontSize * 0.44, 6.0, 14.0);
                        newWordHighlights.push_back(std::move(wh));
                    }
                }
            }
            layout.endLayout();
        }
    }

    Page before = pg;
    bool tableHighlighted = false;
    for (auto& tbl : pg.tables) {
        if (TableRenderer::applyWordHighlightToTable(tbl, pg.width, dragRect, hlColor)) {
            tableHighlighted = true;
        }
    }

    if (newWordHighlights.isEmpty() && !tableHighlighted) {
        // Highlight handwritten strokes along each stroke's actual contour (never a solid block).
        for (const auto& s : pg.strokes) {
            if (s.layer == 0 || s.isHighlighter || s.points.isEmpty()) {
                continue;
            }
            if (!s.boundingBox().intersects(dragRect)) {
                continue;
            }
            bool hit = false;
            for (const auto& pt : s.points) {
                if (dragRect.contains(pt.x, pt.y)) {
                    hit = true;
                    break;
                }
            }
            if (!hit) {
                hit = strokeHitsPoint(s, dragRect.center(), std::max(dragRect.width(), dragRect.height()) * 0.5);
            }
            if (!hit) {
                continue;
            }
            Stroke contourHl;
            contourHl.id = nextItemId();
            contourHl.color = hlColor;
            contourHl.baseWidth = std::clamp(std::max(8.5, s.baseWidth * 5.2), 8.0, 18.0);
            contourHl.isHighlighter = true;
            contourHl.isHighlightRect = false;
            contourHl.isShape = false;
            contourHl.layer = 1;
            contourHl.points = Beautifier::smoothStroke(s.points, 1);
            newStrokeHighlights.push_back(std::move(contourHl));
        }
    }

    if (newWordHighlights.isEmpty() && newStrokeHighlights.isEmpty() && !tableHighlighted) {
        return;
    }

    // Replace any pre-existing highlights covering the exact same words or strokes instead of stacking two colors.
    for (const auto& nw : newWordHighlights) {
        const QRectF nwBox = Beautifier::wordHighlightBounds(nw);
        for (int wi = pg.wordHighlights.size() - 1; wi >= 0; --wi) {
            const WordHighlight& ex = pg.wordHighlights[wi];
            const QRectF exBox = Beautifier::wordHighlightBounds(ex);
            const QRectF inter = nwBox.intersected(exBox);
            const double minArea = std::max(1.0, std::min(nwBox.width() * nwBox.height(), exBox.width() * exBox.height()));
            const bool sameSpot = (ex.text == nw.text && (ex.pos - nw.pos).manhattanLength() <= 6.0);
            const bool strongOverlap = (!inter.isEmpty() && (inter.width() * inter.height()) / minArea >= 0.42);
            if (sameSpot || strongOverlap) {
                pg.wordHighlights.removeAt(wi);
            }
        }
        for (int si = pg.strokes.size() - 1; si >= 0; --si) {
            const Stroke& ex = pg.strokes[si];
            if (!ex.isHighlighter || ex.layer == 0 || !ex.boundingBox().intersects(nwBox)) {
                continue;
            }
            int insideCnt = 0;
            for (const auto& pt : ex.points) {
                if (nwBox.adjusted(-4.0, -4.0, 4.0, 4.0).contains(pt.x, pt.y)) {
                    ++insideCnt;
                }
            }
            if (!ex.points.isEmpty() && insideCnt * 2 >= ex.points.size()) {
                pg.strokes.removeAt(si);
            }
        }
    }
    for (const auto& nsh : newStrokeHighlights) {
        const QRectF nhBox = nsh.boundingBox();
        const double hitR = std::max(8.0, nsh.baseWidth * 0.78);
        for (int si = pg.strokes.size() - 1; si >= 0; --si) {
            const Stroke& ex = pg.strokes[si];
            if (!ex.isHighlighter || ex.isHighlightRect || ex.layer == 0 || !ex.boundingBox().intersects(nhBox)) {
                continue;
            }
            int hits = 0;
            const int step = std::max(1, static_cast<int>(ex.points.size() / 24));
            int checked = 0;
            for (int pi = 0; pi < ex.points.size(); pi += step) {
                ++checked;
                if (strokeHitsPoint(nsh, {ex.points[pi].x, ex.points[pi].y}, hitR)) {
                    ++hits;
                }
            }
            if (checked > 0 && static_cast<double>(hits) / checked >= 0.45) {
                pg.strokes.removeAt(si);
            }
        }
    }
    for (auto& wh : newWordHighlights) {
        pg.wordHighlights.push_back(std::move(wh));
    }
    for (auto& hl : newStrokeHighlights) {
        pg.strokes.push_back(std::move(hl));
    }
    pushPageSnapshot(pageIdx, QStringLiteral("Resaltar palabra"), before);
}

void CanvasWidget::removeHighlightsInRect(int pageIdx, QPointF startPos, QPointF endPos) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const QRectF dragRect = QRectF(startPos, endPos).normalized().adjusted(-4.0, -4.0, 4.0, 4.0);
    Page before = pg;
    bool removed = false;

    for (int wi = pg.wordHighlights.size() - 1; wi >= 0; --wi) {
        if (Beautifier::wordHighlightBounds(pg.wordHighlights[wi]).intersects(dragRect)) {
            m_selectedWordHighlightIds.remove(pg.wordHighlights[wi].id);
            pg.wordHighlights.removeAt(wi);
            removed = true;
        }
    }
    for (auto& tbl : pg.tables) {
        if (TableRenderer::removeHighlightsInTable(tbl, pg.width, dragRect)) {
            removed = true;
        }
    }
    for (int si = pg.strokes.size() - 1; si >= 0; --si) {
        const Stroke& ex = pg.strokes[si];
        if (ex.isHighlighter && ex.layer != 0 && strokeIntersectsRect(ex, dragRect)) {
            m_selectedStrokeIds.remove(ex.id);
            pg.strokes.removeAt(si);
            removed = true;
        }
    }
    if (removed) {
        pushPageSnapshot(pageIdx, QStringLiteral("Quitar resaltado"), before);
        emit statusMessage(QStringLiteral("Resaltado quitado sin modificar el texto."));
    }
}

void CanvasWidget::renderPageItems(QPainter& p,
                                   const Page& pg,
                                   bool onlySelected,
                                   bool excludeSelected,
                                   const QRectF* clipPageRect,
                                   const QSet<uint64_t>* extraSkipIds) const {
    auto wantStroke = [&](const Stroke& s) {
        if (extraSkipIds && extraSkipIds->contains(s.id)) {
            return false;
        }
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedStrokeIds.contains(s.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !s.boundingBox().intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };
    auto wantWordHighlight = [&](const WordHighlight& wh) {
        if (extraSkipIds && extraSkipIds->contains(wh.id)) {
            return false;
        }
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedWordHighlightIds.contains(wh.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !Beautifier::wordHighlightBounds(wh).intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };
    auto wantText = [&](const TextItem& t) {
        if (extraSkipIds && extraSkipIds->contains(t.id)) {
            return false;
        }
        if (m_editingTextId != 0 && t.id == m_editingTextId) {
            return false;
        }
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedTextIds.contains(t.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !textItemBounds(t, pg.width).adjusted(-4.0, -4.0, 4.0, 4.0).intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };
    auto wantMath = [&](const MathItem& m) {
        if (extraSkipIds && extraSkipIds->contains(m.id)) {
            return false;
        }
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedMathIds.contains(m.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !MathLayout::bounds(m).adjusted(-6.0, -6.0, 6.0, 6.0).intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };
    auto wantImage = [&](const ImageItem& im) {
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedImageIds.contains(im.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !im.rect.intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };
    auto wantPlane = [&](const PlaneItem& pl) {
        if (extraSkipIds && extraSkipIds->contains(pl.id)) {
            return false;
        }
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedPlaneIds.contains(pl.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !PlaneRenderer::bounds(pl).intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };
    auto wantTable = [&](const TableItem& tbl) {
        if (extraSkipIds && extraSkipIds->contains(tbl.id)) {
            return false;
        }
        if (onlySelected || excludeSelected) {
            const bool sel = m_selectedTableIds.contains(tbl.id);
            if (onlySelected ? !sel : sel) return false;
        }
        if (clipPageRect && !TableRenderer::bounds(tbl, pg.width).intersects(*clipPageRect)) {
            return false;
        }
        return true;
    };

    for (const auto& im : pg.images) {
        if (!im.image.isNull() && wantImage(im)) {
            const double dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
            const QTransform tf = p.worldTransform();
            const double scaleX = std::hypot(tf.m11(), tf.m21());
            const double scaleY = std::hypot(tf.m12(), tf.m22());
            const int targetW = std::max(8, static_cast<int>(std::ceil(im.rect.width() * scaleX * dpr)));
            const int targetH = std::max(8, static_cast<int>(std::ceil(im.rect.height() * scaleY * dpr)));
            p.save();
            p.setOpacity(im.opacity);
            if (im.id != 0 && (im.image.width() > targetW * 1.15 || im.image.height() > targetH * 1.15)) {
                if (m_scaledImageCache.size() > 128) {
                    m_scaledImageCache.clear();
                }
                auto it = m_scaledImageCache.find(im.id);
                const bool needRebuild =
                    it == m_scaledImageCache.end() ||
                    std::abs(it->targetPx.width() - targetW) > std::max(16, targetW / 10) ||
                    std::abs(it->targetPx.height() - targetH) > std::max(16, targetH / 10);
                if (needRebuild) {
                    ScaledImageCacheEntry entry;
                    entry.targetPx = QSize(targetW, targetH);
                    const QImage scaled = im.image.scaled(
                        std::min(im.image.width(), targetW),
                        std::min(im.image.height(), targetH),
                        Qt::KeepAspectRatio,
                        Qt::SmoothTransformation);
                    entry.pixmap = QPixmap::fromImage(scaled);
                    it = m_scaledImageCache.insert(im.id, std::move(entry));
                }
                p.drawPixmap(im.rect, it->pixmap, QRectF(it->pixmap.rect()));
            } else {
                p.drawImage(im.rect, im.image);
            }
            p.restore();
        }
    }
    for (const auto& s : pg.strokes) {
        if (s.layer == 0 && wantStroke(s)) {
            renderStroke(p, s);
        }
    }
    for (const auto& pl : pg.planes) {
        if (wantPlane(pl)) {
            PlaneRenderer::render(p, pl);
        }
    }
    for (const auto& tbl : pg.tables) {
        if (wantTable(tbl)) {
            TableRenderer::render(p, tbl, pg.width);
        }
    }
    for (const auto& s : pg.strokes) {
        if (s.layer != 0 && s.isHighlighter && wantStroke(s)) {
            renderStroke(p, s);
        }
    }
    for (const auto& wh : pg.wordHighlights) {
        if (wantWordHighlight(wh)) {
            Beautifier::renderWordHighlight(p, wh);
        }
    }
    for (const auto& s : pg.strokes) {
        if (s.layer != 0 && !s.isHighlighter && wantStroke(s)) {
            renderStroke(p, s);
        }
    }
    for (const auto& t : pg.texts) {
        if (wantText(t)) {
            renderTextItem(p, t, pg.width);
        }
    }
    for (const auto& m : pg.maths) {
        if (wantMath(m)) {
            MathLayout::render(p, m);
        }
    }
}

void CanvasWidget::patchPageCacheArea(int pageIdx, const QRectF& pageArea) {
    if (pageIdx == m_selectionPage) {
        m_selBoxDirty = true;
    }
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size() || !m_pageCache.contains(pageIdx)) {
        invalidatePageCache(pageIdx);
        return;
    }
    const Page& pg = m_notebook->pages[pageIdx];
    const QRectF clippedPage = pageArea.intersected(QRectF(0.0, 0.0, pg.width, pg.height));
    if (clippedPage.isEmpty()) {
        return;
    }
    QPixmap& pix = m_pageCache[pageIdx];
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF logicalClip(clippedPage.left() * m_zoom,
                             clippedPage.top() * m_zoom,
                             clippedPage.width() * m_zoom,
                             clippedPage.height() * m_zoom);
    p.setClipRect(logicalClip);
    const QRectF logicalFull(0, 0, pg.width * m_zoom, pg.height * m_zoom);
    renderBackground(p, pg, logicalFull);

    p.save();
    p.scale(m_zoom, m_zoom);
    const bool skipSel = (m_excludeSelectionFromCache && pageIdx == m_selectionPage);
    renderPageItems(p, pg, /*onlySelected=*/false, /*excludeSelected=*/skipSel, &clippedPage);
    p.restore();
}

QRectF CanvasWidget::pageRectToWidgetRect(int pageIdx, const QRectF& pageRect) const {
    const QRectF r = pageRectWidget(pageIdx);
    return QRectF(r.left() + pageRect.left() * m_zoom,
                  r.top() + pageRect.top() * m_zoom,
                  pageRect.width() * m_zoom,
                  pageRect.height() * m_zoom);
}

QRectF CanvasWidget::cachedSelectionBounds(int pageIdx) const {
    if (pageIdx != m_selectionPage) {
        return {};
    }
    if (m_selBoxDirty) {
        m_cachedSelBox = selectionBounds(pageIdx);
        m_selBoxDirty = false;
    }
    return m_cachedSelBox;
}

void CanvasWidget::prepareSelectionDragCache(int pageIdx) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const QRectF rawBox = cachedSelectionBounds(pageIdx);
    if (rawBox.isEmpty()) {
        m_selectionDragCache = QPixmap();
        return;
    }
    const Page& pg = m_notebook->pages[pageIdx];
    const QRectF cacheArea = rawBox.adjusted(-10.0, -10.0, 10.0, 10.0);
    const double dpr = devicePixelRatioF();
    const QSize pxSize(
        std::max(1, static_cast<int>(std::ceil(cacheArea.width() * m_zoom * dpr))),
        std::max(1, static_cast<int>(std::ceil(cacheArea.height() * m_zoom * dpr))));
    QPixmap dragPix(pxSize);
    dragPix.setDevicePixelRatio(dpr);
    dragPix.fill(Qt::transparent);

    QPainter dp(&dragPix);
    dp.setRenderHint(QPainter::Antialiasing, true);
    dp.setRenderHint(QPainter::TextAntialiasing, true);
    dp.setRenderHint(QPainter::SmoothPixmapTransform, true);
    dp.scale(m_zoom, m_zoom);
    dp.translate(-cacheArea.topLeft());
    renderPageItems(dp, pg, /*onlySelected=*/true, /*excludeSelected=*/false);
    dp.end();

    m_dragCacheOrigin = cacheArea.topLeft();
    m_selectionDragCache = std::move(dragPix);
    m_excludeSelectionFromCache = true;
    m_pageCache.remove(pageIdx);
}

void CanvasWidget::ensurePageCache(int pageIdx) {
    const double dpr = devicePixelRatioF();
    if (std::abs(dpr - m_cachedDpr) > 0.01) {
        m_pageCache.clear();
    m_scaledImageCache.clear();
        m_cachedDpr = dpr;
    }
    if (m_pageCache.contains(pageIdx)) {
        return;
    }
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    if (m_pageCache.size() >= kMaxCachedPages) {
        int farKey = m_pageCache.constBegin().key();
        int maxDist = -1;
        for (auto it = m_pageCache.constBegin(); it != m_pageCache.constEnd(); ++it) {
            const int d = std::abs(it.key() - pageIdx);
            if (d > maxDist) {
                maxDist = d;
                farKey = it.key();
            }
        }
        m_pageCache.remove(farKey);
    }

    const Page& pg = m_notebook->pages[pageIdx];
    const QSize pxSize(
        std::max(1, static_cast<int>(std::ceil(pg.width * m_zoom * dpr))),
        std::max(1, static_cast<int>(std::ceil(pg.height * m_zoom * dpr))));
    QPixmap pix(pxSize);
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::white);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF logicalRect(0, 0, pg.width * m_zoom, pg.height * m_zoom);
    renderBackground(p, pg, logicalRect);

    p.save();
    p.scale(m_zoom, m_zoom);
    const bool skipSel = (m_excludeSelectionFromCache && pageIdx == m_selectionPage);
    renderPageItems(p, pg, /*onlySelected=*/false, /*excludeSelected=*/skipSel,
                    nullptr, m_builderExcludedItemIds.isEmpty() ? nullptr : &m_builderExcludedItemIds);
    p.restore();

    m_pageCache.insert(pageIdx, pix);
}

QPixmap CanvasWidget::renderThumbnail(int pageIndex, const QSize& maxSize) {
    return renderThumbnailImpl(pageIndex, maxSize, nullptr);
}

QPixmap CanvasWidget::renderThumbnailImpl(int pageIndex, const QSize& maxSize, const QSet<uint64_t>* skipIds) {
    if (!m_notebook || pageIndex < 0 || pageIndex >= m_notebook->pages.size()) {
        return {};
    }
    const Page& pg = m_notebook->pages[pageIndex];
    const double scale = std::min(maxSize.width() / pg.width, maxSize.height() / pg.height);
    const QSize outSz(
        std::max(1, static_cast<int>(std::round(pg.width * scale))),
        std::max(1, static_cast<int>(std::round(pg.height * scale))));
    QPixmap thumb(outSz);
    thumb.fill(Qt::white);

    QPainter p(&thumb);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    renderBackground(p, pg, QRectF(0, 0, outSz.width(), outSz.height()), /*preferFallback=*/outSz.width() <= 240);

    p.save();
    p.scale(scale, scale);
    renderPageItems(p, pg, /*onlySelected=*/false, /*excludeSelected=*/false, nullptr, skipIds);
    p.restore();

    p.setPen(QColor(180, 190, 205));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(0, 0, outSz.width() - 1, outSz.height() - 1));
    return thumb;
}

void CanvasWidget::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.fillRect(event->rect(), QColor(44, 48, 56));
    if (!m_notebook) {
        return;
    }

    const QRect vis = event->rect();
    for (int i = 0; i < m_layouts.size(); ++i) {
        const QRectF& r = m_layouts[i].rect;
        if (!r.intersects(vis)) {
            continue;
        }
        ensurePageCache(i);

        p.fillRect(r.translated(3, 4), QColor(0, 0, 0, 65));
        p.drawPixmap(r.topLeft(), m_pageCache.value(i));

        const int dragDst = (m_dragTargetPage >= 0 && m_dragTargetPage < m_layouts.size())
                                ? m_dragTargetPage
                                : m_selectionPage;
        if (m_excludeSelectionFromCache && m_draggingSelection && !m_selectionDragCache.isNull() && dragDst == i) {
            const QPointF drawOrigin = (dragDst == m_selectionPage)
                                           ? (m_dragCacheOrigin + m_dragTotalDelta)
                                           : (m_dragCacheOrigin + m_dragTargetOffset);
            p.drawPixmap(r.topLeft() + drawOrigin * m_zoom, m_selectionDragCache);
            if (m_dragSnappedToCenter && dragDst < m_notebook->pages.size()) {
                const double cx = r.left() + printableCenterX(m_notebook->pages[dragDst].width) * m_zoom;
                p.save();
                p.setPen(QPen(QColor(14, 165, 233, 210), 1.35, Qt::DashLine));
                p.drawLine(QPointF(cx, r.top()), QPointF(cx, r.bottom()));
                p.restore();
            }
        } else if (m_excludeSelectionFromCache && m_selectionPage == i && m_scalingSelection && i < m_notebook->pages.size()) {
            p.save();
            p.setClipRect(r);
            p.translate(r.topLeft());
            p.scale(m_zoom, m_zoom);
            renderPageItems(p, m_notebook->pages[i], /*onlySelected=*/true, /*excludeSelected=*/false);
            p.restore();
        }

        p.setPen(QPen(i == m_currentPage ? QColor(88, 152, 245) : QColor(90, 96, 108), i == m_currentPage ? 1.5 : 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);

        if (m_drawing && m_activePage == i) {
            p.save();
            p.setClipRect(r);
            p.translate(r.topLeft());
            p.scale(m_zoom, m_zoom);
            if (m_activeEffectiveTool == ToolKind::WritingPen ||
                m_activeEffectiveTool == ToolKind::FreePen ||
                m_activeEffectiveTool == ToolKind::MathPen ||
                m_activeEffectiveTool == ToolKind::Highlighter) {
                renderStroke(p, m_activeStroke);
            } else if (m_activeEffectiveTool == ToolKind::WordHighlighter ||
                       m_activeEffectiveTool == ToolKind::HighlightEraser) {
                const QRectF box = QRectF(m_shapeStart, m_shapeEnd).normalized();
                const QColor hc = (m_activeEffectiveTool == ToolKind::HighlightEraser)
                                      ? QColor(200, 90, 72)
                                      : effectiveHighlightColor();
                QColor fillHc = hc;
                fillHc.setAlpha(42);
                p.setBrush(fillHc);
                p.setPen(QPen(hc.darker(115), 1.0 / m_zoom, Qt::DashLine));
                p.drawRoundedRect(box, 4.0, 4.0);
            } else if (m_activeEffectiveTool == ToolKind::Line ||
                       m_activeEffectiveTool == ToolKind::Arrow ||
                       m_activeEffectiveTool == ToolKind::DoubleArrow ||
                       m_activeEffectiveTool == ToolKind::Rect ||
                       m_activeEffectiveTool == ToolKind::Ellipse ||
                       m_activeEffectiveTool == ToolKind::IsoPatch ||
                       m_activeEffectiveTool == ToolKind::GridPatch) {
                const QRectF box = QRectF(m_shapeStart, m_shapeEnd).normalized();
                if (m_activeEffectiveTool == ToolKind::Line) {
                    renderStroke(p, Beautifier::makeLine(m_shapeStart, m_shapeEnd, m_color, m_strokeWidth));
                } else if (m_activeEffectiveTool == ToolKind::Arrow || m_activeEffectiveTool == ToolKind::DoubleArrow) {
                    for (const auto& st : Beautifier::makeArrow(m_shapeStart, m_shapeEnd,
                                                                 m_activeEffectiveTool == ToolKind::DoubleArrow,
                                                                 m_color, m_strokeWidth)) {
                        renderStroke(p, st);
                    }
                } else if (m_activeEffectiveTool == ToolKind::Rect) {
                    renderStroke(p, Beautifier::makeRect(box, m_color, m_strokeWidth));
                } else if (m_activeEffectiveTool == ToolKind::Ellipse) {
                    renderStroke(p, Beautifier::makeEllipse(box, m_color, m_strokeWidth));
                } else {
                    p.setPen(QPen(QColor(56, 132, 244), 1.2, Qt::DashLine));
                    p.setBrush(QColor(255, 255, 255, 175));
                    p.drawRect(box);
                }
            } else if (m_activeEffectiveTool == ToolKind::PinRegion) {
                const QRectF rBox = QRectF(m_pinRectStart, m_pinRectEnd).normalized();
                p.setPen(QPen(QColor(37, 99, 235), 1.6 / m_zoom, Qt::DashLine));
                p.setBrush(QColor(59, 130, 246, 36));
                p.drawRect(rBox);
                if (rBox.width() >= 12.0 && rBox.height() >= 12.0) {
                    const double wCm = rBox.width() / kLeftBindingMarginPt;
                    const double hCm = rBox.height() / kLeftBindingMarginPt;
                    const QString badge = QStringLiteral("📌 %1 × %2 cm")
                                              .arg(QString::number(wCm, 'f', 1), QString::number(hCm, 'f', 1));
                    p.save();
                    p.scale(1.0 / m_zoom, 1.0 / m_zoom);
                    QFont bf = font();
                    bf.setPixelSize(11);
                    bf.setBold(true);
                    p.setFont(bf);
                    const QFontMetrics fm(bf);
                    const QRect tr = fm.boundingRect(badge).adjusted(-6, -3, 6, 3);
                    const QPointF anchor(rBox.left() * m_zoom, std::max(4.0, rBox.top() * m_zoom - tr.height() - 4.0));
                    const QRectF br(anchor, tr.size());
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(30, 64, 175, 225));
                    p.drawRoundedRect(br, 4.0, 4.0);
                    p.setPen(Qt::white);
                    p.drawText(br, Qt::AlignCenter, badge);
                    p.restore();
                }
            } else if (m_activeEffectiveTool == ToolKind::Lasso) {
                if (m_selectionMode == SelectionMode::Rect) {
                    const QRectF rBox = QRectF(m_selRectStart, m_selRectEnd).normalized();
                    p.setPen(QPen(QColor(37, 99, 235), 1.3 / m_zoom, Qt::DashLine));
                    p.setBrush(QColor(59, 130, 246, 36));
                    p.drawRect(rBox);
                } else if (m_lassoPoly.size() >= 2) {
                    p.setPen(QPen(QColor(56, 132, 244), 1.2 / m_zoom, Qt::DashLine));
                    p.setBrush(QColor(56, 132, 244, 30));
                    QPolygonF poly;
                    for (const auto& pt : m_lassoPoly) {
                        poly << pt;
                    }
                    p.drawPolygon(poly);
                }
            }
            p.restore();
        }

        if (m_selectionPage == i && hasSelection()) {
            const QRectF baseBox = cachedSelectionBounds(i);
            const QRectF box = (m_draggingSelection && m_activePage == i) ? baseBox.translated(m_dragTotalDelta) : baseBox;
            if (!box.isEmpty()) {
                p.save();
                p.translate(r.topLeft());
                p.scale(m_zoom, m_zoom);
                p.setPen(QPen(QColor(37, 134, 246), 1.2 / m_zoom, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawRect(box);
                const double hs = std::min(8.0 / m_zoom, std::max(3.5, std::min(box.width(), box.height()) * 0.22));
                const QPen handlePen(Qt::white, 1.0 / m_zoom);
                p.setPen(handlePen);
                p.setBrush(QColor(37, 134, 246));
                for (const QPointF& corner : {box.topLeft(), box.topRight(), box.bottomLeft(), box.bottomRight()}) {
                    p.drawRect(QRectF(corner.x() - hs * 0.5, corner.y() - hs * 0.5, hs, hs));
                }
                p.restore();
            }
        }
        if (m_builderOverlayActive && i == m_builderOverlayPage) {
            drawBuilderOverlay(p, i, r);
        }
    }

    drawRulersAndGuides(p);

    if (m_searchFlashPage >= 0 && m_searchFlashPage < m_layouts.size()) {
        const QPointF wPt = pageToWidget(m_searchFlashPage, m_searchFlashPagePos);
        const QRectF haloRect(wPt.x() - 18.0, wPt.y() - 12.0, std::max(130.0, 140.0 * m_zoom), std::max(28.0, 30.0 * m_zoom));
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(37, 99, 235, 220), 2.2));
        p.setBrush(QColor(59, 130, 246, 36));
        p.drawRoundedRect(haloRect, 7.0, 7.0);
        p.restore();
    }

    if (m_hoverVisible && (m_tool == ToolKind::Eraser || m_hoverEraser ||
                           (m_drawing && m_activeEffectiveTool == ToolKind::Eraser))) {
        const double rPx = std::max(2.5, m_eraserRadius * m_zoom);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(239, 68, 68, 22));
        p.setPen(QPen(QColor(255, 255, 255, 210), 2.2));
        p.drawEllipse(m_hoverWidgetPos, rPx, rPx);
        p.setPen(QPen(QColor(220, 38, 38, 200), 1.3, Qt::DashLine));
        p.drawEllipse(m_hoverWidgetPos, rPx, rPx);
        p.setPen(QPen(QColor(220, 38, 38, 210), 1.2));
        p.drawLine(QPointF(m_hoverWidgetPos.x() - 2.5, m_hoverWidgetPos.y()),
                   QPointF(m_hoverWidgetPos.x() + 2.5, m_hoverWidgetPos.y()));
        p.drawLine(QPointF(m_hoverWidgetPos.x(), m_hoverWidgetPos.y() - 2.5),
                   QPointF(m_hoverWidgetPos.x(), m_hoverWidgetPos.y() + 2.5));
        p.restore();
    }
}

void CanvasWidget::tabletEvent(QTabletEvent* event) {
    m_lastTabletMs = QDateTime::currentMSecsSinceEpoch();
    const QPointF widgetPos = event->position();

    ToolKind effective = m_tool;
    const bool isEraserInput = (event->pointerType() == QPointingDevice::PointerType::Eraser ||
                                (event->buttons() & Qt::RightButton));
    if (isEraserInput) {
        effective = ToolKind::Eraser;
    } else if (event->buttons() & Qt::MiddleButton) {
        effective = ToolKind::Hand;
    }
    updateHoverCursor(widgetPos, isEraserInput);

    if (event->type() == QEvent::TabletPress) {
        if (m_showRulers && !(event->buttons() & Qt::RightButton) && !(event->buttons() & Qt::MiddleButton) &&
            beginRulerOrGuideDrag(widgetPos, effective, !m_builderOverlayActive)) {
            event->accept();
            return;
        }
        if (m_builderOverlayActive && effective != ToolKind::PinRegion) {
            const int pgIdx = hitTestPage(widgetPos);
            if (!(event->buttons() & Qt::MiddleButton)) {
                if (beginBuilderOverlayPointer(pgIdx, widgetPos, event->globalPosition())) {
                    event->accept();
                    return;
                }
            }
        }
        if (effective == ToolKind::Hand) {
            m_panning = true;
            m_lastPanGlobal = event->globalPosition();
            m_panAccum = QPointF();
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        const int pgIdx = hitTestPage(widgetPos);
        if (pgIdx >= 0) {
            if (pgIdx != m_currentPage) {
                m_currentPage = pgIdx;
                emit currentPageChanged(pgIdx);
            }
            const float pressure = std::clamp(static_cast<float>(event->pressure()), 0.05f, 1.0f);
            beginPointer(pgIdx, widgetToPage(pgIdx, widgetPos), pressure, effective);
        }
        event->accept();
    } else if (event->type() == QEvent::TabletMove) {
        if (m_builderPointerDown) {
            moveBuilderOverlayPointer(widgetPos, event->globalPosition());
            event->accept();
            return;
        }
        if (m_draggingGuide) {
            moveRulerOrGuideDrag(widgetPos);
            event->accept();
            return;
        }
        if (m_panning) {
            constexpr double kHuionPanSpeed = 2.25;
            const QPointF delta = (event->globalPosition() - m_lastPanGlobal) * kHuionPanSpeed;
            m_lastPanGlobal = event->globalPosition();
            m_panAccum += delta;
            const int stepX = static_cast<int>(m_panAccum.x());
            const int stepY = static_cast<int>(m_panAccum.y());
            m_panAccum -= QPointF(stepX, stepY);
            if (auto* sa = findParentScrollArea()) {
                sa->horizontalScrollBar()->setValue(sa->horizontalScrollBar()->value() - stepX);
                sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->value() - stepY);
            }
            event->accept();
            return;
        }
        if (m_drawing && m_activePage >= 0) {
            const float pressure = std::clamp(static_cast<float>(event->pressure()), 0.05f, 1.0f);
            movePointer(widgetToPage(m_activePage, widgetPos), pressure);
        }
        event->accept();
    } else if (event->type() == QEvent::TabletRelease) {
        if (m_builderPointerDown) {
            endBuilderOverlayPointer();
            event->accept();
            return;
        }
        if (m_draggingGuide) {
            endRulerOrGuideDrag(widgetPos);
            event->accept();
            return;
        }
        if (m_panning) {
            m_panning = false;
            setTool(m_tool);
            event->accept();
            return;
        }
        if (m_drawing) {
            endPointer();
        }
        event->accept();
    }
}

void CanvasWidget::mousePressEvent(QMouseEvent* event) {
    if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 180) {
        return;
    }
    updateHoverCursor(event->position(), event->button() == Qt::RightButton);
    if (event->button() == Qt::LeftButton && m_showRulers &&
        beginRulerOrGuideDrag(event->position(), m_tool, !m_builderOverlayActive)) {
        return;
    }
    if (m_builderOverlayActive && m_tool != ToolKind::PinRegion && event->button() == Qt::LeftButton) {
        const int pgIdx = hitTestPage(event->position());
        if (beginBuilderOverlayPointer(pgIdx, event->position(), event->globalPosition())) {
            return;
        }
    }
    if (event->button() == Qt::MiddleButton || (m_tool == ToolKind::Hand && event->button() == Qt::LeftButton)) {
        m_panning = true;
        m_lastPanGlobal = event->globalPosition();
        m_panAccum = QPointF();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (event->button() != Qt::LeftButton && event->button() != Qt::RightButton) {
        return;
    }
    const int pgIdx = hitTestPage(event->position());
    if (pgIdx < 0) {
        return;
    }
    if (pgIdx != m_currentPage) {
        m_currentPage = pgIdx;
        emit currentPageChanged(pgIdx);
    }
    const ToolKind eff = (event->button() == Qt::RightButton) ? ToolKind::Eraser : m_tool;
    beginPointer(pgIdx, widgetToPage(pgIdx, event->position()), 0.55f, eff);
}

void CanvasWidget::mouseMoveEvent(QMouseEvent* event) {
    if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 180) {
        return;
    }
    updateHoverCursor(event->position(), (event->buttons() & Qt::RightButton) != 0);
    if (m_builderPointerDown) {
        moveBuilderOverlayPointer(event->position(), event->globalPosition());
        return;
    }
    if (m_draggingGuide) {
        moveRulerOrGuideDrag(event->position());
        return;
    }
    if (m_panning) {
        constexpr double kPanSpeed = 1.65;
        const QPointF delta = (event->globalPosition() - m_lastPanGlobal) * kPanSpeed;
        m_lastPanGlobal = event->globalPosition();
        m_panAccum += delta;
        const int stepX = static_cast<int>(m_panAccum.x());
        const int stepY = static_cast<int>(m_panAccum.y());
        m_panAccum -= QPointF(stepX, stepY);
        if (auto* sa = findParentScrollArea()) {
            sa->horizontalScrollBar()->setValue(sa->horizontalScrollBar()->value() - stepX);
            sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->value() - stepY);
        }
        return;
    }
    if (m_drawing && m_activePage >= 0) {
        movePointer(widgetToPage(m_activePage, event->position()), 0.55f);
    }
}

void CanvasWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (QDateTime::currentMSecsSinceEpoch() - m_lastTabletMs < 180) {
        return;
    }
    if (m_builderPointerDown) {
        endBuilderOverlayPointer();
        return;
    }
    if (m_draggingGuide) {
        endRulerOrGuideDrag(event->position());
        return;
    }
    if (m_panning) {
        m_panning = false;
        setTool(m_tool);
        return;
    }
    if (m_drawing) {
        endPointer();
    }
    Q_UNUSED(event);
}

void CanvasWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (m_builderOverlayActive) {
        return;
    }
    const int pgIdx = hitTestPage(event->position());
    if (pgIdx < 0 || !m_notebook || pgIdx >= m_notebook->pages.size()) {
        return;
    }
    const QPointF pt = widgetToPage(pgIdx, event->position());
    const Page& pg = m_notebook->pages[pgIdx];
    for (int i = 0; i < pg.maths.size(); ++i) {
        if (MathLayout::bounds(pg.maths[i]).adjusted(-6, -6, 6, 6).contains(pt)) {
            editMathItem(pgIdx, i, pt);
            return;
        }
    }
    for (const auto& t : pg.texts) {
        if (textItemBounds(t, pg.width).adjusted(-6, -6, 6, 6).contains(pt)) {
            editOrCreateText(pgIdx, pt);
            return;
        }
    }
    for (int i = pg.planes.size() - 1; i >= 0; --i) {
        if (PlaneRenderer::bounds(pg.planes[i]).contains(pt)) {
            emit editPlaneRequested(pgIdx, pg.planes[i].id);
            return;
        }
    }
    for (int i = pg.tables.size() - 1; i >= 0; --i) {
        if (TableRenderer::bounds(pg.tables[i], pg.width).contains(pt)) {
            emit editTableRequested(pgIdx, pg.tables[i].id);
            return;
        }
    }
    if (m_tool == ToolKind::Text) {
        editOrCreateText(pgIdx, pt);
    }
}

void CanvasWidget::wheelEvent(QWheelEvent* event) {
    if (event->modifiers() & Qt::ControlModifier) {
        const double factor = (event->angleDelta().y() > 0) ? 1.12 : 1.0 / 1.12;
        setZoom(m_zoom * factor);
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

void CanvasWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_BracketLeft) {
        const double step = (m_eraserRadius <= 5.5) ? 0.5 : 2.0;
        setEraserRadius(m_eraserRadius - step);
        emit statusMessage(QStringLiteral("Tamaño del borrador: %1 pt").arg(QString::number(m_eraserRadius, 'g', 3)));
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_BracketRight) {
        const double step = (m_eraserRadius < 5.0) ? 0.5 : 2.0;
        setEraserRadius(m_eraserRadius + step);
        emit statusMessage(QStringLiteral("Tamaño del borrador: %1 pt").arg(QString::number(m_eraserRadius, 'g', 3)));
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        if (hasSelection()) {
            deleteSelection();
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

void CanvasWidget::beginPointer(int pageIdx, const QPointF& pagePos, float pressure, ToolKind effectiveTool) {
    if (m_inlineEditor) {
        commitInlineTextEdit();
    }
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[pageIdx];
    m_lastTapPage = pageIdx;
    m_lastTapPagePos = pagePos;
    m_hasTapSinceCopy = true;
    m_pasteCascadeCount = 0;
    m_activePage = pageIdx;
    m_activeEffectiveTool = effectiveTool;

    if (effectiveTool == ToolKind::Text) {
        editOrCreateText(pageIdx, pagePos);
        m_activePage = -1;
        return;
    }

    if (effectiveTool == ToolKind::Eraser) {
        m_beforeEditSnapshot = pg;
        m_drawing = true;
        m_lastErasePagePos = pagePos;
        m_eraseDirty = eraseAt(pageIdx, pagePos, QApplication::keyboardModifiers() & Qt::AltModifier, true);
        return;
    }

    if (effectiveTool == ToolKind::WordHighlighter || effectiveTool == ToolKind::HighlightEraser) {
        m_shapeStart = pagePos;
        m_shapeEnd = pagePos;
        m_drawing = true;
        return;
    }

    if (effectiveTool == ToolKind::Lasso) {
        if (m_selectionPage == pageIdx && hasSelection()) {
            const QRectF box = cachedSelectionBounds(pageIdx);
            const double hitR = std::clamp(9.5 / std::max(0.35, m_zoom), 4.0, std::min(box.width(), box.height()) * 0.28);
            const std::array<QPointF, 4> corners = {box.bottomRight(), box.bottomLeft(), box.topRight(), box.topLeft()};
            int hitCorner = -1;
            for (int c = 0; c < 4; ++c) {
                if (QRectF(corners[c].x() - hitR, corners[c].y() - hitR, hitR * 2.0, hitR * 2.0).contains(pagePos)) {
                    hitCorner = c;
                    break;
                }
            }
            if (hitCorner >= 0) {
                m_drawing = true;
                m_scalingSelection = true;
                m_scaleCorner = hitCorner;
                m_draggingSelection = false;
                m_dragStartPage = pagePos;
                m_origSelBox = box;
                m_beforeEditSnapshot = pg;
                m_excludeSelectionFromCache = true;
                m_pageCache.remove(pageIdx);
                return;
            }
            if (box.contains(pagePos)) {
                m_drawing = true;
                m_draggingSelection = true;
                m_dragSnappedToCenter = false;
                m_dragTargetPage = pageIdx;
                m_dragTargetOffset = QPointF(0.0, 0.0);
                m_scalingSelection = false;
                m_dragStartPage = pagePos;
                m_dragTotalDelta = QPointF(0.0, 0.0);
                m_beforeEditSnapshot = pg;
                prepareSelectionDragCache(pageIdx);
                return;
            }
        }
        clearSelection(true);
        m_selectionPage = pageIdx;
        m_selBoxDirty = true;
        m_selRectStart = pagePos;
        m_selRectEnd = pagePos;
        m_lassoPoly = {pagePos};
        m_lassoBoundsPage = QRectF(pagePos, pagePos);
        m_drawing = true;
        m_draggingSelection = false;
        m_scalingSelection = false;
        update(pageRectWidget(pageIdx).toAlignedRect());
        return;
    }

    if (effectiveTool == ToolKind::PinRegion) {
        m_activePage = pageIdx;
        m_activeEffectiveTool = ToolKind::PinRegion;
        m_pinRectStart = pagePos;
        m_pinRectEnd = pagePos;
        m_drawing = true;
        update(pageRectWidget(pageIdx).toAlignedRect());
        return;
    }

    if (effectiveTool == ToolKind::WritingPen ||
        effectiveTool == ToolKind::FreePen ||
        effectiveTool == ToolKind::MathPen ||
        effectiveTool == ToolKind::Highlighter) {
        if (effectiveTool == ToolKind::WritingPen) {
            m_writingConvertTimer.stop();
        } else if (effectiveTool == ToolKind::MathPen) {
            m_mathConvertTimer.stop();
        }
        m_drawing = true;
        m_activeStroke = Stroke{};
        m_activeStroke.id = nextItemId();
        m_activeStroke.color = (effectiveTool == ToolKind::Highlighter) ? effectiveHighlightColor() : m_color;
        m_activeStroke.baseWidth = (effectiveTool == ToolKind::Highlighter) ? std::max(11.0, m_strokeWidth * 6.5) : m_strokeWidth;
        m_activeStroke.isHighlighter = (effectiveTool == ToolKind::Highlighter);
        m_activeStroke.layer = 1;
        const double clampedX = std::max(leftMarginPt(), pagePos.x());
        m_activeStroke.points.push_back({clampedX, pagePos.y(), pressure});
        update(pageRectWidget(pageIdx).toAlignedRect());
        return;
    }

    QPointF start(std::max(leftMarginPt(), pagePos.x()), pagePos.y());
    if (m_snapToGrid) {
        start = Beautifier::snapPointToGrid(start, pg.gridSize);
    }
    if (m_guidesVisible && m_snapToGuides) {
        start = snapPointToGuides(pageIdx, start);
    }
    m_shapeStart = start;
    m_shapeEnd = start;
    m_drawing = true;
}

void CanvasWidget::movePointer(const QPointF& pagePos, float pressure) {
    if (!m_drawing || !m_notebook || m_activePage < 0 || m_activePage >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[m_activePage];

    if (m_activeEffectiveTool == ToolKind::Eraser) {
        if (std::hypot(pagePos.x() - m_lastErasePagePos.x(), pagePos.y() - m_lastErasePagePos.y()) < (1.2 / m_zoom)) {
            return;
        }
        m_lastErasePagePos = pagePos;
        m_eraseDirty |= eraseAt(m_activePage, pagePos, QApplication::keyboardModifiers() & Qt::AltModifier, false);
        return;
    }

    if (m_activeEffectiveTool == ToolKind::WordHighlighter ||
        m_activeEffectiveTool == ToolKind::HighlightEraser) {
        m_shapeEnd = pagePos;
        update(pageRectWidget(m_activePage).toAlignedRect());
        return;
    }

    if (m_activeEffectiveTool == ToolKind::Lasso) {
        if (m_draggingSelection) {
            const QPointF oldDelta = m_dragTotalDelta;
            const int oldTarget = (m_dragTargetPage >= 0 && m_dragTargetPage < m_layouts.size())
                                      ? m_dragTargetPage
                                      : m_activePage;
            QPointF delta = pagePos - m_dragStartPage;
            const QPointF liveWidgetPt = pageToWidget(m_activePage, pagePos);
            int targetPage = m_activePage;
            double bestPageDist = 1e18;
            for (int i = 0; i < m_layouts.size(); ++i) {
                const QRectF& lr = m_layouts[i].rect;
                const double dy = (liveWidgetPt.y() < lr.top())
                                      ? (lr.top() - liveWidgetPt.y())
                                      : ((liveWidgetPt.y() > lr.bottom()) ? (liveWidgetPt.y() - lr.bottom()) : 0.0);
                if (dy < bestPageDist) {
                    bestPageDist = dy;
                    targetPage = i;
                }
            }
            const Page& dstPg = m_notebook->pages[targetPage];
            QPointF dstDelta = delta;
            if (targetPage != m_activePage) {
                const QPointF curInDst = widgetToPage(targetPage, liveWidgetPt);
                // Map the grabbed point (m_dragStartPage in source coords) directly to curInDst in destination coords
                // so the item lands right under the cursor on the target page instead of reusing source page Y.
                dstDelta = curInDst - m_dragStartPage;
            }

            QRectF rawMoved = m_cachedSelBox.translated(dstDelta);
            const double minX = leftMarginPt();
            const double maxX = dstPg.width - 4.0;
            // Restrict left edge to printable area (>= 1 cm binding margin).
            if (rawMoved.width() <= (dstPg.width - minX - 4.0)) {
                if (rawMoved.left() < minX) {
                    dstDelta.rx() += (minX - rawMoved.left());
                } else if (rawMoved.right() > maxX) {
                    dstDelta.rx() -= (rawMoved.right() - maxX);
                }
            }
            rawMoved = m_cachedSelBox.translated(dstDelta);

            // Magnetic snap to horizontal midpoint of the remaining printable width [1 cm .. width]
            m_dragSnappedToCenter = false;
            const double midX = printableCenterX(dstPg.width);
            const double midTol = 9.0 / std::max(0.35, m_zoom);
            if (std::abs(rawMoved.center().x() - midX) <= midTol) {
                dstDelta.rx() += (midX - rawMoved.center().x());
                m_dragSnappedToCenter = true;
            }

            if (m_guidesVisible && m_snapToGuides && !m_guides.isEmpty()) {
                rawMoved = m_cachedSelBox.translated(dstDelta);
                const double tol = 5.5 / std::max(0.35, m_zoom);
                double bestDx = tol + 1.0, bestDy = tol + 1.0;
                double snapDx = 0.0, snapDy = 0.0;
                for (const auto& g : m_guides) {
                    if (g.pageIdx != targetPage) continue;
                    if (g.orientation == Qt::Vertical) {
                        for (double edge : {rawMoved.left(), rawMoved.center().x(), rawMoved.right()}) {
                            const double d = g.pagePos - edge;
                            if (std::abs(d) < bestDx) { bestDx = std::abs(d); snapDx = d; }
                        }
                    } else {
                        for (double edge : {rawMoved.top(), rawMoved.center().y(), rawMoved.bottom()}) {
                            const double d = g.pagePos - edge;
                            if (std::abs(d) < bestDy) { bestDy = std::abs(d); snapDy = d; }
                        }
                    }
                }
                if (bestDx <= tol && !m_dragSnappedToCenter) dstDelta.rx() += snapDx;
                if (bestDy <= tol) dstDelta.ry() += snapDy;
            }
            m_dragTargetPage = targetPage;
            m_dragTargetOffset = dstDelta;
            m_dragTotalDelta = (targetPage == m_activePage) ? dstDelta : delta;
            if (oldTarget != targetPage || m_dragSnappedToCenter || oldDelta != m_dragTotalDelta) {
                update();
            }
            return;
        }
        if (m_scalingSelection) {
            const QRectF oldBox = m_cachedSelBox;
            const double origW = std::max(12.0, m_origSelBox.width());
            const double origH = std::max(12.0, m_origSelBox.height());
            const bool symmetric = (QApplication::keyboardModifiers() & Qt::ControlModifier) != 0;

            QPointF anchor = m_origSelBox.topLeft();
            double newW = origW;
            double newH = origH;
            if (symmetric) {
                anchor = m_origSelBox.center();
                newW = std::max(12.0, 2.0 * std::abs(pagePos.x() - anchor.x()));
                newH = std::max(12.0, 2.0 * std::abs(pagePos.y() - anchor.y()));
            } else {
                switch (m_scaleCorner) {
                    case 0:  // Dragging BottomRight -> anchor TopLeft
                        anchor = m_origSelBox.topLeft();
                        newW = std::max(12.0, pagePos.x() - anchor.x());
                        newH = std::max(12.0, pagePos.y() - anchor.y());
                        break;
                    case 1:  // Dragging BottomLeft -> anchor TopRight
                        anchor = m_origSelBox.topRight();
                        newW = std::max(12.0, anchor.x() - pagePos.x());
                        newH = std::max(12.0, pagePos.y() - anchor.y());
                        break;
                    case 2:  // Dragging TopRight -> anchor BottomLeft
                        anchor = m_origSelBox.bottomLeft();
                        newW = std::max(12.0, pagePos.x() - anchor.x());
                        newH = std::max(12.0, anchor.y() - pagePos.y());
                        break;
                    case 3:  // Dragging TopLeft -> anchor BottomRight
                    default:
                        anchor = m_origSelBox.bottomRight();
                        newW = std::max(12.0, anchor.x() - pagePos.x());
                        newH = std::max(12.0, anchor.y() - pagePos.y());
                        break;
                }
            }
            double sx = newW / origW;
            double sy = newH / origH;
            if (QApplication::keyboardModifiers() & Qt::ShiftModifier) {
                sx = sy = (std::abs(sx - 1.0) >= std::abs(sy - 1.0)) ? sx : sy;
            }
            for (int i = 0; i < pg.strokes.size() && i < m_beforeEditSnapshot.strokes.size(); ++i) {
                if (m_selectedStrokeIds.contains(pg.strokes[i].id)) {
                    pg.strokes[i] = m_beforeEditSnapshot.strokes[i];
                    for (auto& pt : pg.strokes[i].points) {
                        pt.x = anchor.x() + (pt.x - anchor.x()) * sx;
                        pt.y = anchor.y() + (pt.y - anchor.y()) * sy;
                    }
                }
            }
            for (int i = 0; i < pg.wordHighlights.size() && i < m_beforeEditSnapshot.wordHighlights.size(); ++i) {
                if (m_selectedWordHighlightIds.contains(pg.wordHighlights[i].id)) {
                    pg.wordHighlights[i] = m_beforeEditSnapshot.wordHighlights[i];
                    pg.wordHighlights[i].pos.setX(anchor.x() + (pg.wordHighlights[i].pos.x() - anchor.x()) * sx);
                    pg.wordHighlights[i].pos.setY(anchor.y() + (pg.wordHighlights[i].pos.y() - anchor.y()) * sy);
                    pg.wordHighlights[i].fontSize = std::clamp(m_beforeEditSnapshot.wordHighlights[i].fontSize * sy, 4.5, 72.0);
                    pg.wordHighlights[i].thickness = std::clamp(pg.wordHighlights[i].fontSize * 0.44, 4.5, 16.0);
                }
            }
            for (int i = 0; i < pg.texts.size() && i < m_beforeEditSnapshot.texts.size(); ++i) {
                if (m_selectedTextIds.contains(pg.texts[i].id)) {
                    pg.texts[i] = m_beforeEditSnapshot.texts[i];
                    pg.texts[i].pos.setX(anchor.x() + (pg.texts[i].pos.x() - anchor.x()) * sx);
                    pg.texts[i].pos.setY(anchor.y() + (pg.texts[i].pos.y() - anchor.y()) * sy);
                    pg.texts[i].fontSize = std::clamp(m_beforeEditSnapshot.texts[i].fontSize * sy, 4.5, 72.0);
                }
            }
            for (int i = 0; i < pg.maths.size() && i < m_beforeEditSnapshot.maths.size(); ++i) {
                if (m_selectedMathIds.contains(pg.maths[i].id)) {
                    pg.maths[i] = m_beforeEditSnapshot.maths[i];
                    pg.maths[i].pos.setX(anchor.x() + (pg.maths[i].pos.x() - anchor.x()) * sx);
                    pg.maths[i].pos.setY(anchor.y() + (pg.maths[i].pos.y() - anchor.y()) * sy);
                    pg.maths[i].fontSize = std::clamp(m_beforeEditSnapshot.maths[i].fontSize * sy, 6.5, 64.0);
                }
            }
            const bool soloImageSelected =
                !m_selectedImageIds.isEmpty() && m_selectedStrokeIds.isEmpty() &&
                m_selectedWordHighlightIds.isEmpty() && m_selectedTextIds.isEmpty() &&
                m_selectedMathIds.isEmpty() && m_selectedPlaneIds.isEmpty() && m_selectedTableIds.isEmpty();
            const bool soloPlaneSelected =
                !m_selectedPlaneIds.isEmpty() && m_selectedStrokeIds.isEmpty() &&
                m_selectedWordHighlightIds.isEmpty() && m_selectedTextIds.isEmpty() &&
                m_selectedMathIds.isEmpty() && m_selectedImageIds.isEmpty() && m_selectedTableIds.isEmpty();
            for (int i = 0; i < pg.images.size() && i < m_beforeEditSnapshot.images.size(); ++i) {
                if (m_selectedImageIds.contains(pg.images[i].id)) {
                    const QRectF& origR = m_beforeEditSnapshot.images[i].rect;
                    double imgSx = sx;
                    double imgSy = sy;
                    if (soloImageSelected && !(QApplication::keyboardModifiers() & Qt::AltModifier)) {
                        imgSx = imgSy = std::max(sx, sy);
                    }
                    pg.images[i].rect = QRectF(
                        anchor.x() + (origR.x() - anchor.x()) * imgSx,
                        anchor.y() + (origR.y() - anchor.y()) * imgSy,
                        std::max(16.0, origR.width() * imgSx),
                        std::max(16.0, origR.height() * imgSy));
                }
            }
            for (int i = 0; i < pg.planes.size() && i < m_beforeEditSnapshot.planes.size(); ++i) {
                if (m_selectedPlaneIds.contains(pg.planes[i].id)) {
                    const PlaneItem& origPl = m_beforeEditSnapshot.planes[i];
                    // Always preserve uniform 1:1 geometric scale on coordinate planes (zero aspect deformation!).
                    const double domScale = (std::abs(sx - 1.0) >= std::abs(sy - 1.0)) ? sx : sy;
                    const double uniScale = soloPlaneSelected ? domScale : std::min(sx, sy);
                    const double maxSpan = PlaneRenderer::maxSpanUnits(origPl);
                    const double minPpu = 44.0 / maxSpan;
                    const double maxPpu = 540.0 / maxSpan;
                    const double newPpu = std::clamp(origPl.pixelsPerUnit * uniScale, minPpu, maxPpu);
                    const double actualScale = newPpu / std::max(0.001, origPl.pixelsPerUnit);
                    pg.planes[i] = origPl;
                    pg.planes[i].pixelsPerUnit = newPpu;
                    pg.planes[i].fontSize = std::clamp(origPl.fontSize * std::clamp(actualScale, 0.65, 1.45), 5.0, 14.0);
                    pg.planes[i].originPage = QPointF(
                        anchor.x() + (origPl.originPage.x() - anchor.x()) * actualScale,
                        anchor.y() + (origPl.originPage.y() - anchor.y()) * actualScale);
                }
            }
            for (int i = 0; i < pg.tables.size() && i < m_beforeEditSnapshot.tables.size(); ++i) {
                if (m_selectedTableIds.contains(pg.tables[i].id)) {
                    const TableItem& origTbl = m_beforeEditSnapshot.tables[i];
                    const double uniScale = std::min(sx, sy);
                    const double newScale = std::clamp(origTbl.userScale * uniScale, 0.5, 2.5);
                    const double actualScale = newScale / std::max(0.01, origTbl.userScale);
                    pg.tables[i] = origTbl;
                    pg.tables[i].userScale = newScale;
                    pg.tables[i].pos = QPointF(
                        anchor.x() + (origTbl.pos.x() - anchor.x()) * actualScale,
                        anchor.y() + (origTbl.pos.y() - anchor.y()) * actualScale);
                }
            }
            m_cachedSelBox = selectionBounds(m_activePage);
            m_selBoxDirty = false;
            const QRectF dirtyPage = oldBox.united(m_cachedSelBox).adjusted(-24.0, -24.0, 24.0, 24.0);
            update(pageRectToWidgetRect(m_activePage, dirtyPage).toAlignedRect());
            return;
        }
        if (m_selectionMode == SelectionMode::Rect) {
            const QRectF oldR = QRectF(m_selRectStart, m_selRectEnd).normalized();
            m_selRectEnd = pagePos;
            const QRectF newR = QRectF(m_selRectStart, m_selRectEnd).normalized();
            const QRectF dirtyPage = oldR.united(newR).adjusted(-8.0, -8.0, 8.0, 8.0);
            update(pageRectToWidgetRect(m_activePage, dirtyPage).toAlignedRect());
            return;
        }
        if (!m_lassoPoly.isEmpty() &&
            std::hypot(pagePos.x() - m_lassoPoly.last().x(), pagePos.y() - m_lassoPoly.last().y()) < (2.8 / m_zoom)) {
            return;
        }
        const QRectF oldBounds = m_lassoBoundsPage;
        m_lassoPoly.push_back(pagePos);
        m_lassoBoundsPage = m_lassoBoundsPage.isNull()
                                ? QRectF(pagePos, pagePos)
                                : m_lassoBoundsPage.united(QRectF(pagePos, pagePos));
        const QRectF dirtyPage = oldBounds.united(m_lassoBoundsPage).adjusted(-8.0, -8.0, 8.0, 8.0);
        update(pageRectToWidgetRect(m_activePage, dirtyPage).toAlignedRect());
        return;
    }

    if (m_activeEffectiveTool == ToolKind::PinRegion) {
        const QRectF oldR = QRectF(m_pinRectStart, m_pinRectEnd).normalized();
        m_pinRectEnd = pagePos;
        const QRectF newR = QRectF(m_pinRectStart, m_pinRectEnd).normalized();
        const QRectF dirtyPage = oldR.united(newR).adjusted(-24.0, -32.0, 24.0, 24.0);
        update(pageRectToWidgetRect(m_activePage, dirtyPage).toAlignedRect());
        return;
    }

    if (m_activeEffectiveTool == ToolKind::WritingPen ||
        m_activeEffectiveTool == ToolKind::FreePen ||
        m_activeEffectiveTool == ToolKind::MathPen ||
        m_activeEffectiveTool == ToolKind::Highlighter) {
        const auto& last = m_activeStroke.points.last();
        const double clampedX = std::max(leftMarginPt(), pagePos.x());
        if (std::hypot(clampedX - last.x, pagePos.y() - last.y) >= 0.45) {
            m_activeStroke.points.push_back({clampedX, pagePos.y(), pressure});
            const QRectF localDirty = QRectF(QPointF(last.x, last.y), QPointF(clampedX, pagePos.y())).normalized().adjusted(-20, -20, 20, 20);
            const QRectF widgetDirty(pageToWidget(m_activePage, localDirty.topLeft()),
                                     pageToWidget(m_activePage, localDirty.bottomRight()));
            update(widgetDirty.toAlignedRect());
        }
        return;
    }

    QPointF end(std::max(leftMarginPt(), pagePos.x()), pagePos.y());
    if (m_snapToGrid) {
        end = Beautifier::snapPointToGrid(end, pg.gridSize);
    }
    if (m_guidesVisible && m_snapToGuides) {
        end = snapPointToGuides(m_activePage, end);
    }
    if (QApplication::keyboardModifiers() & Qt::ShiftModifier) {
        if (m_activeEffectiveTool == ToolKind::Line ||
            m_activeEffectiveTool == ToolKind::Arrow ||
            m_activeEffectiveTool == ToolKind::DoubleArrow) {
            end = Beautifier::snapAngle(m_shapeStart, end, 15.0);
        } else if (m_activeEffectiveTool == ToolKind::Rect || m_activeEffectiveTool == ToolKind::Ellipse) {
            const double side = std::max(std::abs(end.x() - m_shapeStart.x()), std::abs(end.y() - m_shapeStart.y()));
            end.setX(m_shapeStart.x() + (end.x() >= m_shapeStart.x() ? side : -side));
            end.setY(m_shapeStart.y() + (end.y() >= m_shapeStart.y() ? side : -side));
        }
    }
    m_shapeEnd = end;
    update(pageRectWidget(m_activePage).toAlignedRect());
}

void CanvasWidget::endPointer() {
    if (!m_drawing || !m_notebook || m_activePage < 0 || m_activePage >= m_notebook->pages.size()) {
        m_drawing = false;
        m_activePage = -1;
        return;
    }
    const int pgIdx = m_activePage;
    Page& pg = m_notebook->pages[pgIdx];

    if (m_activeEffectiveTool == ToolKind::Eraser) {
        if (m_eraseDirty) {
            pushPageSnapshot(pgIdx, QStringLiteral("Borrar"), m_beforeEditSnapshot);
            m_eraseDirty = false;
        }
        m_drawing = false;
        m_activePage = -1;
        return;
    }

    if (m_activeEffectiveTool == ToolKind::WordHighlighter ||
        m_activeEffectiveTool == ToolKind::HighlightEraser) {
        m_drawing = false;
        m_activePage = -1;
        if (m_activeEffectiveTool == ToolKind::HighlightEraser) {
            removeHighlightsInRect(pgIdx, m_shapeStart, m_shapeEnd);
        } else {
            applyWordHighlight(pgIdx, m_shapeStart, m_shapeEnd);
        }
        update();
        return;
    }

    if (m_activeEffectiveTool == ToolKind::Lasso) {
        if (m_draggingSelection) {
            const int targetPage = (m_dragTargetPage >= 0 && m_dragTargetPage < m_notebook->pages.size())
                                       ? m_dragTargetPage
                                       : pgIdx;
            const QPointF totalDelta = (targetPage == pgIdx) ? m_dragTotalDelta : m_dragTargetOffset;
            m_excludeSelectionFromCache = false;
            m_selectionDragCache = QPixmap();
            m_dragTotalDelta = QPointF(0.0, 0.0);
            m_dragTargetOffset = QPointF(0.0, 0.0);
            m_dragTargetPage = -1;
            m_dragSnappedToCenter = false;
            m_draggingSelection = false;
            m_drawing = false;
            m_activePage = -1;
            if (targetPage != pgIdx) {
                moveSelectionToPage(targetPage, totalDelta);
                return;
            }
            if (std::hypot(totalDelta.x(), totalDelta.y()) > 0.01) {
                for (auto& s : pg.strokes) {
                    if (m_selectedStrokeIds.contains(s.id)) {
                        for (auto& pt : s.points) {
                            pt.x += totalDelta.x();
                            pt.y += totalDelta.y();
                        }
                    }
                }
                for (auto& wh : pg.wordHighlights) {
                    if (m_selectedWordHighlightIds.contains(wh.id)) {
                        wh.pos += totalDelta;
                    }
                }
                for (auto& t : pg.texts) {
                    if (m_selectedTextIds.contains(t.id)) {
                        t.pos += totalDelta;
                    }
                }
                for (auto& m : pg.maths) {
                    if (m_selectedMathIds.contains(m.id)) {
                        m.pos += totalDelta;
                    }
                }
                for (auto& im : pg.images) {
                    if (m_selectedImageIds.contains(im.id)) {
                        im.rect.translate(totalDelta);
                    }
                }
                for (auto& pl : pg.planes) {
                    if (m_selectedPlaneIds.contains(pl.id)) {
                        pl.originPage += totalDelta;
                    }
                }
                for (auto& tbl : pg.tables) {
                    if (m_selectedTableIds.contains(tbl.id)) {
                        tbl.pos += totalDelta;
                    }
                }
                pushPageSnapshot(pgIdx, QStringLiteral("Mover selección"), m_beforeEditSnapshot);
            } else {
                invalidatePageCache(pgIdx);
                update(pageRectWidget(pgIdx).toAlignedRect());
            }
            return;
        }
        if (m_scalingSelection) {
            m_excludeSelectionFromCache = false;
            m_scalingSelection = false;
            m_drawing = false;
            m_activePage = -1;
            m_selBoxDirty = true;
            pushPageSnapshot(pgIdx, QStringLiteral("Escalar selección"), m_beforeEditSnapshot);
            return;
        }
        if (m_selectionMode == SelectionMode::Rect) {
            const QRectF rawBox = QRectF(m_selRectStart, m_selRectEnd).normalized();
            const double tapTol = 7.5 / std::clamp(m_zoom, 0.35, 3.0);
            const bool clickOnly = (rawBox.width() < tapTol && rawBox.height() < tapTol);
            const QPointF clickPt = clickOnly ? rawBox.center() : m_selRectStart;
            m_lassoPoly.clear();
            m_lassoBoundsPage = QRectF();
            selectItemsByShape(pgIdx, rawBox, {}, /*isRectMode=*/true, clickOnly, clickPt);
        } else {
            QPolygonF poly;
            poly.reserve(m_lassoPoly.size());
            for (const auto& pt : m_lassoPoly) {
                poly << pt;
            }
            const QRectF polyBounds = poly.boundingRect();
            const double tapTol = 7.5 / std::clamp(m_zoom, 0.35, 3.0);
            const bool clickOnly = (m_lassoPoly.size() < 4) ||
                                   (polyBounds.width() < tapTol && polyBounds.height() < tapTol);
            const QPointF clickPt = m_lassoPoly.isEmpty() ? m_selRectStart : polyBounds.center();
            m_lassoPoly.clear();
            m_lassoBoundsPage = QRectF();
            selectItemsByShape(pgIdx, polyBounds, poly, /*isRectMode=*/false, clickOnly, clickPt);
        }
        m_drawing = false;
        m_activePage = -1;
        update(pageRectWidget(pgIdx).toAlignedRect());
        return;
    }

    if (m_activeEffectiveTool == ToolKind::PinRegion) {
        const QRectF rawBox = QRectF(m_pinRectStart, m_pinRectEnd).normalized()
                                  .intersected(QRectF(0.0, 0.0, pg.width, pg.height));
        m_drawing = false;
        m_activePage = -1;
        m_pinRectStart = QPointF();
        m_pinRectEnd = QPointF();
        update(pageRectWidget(pgIdx).toAlignedRect());
        if (rawBox.width() >= 12.0 && rawBox.height() >= 12.0) {
            const QPixmap snap = capturePageRegion(pgIdx, rawBox, 3.0);
            if (!snap.isNull()) {
                emit regionPinned(snap, rawBox, pgIdx);
            }
        } else {
            emit statusMessage(QStringLiteral("Arrastra un recuadro más grande para fijar el recorte."));
        }
        return;
    }

    if (m_activeEffectiveTool == ToolKind::WritingPen ||
        m_activeEffectiveTool == ToolKind::FreePen ||
        m_activeEffectiveTool == ToolKind::MathPen ||
        m_activeEffectiveTool == ToolKind::Highlighter) {
        Page before = pg;
        if ((m_activeEffectiveTool == ToolKind::WritingPen ||
             m_activeEffectiveTool == ToolKind::FreePen ||
             m_activeEffectiveTool == ToolKind::MathPen) && m_liveSmoothing > 0) {
            m_activeStroke.points = Beautifier::smoothStroke(m_activeStroke.points, m_liveSmoothing);
        }
        if (m_activeEffectiveTool == ToolKind::Highlighter) {
            replaceOverlappedHighlighterStrokes(pg, m_activeStroke);
        }
        pg.strokes.push_back(m_activeStroke);
        const uint64_t addedId = m_activeStroke.id;
        pushPageSnapshot(pgIdx, QStringLiteral("Trazo"), before);

        if (m_activeEffectiveTool == ToolKind::WritingPen) {
            if (m_writingConvertPage != pgIdx) {
                m_pendingWritingIds.clear();
                m_writingConvertPage = pgIdx;
            }
            m_pendingWritingIds.push_back(addedId);
            m_writingConvertTimer.start();
        } else if (m_activeEffectiveTool == ToolKind::MathPen) {
            if (m_mathConvertPage != pgIdx) {
                m_pendingMathIds.clear();
                m_mathConvertPage = pgIdx;
            }
            m_pendingMathIds.push_back(addedId);
            m_mathConvertTimer.start();
        }
        m_drawing = false;
        m_activePage = -1;
        return;
    }

    Page before = pg;
    const QRectF box = QRectF(m_shapeStart, m_shapeEnd).normalized();
    bool added = false;
    if (m_activeEffectiveTool == ToolKind::Line && std::hypot(m_shapeEnd.x() - m_shapeStart.x(), m_shapeEnd.y() - m_shapeStart.y()) > 2.0) {
        pg.strokes.push_back(Beautifier::makeLine(m_shapeStart, m_shapeEnd, m_color, m_strokeWidth));
        added = true;
    } else if ((m_activeEffectiveTool == ToolKind::Arrow || m_activeEffectiveTool == ToolKind::DoubleArrow) &&
               std::hypot(m_shapeEnd.x() - m_shapeStart.x(), m_shapeEnd.y() - m_shapeStart.y()) > 4.0) {
        pg.strokes.append(Beautifier::makeArrow(m_shapeStart, m_shapeEnd,
                                                m_activeEffectiveTool == ToolKind::DoubleArrow,
                                                m_color, m_strokeWidth));
        added = true;
    } else if (m_activeEffectiveTool == ToolKind::Rect && box.width() > 3.0 && box.height() > 3.0) {
        pg.strokes.push_back(Beautifier::makeRect(box, m_color, m_strokeWidth));
        added = true;
    } else if (m_activeEffectiveTool == ToolKind::Ellipse && box.width() > 3.0 && box.height() > 3.0) {
        pg.strokes.push_back(Beautifier::makeEllipse(box, m_color, m_strokeWidth));
        added = true;
    } else if (m_activeEffectiveTool == ToolKind::IsoPatch && box.width() > 24.0 && box.height() > 24.0) {
        pg.strokes.append(Beautifier::makeIsometricPatch(box, pg.gridSize));
        added = true;
    } else if (m_activeEffectiveTool == ToolKind::GridPatch && box.width() > 24.0 && box.height() > 24.0) {
        pg.strokes.append(Beautifier::makeGridPatch(box, pg.gridSize));
        added = true;
    }

    if (added) {
        pushPageSnapshot(pgIdx, QStringLiteral("Figura / Plano"), before);
    }
    m_drawing = false;
    m_activePage = -1;
    update();
}

void CanvasWidget::eraseAtPoint(int pageIdx, const QPointF& pagePos, bool includeLayer0AndImages) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    Page before = m_notebook->pages[pageIdx];
    if (eraseAt(pageIdx, pagePos, includeLayer0AndImages, true)) {
        pushPageSnapshot(pageIdx, QStringLiteral("Borrar"), before);
    }
}

bool CanvasWidget::eraseAt(int pageIdx, const QPointF& pagePos, bool includeLayer0AndImages, bool allowDeleteSlot) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return false;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const double radius = m_eraserRadius;
    const double pad = radius + 12.0;
    QRectF dirtyPageRect(pagePos.x() - pad, pagePos.y() - pad, pad * 2.0, pad * 2.0);
    bool changed = false;

    for (int i = pg.strokes.size() - 1; i >= 0; --i) {
        if (!includeLayer0AndImages && pg.strokes[i].layer == 0) {
            continue;
        }
        const bool wholeUnit = (pg.strokes[i].isShape || pg.strokes[i].isHighlightRect || pg.strokes[i].points.size() <= 1);
        const double bwPad = pg.strokes[i].baseWidth + 6.0;
        QVector<Stroke> pieces;
        if (eraseStrokeByCircle(pg.strokes[i], pagePos, radius, pieces)) {
            if (wholeUnit) {
                dirtyPageRect = dirtyPageRect.united(pg.strokes[i].boundingBox().adjusted(-6.0, -6.0, 6.0, 6.0));
            } else {
                const double localR = radius + bwPad;
                dirtyPageRect = dirtyPageRect.united(QRectF(pagePos.x() - localR, pagePos.y() - localR, localR * 2.0, localR * 2.0));
            }
            pg.strokes.removeAt(i);
            for (int k = 0; k < pieces.size(); ++k) {
                pg.strokes.insert(i + k, std::move(pieces[k]));
            }
            changed = true;
        }
    }

    for (int i = pg.texts.size() - 1; i >= 0; --i) {
        const TextItem& ti = pg.texts[i];
        if (pagePos.y() < ti.pos.y() - radius - 8.0) {
            continue;
        }
        const QRectF tb = textItemBounds(ti, pg.width);
        if (!rectHitsCircle(tb.adjusted(-4.0, -4.0, 4.0, 4.0), pagePos, radius)) {
            continue;
        }
        QVector<TextItem> remaining;
        if (eraseTextCharacters(ti, pg.width, pagePos, radius, remaining)) {
            dirtyPageRect = dirtyPageRect.united(tb.adjusted(-8.0, -8.0, 8.0, 8.0));
            pg.texts.removeAt(i);
            for (int k = 0; k < remaining.size(); ++k) {
                pg.texts.insert(i + k, std::move(remaining[k]));
            }
            changed = true;
        }
    }

    for (int i = pg.wordHighlights.size() - 1; i >= 0; --i) {
        const WordHighlight& wh = pg.wordHighlights[i];
        if (std::abs(wh.pos.y() - pagePos.y()) > wh.fontSize * 2.5 + radius ||
            pagePos.x() < wh.pos.x() - wh.thickness - radius - 8.0) {
            continue;
        }
        const QRectF wb = Beautifier::wordHighlightBounds(wh);
        if (rectHitsCircle(wb, pagePos, radius)) {
            dirtyPageRect = dirtyPageRect.united(wb.adjusted(-6.0, -6.0, 6.0, 6.0));
            pg.wordHighlights.removeAt(i);
            changed = true;
        }
    }

    for (int i = pg.maths.size() - 1; i >= 0; --i) {
        const QRectF mb = MathLayout::bounds(pg.maths[i]).adjusted(-6.0, -6.0, 6.0, 6.0);
        if (!rectHitsCircle(mb, pagePos, radius)) {
            continue;
        }
        bool removeItem = false;
        if (MathLayout::eraseAt(pg.maths[i], pagePos, radius, allowDeleteSlot, removeItem)) {
            dirtyPageRect = dirtyPageRect.united(mb.adjusted(-8.0, -8.0, 14.0, 8.0));
            if (removeItem) {
                pg.maths.removeAt(i);
            } else {
                dirtyPageRect = dirtyPageRect.united(MathLayout::bounds(pg.maths[i]).adjusted(-8.0, -8.0, 14.0, 8.0));
            }
            changed = true;
        }
    }

    if (includeLayer0AndImages) {
        for (int i = pg.images.size() - 1; i >= 0; --i) {
            if (pg.images[i].rect.contains(pagePos)) {
                dirtyPageRect = dirtyPageRect.united(pg.images[i].rect.adjusted(-4.0, -4.0, 4.0, 4.0));
                pg.images.removeAt(i);
                changed = true;
            }
        }
    }

    if (changed) {
        patchPageCacheArea(pageIdx, dirtyPageRect);
        update(pageRectToWidgetRect(pageIdx, dirtyPageRect).toAlignedRect());
    }
    return changed;
}

bool CanvasWidget::eventFilter(QObject* watched, QEvent* event) {
    if (m_inlineEditor && watched == m_inlineEditor && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Escape ||
            ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) &&
             (ke->modifiers() & Qt::ControlModifier))) {
            commitInlineTextEdit();
            setFocus();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CanvasWidget::refreshInlineEditorStyle() {
    if (!m_inlineEditor) {
        return;
    }
    const double dpiY = std::max(72.0, static_cast<double>(logicalDpiY()));
    const double screenPt = std::max(4.5, m_inlineEditFontSize * m_zoom * 72.0 / dpiY);
    QFont f(m_inlineEditFontFamily.isEmpty() ? QStringLiteral("Coming Soon") : m_inlineEditFontFamily);
    f.setPointSizeF(screenPt);
    f.setWeight(QFont::Light);
    m_inlineEditor->setFont(f);
    m_inlineEditor->setStyleSheet(QStringLiteral(
        "QTextEdit { background: rgba(255, 255, 255, 232); color: %1; "
        "border: 1.5px dashed #3b82f6; border-radius: 3px; padding: 0px; }")
        .arg(m_inlineEditColor.name()));
}

void CanvasWidget::updateInlineEditorGeometry() {
    if (!m_inlineEditor || !m_notebook || m_inlineEditPage < 0 || m_inlineEditPage >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[m_inlineEditPage];
    const double maxPageW = std::max(60.0, pg.width - m_inlineEditPagePos.x() - 16.0);
    const int maxW = std::max(64, static_cast<int>(std::ceil(maxPageW * m_zoom)) + 6);
    const int minW = std::min(maxW, std::max(64, static_cast<int>(std::ceil(m_inlineEditFontSize * 4.5 * m_zoom))));

    QTextDocument* doc = m_inlineEditor->document();
    doc->setTextWidth(-1);
    const int idealW = static_cast<int>(std::ceil(doc->idealWidth())) + 22;
    const int w = std::clamp(idealW, minW, maxW);
    doc->setTextWidth(std::max(24, w - 4));
    const int minH = static_cast<int>(std::ceil(m_inlineEditFontSize * 1.45 * m_zoom)) + 8;
    const int h = std::max(minH, static_cast<int>(std::ceil(doc->size().height())) + 8);

    const QPointF wPos = pageToWidget(m_inlineEditPage, m_inlineEditPagePos);
    m_inlineEditor->setGeometry(static_cast<int>(std::round(wPos.x())) - 2,
                                static_cast<int>(std::round(wPos.y())) - 2,
                                w, h);
}

void CanvasWidget::commitInlineTextEdit() {
    if (!m_inlineEditor) {
        return;
    }
    QTextEdit* ed = m_inlineEditor;
    m_inlineEditor = nullptr;
    const QString txt = ed->toPlainText().normalized(QString::NormalizationForm_C);
    ed->setObjectName(QString());
    ed->removeEventFilter(this);
    ed->hide();
    ed->deleteLater();

    const int pgIdx = m_inlineEditPage;
    const uint64_t editId = m_editingTextId;
    m_inlineEditPage = -1;
    m_editingTextId = 0;

    if (!m_notebook || pgIdx < 0 || pgIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pgIdx];

    if (editId != 0) {
        int foundIdx = -1;
        for (int i = 0; i < pg.texts.size(); ++i) {
            if (pg.texts[i].id == editId) {
                foundIdx = i;
                break;
            }
        }
        if (foundIdx >= 0) {
            const TextItem& cur = pg.texts[foundIdx];
            const bool emptyTxt = txt.trimmed().isEmpty();
            const bool modified = emptyTxt || txt != cur.text ||
                                  m_inlineEditColor != cur.color ||
                                  std::abs(m_inlineEditFontSize - cur.fontSize) > 0.05 ||
                                  m_inlineEditFontFamily != cur.fontFamily;
            if (modified) {
                Page before = pg;
                if (emptyTxt) {
                    pg.texts.removeAt(foundIdx);
                    pushPageSnapshot(pgIdx, QStringLiteral("Eliminar texto"), before);
                } else {
                    pg.texts[foundIdx].text = txt;
                    pg.texts[foundIdx].color = m_inlineEditColor;
                    pg.texts[foundIdx].fontSize = m_inlineEditFontSize;
                    pg.texts[foundIdx].fontFamily = m_inlineEditFontFamily;
                    pushPageSnapshot(pgIdx, QStringLiteral("Editar texto"), before);
                }
            } else {
                invalidatePageCache(pgIdx);
                update(pageRectWidget(pgIdx).toAlignedRect());
            }
        }
    } else if (!txt.trimmed().isEmpty()) {
        Page before = pg;
        TextItem ti;
        ti.id = nextItemId();
        ti.pos = m_inlineEditPagePos;
        ti.text = txt;
        ti.color = m_inlineEditColor;
        ti.fontSize = m_inlineEditFontSize;
        ti.fontFamily = m_inlineEditFontFamily;
        pg.texts.push_back(std::move(ti));
        pushPageSnapshot(pgIdx, QStringLiteral("Texto"), before);
    }
}

void CanvasWidget::editOrCreateText(int pageIdx, const QPointF& pagePos) {
    commitInlineTextEdit();
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    int existingIdx = -1;
    for (int i = 0; i < pg.texts.size(); ++i) {
        if (textItemBounds(pg.texts[i], pg.width).adjusted(-4, -4, 4, 4).contains(pagePos)) {
            existingIdx = i;
            break;
        }
    }

    m_inlineEditPage = pageIdx;
    if (existingIdx >= 0) {
        const TextItem& ti = pg.texts[existingIdx];
        m_editingTextId = ti.id;
        m_inlineEditPagePos = ti.pos;
        m_inlineEditFontSize = ti.fontSize;
        m_inlineEditFontFamily = ti.fontFamily;
        m_inlineEditColor = ti.color;
        patchPageCacheArea(pageIdx, textItemBounds(ti, pg.width).adjusted(-8.0, -8.0, 8.0, 8.0));
        update(pageRectWidget(pageIdx).toAlignedRect());
    } else {
        m_editingTextId = 0;
        QPointF pos = m_snapToGrid ? Beautifier::snapPointToGrid(pagePos, pg.gridSize) : pagePos;
        pos.setX(std::clamp(pos.x(), 12.0, std::max(12.0, pg.width - 64.0)));
        pos.setY(std::clamp(pos.y(), 12.0, std::max(12.0, pg.height - 28.0)));
        m_inlineEditPagePos = pos;
        m_inlineEditFontSize = (m_preferredFontSize > 0.0) ? m_preferredFontSize : 15.0;
        m_inlineEditFontFamily = m_textFontFamily;
        m_inlineEditColor = m_color;
    }

    m_inlineEditor = new QTextEdit(this);
    m_inlineEditor->setObjectName(QStringLiteral("inlineTextEditor"));
    m_inlineEditor->setAcceptRichText(false);
    m_inlineEditor->setFrameShape(QFrame::NoFrame);
    m_inlineEditor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_inlineEditor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_inlineEditor->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    m_inlineEditor->document()->setDocumentMargin(0.0);
    m_inlineEditor->setContentsMargins(0, 0, 0, 0);
    if (existingIdx >= 0) {
        m_inlineEditor->setPlainText(pg.texts[existingIdx].text);
        m_inlineEditor->moveCursor(QTextCursor::End);
    }
    m_inlineEditor->installEventFilter(this);
    connect(m_inlineEditor, &QTextEdit::textChanged, this, &CanvasWidget::updateInlineEditorGeometry);
    refreshInlineEditorStyle();
    updateInlineEditorGeometry();
    m_inlineEditor->show();
    m_inlineEditor->setFocus(Qt::MouseFocusReason);
}

void CanvasWidget::editMathItem(int pageIdx, int mathIdx, const QPointF& pagePos) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    if (mathIdx < 0 || mathIdx >= pg.maths.size()) {
        return;
    }

    if (!pagePos.isNull()) {
        const auto targets = MathLayout::hitTargets(pg.maths[mathIdx]);
        for (const auto& t : targets) {
            if (t.isSlot && t.rect.adjusted(-6.0, -6.0, 6.0, 6.0).contains(pagePos)) {
                bool slotOk = false;
                const QString fill = QInputDialog::getText(
                    this, QStringLiteral("Completar espacio en fórmula"),
                    QStringLiteral("Escribe el número, símbolo o expresión para este espacio (ej. 5, n+1, \\infty):"),
                    QLineEdit::Normal, QString(), &slotOk);
                if (!slotOk) {
                    return;
                }
                const QString cleaned = MathLayout::normalizeLatex(fill);
                if (cleaned.isEmpty()) {
                    return;
                }
                Page before = pg;
                if (MathLayout::fillSlotNear(pg.maths[mathIdx], t.rect, cleaned)) {
                    pushPageSnapshot(pageIdx, QStringLiteral("Completar fórmula"), before);
                }
                return;
            }
        }
    }

    emit editMathRequested(pageIdx, pg.maths[mathIdx].id);
}

bool CanvasWidget::updateMathItem(int pageIdx, uint64_t mathId, const QString& newLatex, double fontSize) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return false;
    }
    Page& pg = m_notebook->pages[pageIdx];
    for (int i = 0; i < pg.maths.size(); ++i) {
        if (pg.maths[i].id == mathId) {
            Page before = pg;
            const QString norm = MathLayout::normalizeLatex(newLatex);
            if (norm.isEmpty()) {
                pg.maths.removeAt(i);
            } else {
                pg.maths[i].latex = norm;
                pg.maths[i].fontFamily = m_textFontFamily;
                if (fontSize > 0.0) {
                    pg.maths[i].fontSize = fontSize;
                }
            }
            m_selBoxDirty = true;
            pushPageSnapshot(pageIdx, QStringLiteral("Editar fórmula"), before);
            emit selectionChanged(hasSelection());
            return true;
        }
    }
    return false;
}

void CanvasWidget::insertImage(const QImage& rawImg) {
    if (rawImg.isNull() || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const QImage img = NotebookIO::optimizeImage(rawImg, 1600);
    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    // Fit cleanly to at most 62% of page width and 50% of page height while keeping aspect ratio.
    const double maxW = pg.width * 0.62;
    const double maxH = pg.height * 0.50;
    double w = img.width();
    double h = img.height();
    if (w > maxW || h > maxH || w < 40.0) {
        const double s = std::min(maxW / std::max(1.0, w), maxH / std::max(1.0, h));
        w *= s;
        h *= s;
    }

    const QPointF center = preferredPageInsertionCenter(pgIdx);
    const double minX = leftMarginPt();
    const double x = std::clamp(center.x() - 0.5 * w, minX, std::max(minX, pg.width - w - 12.0));
    const double y = std::clamp(center.y() - 0.5 * h, 24.0, std::max(24.0, pg.height - h - 24.0));

    ImageItem item;
    item.id = nextItemId();
    item.rect = QRectF(x, y, w, h);
    item.image = img;
    pg.images.push_back(item);

    clearSelection(false);
    m_selectedImageIds = {item.id};
    m_selectionPage = pgIdx;
    pushPageSnapshot(pgIdx, QStringLiteral("Insertar imagen"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(true);
    emit statusMessage(QStringLiteral("Imagen insertada. Arrastra para mover o usa la esquina azul para escalar."));
}

void CanvasWidget::pushPageSnapshot(int pageIdx, const QString& label, const Page& beforeState) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const Page& after = m_notebook->pages[pageIdx];
    // Track the most recently written/modified item on this page so Freeform/Text builders open there.
    QRectF recentRect;
    auto considerRecent = [&](const QRectF& b) {
        if (!b.isEmpty()) {
            recentRect = recentRect.isEmpty() ? b : recentRect.united(b);
        }
    };
    QSet<uint64_t> oldIds;
    for (const auto& s : beforeState.strokes) oldIds.insert(s.id);
    for (const auto& t : beforeState.texts) oldIds.insert(t.id);
    for (const auto& m : beforeState.maths) oldIds.insert(m.id);
    for (const auto& pl : beforeState.planes) oldIds.insert(pl.id);
    for (const auto& tbl : beforeState.tables) oldIds.insert(tbl.id);

    for (const auto& s : after.strokes) {
        if (!oldIds.contains(s.id) && !s.isHighlighter) considerRecent(s.boundingBox());
    }
    for (const auto& t : after.texts) {
        if (!oldIds.contains(t.id)) considerRecent(textItemBounds(t, after.width));
    }
    for (const auto& m : after.maths) {
        if (!oldIds.contains(m.id)) considerRecent(MathLayout::bounds(m));
    }
    for (const auto& pl : after.planes) {
        if (!oldIds.contains(pl.id)) considerRecent(PlaneRenderer::bounds(pl));
    }
    for (const auto& tbl : after.tables) {
        if (!oldIds.contains(tbl.id)) considerRecent(TableRenderer::bounds(tbl, after.width));
    }
    if (!recentRect.isEmpty()) {
        m_lastWrittenPage = pageIdx;
        m_lastWrittenRect = recentRect;
    }

    undoStack()->push(new PageSnapshotCommand(this, pageIdx, beforeState, after, label));
    invalidatePageCache(pageIdx);
    update(pageRectWidget(pageIdx).toAlignedRect());
    emit documentModified();
}

QRectF CanvasWidget::selectionBounds(int pageIdx) const {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return {};
    }
    const Page& pg = m_notebook->pages[pageIdx];
    QRectF box;
    for (const auto& s : pg.strokes) {
        if (m_selectedStrokeIds.contains(s.id)) {
            box = box.isEmpty() ? s.boundingBox() : box.united(s.boundingBox());
        }
    }
    for (const auto& wh : pg.wordHighlights) {
        if (m_selectedWordHighlightIds.contains(wh.id)) {
            const QRectF wb = Beautifier::wordHighlightBounds(wh);
            if (!wb.isEmpty()) {
                box = box.isEmpty() ? wb : box.united(wb);
            }
        }
    }
    for (const auto& t : pg.texts) {
        if (m_selectedTextIds.contains(t.id)) {
            const QRectF tb = textItemBounds(t, pg.width);
            box = box.isEmpty() ? tb : box.united(tb);
        }
    }
    for (const auto& m : pg.maths) {
        if (m_selectedMathIds.contains(m.id)) {
            const QRectF mb = MathLayout::bounds(m);
            box = box.isEmpty() ? mb : box.united(mb);
        }
    }
    for (const auto& im : pg.images) {
        if (m_selectedImageIds.contains(im.id)) {
            box = box.isEmpty() ? im.rect : box.united(im.rect);
        }
    }
    for (const auto& pl : pg.planes) {
        if (m_selectedPlaneIds.contains(pl.id)) {
            const QRectF pb = PlaneRenderer::bounds(pl);
            box = box.isEmpty() ? pb : box.united(pb);
        }
    }
    for (const auto& tbl : pg.tables) {
        if (m_selectedTableIds.contains(tbl.id)) {
            const QRectF tb = TableRenderer::bounds(tbl, pg.width);
            box = box.isEmpty() ? tb : box.united(tb);
        }
    }
    return box;
}

bool CanvasWidget::tryFillMathSlot(Page& pg,
                                   const QRectF& targetBounds,
                                   const QString& replacementLatex,
                                   double expandMargin) {
    const QString rep = MathLayout::normalizeLatex(replacementLatex);
    if (rep.isEmpty() || rep == QStringLiteral("\\slot") || pg.maths.isEmpty()) {
        return false;
    }
    int bestMathIdx = -1;
    double bestDist = 1e18;
    const QPointF tc = targetBounds.center();
    const QRectF probe = targetBounds.adjusted(-expandMargin, -expandMargin, expandMargin, expandMargin);

    for (int i = 0; i < pg.maths.size(); ++i) {
        const auto targets = MathLayout::hitTargets(pg.maths[i]);
        for (const auto& t : targets) {
            if (!t.isSlot || !t.rect.intersects(probe)) {
                continue;
            }
            const QPointF sc = t.rect.center();
            double d = std::hypot(sc.x() - tc.x(), sc.y() - tc.y());
            if (t.rect.intersects(targetBounds)) {
                d -= 8.0;
            }
            if (d < bestDist) {
                bestDist = d;
                bestMathIdx = i;
            }
        }
    }
    if (bestMathIdx < 0) {
        return false;
    }
    return MathLayout::fillSlotNear(pg.maths[bestMathIdx], targetBounds, rep);
}

int CanvasWidget::applyRecognizedLinesToPage(int pageIdx, const QVector<RecognizedLine>& lines, const QSet<uint64_t>* limitToIds) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size() || lines.isEmpty()) {
        return 0;
    }
    Page& pg = m_notebook->pages[pageIdx];
    QSet<uint64_t> consumedIds;
    int convertedCount = 0;

    const QFontMetricsF fmRef = metricsInPageCoords(m_textFontFamily, 100.0);
    const double capRatio = std::max(0.45, fmRef.capHeight() / 100.0);
    const double ascentRatio = std::max(0.65, fmRef.ascent() / 100.0);

    for (const auto& rl : lines) {
        if (rl.text.isEmpty()) {
            continue;
        }
        if (tryFillMathSlot(pg, rl.bounds, rl.text, 12.0)) {
            for (uint64_t id : rl.strokeIds) {
                if (!limitToIds || limitToIds->contains(id)) {
                    consumedIds.insert(id);
                }
            }
            ++convertedCount;
            continue;
        }
        QColor inkColor = m_color;
        double inkWidth = m_strokeWidth;
        for (const auto& s : pg.strokes) {
            if (!rl.strokeIds.isEmpty() && s.id == rl.strokeIds.first()) {
                inkColor = s.color;
                inkWidth = s.baseWidth;
                break;
            }
        }

        // Remove Stroke::boundingBox() padding (2 * max(2.0, baseWidth * 1.5)) so small strokes keep true 1:1 height.
        const double bboxPad = std::max(2.0, inkWidth * 1.5);
        const double drawnNetH = std::max(1.5, rl.bounds.height() - 2.0 * bboxPad);
        const double drawnNetW = std::max(1.5, rl.bounds.width() - 2.0 * bboxPad);

        // Determine nearest horizontal line reference on the same band (for comma vs '1' & case checks).
        int bandLineIdx = -1;
        double bandRefFontSize = (m_preferredFontSize > 0.0) ? m_preferredFontSize : 15.0;
        double bandBaseY = rl.baselineY;
        double bestBandXDist = 1e9;
        for (int i = 0; i < pg.texts.size(); ++i) {
            const TextItem& ex = pg.texts[i];
            const QFontMetricsF exFm = metricsInPageCoords(ex.fontFamily, ex.fontSize);
            const double exBaseY = ex.pos.y() + exFm.ascent();
            if (std::abs(exBaseY - rl.baselineY) > std::max(14.0, ex.fontSize * 0.95)) {
                continue;
            }
            const QRectF exBox = textItemBounds(ex, pg.width);
            const double xDist = std::max(0.0, std::max(rl.bounds.left() - exBox.right(), exBox.left() - rl.bounds.right()));
            if (xDist < bestBandXDist && xDist <= 140.0) {
                bestBandXDist = xDist;
                bandLineIdx = i;
                bandRefFontSize = ex.fontSize;
                bandBaseY = exBaseY;
            }
        }

        QString textToApply = Beautifier::normalizeHandwrittenCase(rl.text).normalized(QString::NormalizationForm_C);
        const QString trimmedToken = textToApply.trimmed();

        // Allow adding a handwritten tilde (~ / ¯ / -) directly above an existing 'n'/'N' to turn it into 'ñ'/'Ñ'.
        const bool isTildeMark =
            (rl.strokeIds.size() <= 2 && drawnNetH <= 9.0 && drawnNetW >= 4.0 && drawnNetW <= 34.0 &&
             (trimmedToken == QStringLiteral("-") || trimmedToken == QStringLiteral("—") ||
              trimmedToken == QStringLiteral("~") || trimmedToken == QStringLiteral("_") ||
              trimmedToken == QStringLiteral("¯") || trimmedToken == QStringLiteral("^") ||
              trimmedToken == QStringLiteral("=") || trimmedToken == QStringLiteral("'") ||
              (rl.confidence < 0.60f && trimmedToken.size() <= 2)));
        if (isTildeMark) {
            bool upgradedN = false;
            for (TextItem& ex : pg.texts) {
                const QRectF exBox = textItemBounds(ex, pg.width);
                const QFontMetricsF exFm = metricsInPageCoords(ex.fontFamily, ex.fontSize);
                const double exBaseY = ex.pos.y() + exFm.ascent();
                if (rl.bounds.center().x() < exBox.left() - 3.0 || rl.bounds.center().x() > exBox.right() + 3.0 ||
                    rl.bounds.center().y() > exBaseY - exFm.xHeight() * 0.40 ||
                    rl.bounds.bottom() < ex.pos.y() - 12.0) {
                    continue;
                }
                const QFont f = makeFontInPageCoords(ex.fontFamily, ex.fontSize);
                const double maxW = std::max(40.0, pg.width - ex.pos.x() - 16.0);
                const double lineSpacing = exFm.lineSpacing();
                const QStringList paras = ex.text.split(QLatin1Char('\n'));
                double curY = ex.pos.y();
                int globalOffset = 0;
                int bestIdx = -1;
                double bestDx = 1e9;
                for (int pi = 0; pi < paras.size(); ++pi) {
                    const QString& para = paras[pi];
                    QTextLayout tl(para, f, &dpi72ReferenceDevice());
                    tl.beginLayout();
                    while (true) {
                        QTextLine ln = tl.createLine();
                        if (!ln.isValid()) break;
                        ln.setLineWidth(maxW);
                        const double lineTop = curY;
                        curY += lineSpacing;
                        if (rl.bounds.center().y() >= lineTop - 12.0 && rl.bounds.center().y() <= lineTop + lineSpacing * 0.72) {
                            for (int c = ln.textStart(); c < ln.textStart() + ln.textLength(); ++c) {
                                const QChar ch = para.at(c);
                                if (ch != QLatin1Char('n') && ch != QLatin1Char('N')) continue;
                                const double cMidX = ex.pos.x() + 0.5 * (ln.cursorToX(c) + ln.cursorToX(c + 1));
                                const double dx = std::abs(cMidX - rl.bounds.center().x());
                                if (dx < bestDx && dx <= std::max(8.0, ex.fontSize * 0.65)) {
                                    bestDx = dx;
                                    bestIdx = globalOffset + c;
                                }
                            }
                        }
                    }
                    tl.endLayout();
                    if (para.isEmpty()) curY += lineSpacing;
                    globalOffset += para.size() + 1;
                }
                if (bestIdx >= 0 && bestIdx < ex.text.size()) {
                    ex.text[bestIdx] = (ex.text.at(bestIdx) == QLatin1Char('N')) ? QChar(0x00D1) : QChar(0x00F1);
                    upgradedN = true;
                    break;
                }
            }
            if (upgradedN) {
                for (uint64_t id : rl.strokeIds) {
                    if (!limitToIds || limitToIds->contains(id)) {
                        consumedIds.insert(id);
                    }
                }
                ++convertedCount;
                continue;
            }
        }
        const bool verticalBarAmbiguous =
            (trimmedToken == QStringLiteral("1") || trimmedToken == QStringLiteral("l") ||
             trimmedToken == QStringLiteral("I") || trimmedToken == QStringLiteral("|") ||
             trimmedToken == QStringLiteral("'") || trimmedToken == QStringLiteral("’") ||
             trimmedToken == QStringLiteral("`") || trimmedToken == QStringLiteral("/") ||
             trimmedToken == QStringLiteral(")") || trimmedToken == QStringLiteral(";") ||
             (trimmedToken == QStringLiteral(".") && drawnNetH >= 3.2));
        if (verticalBarAmbiguous) {
            const QFontMetricsF bandFm = metricsInPageCoords(m_textFontFamily, bandRefFontSize);
            const bool isShortMark = (drawnNetH <= std::max(8.5, bandRefFontSize * 0.58)) &&
                                     (drawnNetW <= std::max(8.5, bandRefFontSize * 0.65));
            const bool isLowNearBaseline = (bandLineIdx < 0)
                                               ? (drawnNetH <= 6.8 && drawnNetW <= 6.5)
                                               : (rl.bounds.center().y() >= bandBaseY - bandFm.xHeight() * 0.55);
            if (isShortMark && isLowNearBaseline) {
                textToApply = (drawnNetH <= 2.4 && drawnNetW <= 2.4) ? QStringLiteral(".") : QStringLiteral(",");
            }
        }
        const bool isClosePunct = (textToApply == QStringLiteral(",") || textToApply == QStringLiteral(".") ||
                                   textToApply == QStringLiteral(";") || textToApply == QStringLiteral(":"));

        double fontSize = m_preferredFontSize;
        QRectF tightRef;
        if (fontSize <= 0.0) {
            double targetRatio = capRatio;
            bool hasAlphaNum = false;
            for (QChar ch : textToApply) {
                if (ch.isLetterOrNumber()) {
                    hasAlphaNum = true;
                    break;
                }
            }
            if (hasAlphaNum) {
                tightRef = fmRef.tightBoundingRect(textToApply);
                if (tightRef.height() > 10.0) {
                    targetRatio = std::clamp(tightRef.height() / 100.0, 0.42, 1.15);
                }
            }
            const double rawFontSize = std::clamp(drawnNetH / targetRatio, 4.8, 40.0);
            // Stabilize size across consecutive lines: stay locked to nearby paragraph size if within +/-30%,
            // otherwise snap to comfortable stepped tiers so minor hand jitter doesn't vary line sizes.
            auto stabilizeNoteFontSize = [&](double rawSz) -> double {
                int bestIdx = -1;
                double bestVertDist = 1e9;
                for (int i = 0; i < pg.texts.size(); ++i) {
                    const TextItem& ex = pg.texts[i];
                    const double approxW = std::max(24.0, ex.text.size() * ex.fontSize * 0.52);
                    const double hGap = std::max(0.0, std::max(rl.bounds.left() - (ex.pos.x() + approxW),
                                                               ex.pos.x() - rl.bounds.right()));
                    if (hGap > 96.0) {
                        continue;
                    }
                    const double vDist = std::abs(rl.bounds.center().y() - (ex.pos.y() + ex.fontSize * 0.65));
                    const double maxVertRange = std::max(44.0, ex.fontSize * 3.8);
                    if (vDist <= maxVertRange && vDist < bestVertDist) {
                        bestVertDist = vDist;
                        bestIdx = i;
                    }
                }
                if (bestIdx >= 0) {
                    const double refSz = pg.texts[bestIdx].fontSize;
                    if (std::abs(rawSz - refSz) / std::max(1.0, refSz) <= 0.30) {
                        return refSz;
                    }
                }
                static constexpr double kTiers[] = {7.0, 9.5, 12.5, 16.0, 21.0, 27.0, 33.0};
                static constexpr double kCuts[] = {8.4, 11.4, 14.8, 18.8, 24.5, 30.5};
                for (int t = 0; t < 6; ++t) {
                    if (rawSz < kCuts[t]) {
                        return kTiers[t];
                    }
                }
                return kTiers[6];
            };
            fontSize = stabilizeNoteFontSize(rawFontSize);
        }

        double targetTopY = rl.baselineY - fontSize * ascentRatio;
        if (m_preferredFontSize <= 0.0 && !tightRef.isNull()) {
            const double centerOffsetRatio = (fmRef.ascent() + tightRef.center().y()) / 100.0;
            const double centeredTopY = rl.bounds.center().y() - fontSize * centerOffsetRatio;
            targetTopY = 0.55 * centeredTopY + 0.45 * targetTopY;
        }
        double targetX = rl.bounds.left();
        const double xPadTrim = std::min(bboxPad, rl.bounds.width() * 0.25);
        const double rx0 = rl.bounds.left() + xPadTrim;
        const double rx1 = rl.bounds.right() - xPadTrim;
        const double rcx = rl.bounds.center().x();

        int sameLineIdx = -1;
        int leftSameWordIdx = -1;
        double bestLeftSameGap = 1e9;
        int rightSameWordIdx = -1;
        double bestRightSameGap = 1e9;
        int insideIdx = -1;
        int nextWordMergeIdx = -1;
        double bestNextWordGap = 1e9;

        for (int i = 0; i < pg.texts.size(); ++i) {
            const TextItem& ex = pg.texts[i];
            const QFontMetricsF exFm = metricsInPageCoords(ex.fontFamily, ex.fontSize);
            const double exBaseY = ex.pos.y() + exFm.ascent();
            if (isClosePunct) {
                const double descAllow = std::clamp(std::max(ex.fontSize, fontSize) * 0.68, 9.5, 14.5);
                if (rl.baselineY < exBaseY - ex.fontSize * 0.35 || rl.baselineY > exBaseY + descAllow) {
                    continue;
                }
            } else {
                const double lineYTol = std::clamp(std::min(fontSize, ex.fontSize) * 0.36, 5.0, 10.5);
                if (std::abs(exBaseY - rl.baselineY) > lineYTol) {
                    continue;
                }
            }
            const QRectF exBox = textItemBounds(ex, pg.width);
            if (std::abs(rx0 - exBox.right()) <= std::max(40.0, ex.fontSize * 3.5) ||
                std::abs(exBox.left() - rx1) <= std::max(40.0, ex.fontSize * 3.5) ||
                (rx1 >= exBox.left() && rx0 <= exBox.right())) {
                sameLineIdx = i;
            }
            if (ex.text.contains(QLatin1Char('\n'))) {
                continue;
            }

            // Tight proximity thresholds: only glue to a word when written literally right next to it.
            const double sameWordThreshold = std::clamp(ex.fontSize * 0.34, 4.0, 8.5);
            const double nextWordThreshold = std::clamp(ex.fontSize * 1.15, 14.0, 26.0);
            const double overlapMargin = std::clamp(ex.fontSize * 0.25, 3.0, 6.5);

            const double gapRight = rx0 - exBox.right();
            const double gapLeft = exBox.left() - rx1;

            if (gapRight >= -overlapMargin && gapRight <= sameWordThreshold && std::abs(gapRight) < std::abs(bestLeftSameGap)) {
                bestLeftSameGap = gapRight;
                leftSameWordIdx = i;
            }
            if (gapLeft >= -overlapMargin && gapLeft <= sameWordThreshold && std::abs(gapLeft) < std::abs(bestRightSameGap)) {
                bestRightSameGap = gapLeft;
                rightSameWordIdx = i;
            }
            if (rcx >= exBox.left() && rcx <= exBox.right() && gapRight < -overlapMargin && gapLeft < -overlapMargin) {
                insideIdx = i;
            }
            if (gapRight > sameWordThreshold && gapRight <= nextWordThreshold && gapRight < bestNextWordGap) {
                bestNextWordGap = gapRight;
                nextWordMergeIdx = i;
            }
        }

        // Attach punctuation marks cleanly without spaces when written near a word end.
        if (isClosePunct && leftSameWordIdx < 0 && nextWordMergeIdx >= 0) {
            leftSameWordIdx = nextWordMergeIdx;
            nextWordMergeIdx = -1;
        }

        auto isAllUpperWord = [](const QString& w) {
            int uppers = 0;
            for (QChar ch : w) {
                if (ch.isLower()) return false;
                if (ch.isUpper()) ++uppers;
            }
            return uppers >= 2;
        };
        auto isAmbiguousCaseLetter = [](QChar ch) {
            const QChar u = ch.toUpper();
            return u == QLatin1Char('C') || u == QLatin1Char('K') || u == QLatin1Char('O') ||
                   u == QLatin1Char('P') || u == QLatin1Char('S') || u == QLatin1Char('U') ||
                   u == QLatin1Char('V') || u == QLatin1Char('W') || u == QLatin1Char('X') ||
                   u == QLatin1Char('Z');
        };
        auto lastWordIsAllUpper = [&](const QString& txt) {
            const QString trimmed = txt.trimmed();
            const int sp = trimmed.lastIndexOf(QLatin1Char(' '));
            return isAllUpperWord((sp >= 0) ? trimmed.mid(sp + 1) : trimmed);
        };

        // Prevent spurious uppercase when replacing/inserting a single letter or mid-sentence ambiguous word.
        if (leftSameWordIdx >= 0 && !isClosePunct && !lastWordIsAllUpper(pg.texts[leftSameWordIdx].text)) {
            textToApply = textToApply.toLower();
        } else if (insideIdx >= 0 && !isAllUpperWord(pg.texts[insideIdx].text)) {
            textToApply = textToApply.toLower();
        } else if (!textToApply.isEmpty() && textToApply.at(0).isUpper() && isAmbiguousCaseLetter(textToApply.at(0))) {
            const int prevIdx = (nextWordMergeIdx >= 0) ? nextWordMergeIdx : sameLineIdx;
            bool afterSentenceEnd = (prevIdx < 0);
            if (prevIdx >= 0) {
                const QString prevTrim = pg.texts[prevIdx].text.trimmed();
                afterSentenceEnd = prevTrim.isEmpty() || prevTrim.endsWith(QLatin1Char('.')) ||
                                   prevTrim.endsWith(QLatin1Char('?')) || prevTrim.endsWith(QLatin1Char('!'));
            }
            const bool isSingleAmbiguousLowerHeight =
                (textToApply.size() == 1 && drawnNetH <= bandRefFontSize * 0.72);
            const bool midSentenceSmallCap =
                (prevIdx >= 0 && !afterSentenceEnd && drawnNetH <= bandRefFontSize * 0.78);
            if (isSingleAmbiguousLowerHeight || midSentenceSmallCap) {
                textToApply[0] = textToApply.at(0).toLower();
            }
        }

        if (leftSameWordIdx >= 0 && rightSameWordIdx >= 0 && leftSameWordIdx != rightSameWordIdx) {
            // Stitch fragment bridging a missing middle letter between two parts ("Va" + "i" + "nereta" -> "Vainereta").
            TextItem& leftEx = pg.texts[leftSameWordIdx];
            const TextItem rightEx = pg.texts[rightSameWordIdx];
            leftEx.text += textToApply + rightEx.text;
            pg.texts.removeAt(rightSameWordIdx);
        } else if (leftSameWordIdx >= 0) {
            // Append directly to incomplete/edited word or punctuation with no extra space.
            pg.texts[leftSameWordIdx].text += textToApply;
        } else if (rightSameWordIdx >= 0) {
            // Prepend directly before existing word with no extra space.
            TextItem& ex = pg.texts[rightSameWordIdx];
            const QFontMetricsF exFm = metricsInPageCoords(ex.fontFamily, ex.fontSize);
            ex.text = textToApply + ex.text;
            ex.pos.setX(std::max(12.0, std::min(rx0, ex.pos.x() - exFm.horizontalAdvance(textToApply))));
        } else if (insideIdx >= 0) {
            // Insert directly into matching character position / gap inside existing TextItem.
            TextItem& ex = pg.texts[insideIdx];
            const QFontMetricsF exFm = metricsInPageCoords(ex.fontFamily, ex.fontSize);
            int insertPos = ex.text.size();
            double bestDist = 1e9;
            for (int c = 0; c <= ex.text.size(); ++c) {
                const double cx = ex.pos.x() + exFm.horizontalAdvance(ex.text.left(c));
                const double d = std::abs(cx - rcx);
                if (d < bestDist) {
                    bestDist = d;
                    insertPos = c;
                }
            }
            if (insertPos > 0 && insertPos <= ex.text.size() && ex.text.at(insertPos - 1).isSpace()) {
                ex.text.insert(insertPos - 1, textToApply);
            } else {
                ex.text.insert(insertPos, textToApply);
            }
        } else if (nextWordMergeIdx >= 0) {
            // Separated word on the same line -> keep single space separation.
            pg.texts[nextWordMergeIdx].text += QStringLiteral(" ") + textToApply;
        } else {
            if (sameLineIdx >= 0) {
                const TextItem& ex = pg.texts[sameLineIdx];
                const QFontMetricsF exFm = metricsInPageCoords(ex.fontFamily, ex.fontSize);
                const double exBaseY = ex.pos.y() + exFm.ascent();
                fontSize = ex.fontSize;
                targetTopY = exBaseY - fontSize * ascentRatio;
            } else {
                targetTopY = std::round(targetTopY / 2.0) * 2.0;
                for (const auto& ex : pg.texts) {
                    if (std::abs(ex.pos.x() - targetX) < 6.0 &&
                        std::abs(ex.pos.y() - targetTopY) >= fontSize * 1.05 &&
                        std::abs(ex.pos.y() - targetTopY) < fontSize * 2.4) {
                        targetX = ex.pos.x();
                        break;
                    }
                }
            }

            TextItem ti;
            ti.id = nextItemId();
            ti.pos = QPointF(std::max(12.0, targetX), std::max(12.0, targetTopY));
            ti.text = textToApply;
            ti.color = inkColor;
            ti.fontSize = fontSize;
            ti.fontFamily = m_textFontFamily;
            pg.texts.push_back(std::move(ti));
        }

        for (uint64_t id : rl.strokeIds) {
            if (!limitToIds || limitToIds->contains(id)) {
                consumedIds.insert(id);
            }
        }
        ++convertedCount;
    }

    for (int i = pg.strokes.size() - 1; i >= 0; --i) {
        if (consumedIds.contains(pg.strokes[i].id)) {
            pg.strokes.removeAt(i);
        }
    }
    return convertedCount;
}

void CanvasWidget::commitPendingWriting() {
    if (!m_recognizer || !m_recognizer->isReady() || !m_notebook ||
        m_writingConvertPage < 0 || m_writingConvertPage >= m_notebook->pages.size() || m_pendingWritingIds.isEmpty()) {
        m_pendingWritingIds.clear();
        return;
    }
    const int pgIdx = m_writingConvertPage;
    Page& pg = m_notebook->pages[pgIdx];
    const QSet<uint64_t> pendingSet(m_pendingWritingIds.begin(), m_pendingWritingIds.end());
    m_pendingWritingIds.clear();

    QVector<Stroke> subset;
    for (const auto& s : pg.strokes) {
        if (pendingSet.contains(s.id)) {
            subset.push_back(s);
        }
    }
    if (subset.isEmpty()) {
        return;
    }

    const auto lines = m_recognizer->recognizeStrokes(subset);
    if (lines.isEmpty()) {
        return;
    }
    Page before = pg;
    if (applyRecognizedLinesToPage(pgIdx, lines, &pendingSet) > 0) {
        pushPageSnapshot(pgIdx, QStringLiteral("Escribir a texto"), before);
        emit statusMessage(QStringLiteral("Convertido: \"%1\"").arg(lines.first().text));
    }
}

void CanvasWidget::convertHandwritingToText() {
    if (!m_recognizer || !m_recognizer->isReady()) {
        emit statusMessage(QStringLiteral("El motor de reconocimiento de escritura no está cargado."));
        return;
    }
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = (m_selectionPage >= 0 && !m_selectedStrokeIds.isEmpty()) ? m_selectionPage : visibleCenterPage();
    if (pgIdx < 0 || pgIdx >= m_notebook->pages.size()) {
        return;
    }

    Page& pg = m_notebook->pages[pgIdx];
    QVector<Stroke> targetStrokes;
    QSet<uint64_t> limitSet;
    const bool usingSelection = (!m_selectedStrokeIds.isEmpty() && m_selectionPage == pgIdx);

    if (usingSelection) {
        for (const auto& s : pg.strokes) {
            if (m_selectedStrokeIds.contains(s.id)) {
                targetStrokes.push_back(s);
                limitSet.insert(s.id);
            }
        }
    } else {
        targetStrokes = pg.strokes;
    }

    const auto lines = m_recognizer->recognizeStrokes(targetStrokes);
    if (lines.isEmpty()) {
        emit statusMessage(QStringLiteral("No se detectaron trazos manuscritos para convertir."));
        return;
    }

    Page before = pg;
    const int count = applyRecognizedLinesToPage(pgIdx, lines, usingSelection ? &limitSet : nullptr);
    if (count > 0) {
        m_selectedStrokeIds.clear();
        m_pendingWritingIds.clear();
        emit selectionChanged(false);
        pushPageSnapshot(pgIdx, QStringLiteral("Pasar escritura a texto"), before);
        emit statusMessage(QStringLiteral("Se convirtieron %1 línea(s) a fuente '%2'.").arg(count).arg(m_textFontFamily));
    }
}

int CanvasWidget::applyRecognizedMathsToPage(int pageIdx, const QVector<RecognizedMath>& maths, const QSet<uint64_t>* limitToIds) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size() || maths.isEmpty()) {
        return 0;
    }
    Page& pg = m_notebook->pages[pageIdx];
    QSet<uint64_t> consumedIds;
    int converted = 0;

    QVector<RecognizedMath> orderedMaths = maths;
    std::sort(orderedMaths.begin(), orderedMaths.end(), [](const RecognizedMath& a, const RecognizedMath& b) {
        if (std::abs(a.bounds.left() - b.bounds.left()) > 4.0) {
            return a.bounds.left() < b.bounds.left();
        }
        return a.bounds.top() < b.bounds.top();
    });

    auto resolveMathFontSize = [&](const RecognizedMath& rm) -> double {
        if (m_preferredFontSize > 0.0) {
            return std::clamp(m_preferredFontSize, 6.5, 64.0);
        }
        const double rawSz = std::clamp(rm.estimatedFontSize, 8.0, 48.0);
        int bestIdx = -1;
        double bestDist = 1e9;
        for (int i = 0; i < pg.maths.size(); ++i) {
            const QRectF b = MathLayout::bounds(pg.maths[i]);
            const double hGap = std::max(0.0, std::max(rm.bounds.left() - b.right(), b.left() - rm.bounds.right()));
            const double vDist = std::abs(rm.bounds.center().y() - b.center().y());
            if (hGap <= 160.0 && vDist <= 68.0 && (hGap + vDist) < bestDist) {
                bestDist = hGap + vDist;
                bestIdx = i;
            }
        }
        if (bestIdx >= 0) {
            const double refSz = pg.maths[bestIdx].fontSize;
            if (std::abs(rawSz - refSz) / std::max(1.0, refSz) <= 0.30) {
                return refSz;
            }
        }
        static constexpr double kTiers[] = {10.0, 12.0, 15.0, 19.0, 24.0, 30.0};
        static constexpr double kCuts[] = {11.0, 13.5, 17.0, 21.5, 27.0};
        for (int t = 0; t < 5; ++t) {
            if (rawSz < kCuts[t]) {
                return kTiers[t];
            }
        }
        return kTiers[5];
    };

    auto hasInkBarrierBetween = [&](const QRectF& boxA, const QRectF& boxB, const QVector<uint64_t>& excludeIds) -> bool {
        if (boxA.intersects(boxB)) {
            return false;
        }
        const QLineF spanLine(boxA.center(), boxB.center());
        const QRectF corridor = boxA.united(boxB).adjusted(-2.0, -2.0, 2.0, 2.0);
        for (const auto& s : pg.strokes) {
            if (s.isHighlighter || s.isHighlightRect || s.isFillWhite || s.layer == 0 ||
                s.points.size() < 2 || excludeIds.contains(s.id)) {
                continue;
            }
            const QRectF sb = s.boundingBox();
            if (!s.isShape && std::max(sb.width(), sb.height()) < 18.0) {
                continue;
            }
            if (!sb.intersects(corridor)) {
                continue;
            }
            for (int k = 1; k < s.points.size(); ++k) {
                const QLineF seg(s.points[k - 1].x, s.points[k - 1].y, s.points[k].x, s.points[k].y);
                QPointF hit;
                if (spanLine.intersects(seg, &hit) == QLineF::BoundedIntersection) {
                    return true;
                }
            }
        }
        return false;
    };

    auto tryContextualMathEdit = [&](const RecognizedMath& rm, const QColor& inkColor) -> bool {
        if (pg.maths.isEmpty()) {
            return false;
        }
        struct Candidate {
            int idx = -1;
            double score = 1e18;
        };
        QVector<Candidate> candidates;
        for (int i = 0; i < pg.maths.size(); ++i) {
            const QRectF itemBox = MathLayout::bounds(pg.maths[i]);
            const double hPad = std::max(12.0, pg.maths[i].fontSize * 1.05);
            const double vPad = std::max(10.0, pg.maths[i].fontSize * 0.95);
            const QRectF probe = itemBox.adjusted(-hPad, -vPad, hPad, vPad);
            if (!probe.intersects(rm.bounds)) {
                continue;
            }
            if (hasInkBarrierBetween(itemBox, rm.bounds, rm.strokeIds)) {
                continue;
            }
            const bool touchesItem = itemBox.adjusted(-3.0, -3.0, 3.0, 3.0).intersects(rm.bounds);
            const bool isSmallAppendage = (rm.latex.size() <= 4 || rm.latex == QStringLiteral("()"));
            // Keep separate multi-token formulas independent; only contextualize overlapping edits or compact appendages.
            if (!touchesItem && !isSmallAppendage) {
                continue;
            }
            if (inkColor != pg.maths[i].color && !touchesItem && rm.latex.size() >= 3 && rm.latex != QStringLiteral("()")) {
                continue;
            }
            const double dx = std::max({0.0, itemBox.left() - rm.bounds.right(), rm.bounds.left() - itemBox.right()});
            const double dy = std::max({0.0, itemBox.top() - rm.bounds.bottom(), rm.bounds.top() - itemBox.bottom()});
            double dist = std::hypot(dx, dy);
            if (itemBox.intersects(rm.bounds)) {
                dist -= 10.0;
            }
            candidates.push_back({i, dist});
        }
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return a.score < b.score;
        });
        for (const auto& c : candidates) {
            MathItem updated = pg.maths[c.idx];
            double shiftX = 0.0;
            if (MathLayout::applyContextualEdit(updated, rm.bounds, rm.latex, shiftX)) {
                updated.pos.setX(std::clamp(updated.pos.x() + shiftX, 12.0, std::max(12.0, pg.width - 24.0)));
                const QRectF ub = MathLayout::bounds(updated);
                updated.pos.setY(std::clamp(updated.pos.y(), 12.0, std::max(12.0, pg.height - ub.height() - 12.0)));
                pg.maths[c.idx] = std::move(updated);
                return true;
            }
        }
        return false;
    };

    for (const auto& rm : orderedMaths) {
        if (rm.latex.isEmpty()) {
            continue;
        }
        bool anyStrokeStillExists = false;
        QColor inkColor = m_color;
        double inkWidth = m_strokeWidth;
        for (const auto& s : pg.strokes) {
            if (rm.strokeIds.contains(s.id)) {
                anyStrokeStillExists = true;
                inkColor = s.color;
                inkWidth = s.baseWidth;
                break;
            }
        }
        if (!anyStrokeStillExists) {
            continue;
        }

        RecognizedMath adjRm = rm;
        if (rm.strokeIds.size() == 1) {
            const QString tok = rm.latex.trimmed();
            const bool ambigComma =
                (tok == QStringLiteral("1") || tok == QStringLiteral("l") || tok == QStringLiteral("I") ||
                 tok == QStringLiteral("|") || tok == QStringLiteral("/") || tok == QStringLiteral("'") ||
                 tok == QStringLiteral("’") || tok == QStringLiteral("`") || tok == QStringLiteral(")") ||
                 tok == QStringLiteral(";"));
            if (ambigComma) {
                const double bboxPad = std::max(2.0, inkWidth * 1.5);
                const double drawnNetH = std::max(1.0, rm.bounds.height() - 2.0 * bboxPad);
                const double drawnNetW = std::max(1.0, rm.bounds.width() - 2.0 * bboxPad);
                double bestXDist = 1e9;
                int nearIdx = -1;
                QRectF nearBox;
                for (int k = 0; k < pg.maths.size(); ++k) {
                    const QRectF kb = MathLayout::bounds(pg.maths[k]);
                    const double vOv = std::min(kb.bottom(), rm.bounds.bottom()) - std::max(kb.top(), rm.bounds.top());
                    if (vOv < -8.0) continue;
                    const double xDist = std::max({0.0, rm.bounds.left() - kb.right(), kb.left() - rm.bounds.right()});
                    if (xDist < bestXDist && xDist <= 140.0) {
                        bestXDist = xDist;
                        nearIdx = k;
                        nearBox = kb;
                    }
                }
                const double bandFontSize = (nearIdx >= 0) ? pg.maths[nearIdx].fontSize
                                                           : ((m_preferredFontSize > 0.0) ? m_preferredFontSize : 15.0);
                const bool smallSingle = (drawnNetH <= std::max(9.0, bandFontSize * 0.56)) &&
                                         (drawnNetW <= std::max(8.5, bandFontSize * 0.60));
                const bool lowPos = (nearIdx < 0)
                                        ? (drawnNetH <= 7.0 && drawnNetW <= 6.5)
                                        : (rm.bounds.top() >= nearBox.top() + nearBox.height() * 0.35 &&
                                           rm.bounds.center().y() >= nearBox.center().y() - 1.0 &&
                                           drawnNetH <= std::max(8.5, nearBox.height() * 0.62));
                if (smallSingle && lowPos) {
                    adjRm.latex = (drawnNetH <= 2.4 && drawnNetW <= 2.4) ? QStringLiteral(".") : QStringLiteral(",");
                }
            }
        }

        if (!tryFillMathSlot(pg, adjRm.bounds, adjRm.latex, 16.0) && !tryContextualMathEdit(adjRm, inkColor)) {
            MathItem mi;
            mi.id = nextItemId();
            mi.latex = adjRm.latex;
            mi.color = inkColor;
            mi.fontSize = resolveMathFontSize(adjRm);
            mi.fontFamily = m_textFontFamily;
            mi.pos = QPointF(std::max(12.0, adjRm.bounds.left()), std::max(12.0, adjRm.bounds.top()));

            // Center vertically relative to the handwritten equation box, and align gently with same-row equations.
            const QRectF b = MathLayout::bounds(mi);
            const double dy = adjRm.bounds.center().y() - b.center().y();
            mi.pos.setY(std::clamp(mi.pos.y() + dy * 0.85, 12.0, std::max(12.0, pg.height - b.height() - 12.0)));

            const QRectF placedBox = MathLayout::bounds(mi);
            for (const auto& ex : pg.maths) {
                if (std::abs(ex.fontSize - mi.fontSize) > 2.5) {
                    continue;
                }
                const QRectF exBox = MathLayout::bounds(ex);
                const double rowDy = exBox.center().y() - placedBox.center().y();
                if (std::abs(rowDy) <= 9.0) {
                    mi.pos.setY(std::clamp(mi.pos.y() + rowDy, 12.0, std::max(12.0, pg.height - placedBox.height() - 12.0)));
                    break;
                }
            }

            pg.maths.push_back(std::move(mi));
        }
        for (uint64_t id : rm.strokeIds) {
            if (!limitToIds || limitToIds->contains(id)) {
                consumedIds.insert(id);
            }
        }
        ++converted;
    }

    for (int i = pg.strokes.size() - 1; i >= 0; --i) {
        if (consumedIds.contains(pg.strokes[i].id)) {
            pg.strokes.removeAt(i);
        }
    }
    return converted;
}

void CanvasWidget::commitPendingMath() {
    if (!m_mathRecognizer || !m_mathRecognizer->isReady() || !m_notebook ||
        m_mathConvertPage < 0 || m_mathConvertPage >= m_notebook->pages.size() || m_pendingMathIds.isEmpty()) {
        m_pendingMathIds.clear();
        return;
    }
    const int pgIdx = m_mathConvertPage;
    const Page& pg = m_notebook->pages[pgIdx];
    const QSet<uint64_t> pendingSet(m_pendingMathIds.begin(), m_pendingMathIds.end());
    m_pendingMathIds.clear();

    QVector<Stroke> subset;
    for (const auto& s : pg.strokes) {
        if (pendingSet.contains(s.id)) {
            subset.push_back(s);
        }
    }
    if (subset.isEmpty()) {
        return;
    }

    emit statusMessage(QStringLiteral("Reconociendo ecuación..."));
    const uint64_t gen = m_mathGeneration.load();
    QPointer<CanvasWidget> self(this);
    MathRecognizer* recognizer = m_mathRecognizer;
    const HandwritingRecognizer* htrFallback = m_recognizer;

    std::thread([self, recognizer, htrFallback, subset = std::move(subset), pendingSet, pgIdx, gen]() mutable {
        if (!recognizer) {
            return;
        }
        QVector<RecognizedMath> maths = recognizer->recognizeStrokes(subset, htrFallback);
        QMetaObject::invokeMethod(
            qApp,
            [self, maths = std::move(maths), pendingSet, pgIdx, gen]() mutable {
                if (!self || gen != self->m_mathGeneration.load() || !self->m_notebook ||
                    pgIdx < 0 || pgIdx >= self->m_notebook->pages.size()) {
                    return;
                }
                if (maths.isEmpty()) {
                    return;
                }
                Page before = self->m_notebook->pages[pgIdx];
                if (self->applyRecognizedMathsToPage(pgIdx, maths, &pendingSet) > 0) {
                    self->pushPageSnapshot(pgIdx, QStringLiteral("Fórmula matemática"), before);
                    emit self->statusMessage(QStringLiteral("Ecuación convertida: %1").arg(maths.first().latex));
                }
            },
            Qt::QueuedConnection);
    }).detach();
}

void CanvasWidget::convertHandwritingToMath() {
    if (!m_mathRecognizer || !m_mathRecognizer->isReady()) {
        emit statusMessage(QStringLiteral("El motor matemático no está cargado."));
        return;
    }
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = (m_selectionPage >= 0 && !m_selectedStrokeIds.isEmpty()) ? m_selectionPage : visibleCenterPage();
    if (pgIdx < 0 || pgIdx >= m_notebook->pages.size()) {
        return;
    }

    Page& pg = m_notebook->pages[pgIdx];
    QVector<Stroke> targetStrokes;
    QSet<uint64_t> limitSet;
    const bool usingSelection = (!m_selectedStrokeIds.isEmpty() && m_selectionPage == pgIdx);
    if (usingSelection) {
        for (const auto& s : pg.strokes) {
            if (m_selectedStrokeIds.contains(s.id)) {
                targetStrokes.push_back(s);
                limitSet.insert(s.id);
            }
        }
    } else {
        targetStrokes = pg.strokes;
    }
    if (targetStrokes.isEmpty()) {
        return;
    }

    QVector<RecognizedMath> maths = m_mathRecognizer->recognizeStrokes(targetStrokes, m_recognizer);
    if (maths.isEmpty()) {
        emit statusMessage(QStringLiteral("No se detectó una expresión matemática."));
        return;
    }
    Page before = pg;
    const int count = applyRecognizedMathsToPage(pgIdx, maths, usingSelection ? &limitSet : nullptr);
    if (count > 0) {
        m_selectedStrokeIds.clear();
        m_pendingMathIds.clear();
        emit selectionChanged(false);
        pushPageSnapshot(pgIdx, QStringLiteral("Pasar a fórmula"), before);
        emit statusMessage(QStringLiteral("Convertida(s) %1 fórmula(s) en fuente '%2'.").arg(count).arg(m_textFontFamily));
    }
}

void CanvasWidget::insertMathLatex(const QString& latex, double fontSizePt) {
    const QString norm = MathLayout::normalizeLatex(latex);
    if (norm.isEmpty() || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    const QPointF center = preferredPageInsertionCenter(pgIdx);

    MathItem mi;
    mi.id = nextItemId();
    mi.latex = norm;
    mi.color = m_color;
    const double resolvedSize = (fontSizePt > 0.0)
                                    ? fontSizePt
                                    : ((m_preferredFontSize > 0.0) ? m_preferredFontSize : 15.0);
    mi.fontSize = std::clamp(resolvedSize, 6.5, 64.0);
    mi.fontFamily = m_textFontFamily;
    mi.pos = QPointF(std::clamp(center.x() - 45.0, leftMarginPt(), std::max(leftMarginPt(), pg.width - 140.0)),
                     std::clamp(center.y() - 18.0, 24.0, pg.height - 60.0));
    pg.maths.push_back(mi);

    clearSelection(false);
    m_selectedMathIds = {mi.id};
    m_selectionPage = pgIdx;
    pushPageSnapshot(pgIdx, QStringLiteral("Insertar fórmula"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(true);
    emit statusMessage(QStringLiteral("Símbolo / fórmula insertada (%1 pt). Arrástrala para ubicarla.").arg(QString::number(mi.fontSize, 'g', 3)));
}

void CanvasWidget::insertComposedMathItems(QVector<MathItem> items, bool preservePagePositions) {
    if (items.isEmpty() || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    if (items.size() == 1 && !preservePagePositions) {
        insertMathLatex(items.first().latex, items.first().fontSize);
        return;
    }

    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    clearSelection(false);
    m_selectionPage = pgIdx;
    for (auto& m : items) {
        m.latex = MathLayout::normalizeLatex(m.latex);
        if (m.latex.isEmpty()) {
            continue;
        }
        if (m.fontFamily.isEmpty()) {
            m.fontFamily = m_textFontFamily;
        }
        m.id = nextItemId();
        m.pos = QPointF(std::clamp(m.pos.x(), leftMarginPt(), std::max(leftMarginPt(), pg.width - 36.0)),
                        std::clamp(m.pos.y(), 12.0, std::max(14.0, pg.height - 24.0)));
        pg.maths.push_back(m);
        m_selectedMathIds.insert(m.id);
    }
    if (m_selectedMathIds.isEmpty()) {
        return;
    }
    m_selBoxDirty = true;
    pushPageSnapshot(pgIdx, QStringLiteral("Insertar fórmulas compuestas"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(hasSelection());
    emit statusMessage(QStringLiteral("Composición de fórmulas insertada (%1 pieza(s)).").arg(m_selectedMathIds.size()));
}

bool CanvasWidget::wrapSelectedMathInDelimiters(const QString& openDelim, const QString& closeDelim) {
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() ||
        m_selectedMathIds.isEmpty()) {
        return false;
    }
    Page& pg = m_notebook->pages[m_selectionPage];
    Page before = pg;
    QVector<int> selIndices;
    for (int i = 0; i < pg.maths.size(); ++i) {
        if (m_selectedMathIds.contains(pg.maths[i].id)) {
            selIndices.push_back(i);
        }
    }
    if (selIndices.isEmpty()) {
        return false;
    }

    if (selIndices.size() == 1) {
        MathItem& m = pg.maths[selIndices.first()];
        const QString prev = MathLayout::normalizeLatex(m.latex);
        const QString wrapped = MathLayout::wrapInScaledDelimiters(prev, openDelim, closeDelim);
        if (!wrapped.isEmpty() && wrapped != prev) {
            m.latex = wrapped;
            m_selBoxDirty = true;
            pushPageSnapshot(m_selectionPage, QStringLiteral("Envolver fórmula en paréntesis"), before);
            emit selectionChanged(true);
            emit statusMessage(QStringLiteral("Fórmula envuelta con paréntesis adaptables."));
        } else {
            emit statusMessage(QStringLiteral("La fórmula seleccionada ya tiene paréntesis adaptables completos."));
        }
        return true;
    }

    // Multiple selected math items: combine left-to-right into ONE single unified expression
    // wrapped in outer full-height delimiters, preserving distinct item colors cleanly!
    std::sort(selIndices.begin(), selIndices.end(), [&pg](int ia, int ib) {
        return pg.maths[ia].pos.x() < pg.maths[ib].pos.x();
    });
    const MathItem& firstItem = pg.maths[selIndices.first()];
    const QColor baseColor = firstItem.color;
    QStringList parts;
    for (int idx : selIndices) {
        const MathItem& it = pg.maths[idx];
        QString term = MathLayout::normalizeLatex(it.latex).trimmed();
        if (term.isEmpty()) {
            continue;
        }
        if (it.color.isValid() && it.color != baseColor && !term.startsWith(QStringLiteral("\\color{"))) {
            term = QStringLiteral("\\color{%1}{%2}").arg(it.color.name(), term);
        }
        parts << term;
    }
    const QString joined = parts.join(QLatin1Char(' '));
    const QString wrapped = MathLayout::wrapInScaledDelimiters(joined, openDelim, closeDelim);
    if (wrapped.isEmpty()) {
        return false;
    }

    MathItem combined = firstItem;
    combined.id = nextItemId();
    combined.latex = wrapped;

    QVector<MathItem> remaining;
    remaining.reserve(pg.maths.size() - selIndices.size() + 1);
    bool insertedCombined = false;
    for (int i = 0; i < pg.maths.size(); ++i) {
        if (m_selectedMathIds.contains(pg.maths[i].id)) {
            if (!insertedCombined) {
                remaining.push_back(combined);
                insertedCombined = true;
            }
        } else {
            remaining.push_back(pg.maths[i]);
        }
    }
    pg.maths = std::move(remaining);
    m_selectedMathIds.clear();
    m_selectedMathIds.insert(combined.id);
    m_selBoxDirty = true;
    pushPageSnapshot(m_selectionPage, QStringLiteral("Agrupar y envolver fórmulas"), before);
    emit selectionChanged(true);
    emit statusMessage(QStringLiteral("Fórmulas unidas y envueltas en un solo paréntesis adaptable."));
    return true;
}

QPixmap CanvasWidget::capturePageRegion(int pageIdx, const QRectF& pageRect, double scale) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return {};
    }
    const Page& pg = m_notebook->pages[pageIdx];
    const QRectF clamped = pageRect.normalized().intersected(QRectF(0.0, 0.0, pg.width, pg.height));
    if (clamped.width() < 4.0 || clamped.height() < 4.0) {
        return {};
    }
    const double effScale = std::clamp(scale, 1.0, 4.0);
    const int outW = std::max(8, static_cast<int>(std::ceil(clamped.width() * effScale)));
    const int outH = std::max(8, static_cast<int>(std::ceil(clamped.height() * effScale)));
    QPixmap pix(outW, outH);
    pix.fill(Qt::white);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.translate(-clamped.left() * effScale, -clamped.top() * effScale);
    renderBackground(p, pg, QRectF(0.0, 0.0, pg.width * effScale, pg.height * effScale));
    p.scale(effScale, effScale);
    renderPageItems(p, pg, /*onlySelected=*/false, /*excludeSelected=*/false, &clamped);
    return pix;
}

void CanvasWidget::cancelPinRegion() {
    if (m_activeEffectiveTool == ToolKind::PinRegion && m_drawing) {
        const int pgIdx = m_activePage;
        m_drawing = false;
        m_activePage = -1;
        m_pinRectStart = QPointF();
        m_pinRectEnd = QPointF();
        if (pgIdx >= 0 && pgIdx < m_layouts.size()) {
            update(pageRectWidget(pgIdx).toAlignedRect());
        }
    }
}

QPixmap CanvasWidget::renderPageComposeSnapshot(int targetWidthPx,
                                                  QSizeF* pageSizePtOut,
                                                  QPointF* initialAnchorPtOut,
                                                  const QSet<uint64_t>& excludeItemIds) {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return {};
    }
    const int pgIdx = std::clamp(visibleCenterPage(), 0, static_cast<int>(m_notebook->pages.size()) - 1);
    const Page& pg = m_notebook->pages[pgIdx];
    if (pageSizePtOut) {
        *pageSizePtOut = QSizeF(pg.width, pg.height);
    }
    if (initialAnchorPtOut) {
        double targetY = -1.0;
        if (m_lastWrittenPage == pgIdx && m_lastWrittenRect.isValid() && !m_lastWrittenRect.isEmpty()) {
            targetY = m_lastWrittenRect.bottom() + 8.0;
        } else {
            double maxBottomY = -1.0;
            for (const auto& s : pg.strokes) {
                if (!s.isHighlighter) {
                    maxBottomY = std::max(maxBottomY, s.boundingBox().bottom());
                }
            }
            for (const auto& t : pg.texts) {
                maxBottomY = std::max(maxBottomY, textItemBounds(t, pg.width).bottom());
            }
            for (const auto& m : pg.maths) {
                maxBottomY = std::max(maxBottomY, MathLayout::bounds(m).bottom());
            }
            for (const auto& pl : pg.planes) {
                maxBottomY = std::max(maxBottomY, PlaneRenderer::bounds(pl).bottom());
            }
            for (const auto& im : pg.images) {
                if (im.rect.height() < pg.height * 0.85) {
                    maxBottomY = std::max(maxBottomY, im.rect.bottom());
                }
            }
            if (maxBottomY > 0.0) {
                targetY = maxBottomY + 8.0;
            }
        }
        if (targetY < 0.0) {
            targetY = 38.0;
        }
        *initialAnchorPtOut = QPointF(36.0, std::clamp(targetY, 24.0, std::max(24.0, pg.height - 36.0)));
    }
    const int reqW = std::clamp(targetWidthPx, 480, 1600);
    const int reqH = std::max(300, static_cast<int>(std::round(reqW * (pg.height / std::max(100.0, pg.width)))));
    return renderThumbnailImpl(pgIdx, QSize(reqW, reqH), excludeItemIds.isEmpty() ? nullptr : &excludeItemIds);
}

QPixmap CanvasWidget::grabVisibleSheetFragment() {
    if (!m_notebook || m_notebook->pages.isEmpty() || m_layouts.isEmpty()) {
        return {};
    }
    const int pgIdx = visibleCenterPage();
    QRect vis = visibleRegion().boundingRect();
    if (vis.isEmpty()) {
        vis = rect();
    }
    if (m_showRulers) {
        const int r = static_cast<int>(std::ceil(kRulerSizePx)) + 2;
        vis.adjust(r, r, 0, 0);
    }
    const QRect pageR = pageRectWidget(pgIdx).toAlignedRect().adjusted(3, 3, -3, -3);
    const QRect target = vis.intersected(pageR);
    if (target.width() < 24 || target.height() < 24) {
        return {};
    }
    return grab(target);
}

void CanvasWidget::beautifySelectionOrPage(const BeautifyOptions& opts) {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = (m_selectionPage >= 0 && !m_selectedStrokeIds.isEmpty()) ? m_selectionPage : visibleCenterPage();
    if (pgIdx < 0 || pgIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    if (!m_selectedStrokeIds.isEmpty() && m_selectionPage == pgIdx) {
        QVector<Stroke> subset;
        QVector<int> subsetIndices;
        for (int i = 0; i < pg.strokes.size(); ++i) {
            if (m_selectedStrokeIds.contains(pg.strokes[i].id)) {
                subset.push_back(pg.strokes[i]);
                subsetIndices.push_back(i);
            }
        }
        const QVector<Stroke> polished = Beautifier::beautifyAndAlignStrokes(subset, pg.gridSize, opts);
        for (int k = 0; k < subsetIndices.size(); ++k) {
            pg.strokes[subsetIndices[k]] = polished[k];
        }
        pushPageSnapshot(pgIdx, QStringLiteral("Alinear trazo"), before);
        emit statusMessage(QStringLiteral("Trazos suavizados y alineados."));
    } else {
        pg.strokes = Beautifier::beautifyAndAlignStrokes(pg.strokes, pg.gridSize, opts);
        pushPageSnapshot(pgIdx, QStringLiteral("Alinear página"), before);
        emit statusMessage(QStringLiteral("Trazos de la página suavizados y alineados."));
    }
}

QPointF CanvasWidget::suggestedNewPlaneOrigin(int& pageIdxOut) const {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        pageIdxOut = 0;
        return QPointF(306.0, 396.0);
    }
    pageIdxOut = visibleCenterPage();
    const Page& pg = m_notebook->pages[pageIdxOut];
    const QRect vis = visibleRegion().boundingRect();
    const QPointF raw = vis.isEmpty()
                            ? QPointF(pg.width * 0.5, pg.height * 0.42)
                            : widgetToPage(pageIdxOut, QPointF(pageRectWidget(pageIdxOut).center().x(), vis.center().y()));
    const QPointF snapped = Beautifier::snapPointToGrid(raw, pg.gridSize);
    return QPointF(std::clamp(snapped.x(), 140.0, std::max(140.0, pg.width - 140.0)),
                   std::clamp(snapped.y(), 140.0, std::max(140.0, pg.height - 140.0)));
}

void CanvasWidget::insertPlane(PlaneItem plane) {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    int pgIdx = 0;
    const QPointF defaultOrigin = suggestedNewPlaneOrigin(pgIdx);
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    if (plane.id == 0) {
        plane.id = nextItemId();
    }
    if (plane.originPage.isNull()) {
        plane.originPage = defaultOrigin;
    }
    if (plane.fontFamily.isEmpty()) {
        plane.fontFamily = m_textFontFamily;
    }
    const QRectF plBounds = PlaneRenderer::bounds(plane);
    if (plBounds.left() < leftMarginPt() && plBounds.width() <= pg.width - leftMarginPt()) {
        plane.originPage.rx() += (leftMarginPt() - plBounds.left());
    }
    pg.planes.push_back(plane);

    clearSelection(false);
    m_selectionPage = pgIdx;
    m_selectedPlaneIds.insert(plane.id);
    m_selBoxDirty = true;
    pushPageSnapshot(pgIdx, plane.is3D ? QStringLiteral("Insertar plano 3D") : QStringLiteral("Insertar plano 2D"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(true);
    emit statusMessage(plane.is3D ? QStringLiteral("Plano 3D insertado (doble clic para editar).")
                                  : QStringLiteral("Plano 2D insertado (doble clic para editar)."));
}

bool CanvasWidget::updatePlane(int pageIdx, uint64_t planeId, const PlaneItem& updated) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return false;
    }
    Page& pg = m_notebook->pages[pageIdx];
    for (int i = 0; i < pg.planes.size(); ++i) {
        if (pg.planes[i].id == planeId) {
            Page before = pg;
            PlaneItem copy = updated;
            copy.id = planeId;
            if (copy.originPage.isNull()) {
                copy.originPage = pg.planes[i].originPage;
            }
            const QRectF plBounds = PlaneRenderer::bounds(copy);
            if (plBounds.left() < leftMarginPt() && plBounds.width() <= pg.width - leftMarginPt()) {
                copy.originPage.rx() += (leftMarginPt() - plBounds.left());
            }
            pg.planes[i] = std::move(copy);
            clearSelection(false);
            m_selectionPage = pageIdx;
            m_selectedPlaneIds.insert(planeId);
            m_selBoxDirty = true;
            pushPageSnapshot(pageIdx, QStringLiteral("Editar plano"), before);
            emit selectionChanged(true);
            emit statusMessage(QStringLiteral("Plano actualizado."));
            return true;
        }
    }
    return false;
}

bool CanvasWidget::hasSelectedPlane() const {
    int pg = -1;
    PlaneItem dummy;
    return selectedPlaneCopy(pg, dummy);
}

bool CanvasWidget::hasSelectedMath() const {
    int pg = -1;
    QVector<MathItem> items;
    return selectedMathCopy(pg, items);
}

bool CanvasWidget::selectedMathCopy(int& pageIdxOut, QVector<MathItem>& itemsOut) const {
    itemsOut.clear();
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() || m_selectedMathIds.isEmpty()) {
        return false;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    for (const auto& m : pg.maths) {
        if (m_selectedMathIds.contains(m.id)) {
            itemsOut.push_back(m);
        }
    }
    if (itemsOut.isEmpty()) {
        return false;
    }
    std::sort(itemsOut.begin(), itemsOut.end(), [](const MathItem& a, const MathItem& b) {
        if (std::abs(a.pos.y() - b.pos.y()) > std::max(a.fontSize, b.fontSize) * 0.6) {
            return a.pos.y() < b.pos.y();
        }
        return a.pos.x() < b.pos.x();
    });
    pageIdxOut = m_selectionPage;
    return true;
}

bool CanvasWidget::replaceSelectedMathsWithLatex(int pageIdx,
                                                 const QVector<uint64_t>& idsToReplace,
                                                 const QString& newLatex,
                                                 double fontSize) {
    if (idsToReplace.size() == 1) {
        return updateMathItem(pageIdx, idsToReplace.first(), newLatex, fontSize);
    }
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size() || idsToReplace.isEmpty()) {
        return false;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const QSet<uint64_t> idSet(idsToReplace.begin(), idsToReplace.end());
    int anchorIdx = -1;
    QPointF anchorPos(1e9, 1e9);
    MathItem anchorItem;
    for (int i = 0; i < pg.maths.size(); ++i) {
        if (idSet.contains(pg.maths[i].id)) {
            const QPointF p = pg.maths[i].pos;
            if (anchorIdx < 0 || p.y() < anchorPos.y() - 6.0 ||
                (std::abs(p.y() - anchorPos.y()) <= 6.0 && p.x() < anchorPos.x())) {
                anchorIdx = i;
                anchorPos = p;
                anchorItem = pg.maths[i];
            }
        }
    }
    if (anchorIdx < 0) {
        return false;
    }

    Page before = pg;
    const QString norm = MathLayout::normalizeLatex(newLatex);
    QVector<MathItem> remaining;
    remaining.reserve(pg.maths.size());
    uint64_t keptId = 0;
    for (const auto& m : pg.maths) {
        if (!idSet.contains(m.id)) {
            remaining.push_back(m);
            continue;
        }
        if (m.id == anchorItem.id && !norm.isEmpty()) {
            MathItem updated = anchorItem;
            updated.latex = norm;
            updated.fontFamily = m_textFontFamily;
            if (fontSize > 0.0) {
                updated.fontSize = fontSize;
            }
            keptId = updated.id;
            remaining.push_back(std::move(updated));
        }
    }
    pg.maths = std::move(remaining);
    m_selectedMathIds.clear();
    if (keptId != 0) {
        m_selectedMathIds.insert(keptId);
    }
    m_selBoxDirty = true;
    pushPageSnapshot(pageIdx, QStringLiteral("Editar fórmula"), before);
    emit selectionChanged(hasSelection());
    return true;
}

bool CanvasWidget::hasSelectedText() const {
    int pg = -1;
    QVector<TextItem> items;
    return selectedTextsCopy(pg, items);
}

bool CanvasWidget::selectedTextsCopy(int& pageIdxOut, QVector<TextItem>& itemsOut) const {
    itemsOut.clear();
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() || m_selectedTextIds.isEmpty()) {
        return false;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    for (const auto& t : pg.texts) {
        if (m_selectedTextIds.contains(t.id)) {
            itemsOut.push_back(t);
        }
    }
    if (itemsOut.isEmpty()) {
        return false;
    }
    std::sort(itemsOut.begin(), itemsOut.end(), [](const TextItem& a, const TextItem& b) {
        if (std::abs(a.pos.y() - b.pos.y()) > std::max(a.fontSize, b.fontSize) * 0.65) {
            return a.pos.y() < b.pos.y();
        }
        return a.pos.x() < b.pos.x();
    });
    pageIdxOut = m_selectionPage;
    return true;
}

void CanvasWidget::insertRichTextItem(const TextItem& item) {
    if (item.text.trimmed().isEmpty() || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    const QPointF center = preferredPageInsertionCenter(pgIdx);
    TextItem copy = item;
    copy.id = nextItemId();
    if (copy.fontFamily.isEmpty()) {
        copy.fontFamily = m_textFontFamily;
    }
    if (copy.fontSize <= 0.0) {
        copy.fontSize = (m_preferredFontSize > 0.0) ? m_preferredFontSize : 15.0;
    }
    copy.fontSize = std::clamp(copy.fontSize, 6.0, 72.0);
    copy.pos = QPointF(std::clamp(center.x() - 110.0, leftMarginPt(), std::max(leftMarginPt(), pg.width - 140.0)),
                       std::clamp(center.y() - 16.0, 24.0, std::max(24.0, pg.height - 48.0)));
    pg.texts.push_back(copy);

    clearSelection(false);
    m_selectedTextIds = {copy.id};
    m_selectionPage = pgIdx;
    m_selBoxDirty = true;
    pushPageSnapshot(pgIdx, QStringLiteral("Insertar texto"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(true);
    emit statusMessage(QStringLiteral("Texto insertado. Arrastra para ubicarlo."));
}

void CanvasWidget::insertComposedTextItems(QVector<TextItem> items, bool preservePagePositions) {
    if (items.isEmpty() || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    if (items.size() == 1 && !preservePagePositions) {
        insertRichTextItem(items.first());
        return;
    }

    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    clearSelection(false);
    m_selectionPage = pgIdx;
    for (auto& t : items) {
        if (t.text.trimmed().isEmpty()) {
            continue;
        }
        if (t.fontFamily.isEmpty()) {
            t.fontFamily = m_textFontFamily;
        }
        t.fontSize = std::clamp(t.fontSize > 0.0 ? t.fontSize : 15.0, 6.0, 72.0);
        t.id = nextItemId();
        t.pos = QPointF(std::clamp(t.pos.x(), leftMarginPt(), std::max(leftMarginPt(), pg.width - 36.0)),
                        std::clamp(t.pos.y(), 12.0, std::max(14.0, pg.height - 24.0)));
        pg.texts.push_back(t);
        m_selectedTextIds.insert(t.id);
    }
    if (m_selectedTextIds.isEmpty()) {
        return;
    }
    m_selBoxDirty = true;
    pushPageSnapshot(pgIdx, QStringLiteral("Insertar bloque de texto"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(hasSelection());
    emit statusMessage(QStringLiteral("Bloque de texto insertado (%1 parte(s)).").arg(m_selectedTextIds.size()));
}

bool CanvasWidget::replaceSelectedTextsWithItem(int pageIdx,
                                                const QVector<uint64_t>& idsToReplace,
                                                const TextItem& replacement) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size() || idsToReplace.isEmpty()) {
        return false;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const QSet<uint64_t> idSet(idsToReplace.begin(), idsToReplace.end());
    int anchorIdx = -1;
    QPointF anchorPos(1e9, 1e9);
    uint64_t anchorId = 0;
    for (int i = 0; i < pg.texts.size(); ++i) {
        if (idSet.contains(pg.texts[i].id)) {
            const QPointF p = pg.texts[i].pos;
            if (anchorIdx < 0 || p.y() < anchorPos.y() - 6.0 ||
                (std::abs(p.y() - anchorPos.y()) <= 6.0 && p.x() < anchorPos.x())) {
                anchorIdx = i;
                anchorPos = p;
                anchorId = pg.texts[i].id;
            }
        }
    }
    if (anchorIdx < 0) {
        return false;
    }

    Page before = pg;
    const bool keepNonEmpty = !replacement.text.trimmed().isEmpty();
    QVector<TextItem> remaining;
    remaining.reserve(pg.texts.size());
    uint64_t keptId = 0;
    for (const auto& t : pg.texts) {
        if (!idSet.contains(t.id)) {
            remaining.push_back(t);
            continue;
        }
        if (t.id == anchorId && keepNonEmpty) {
            TextItem updated = replacement;
            updated.id = t.id;
            updated.pos = (!replacement.pos.isNull() ? replacement.pos : anchorPos);
            if (updated.fontFamily.isEmpty()) {
                updated.fontFamily = m_textFontFamily;
            }
            updated.fontSize = std::clamp(updated.fontSize > 0.0 ? updated.fontSize : t.fontSize, 6.0, 72.0);
            keptId = updated.id;
            remaining.push_back(std::move(updated));
        }
    }
    pg.texts = std::move(remaining);
    m_selectedTextIds.clear();
    if (keptId != 0) {
        m_selectedTextIds.insert(keptId);
    }
    m_selBoxDirty = true;
    pushPageSnapshot(pageIdx, QStringLiteral("Editar texto"), before);
    emit selectionChanged(hasSelection());
    return true;
}

bool CanvasWidget::selectedPlaneCopy(int& pageIdxOut, PlaneItem& planeOut) const {
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() || m_selectedPlaneIds.isEmpty()) {
        return false;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    for (const auto& pl : pg.planes) {
        if (m_selectedPlaneIds.contains(pl.id)) {
            pageIdxOut = m_selectionPage;
            planeOut = pl;
            return true;
        }
    }
    return false;
}

bool CanvasWidget::selectedPlanesCopy(int& pageIdxOut, QVector<PlaneItem>& planesOut) const {
    planesOut.clear();
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() || m_selectedPlaneIds.isEmpty()) {
        return false;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    for (const auto& pl : pg.planes) {
        if (m_selectedPlaneIds.contains(pl.id)) {
            planesOut.push_back(pl);
        }
    }
    if (planesOut.isEmpty()) {
        return false;
    }
    pageIdxOut = m_selectionPage;
    return true;
}

bool CanvasWidget::hasSelectedTable() const {
    return !m_selectedTableIds.isEmpty();
}

bool CanvasWidget::selectedTableCopy(int& pageIdxOut, TableItem& tableOut) const {
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() || m_selectedTableIds.isEmpty()) {
        return false;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    for (const auto& tbl : pg.tables) {
        if (m_selectedTableIds.contains(tbl.id)) {
            pageIdxOut = m_selectionPage;
            tableOut = tbl;
            return true;
        }
    }
    return false;
}

bool CanvasWidget::selectedTablesCopy(int& pageIdxOut, QVector<TableItem>& tablesOut) const {
    tablesOut.clear();
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size() || m_selectedTableIds.isEmpty()) {
        return false;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    for (const auto& tbl : pg.tables) {
        if (m_selectedTableIds.contains(tbl.id)) {
            tablesOut.push_back(tbl);
        }
    }
    if (tablesOut.isEmpty()) {
        return false;
    }
    pageIdxOut = m_selectionPage;
    return true;
}

void CanvasWidget::insertCartesian2D() {
    int pgIdx = 0;
    const QPointF origin = suggestedNewPlaneOrigin(pgIdx);
    insertPlane(PlaneRenderer::makeDefaultPlane(false, origin, m_color, std::max(1.3, m_strokeWidth), m_textFontFamily));
}

void CanvasWidget::insertCartesian3D() {
    int pgIdx = 0;
    const QPointF origin = suggestedNewPlaneOrigin(pgIdx);
    insertPlane(PlaneRenderer::makeDefaultPlane(true, origin, m_color, std::max(1.3, m_strokeWidth), m_textFontFamily));
}

void CanvasWidget::deleteSelection() {
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size()) {
        return;
    }
    if (!hasSelection()) {
        return;
    }
    Page& pg = m_notebook->pages[m_selectionPage];
    Page before = pg;
    for (int i = pg.strokes.size() - 1; i >= 0; --i) {
        if (m_selectedStrokeIds.contains(pg.strokes[i].id)) {
            pg.strokes.removeAt(i);
        }
    }
    for (int i = pg.wordHighlights.size() - 1; i >= 0; --i) {
        if (m_selectedWordHighlightIds.contains(pg.wordHighlights[i].id)) {
            pg.wordHighlights.removeAt(i);
        }
    }
    for (int i = pg.texts.size() - 1; i >= 0; --i) {
        if (m_selectedTextIds.contains(pg.texts[i].id)) {
            pg.texts.removeAt(i);
        }
    }
    for (int i = pg.maths.size() - 1; i >= 0; --i) {
        if (m_selectedMathIds.contains(pg.maths[i].id)) {
            pg.maths.removeAt(i);
        }
    }
    for (int i = pg.images.size() - 1; i >= 0; --i) {
        if (m_selectedImageIds.contains(pg.images[i].id)) {
            pg.images.removeAt(i);
        }
    }
    for (int i = pg.planes.size() - 1; i >= 0; --i) {
        if (m_selectedPlaneIds.contains(pg.planes[i].id)) {
            pg.planes.removeAt(i);
        }
    }
    for (int i = pg.tables.size() - 1; i >= 0; --i) {
        if (m_selectedTableIds.contains(pg.tables[i].id)) {
            pg.tables.removeAt(i);
        }
    }
    clearSelection(false);
    pushPageSnapshot(m_selectionPage, QStringLiteral("Eliminar selección"), before);
    emit selectionChanged(false);
}

void CanvasWidget::copySelection() {
    if (!m_notebook || m_selectionPage < 0 || m_selectionPage >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[m_selectionPage];
    m_clipboardStrokes.clear();
    m_clipboardWordHighlights.clear();
    m_clipboardTexts.clear();
    m_clipboardMaths.clear();
    m_clipboardImages.clear();
    m_clipboardPlanes.clear();
    m_clipboardTables.clear();
    for (const auto& s : pg.strokes) {
        if (m_selectedStrokeIds.contains(s.id)) {
            m_clipboardStrokes.push_back(s);
        }
    }
    for (const auto& wh : pg.wordHighlights) {
        if (m_selectedWordHighlightIds.contains(wh.id)) {
            m_clipboardWordHighlights.push_back(wh);
        }
    }
    for (const auto& t : pg.texts) {
        if (m_selectedTextIds.contains(t.id)) {
            m_clipboardTexts.push_back(t);
        }
    }
    for (const auto& m : pg.maths) {
        if (m_selectedMathIds.contains(m.id)) {
            m_clipboardMaths.push_back(m);
        }
    }
    for (const auto& im : pg.images) {
        if (m_selectedImageIds.contains(im.id)) {
            m_clipboardImages.push_back(im);
        }
    }
    for (const auto& pl : pg.planes) {
        if (m_selectedPlaneIds.contains(pl.id)) {
            m_clipboardPlanes.push_back(pl);
        }
    }
    for (const auto& tbl : pg.tables) {
        if (m_selectedTableIds.contains(tbl.id)) {
            m_clipboardTables.push_back(tbl);
        }
    }
    if (!m_clipboardStrokes.isEmpty() || !m_clipboardWordHighlights.isEmpty() ||
        !m_clipboardTexts.isEmpty() || !m_clipboardMaths.isEmpty() ||
        !m_clipboardImages.isEmpty() || !m_clipboardPlanes.isEmpty() || !m_clipboardTables.isEmpty()) {
        m_clipboardBounds = selectionBounds(m_selectionPage);
        m_clipboardSourcePage = m_selectionPage;
        m_hasTapSinceCopy = false;
        m_pasteCascadeCount = 0;
        m_internalClipboardActive = true;
        emit statusMessage(QStringLiteral("Selección copiada."));
    }
}

QPointF CanvasWidget::preferredPageInsertionCenter(int pgIdx,
                                                     const QRectF& origBounds,
                                                     int origPage,
                                                     bool* shouldCascadeOut) const {
    if (shouldCascadeOut) {
        *shouldCascadeOut = false;
    }
    const QRect vp = viewportBoundsInWidget();
    const QRectF pgW = pageRectWidget(pgIdx);
    const QRectF visW = QRectF(vp).intersected(pgW);
    const QPointF visCenterPage = widgetToPage(pgIdx, visW.isEmpty() ? pgW.center() : visW.center());

    if (m_hasTapSinceCopy && m_lastTapPage == pgIdx) {
        if (origPage != pgIdx || origBounds.isNull() ||
            QLineF(m_lastTapPagePos, origBounds.center()).length() > 32.0) {
            return m_lastTapPagePos;
        }
    }
    if (m_hoverVisible && QRectF(vp).contains(m_hoverWidgetPos) && hitTestPage(m_hoverWidgetPos) == pgIdx) {
        const QPointF hoverPage = widgetToPage(pgIdx, m_hoverWidgetPos);
        if (origPage != pgIdx || origBounds.isNull() ||
            QLineF(hoverPage, origBounds.center()).length() > 36.0) {
            return hoverPage;
        }
    }
    if (origPage == pgIdx && !origBounds.isNull() && !visW.isEmpty()) {
        const QRectF origW = pageRectToWidgetRect(pgIdx, origBounds);
        if (visW.intersects(origW.adjusted(-12.0, -12.0, 12.0, 12.0))) {
            if (shouldCascadeOut) {
                *shouldCascadeOut = true;
            }
            return origBounds.center();
        }
    }
    return visCenterPage;
}

void CanvasWidget::insertPastedText(const QString& text) {
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty() || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    const double fs = (m_preferredFontSize > 0.0) ? m_preferredFontSize : 15.0;
    const QPointF center = preferredPageInsertionCenter(pgIdx);

    TextItem item;
    item.id = nextItemId();
    item.text = cleaned;
    item.color = m_color;
    item.fontSize = std::clamp(fs, 6.0, 72.0);
    item.fontFamily = m_textFontFamily;
    item.pos = QPointF(std::clamp(center.x() - 120.0, leftMarginPt(), std::max(leftMarginPt(), pg.width - 140.0)),
                       std::clamp(center.y() - 14.0, 24.0, std::max(24.0, pg.height - 48.0)));
    pg.texts.push_back(item);

    clearSelection(false);
    m_selectedTextIds = {item.id};
    m_selectionPage = pgIdx;
    pushPageSnapshot(pgIdx, QStringLiteral("Pegar texto"), before);
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(true);
    emit statusMessage(QStringLiteral("Texto pegado. Arrastra para ubicarlo."));
}

void CanvasWidget::pasteClipboard() {
    const bool hasInternal = !m_clipboardStrokes.isEmpty() || !m_clipboardWordHighlights.isEmpty() ||
                             !m_clipboardTexts.isEmpty() || !m_clipboardMaths.isEmpty() ||
                             !m_clipboardImages.isEmpty() || !m_clipboardPlanes.isEmpty() || !m_clipboardTables.isEmpty();
    if (!m_internalClipboardActive || !hasInternal) {
        if (const auto* cb = QApplication::clipboard()) {
            const QImage clipImg = cb->image();
            if (!clipImg.isNull()) {
                insertImage(clipImg);
                return;
            }
            const QString clipText = cb->text();
            if (!clipText.trimmed().isEmpty()) {
                insertPastedText(clipText);
                return;
            }
        }
        if (!hasInternal) {
            return;
        }
    }
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int pgIdx = visibleCenterPage();
    Page& pg = m_notebook->pages[pgIdx];
    Page before = pg;

    clearSelection(false);
    m_selectionPage = pgIdx;

    bool shouldCascade = false;
    QPointF delta(18.0 * (m_pasteCascadeCount + 1), 18.0 * (m_pasteCascadeCount + 1));
    if (!m_clipboardBounds.isNull()) {
        const QPointF targetCenter = preferredPageInsertionCenter(
            pgIdx, m_clipboardBounds, m_clipboardSourcePage, &shouldCascade);
        if (!shouldCascade) {
            delta = targetCenter - m_clipboardBounds.center() +
                    QPointF(16.0 * m_pasteCascadeCount, 16.0 * m_pasteCascadeCount);
        }
        // Keep pasted group cleanly inside printable boundaries (respecting 1 cm left margin).
        const QRectF dst = m_clipboardBounds.translated(delta);
        const double minX = leftMarginPt();
        if (dst.width() + minX + 12.0 <= pg.width) {
            if (dst.left() < minX) delta.rx() += (minX - dst.left());
            else if (dst.right() > pg.width - 12.0) delta.rx() -= (dst.right() - (pg.width - 12.0));
        }
        if (dst.height() + 24.0 <= pg.height) {
            if (dst.top() < 12.0) delta.ry() += (12.0 - dst.top());
            else if (dst.bottom() > pg.height - 12.0) delta.ry() -= (dst.bottom() - (pg.height - 12.0));
        }
    }

    for (auto s : m_clipboardStrokes) {
        s.id = nextItemId();
        for (auto& pt : s.points) {
            pt.x += delta.x();
            pt.y += delta.y();
        }
        pg.strokes.push_back(s);
        m_selectedStrokeIds.insert(s.id);
    }
    for (auto wh : m_clipboardWordHighlights) {
        wh.id = nextItemId();
        wh.pos += delta;
        pg.wordHighlights.push_back(wh);
        m_selectedWordHighlightIds.insert(wh.id);
    }
    for (auto t : m_clipboardTexts) {
        t.id = nextItemId();
        t.pos += delta;
        pg.texts.push_back(t);
        m_selectedTextIds.insert(t.id);
    }
    for (auto m : m_clipboardMaths) {
        m.id = nextItemId();
        m.pos += delta;
        pg.maths.push_back(m);
        m_selectedMathIds.insert(m.id);
    }
    for (auto im : m_clipboardImages) {
        im.id = nextItemId();
        im.rect.translate(delta);
        pg.images.push_back(im);
        m_selectedImageIds.insert(im.id);
    }
    for (auto pl : m_clipboardPlanes) {
        pl.id = nextItemId();
        pl.originPage += delta;
        pg.planes.push_back(pl);
        m_selectedPlaneIds.insert(pl.id);
    }
    for (auto tbl : m_clipboardTables) {
        tbl.id = nextItemId();
        tbl.pos += delta;
        pg.tables.push_back(tbl);
        m_selectedTableIds.insert(tbl.id);
    }
    ++m_pasteCascadeCount;
    m_selBoxDirty = true;
    pushPageSnapshot(pgIdx, QStringLiteral("Pegar"), before);
    emit selectionChanged(true);
}

void CanvasWidget::selectAllOnCurrentPage() {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    commitInlineTextEdit();
    const int pgIdx = std::clamp(m_currentPage, 0, static_cast<int>(m_notebook->pages.size()) - 1);
    const Page& pg = m_notebook->pages[pgIdx];
    clearSelection(false);
    m_selectionPage = pgIdx;
    for (const auto& s : pg.strokes) {
        m_selectedStrokeIds.insert(s.id);
    }
    for (const auto& wh : pg.wordHighlights) {
        m_selectedWordHighlightIds.insert(wh.id);
    }
    for (const auto& t : pg.texts) {
        m_selectedTextIds.insert(t.id);
    }
    for (const auto& m : pg.maths) {
        m_selectedMathIds.insert(m.id);
    }
    for (const auto& im : pg.images) {
        m_selectedImageIds.insert(im.id);
    }
    for (const auto& pl : pg.planes) {
        m_selectedPlaneIds.insert(pl.id);
    }
    for (const auto& tbl : pg.tables) {
        m_selectedTableIds.insert(tbl.id);
    }
    m_selBoxDirty = true;
    setTool(ToolKind::Lasso);
    emit toolChangedExternally(ToolKind::Lasso);
    emit selectionChanged(hasSelection());
    update();
}

bool CanvasWidget::hasSelection() const {
    return !m_selectedStrokeIds.isEmpty() || !m_selectedWordHighlightIds.isEmpty() ||
           !m_selectedTextIds.isEmpty() || !m_selectedMathIds.isEmpty() ||
           !m_selectedImageIds.isEmpty() || !m_selectedPlaneIds.isEmpty() || !m_selectedTableIds.isEmpty();
}

void CanvasWidget::clearSelection(bool emitSignal) {
    const bool had = hasSelection();
    m_selectedStrokeIds.clear();
    m_selectedWordHighlightIds.clear();
    m_selectedTextIds.clear();
    m_selectedMathIds.clear();
    m_selectedImageIds.clear();
    m_selectedPlaneIds.clear();
    m_selectedTableIds.clear();
    m_excludeSelectionFromCache = false;
    m_draggingSelection = false;
    m_scalingSelection = false;
    m_selectionDragCache = QPixmap();
    m_selBoxDirty = true;
    if (emitSignal && had) {
        emit selectionChanged(false);
    }
}

void CanvasWidget::selectItemsByShape(int pageIdx,
                                      const QRectF& rectShape,
                                      const QPolygonF& polyShape,
                                      bool isRectMode,
                                      bool clickOnly,
                                      QPointF clickPt) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[pageIdx];
    const double clickTol = 8.0 / std::max(0.35, m_zoom);

    if (clickOnly) {
        for (int i = pg.texts.size() - 1; i >= 0; --i) {
            if (textItemBounds(pg.texts[i], pg.width).adjusted(-3.0, -3.0, 3.0, 3.0).contains(clickPt)) {
                m_selectedTextIds.insert(pg.texts[i].id);
                break;
            }
        }
        if (m_selectedTextIds.isEmpty()) {
            for (int i = pg.maths.size() - 1; i >= 0; --i) {
                if (MathLayout::bounds(pg.maths[i]).adjusted(-4.0, -4.0, 4.0, 4.0).contains(clickPt)) {
                    m_selectedMathIds.insert(pg.maths[i].id);
                    break;
                }
            }
        }
        if (m_selectedTextIds.isEmpty() && m_selectedMathIds.isEmpty()) {
            for (int i = pg.strokes.size() - 1; i >= 0; --i) {
                const Stroke& s = pg.strokes[i];
                if (s.layer != 0 && !s.isHighlighter && strokeHitsPoint(s, clickPt, clickTol)) {
                    m_selectedStrokeIds.insert(s.id);
                    break;
                }
            }
        }
        if (m_selectedTextIds.isEmpty() && m_selectedMathIds.isEmpty() && m_selectedStrokeIds.isEmpty()) {
            for (int i = pg.wordHighlights.size() - 1; i >= 0; --i) {
                if (Beautifier::wordHighlightBounds(pg.wordHighlights[i]).contains(clickPt)) {
                    m_selectedWordHighlightIds.insert(pg.wordHighlights[i].id);
                    break;
                }
            }
        }
        if (m_selectedTextIds.isEmpty() && m_selectedMathIds.isEmpty() &&
            m_selectedStrokeIds.isEmpty() && m_selectedWordHighlightIds.isEmpty()) {
            for (int i = pg.strokes.size() - 1; i >= 0; --i) {
                const Stroke& s = pg.strokes[i];
                if (s.layer != 0 && s.isHighlighter && strokeHitsPoint(s, clickPt, clickTol + 2.0)) {
                    m_selectedStrokeIds.insert(s.id);
                    break;
                }
            }
        }
        if (m_selectedTextIds.isEmpty() && m_selectedMathIds.isEmpty() &&
            m_selectedStrokeIds.isEmpty() && m_selectedWordHighlightIds.isEmpty()) {
            for (int i = pg.planes.size() - 1; i >= 0; --i) {
                if (PlaneRenderer::bounds(pg.planes[i]).contains(clickPt)) {
                    m_selectedPlaneIds.insert(pg.planes[i].id);
                    break;
                }
            }
        }
        if (!hasSelection()) {
            for (int i = pg.tables.size() - 1; i >= 0; --i) {
                if (TableRenderer::bounds(pg.tables[i], pg.width).contains(clickPt)) {
                    m_selectedTableIds.insert(pg.tables[i].id);
                    break;
                }
            }
        }
        if (!hasSelection()) {
            for (int i = pg.images.size() - 1; i >= 0; --i) {
                if (pg.images[i].rect.contains(clickPt)) {
                    m_selectedImageIds.insert(pg.images[i].id);
                    break;
                }
            }
        }
        if (!hasSelection()) {
            for (int i = pg.strokes.size() - 1; i >= 0; --i) {
                if (pg.strokes[i].layer == 0 && strokeHitsPoint(pg.strokes[i], clickPt, clickTol)) {
                    m_selectedStrokeIds.insert(pg.strokes[i].id);
                    break;
                }
            }
        }
    } else {
        for (const auto& s : pg.strokes) {
            if (s.layer == 0) {
                const QRectF sb = s.boundingBox();
                const bool hit = isRectMode
                                     ? (rectShape.contains(sb.center()) || rectOverlapFraction(sb, rectShape) >= 0.45)
                                     : polyShape.containsPoint(sb.center(), Qt::OddEvenFill);
                if (hit) {
                    m_selectedStrokeIds.insert(s.id);
                }
            } else {
                const bool hit = isRectMode
                                     ? strokeIntersectsRect(s, rectShape)
                                     : strokeIntersectsPolygon(s, polyShape, rectShape);
                if (hit) {
                    m_selectedStrokeIds.insert(s.id);
                }
            }
        }
        for (const auto& wh : pg.wordHighlights) {
            const QRectF wb = Beautifier::wordHighlightBounds(wh);
            const bool hit = isRectMode
                                 ? wb.intersects(rectShape)
                                 : (wb.intersects(rectShape) && QPolygonF(wb).intersects(polyShape));
            if (hit) {
                m_selectedWordHighlightIds.insert(wh.id);
            }
        }
        for (const auto& t : pg.texts) {
            const QRectF tb = textItemBounds(t, pg.width);
            const bool hit = isRectMode
                                 ? tb.intersects(rectShape)
                                 : (tb.intersects(rectShape) && QPolygonF(tb).intersects(polyShape));
            if (hit) {
                m_selectedTextIds.insert(t.id);
            }
        }
        for (const auto& m : pg.maths) {
            const QRectF mb = MathLayout::bounds(m);
            const bool hit = isRectMode
                                 ? mb.intersects(rectShape)
                                 : (mb.intersects(rectShape) && QPolygonF(mb).intersects(polyShape));
            if (hit) {
                m_selectedMathIds.insert(m.id);
            }
        }
        for (const auto& im : pg.images) {
            const bool hit = isRectMode
                                 ? (rectShape.contains(im.rect.center()) || rectOverlapFraction(im.rect, rectShape) >= 0.30)
                                 : (polyShape.containsPoint(im.rect.center(), Qt::OddEvenFill) ||
                                    (rectOverlapFraction(im.rect, rectShape) >= 0.40 && QPolygonF(im.rect).intersects(polyShape)));
            if (hit) {
                m_selectedImageIds.insert(im.id);
            }
        }
        for (const auto& pl : pg.planes) {
            const QRectF pb = PlaneRenderer::bounds(pl);
            const bool hit = isRectMode
                                 ? (rectShape.contains(pb.center()) || rectOverlapFraction(pb, rectShape) >= 0.30)
                                 : (polyShape.containsPoint(pb.center(), Qt::OddEvenFill) ||
                                    (rectOverlapFraction(pb, rectShape) >= 0.40 && QPolygonF(pb).intersects(polyShape)));
            if (hit) {
                m_selectedPlaneIds.insert(pl.id);
            }
        }
        for (const auto& tbl : pg.tables) {
            const QRectF tb = TableRenderer::bounds(tbl, pg.width);
            const bool hit = isRectMode
                                 ? (rectShape.contains(tb.center()) || rectOverlapFraction(tb, rectShape) >= 0.30)
                                 : (polyShape.containsPoint(tb.center(), Qt::OddEvenFill) ||
                                    (rectOverlapFraction(tb, rectShape) >= 0.40 && QPolygonF(tb).intersects(polyShape)));
            if (hit) {
                m_selectedTableIds.insert(tbl.id);
            }
        }
    }

    attachOverlappingHighlightsToSelection(pageIdx, clickOnly);
    m_selBoxDirty = true;
    emit selectionChanged(hasSelection());
}

void CanvasWidget::attachOverlappingHighlightsToSelection(int pageIdx, bool clickOnly) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[pageIdx];
    QVector<QRectF> selTextBoxes;
    for (const auto& t : pg.texts) {
        if (m_selectedTextIds.contains(t.id)) {
            selTextBoxes.push_back(textItemBounds(t, pg.width));
        }
    }
    QVector<QRectF> selInkBoxes;
    if (clickOnly) {
        for (const auto& s : pg.strokes) {
            if (s.layer != 0 && !s.isHighlighter && m_selectedStrokeIds.contains(s.id)) {
                selInkBoxes.push_back(s.boundingBox());
            }
        }
    }

    if (!selTextBoxes.isEmpty()) {
        for (const auto& wh : pg.wordHighlights) {
            if (m_selectedWordHighlightIds.contains(wh.id)) {
                continue;
            }
            const QRectF wb = Beautifier::wordHighlightBounds(wh);
            for (const auto& tb : selTextBoxes) {
                const QRectF inter = tb.adjusted(-2.0, -2.0, 2.0, 2.0).intersected(wb);
                if (!inter.isEmpty() && inter.width() >= 2.0 && inter.height() >= 2.0) {
                    m_selectedWordHighlightIds.insert(wh.id);
                    break;
                }
            }
        }
    }

    for (const auto& s : pg.strokes) {
        if (s.layer == 0 || !s.isHighlighter || m_selectedStrokeIds.contains(s.id)) {
            continue;
        }
        const QRectF hb = s.boundingBox();
        bool attach = false;
        for (const auto& tb : selTextBoxes) {
            const QRectF inter = tb.adjusted(-3.0, -3.0, 3.0, 3.0).intersected(hb);
            if (!inter.isEmpty() &&
                hb.width() <= tb.width() * 1.45 + 24.0 &&
                hb.height() <= tb.height() * 1.65 + 18.0) {
                attach = true;
                break;
            }
        }
        if (!attach && clickOnly) {
            for (const auto& ib : selInkBoxes) {
                const QRectF inter = ib.adjusted(-3.0, -3.0, 3.0, 3.0).intersected(hb);
                if (!inter.isEmpty() &&
                    hb.width() <= ib.width() * 1.60 + 24.0 &&
                    hb.height() <= ib.height() * 1.65 + 18.0) {
                    attach = true;
                    break;
                }
            }
        }
        if (attach) {
            m_selectedStrokeIds.insert(s.id);
        }
    }
}

void CanvasWidget::replaceOverlappedHighlighterStrokes(Page& pg, const Stroke& newHlStroke) {
    if (newHlStroke.points.isEmpty()) {
        return;
    }
    const QRectF newBox = newHlStroke.boundingBox();
    // 1) Replace any WordHighlights covered along the freehand highlighter swipe.
    for (int wi = pg.wordHighlights.size() - 1; wi >= 0; --wi) {
        const QRectF wb = Beautifier::wordHighlightBounds(pg.wordHighlights[wi]);
        if (!wb.intersects(newBox)) {
            continue;
        }
        const double probeR = std::max(newHlStroke.baseWidth * 0.65, wb.height() * 0.45);
        int hits = 0;
        constexpr int kProbes = 5;
        for (int k = 0; k < kProbes; ++k) {
            const double px = wb.left() + wb.width() * (k + 0.5) / kProbes;
            if (strokeHitsPoint(newHlStroke, QPointF(px, wb.center().y()), probeR)) {
                ++hits;
            }
        }
        if (hits >= 2) {
            pg.wordHighlights.removeAt(wi);
        }
    }

    // 2) Replace or carve existing highlighter strokes covered by the new highlighter stroke.
    QVector<QPointF> pathSamples;
    if (!newHlStroke.points.isEmpty()) {
        pathSamples.push_back({newHlStroke.points[0].x, newHlStroke.points[0].y});
        const double stepMin = std::max(3.0, newHlStroke.baseWidth * 0.35);
        for (int i = 1; i < newHlStroke.points.size(); ++i) {
            const QPointF cur(newHlStroke.points[i].x, newHlStroke.points[i].y);
            if (std::hypot(cur.x() - pathSamples.last().x(), cur.y() - pathSamples.last().y()) >= stepMin ||
                i + 1 == newHlStroke.points.size()) {
                pathSamples.push_back(cur);
            }
        }
    }

    for (int si = pg.strokes.size() - 1; si >= 0; --si) {
        const Stroke ex = pg.strokes[si];
        if (!ex.isHighlighter || ex.layer == 0 || !ex.boundingBox().intersects(newBox)) {
            continue;
        }
        if (ex.isHighlightRect) {
            const QRectF eb = ex.boundingBox();
            int rectHits = 0;
            const double hitR = std::max(newHlStroke.baseWidth * 0.65, 6.0);
            for (int ry = 0; ry < 2; ++ry) {
                for (int rx = 0; rx < 4; ++rx) {
                    const QPointF probe(eb.left() + eb.width() * (rx + 0.5) / 4.0,
                                        eb.top() + eb.height() * (ry + 0.5) / 2.0);
                    if (strokeHitsPoint(newHlStroke, probe, hitR)) {
                        ++rectHits;
                    }
                }
            }
            if (rectHits >= 3) {
                pg.strokes.removeAt(si);
            }
            continue;
        }

        const double hitR = std::max(ex.baseWidth, newHlStroke.baseWidth) * 0.72;
        const int step = std::max(1, static_cast<int>(ex.points.size() / 24));
        int checked = 0;
        int hits = 0;
        for (int pi = 0; pi < ex.points.size(); pi += step) {
            ++checked;
            if (strokeHitsPoint(newHlStroke, QPointF(ex.points[pi].x, ex.points[pi].y), hitR)) {
                ++hits;
            }
        }
        const double frac = (checked > 0) ? (static_cast<double>(hits) / checked) : 0.0;
        if (frac >= 0.50) {
            pg.strokes.removeAt(si);
        } else if (frac >= 0.08 && !pathSamples.isEmpty()) {
            const double carveR = std::max(4.0, newHlStroke.baseWidth * 0.45);
            QVector<Stroke> curList = {ex};
            for (const QPointF& sp : pathSamples) {
                QVector<Stroke> nextList;
                for (const Stroke& segSt : curList) {
                    if (!segSt.boundingBox().adjusted(-carveR, -carveR, carveR, carveR).contains(sp)) {
                        nextList.push_back(segSt);
                        continue;
                    }
                    QVector<Stroke> pieces;
                    if (eraseStrokeByCircle(segSt, sp, carveR, pieces)) {
                        for (const Stroke& pc : pieces) {
                            nextList.push_back(pc);
                        }
                    } else {
                        nextList.push_back(segSt);
                    }
                }
                curList = std::move(nextList);
                if (curList.isEmpty()) {
                    break;
                }
            }
            pg.strokes.removeAt(si);
            for (int k = 0; k < curList.size(); ++k) {
                pg.strokes.insert(si + k, std::move(curList[k]));
            }
        }
    }
}

QRect CanvasWidget::viewportBoundsInWidget() const {
    if (QScrollArea* sa = findParentScrollArea()) {
        if (sa->viewport()) {
            return QRect(sa->horizontalScrollBar()->value(),
                         sa->verticalScrollBar()->value(),
                         sa->viewport()->width(),
                         sa->viewport()->height());
        }
    }
    return rect();
}

int CanvasWidget::targetGuidePageForWidgetPos(const QPointF& widgetPos) const {
    const int direct = hitTestPage(widgetPos);
    if (direct >= 0) {
        return direct;
    }
    if (m_layouts.isEmpty()) {
        return -1;
    }
    int best = std::clamp(m_currentPage, 0, static_cast<int>(m_layouts.size()) - 1);
    double bestDist = 1e18;
    for (int i = 0; i < m_layouts.size(); ++i) {
        const QRectF& r = m_layouts[i].rect;
        const double dy = (widgetPos.y() < r.top()) ? (r.top() - widgetPos.y())
                                                    : (widgetPos.y() > r.bottom() ? (widgetPos.y() - r.bottom()) : 0.0);
        if (dy < bestDist) {
            bestDist = dy;
            best = i;
        }
    }
    return best;
}

int CanvasWidget::hitTestGuide(const QPointF& widgetPos) const {
    if (!m_guidesVisible || m_guides.isEmpty()) {
        return -1;
    }
    constexpr double kTolPx = 5.5;
    for (int i = m_guides.size() - 1; i >= 0; --i) {
        const VisualGuide& g = m_guides[i];
        if (g.pageIdx < 0 || g.pageIdx >= m_layouts.size()) {
            continue;
        }
        const QRectF& r = m_layouts[g.pageIdx].rect;
        if (g.orientation == Qt::Horizontal) {
            const double gy = r.top() + g.pagePos * m_zoom;
            if (widgetPos.x() >= r.left() - 6.0 && widgetPos.x() <= r.right() + 6.0 &&
                std::abs(widgetPos.y() - gy) <= kTolPx) {
                return i;
            }
        } else {
            const double gx = r.left() + g.pagePos * m_zoom;
            if (widgetPos.y() >= r.top() - 6.0 && widgetPos.y() <= r.bottom() + 6.0 &&
                std::abs(widgetPos.x() - gx) <= kTolPx) {
                return i;
            }
        }
    }
    return -1;
}

QPointF CanvasWidget::snapPointToGuides(int pageIdx, QPointF pt) const {
    if (!m_guidesVisible || !m_snapToGuides || m_guides.isEmpty()) {
        return pt;
    }
    const double tol = 5.5 / std::max(0.35, m_zoom);
    double bestDx = tol + 1.0;
    double bestDy = tol + 1.0;
    double bestX = pt.x();
    double bestY = pt.y();
    for (const auto& g : m_guides) {
        if (g.pageIdx != pageIdx) {
            continue;
        }
        if (g.orientation == Qt::Vertical) {
            const double d = std::abs(pt.x() - g.pagePos);
            if (d < bestDx) {
                bestDx = d;
                bestX = g.pagePos;
            }
        } else {
            const double d = std::abs(pt.y() - g.pagePos);
            if (d < bestDy) {
                bestDy = d;
                bestY = g.pagePos;
            }
        }
    }
    return QPointF(bestX, bestY);
}

QString CanvasWidget::formatRulerCoord(double pagePt) const {
    if (m_rulerUnit == RulerUnit::Centimeters) {
        return QStringLiteral("%1 cm").arg(pagePt / kPtPerCm, 0, 'f', 2);
    }
    return QStringLiteral("%1 pt").arg(qRound(pagePt));
}

bool CanvasWidget::beginRulerOrGuideDrag(const QPointF& widgetPos, ToolKind effective, bool allowExistingGuideDrag) {
    if (!m_showRulers || effective == ToolKind::PinRegion || !m_notebook || m_notebook->pages.isEmpty()) {
        return false;
    }
    const QRect vp = viewportBoundsInWidget();
    const bool inCorner = (widgetPos.x() >= vp.left() && widgetPos.x() <= vp.left() + kRulerSizePx &&
                           widgetPos.y() >= vp.top() && widgetPos.y() <= vp.top() + kRulerSizePx);
    if (inCorner) {
        setRulerUnit(m_rulerUnit == RulerUnit::Centimeters ? RulerUnit::Points : RulerUnit::Centimeters);
        return true;
    }
    const bool inTopRuler = (widgetPos.y() >= vp.top() && widgetPos.y() <= vp.top() + kRulerSizePx &&
                             widgetPos.x() > vp.left() + kRulerSizePx);
    const bool inLeftRuler = (widgetPos.x() >= vp.left() && widgetPos.x() <= vp.left() + kRulerSizePx &&
                              widgetPos.y() > vp.top() + kRulerSizePx);
    if (inTopRuler || inLeftRuler) {
        m_draggingGuide = true;
        m_creatingNewGuide = true;
        m_dragGuideOrientation = inTopRuler ? Qt::Horizontal : Qt::Vertical;
        m_dragGuideIndex = -1;
        m_dragGuidePage = targetGuidePageForWidgetPos(widgetPos);
        m_dragGuideWidgetPos = widgetPos;
        m_dragGuidePagePos = 0.0;
        setCursor(m_dragGuideOrientation == Qt::Horizontal ? Qt::SizeVerCursor : Qt::SizeHorCursor);
        update();
        return true;
    }
    if (allowExistingGuideDrag && m_guidesVisible && (effective == ToolKind::Lasso || effective == ToolKind::Hand)) {
        const int pgCheck = hitTestPage(widgetPos);
        const QRectF selB = (pgCheck == m_selectionPage && hasSelection()) ? cachedSelectionBounds(pgCheck) : QRectF();
        const QPointF pPt = (pgCheck >= 0) ? widgetToPage(pgCheck, widgetPos) : QPointF();
        const int gi = hitTestGuide(widgetPos);
        if (gi >= 0 && (selB.isEmpty() || !selB.contains(pPt))) {
            m_draggingGuide = true;
            m_creatingNewGuide = false;
            m_dragGuideIndex = gi;
            m_dragGuideOrientation = m_guides[gi].orientation;
            m_dragGuidePage = m_guides[gi].pageIdx;
            m_dragGuidePagePos = m_guides[gi].pagePos;
            m_dragGuideWidgetPos = widgetPos;
            setCursor(m_dragGuideOrientation == Qt::Horizontal ? Qt::SizeVerCursor : Qt::SizeHorCursor);
            update();
            return true;
        }
    }
    return false;
}

void CanvasWidget::moveRulerOrGuideDrag(const QPointF& widgetPos) {
    if (!m_draggingGuide || !m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    m_dragGuideWidgetPos = widgetPos;
    const int targetPg = targetGuidePageForWidgetPos(widgetPos);
    if (targetPg >= 0 && targetPg < m_notebook->pages.size()) {
        m_dragGuidePage = targetPg;
        const QPointF pPt = widgetToPage(targetPg, widgetPos);
        const Page& pg = m_notebook->pages[targetPg];
        m_dragGuidePagePos = (m_dragGuideOrientation == Qt::Horizontal)
                                 ? std::clamp(pPt.y(), 0.0, pg.height)
                                 : std::clamp(pPt.x(), 0.0, pg.width);
    }
    update();
}

void CanvasWidget::endRulerOrGuideDrag(const QPointF& widgetPos) {
    if (!m_draggingGuide) {
        return;
    }
    const QRect vp = viewportBoundsInWidget();
    const bool droppedOnRuler = (m_dragGuideOrientation == Qt::Horizontal)
                                    ? (widgetPos.y() <= vp.top() + kRulerSizePx + 2.0)
                                    : (widgetPos.x() <= vp.left() + kRulerSizePx + 2.0);
    if (!droppedOnRuler && m_notebook && m_dragGuidePage >= 0 && m_dragGuidePage < m_notebook->pages.size()) {
        const QPointF pPt = widgetToPage(m_dragGuidePage, widgetPos);
        const Page& pg = m_notebook->pages[m_dragGuidePage];
        const double pos = (m_dragGuideOrientation == Qt::Horizontal)
                               ? std::clamp(pPt.y(), 0.0, pg.height)
                               : std::clamp(pPt.x(), 0.0, pg.width);
        if (m_creatingNewGuide) {
            m_guides.push_back({nextItemId(), m_dragGuidePage, m_dragGuideOrientation, pos});
            m_guidesVisible = true;
        } else if (m_dragGuideIndex >= 0 && m_dragGuideIndex < m_guides.size()) {
            m_guides[m_dragGuideIndex].pageIdx = m_dragGuidePage;
            m_guides[m_dragGuideIndex].pagePos = pos;
        }
    } else if (!m_creatingNewGuide && m_dragGuideIndex >= 0 && m_dragGuideIndex < m_guides.size()) {
        m_guides.removeAt(m_dragGuideIndex);
    }
    m_draggingGuide = false;
    m_creatingNewGuide = false;
    m_dragGuideIndex = -1;
    setTool(m_tool);
    emit guidesCountChanged(static_cast<int>(m_guides.size()));
    update();
}

void CanvasWidget::drawRulersAndGuides(QPainter& p) {
    if (!m_notebook || m_layouts.isEmpty()) {
        return;
    }
    const QRect vp = viewportBoundsInWidget();

    // 1) Draw purely visual 1 cm left binding margin band + Photoshop-style guide lines (never exported to PDF).
    if (m_showRulers) {
        p.save();
        for (int i = 0; i < m_layouts.size(); ++i) {
            if (i >= m_notebook->pages.size()) break;
            const QRectF& r = m_layouts[i].rect;
            if (!r.intersects(vp)) continue;
            const double mPx = leftMarginPt() * m_zoom;
            const QRectF marginBand(r.left(), r.top(), mPx, r.height());
            p.fillRect(marginBand, QColor(249, 115, 22, 16));
            p.setPen(QPen(QColor(249, 115, 22, 145), 1.0, Qt::DashLine));
            p.drawLine(QPointF(r.left() + mPx, r.top()), QPointF(r.left() + mPx, r.bottom()));
        }
        p.restore();
    }
    if (m_showRulers && m_guidesVisible) {
        p.save();
        for (int i = 0; i < m_guides.size(); ++i) {
            const VisualGuide& g = m_guides[i];
            if (g.pageIdx < 0 || g.pageIdx >= m_layouts.size()) {
                continue;
            }
            const QRectF& r = m_layouts[g.pageIdx].rect;
            if (!r.intersects(vp)) {
                continue;
            }
            const bool isDragged = (m_draggingGuide && !m_creatingNewGuide && i == m_dragGuideIndex);
            p.setPen(QPen(isDragged ? QColor(37, 99, 235) : QColor(6, 182, 212, 220),
                          isDragged ? 1.5 : 1.1, isDragged ? Qt::DashLine : Qt::SolidLine));
            if (g.orientation == Qt::Horizontal) {
                const double y = r.top() + g.pagePos * m_zoom;
                p.drawLine(QPointF(r.left() - 6.0, y), QPointF(r.right() + 6.0, y));
            } else {
                const double x = r.left() + g.pagePos * m_zoom;
                p.drawLine(QPointF(x, r.top() - 6.0), QPointF(x, r.bottom() + 6.0));
            }
        }
        if (m_draggingGuide && m_dragGuidePage >= 0 && m_dragGuidePage < m_layouts.size()) {
            const QRectF& r = m_layouts[m_dragGuidePage].rect;
            p.setPen(QPen(QColor(37, 99, 235), 1.5, Qt::DashLine));
            if (m_dragGuideOrientation == Qt::Horizontal) {
                const double y = r.top() + m_dragGuidePagePos * m_zoom;
                p.drawLine(QPointF(r.left() - 8.0, y), QPointF(r.right() + 8.0, y));
            } else {
                const double x = r.left() + m_dragGuidePagePos * m_zoom;
                p.drawLine(QPointF(x, r.top() - 8.0), QPointF(x, r.bottom() + 8.0));
            }
            const QString tag = QStringLiteral("%1: %2")
                                    .arg(m_dragGuideOrientation == Qt::Horizontal ? QStringLiteral("Y") : QStringLiteral("X"),
                                         formatRulerCoord(m_dragGuidePagePos));
            QFont badgeFont(QStringLiteral("DejaVu Sans"), 8);
            p.setFont(badgeFont);
            const QFontMetrics fm(badgeFont);
            const QRectF pill(m_dragGuideWidgetPos.x() + 12.0, m_dragGuideWidgetPos.y() + 12.0,
                              fm.horizontalAdvance(tag) + 12.0, fm.height() + 6.0);
            p.setBrush(QColor(15, 23, 42, 225));
            p.setPen(QPen(QColor(56, 189, 248), 1.0));
            p.drawRoundedRect(pill, 4.0, 4.0);
            p.setPen(Qt::white);
            p.drawText(pill, Qt::AlignCenter, tag);
        }
        p.restore();
    }

    if (!m_showRulers) {
        return;
    }

    // 2) Top Horizontal & Left Vertical Rulers pinned to visible viewport edges.
    int refPage = std::clamp(m_currentPage, 0, static_cast<int>(m_layouts.size()) - 1);
    const QRectF rulerProbe(vp.left() + kRulerSizePx, vp.top() + kRulerSizePx,
                            std::max(10.0, static_cast<double>(vp.width()) - kRulerSizePx),
                            std::max(10.0, static_cast<double>(vp.height()) - kRulerSizePx));
    double bestOverlap = -1.0;
    for (int i = 0; i < m_layouts.size(); ++i) {
        const QRectF inter = m_layouts[i].rect.intersected(rulerProbe);
        if (!inter.isEmpty()) {
            const double area = inter.width() * inter.height();
            if (area > bestOverlap) {
                bestOverlap = area;
                refPage = i;
            }
        }
    }
    const Page& pg = m_notebook->pages[refPage];
    const QRectF& pageWRect = m_layouts[refPage].rect;
    const double unitPt = (m_rulerUnit == RulerUnit::Centimeters) ? kPtPerCm : 72.0;
    const double majorStepU = (m_rulerUnit == RulerUnit::Centimeters)
                                  ? ((m_zoom < 0.72) ? 2.0 : 1.0)
                                  : ((m_zoom < 0.72) ? 2.0 : 1.0);
    const int subDivs = (m_rulerUnit == RulerUnit::Centimeters)
                            ? ((m_zoom >= 1.15) ? 10 : 2)
                            : ((m_zoom >= 0.90) ? 4 : 2);
    const double subStepU = majorStepU / subDivs;

    p.save();
    const int rSz = static_cast<int>(kRulerSizePx);
    const QRect topBar(vp.left() + rSz, vp.top(), std::max(0, vp.width() - rSz), rSz);
    const QRect leftBar(vp.left(), vp.top() + rSz, rSz, std::max(0, vp.height() - rSz));
    const QRect cornerBox(vp.left(), vp.top(), rSz, rSz);

    p.fillRect(topBar, QColor(30, 34, 42, 244));
    p.fillRect(leftBar, QColor(30, 34, 42, 244));
    p.fillRect(cornerBox, QColor(24, 28, 35, 250));

    QFont rulerFont(QStringLiteral("DejaVu Sans"), 7);
    p.setFont(rulerFont);

    // Top ruler ticks
    p.setClipRect(topBar);
    const double maxU_X = pg.width / unitPt;
    for (int k = 0;; ++k) {
        const double uVal = k * subStepU;
        if (uVal > maxU_X + 0.001) {
            break;
        }
        const double xPx = pageWRect.left() + uVal * unitPt * m_zoom;
        if (xPx < topBar.left() - 20.0 || xPx > topBar.right() + 20.0) {
            continue;
        }
        const bool isMajor = (k % subDivs == 0);
        const bool isMid = (!isMajor && subDivs >= 2 && (k % (subDivs / 2) == 0));
        const double tickH = isMajor ? 10.0 : (isMid ? 6.5 : 3.5);
        p.setPen(QPen(isMajor ? QColor(203, 213, 225) : QColor(100, 116, 139), 1.0));
        p.drawLine(QPointF(xPx, topBar.bottom() - tickH), QPointF(xPx, topBar.bottom()));
        if (isMajor) {
            const int labelNum = (m_rulerUnit == RulerUnit::Centimeters)
                                     ? static_cast<int>(std::round(uVal))
                                     : static_cast<int>(std::round(uVal * unitPt));
            p.setPen(QColor(226, 232, 240));
            p.drawText(QRectF(xPx + 2.0, topBar.top() + 1.0, 34.0, 11.0), Qt::AlignLeft | Qt::AlignTop,
                       QString::number(labelNum));
        }
    }
    // Explicit 1 cm left binding margin marker (amber) & midpoint of remaining printable width (cyan ▼)
    {
        const double marginPx = pageWRect.left() + leftMarginPt() * m_zoom;
        if (marginPx >= topBar.left() - 2.0 && marginPx <= topBar.right() + 2.0) {
            p.setPen(QPen(QColor(249, 115, 22), 2.0));
            p.drawLine(QPointF(marginPx, topBar.top()), QPointF(marginPx, topBar.bottom()));
        }
        const double centerPx = pageWRect.left() + printableCenterX(pg.width) * m_zoom;
        if (centerPx >= topBar.left() - 8.0 && centerPx <= topBar.right() + 8.0) {
            p.setPen(QPen(QColor(14, 165, 233), 1.6));
            p.drawLine(QPointF(centerPx, topBar.top() + 5.0), QPointF(centerPx, topBar.bottom()));
            QPolygonF tri;
            tri << QPointF(centerPx - 4.5, topBar.top() + 1.0)
                << QPointF(centerPx + 4.5, topBar.top() + 1.0)
                << QPointF(centerPx, topBar.top() + 7.5);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(14, 165, 233));
            p.drawPolygon(tri);
        }
    }
    if (m_hoverVisible) {
        p.setPen(QPen(QColor(56, 189, 248), 1.3));
        p.drawLine(QPointF(m_hoverWidgetPos.x(), topBar.top()), QPointF(m_hoverWidgetPos.x(), topBar.bottom()));
    }
    p.setPen(QColor(56, 65, 82));
    p.drawLine(topBar.bottomLeft(), topBar.bottomRight());

    // Left ruler ticks
    p.setClipRect(leftBar);
    const double maxU_Y = pg.height / unitPt;
    for (int k = 0;; ++k) {
        const double uVal = k * subStepU;
        if (uVal > maxU_Y + 0.001) {
            break;
        }
        const double yPx = pageWRect.top() + uVal * unitPt * m_zoom;
        if (yPx < leftBar.top() - 20.0 || yPx > leftBar.bottom() + 20.0) {
            continue;
        }
        const bool isMajor = (k % subDivs == 0);
        const bool isMid = (!isMajor && subDivs >= 2 && (k % (subDivs / 2) == 0));
        const double tickW = isMajor ? 10.0 : (isMid ? 6.5 : 3.5);
        p.setPen(QPen(isMajor ? QColor(203, 213, 225) : QColor(100, 116, 139), 1.0));
        p.drawLine(QPointF(leftBar.right() - tickW, yPx), QPointF(leftBar.right(), yPx));
        if (isMajor) {
            const int labelNum = (m_rulerUnit == RulerUnit::Centimeters)
                                     ? static_cast<int>(std::round(uVal))
                                     : static_cast<int>(std::round(uVal * unitPt));
            p.setPen(QColor(226, 232, 240));
            p.save();
            p.translate(leftBar.left() + 10.0, yPx + 2.0);
            p.rotate(-90.0);
            p.drawText(QRectF(-34.0, -9.0, 34.0, 11.0), Qt::AlignRight | Qt::AlignTop, QString::number(labelNum));
            p.restore();
        }
    }
    if (m_hoverVisible) {
        p.setPen(QPen(QColor(56, 189, 248), 1.3));
        p.drawLine(QPointF(leftBar.left(), m_hoverWidgetPos.y()), QPointF(leftBar.right(), m_hoverWidgetPos.y()));
    }
    p.setPen(QColor(56, 65, 82));
    p.drawLine(leftBar.topRight(), leftBar.bottomRight());

    // Corner unit button badge
    p.setClipping(false);
    p.setPen(QColor(56, 65, 82));
    p.drawRect(cornerBox);
    p.setPen(QColor(148, 163, 184));
    p.drawText(cornerBox, Qt::AlignCenter, (m_rulerUnit == RulerUnit::Centimeters) ? QStringLiteral("cm") : QStringLiteral("pt"));
    p.restore();
}

void CanvasWidget::setBuilderOverlayActive(bool active) {
    if (m_builderOverlayActive == active) {
        return;
    }
    m_builderOverlayActive = active;
    m_builderPointerDown = false;
    m_builderDraggingActive = false;
    m_builderDraggingStaged = false;
    m_builderPendingPanOrPlace = false;
    m_builderSnappedCenter = false;
    m_builderSnappedBottom = false;
    if (active) {
        clearSelection(true);
        commitInlineTextEdit();
        setCursor(Qt::CrossCursor);
    } else {
        m_builderStaged.clear();
        m_builderActivePiece = BuilderOverlayPiece{};
        if (!m_builderExcludedItemIds.isEmpty()) {
            m_builderExcludedItemIds.clear();
            m_pageCache.remove(m_builderOverlayPage);
        }
        setTool(m_tool);
    }
    update();
}

void CanvasWidget::setBuilderOverlayAnchor(int pageIdx, const QPointF& pagePos) {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        return;
    }
    const int oldPg = m_builderOverlayPage;
    m_builderOverlayPage = std::clamp(pageIdx, 0, static_cast<int>(m_notebook->pages.size()) - 1);
    const QPointF clamped = clampBuilderPiecePos(m_builderOverlayPage, m_builderActivePiece, pagePos);
    m_builderOverlayAnchor = clamped;
    if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Text) {
        m_builderActivePiece.textItem.pos = clamped;
    } else if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Math) {
        m_builderActivePiece.mathItem.pos = clamped;
    } else if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Table) {
        m_builderActivePiece.tableItem.pos = clamped;
    } else {
        m_builderActivePiece.planeItem.originPage = clamped;
    }
    if (m_builderOverlayPage != oldPg) {
        m_pageCache.remove(oldPg);
        m_pageCache.remove(m_builderOverlayPage);
    }
    update();
}

void CanvasWidget::setBuilderActivePiece(const BuilderOverlayPiece& piece) {
    m_builderActivePiece = piece;
    if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Text) {
        m_builderActivePiece.textItem.pos = m_builderOverlayAnchor;
    } else if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Math) {
        m_builderActivePiece.mathItem.pos = m_builderOverlayAnchor;
    } else if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Table) {
        m_builderActivePiece.tableItem.pos = m_builderOverlayAnchor;
    } else {
        m_builderActivePiece.planeItem.originPage = m_builderOverlayAnchor;
    }
    update();
}

void CanvasWidget::setBuilderActiveTableCell(int row, int col) {
    m_builderTableActiveRow = row;
    m_builderTableActiveCol = col;
    update();
}

void CanvasWidget::setBuilderStagedPieces(const QVector<BuilderOverlayPiece>& pieces) {
    m_builderStaged = pieces;
    update();
}

void CanvasWidget::setBuilderExcludedItemIds(const QSet<uint64_t>& ids) {
    if (m_builderExcludedItemIds == ids) {
        return;
    }
    m_builderExcludedItemIds = ids;
    m_pageCache.clear();
    update();
}

void CanvasWidget::clearBuilderOverlay() {
    m_builderOverlayActive = false;
    m_builderPointerDown = false;
    m_builderDraggingActive = false;
    m_builderDraggingStaged = false;
    m_builderPendingPanOrPlace = false;
    m_builderSnappedCenter = false;
    m_builderSnappedBottom = false;
    m_builderStaged.clear();
    m_builderActivePiece = BuilderOverlayPiece{};
    if (!m_builderExcludedItemIds.isEmpty()) {
        m_builderExcludedItemIds.clear();
        m_pageCache.clear();
    }
    setTool(m_tool);
    update();
}

QPointF CanvasWidget::suggestedBuilderAnchor(int& pageIdxOut) const {
    if (!m_notebook || m_notebook->pages.isEmpty()) {
        pageIdxOut = 0;
        return QPointF(kLeftBindingMarginPt + 12.0, 96.0);
    }
    const int pgIdx = std::clamp(m_currentPage, 0, static_cast<int>(m_notebook->pages.size()) - 1);
    pageIdxOut = pgIdx;
    const Page& pg = m_notebook->pages[pgIdx];

    double maxBottomY = 0.0;
    for (const auto& t : pg.texts) {
        maxBottomY = std::max(maxBottomY, textItemBounds(t, pg.width).bottom());
    }
    for (const auto& m : pg.maths) {
        maxBottomY = std::max(maxBottomY, MathLayout::bounds(m).bottom());
    }
    for (const auto& pl : pg.planes) {
        maxBottomY = std::max(maxBottomY, PlaneRenderer::bounds(pl).bottom());
    }
    for (const auto& im : pg.images) {
        maxBottomY = std::max(maxBottomY, im.rect.bottom());
    }
    for (const auto& s : pg.strokes) {
        if (!s.isHighlighter && s.points.size() >= 2) {
            maxBottomY = std::max(maxBottomY, s.boundingBox().bottom());
        }
    }
    double y = (maxBottomY > 12.0) ? (maxBottomY + 26.0) : 96.0;
    y = std::clamp(y, 44.0, std::max(44.0, pg.height - 96.0));
    return QPointF(kLeftBindingMarginPt + 12.0, y);
}

QRectF CanvasWidget::builderPieceBounds(int pageIdx, const BuilderOverlayPiece& piece) const {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return QRectF(m_builderOverlayAnchor, QSizeF(64.0, 26.0));
    }
    const Page& pg = m_notebook->pages[pageIdx];
    if (piece.kind == BuilderOverlayPiece::Kind::Plane) {
        PlaneItem tmp = piece.planeItem;
        const QRectF b = PlaneRenderer::bounds(tmp);
        return b.isEmpty() ? QRectF(tmp.originPage - QPointF(40, 40), QSizeF(80, 80)) : b;
    }
    if (piece.kind == BuilderOverlayPiece::Kind::Table) {
        const QRectF b = TableRenderer::bounds(piece.tableItem, pg.width);
        return b.isEmpty() ? QRectF(piece.tableItem.pos, QSizeF(120.0, 48.0)) : b;
    }
    if (!piece.hasContent) {
        const double rawFs = (piece.kind == BuilderOverlayPiece::Kind::Text) ? piece.textItem.fontSize : piece.mathItem.fontSize;
        const double fs = std::clamp(rawFs > 0.0 ? rawFs : (m_preferredFontSize > 0.0 ? m_preferredFontSize : 15.0), 8.0, 36.0);
        const QString fam = (piece.kind == BuilderOverlayPiece::Kind::Text && !piece.textItem.fontFamily.isEmpty())
                                ? piece.textItem.fontFamily
                                : ((piece.kind == BuilderOverlayPiece::Kind::Math && !piece.mathItem.fontFamily.isEmpty())
                                       ? piece.mathItem.fontFamily
                                       : m_textFontFamily);
        QFont f(fam);
        f.setPointSizeF(fs);
        f.setItalic(true);
        const QFontMetricsF fm(f);
        const QPointF pos = (piece.kind == BuilderOverlayPiece::Kind::Text) ? piece.textItem.pos : piece.mathItem.pos;
        return QRectF(pos, QSizeF(std::max(32.0, fm.horizontalAdvance(QStringLiteral("Aquí")) + fs * 1.15),
                                  std::max(14.0, fm.height() * 1.12)));
    }
    if (piece.kind == BuilderOverlayPiece::Kind::Text) {
        TextItem tmp = piece.textItem;
        if (tmp.fontFamily.isEmpty()) {
            tmp.fontFamily = m_textFontFamily;
        }
        const QRectF b = textItemBounds(tmp, pg.width);
        return b.isEmpty() ? QRectF(tmp.pos, QSizeF(58.0, 24.0)) : b;
    }
    MathItem tmp = piece.mathItem;
    if (tmp.fontFamily.isEmpty()) {
        tmp.fontFamily = m_textFontFamily;
    }
    const QRectF b = MathLayout::bounds(tmp);
    return b.isEmpty() ? QRectF(tmp.pos, QSizeF(58.0, 24.0)) : b;
}

QPointF CanvasWidget::clampBuilderPiecePos(int pageIdx, const BuilderOverlayPiece& piece,
                                           QPointF desiredPos, BuilderSnapInfo* snapOut,
                                           int ignoreStagedIdx) const {
    if (snapOut) {
        *snapOut = BuilderSnapInfo{};
    }
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        desiredPos.setX(std::max(kLeftBindingMarginPt, desiredPos.x()));
        return desiredPos;
    }
    const Page& pg = m_notebook->pages[pageIdx];
    if (piece.kind == BuilderOverlayPiece::Kind::Plane) {
        PlaneItem tmp = piece.planeItem;
        const QRectF b = PlaneRenderer::bounds(tmp);
        const QPointF relTopLeft = b.topLeft() - tmp.originPage;
        const double minX = kLeftBindingMarginPt - relTopLeft.x() + 4.0;
        const double maxX = std::max(minX, pg.width - (b.right() - tmp.originPage.x()) - 4.0);
        const double minY = 8.0 - relTopLeft.y();
        const double maxY = std::max(minY, pg.height - (b.bottom() - tmp.originPage.y()) - 8.0);
        desiredPos.setX(std::clamp(desiredPos.x(), minX, maxX));
        desiredPos.setY(std::clamp(desiredPos.y(), minY, maxY));
        const double planeCenterOffset = b.center().x() - tmp.originPage.x();
        const double midX = printableCenterX(pg.width);
        if (std::abs((desiredPos.x() + planeCenterOffset) - midX) <= 7.0) {
            desiredPos.setX(std::clamp(midX - planeCenterOffset, minX, maxX));
            if (snapOut) snapOut->center = true;
        }
        return desiredPos;
    }

    constexpr double kBuilderBoxPadX = 4.0;
    constexpr double kBuilderBoxLeftClearancePt = kBuilderBoxPadX + 0.5;
    const QRectF b = builderPieceBounds(pageIdx, piece);
    const double curAnchorX = (piece.kind == BuilderOverlayPiece::Kind::Text)
                                  ? piece.textItem.pos.x()
                                  : (piece.kind == BuilderOverlayPiece::Kind::Table ? piece.tableItem.pos.x() : piece.mathItem.pos.x());
    const double relLeft = b.left() - curAnchorX;
    const double minX = kLeftBindingMarginPt + kBuilderBoxLeftClearancePt - relLeft;
    const double w = std::max(24.0, b.width());
    const double maxX = std::max(minX, pg.width - w - 6.0 - relLeft - kBuilderBoxPadX);
    const double minY = 12.0;
    const double maxY = std::max(minY, pg.height - std::max(20.0, b.height()) - 8.0);
    desiredPos.setX(std::clamp(desiredPos.x(), minX, maxX));
    desiredPos.setY(std::clamp(desiredPos.y(), minY, maxY));
    const double centerOff = (b.center().x() - curAnchorX);
    const double midX = printableCenterX(pg.width);
    if (piece.hasContent && std::abs((desiredPos.x() + centerOff) - midX) <= 7.0) {
        desiredPos.setX(std::clamp(midX - centerOff, minX, maxX));
        if (snapOut) snapOut->center = true;
    }

    // Calibrated typographic-baseline vertical magnet for Text & Math blocks during drag.
    // Aligns the actual bottom of the letters/main math row (ignoring font descent padding,
    // subscripts, or box padding) strictly within 6.0 pt so separate rows never pull pieces away,
    // and prefers the nearest neighbor on the LEFT.
    const bool isTextOrMath = piece.hasContent &&
                              (piece.kind == BuilderOverlayPiece::Kind::Text ||
                               piece.kind == BuilderOverlayPiece::Kind::Math);
    if (snapOut && isTextOrMath) {
        auto textBaselineOffset = [&](const TextItem& t) -> double {
            const double maxW = std::max(40.0, pg.width - t.pos.x() - 16.0);
            const QString fam = t.fontFamily.isEmpty() ? m_textFontFamily : t.fontFamily;
            return Beautifier::richTextItemLastBaselineOffset(
                t, makeFontInPageCoords(fam, t.fontSize), &dpi72ReferenceDevice(), maxW);
        };
        auto pieceBaselineOffset = [&](const BuilderOverlayPiece& bp) -> double {
            if (bp.kind == BuilderOverlayPiece::Kind::Text) {
                return textBaselineOffset(bp.textItem);
            }
            MathItem tmp = bp.mathItem;
            if (tmp.fontFamily.isEmpty()) tmp.fontFamily = m_textFontFamily;
            return MathLayout::baselineOffset(tmp);
        };

        constexpr double kSnapBaselineTolPt = 6.0;
        constexpr double kMaxHorizGapPt = 360.0;
        const double relBaseline = pieceBaselineOffset(piece);
        const double desiredLeft = desiredPos.x() + relLeft;
        const double desiredRight = desiredLeft + b.width();
        const double desiredCenterX = 0.5 * (desiredLeft + desiredRight);
        const double desiredBaselineY = desiredPos.y() + relBaseline;

        bool found = false;
        double bestScore = 1e9;
        double bestTargetY = desiredPos.y();
        double bestBaselineY = desiredBaselineY;
        QRectF bestCandBox;

        auto considerCandidate = [&](const QRectF& candBox, double candBaselineY) {
            if (candBox.isEmpty()) {
                return;
            }
            const double distY = std::abs(desiredBaselineY - candBaselineY);
            if (distY > kSnapBaselineTolPt) {
                return;
            }
            const bool isLeft = (candBox.center().x() < desiredCenterX);
            const double horizGap = isLeft ? std::max(0.0, desiredLeft - candBox.right())
                                           : std::max(0.0, candBox.left() - desiredRight);
            if (horizGap > kMaxHorizGapPt) {
                return;
            }
            const double snappedY = candBaselineY - relBaseline;
            if (snappedY < minY - 0.01 || snappedY > maxY + 0.01) {
                return;
            }
            const double score = (isLeft ? 0.0 : 4.0) + std::min(horizGap, 240.0) * 0.025 + distY * 0.75;
            if (!found || score < bestScore) {
                found = true;
                bestScore = score;
                bestTargetY = std::clamp(snappedY, minY, maxY);
                bestBaselineY = candBaselineY;
                bestCandBox = candBox;
            }
        };

        for (int i = 0; i < m_builderStaged.size(); ++i) {
            if (i == ignoreStagedIdx) {
                continue;
            }
            const auto& sp = m_builderStaged[i];
            if (sp.hasContent &&
                (sp.kind == BuilderOverlayPiece::Kind::Text || sp.kind == BuilderOverlayPiece::Kind::Math)) {
                const double baseY = (sp.kind == BuilderOverlayPiece::Kind::Text ? sp.textItem.pos.y() : sp.mathItem.pos.y()) +
                                     pieceBaselineOffset(sp);
                considerCandidate(builderPieceBounds(pageIdx, sp), baseY);
            }
        }
        if (ignoreStagedIdx >= 0 && m_builderActivePiece.hasContent &&
            (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Text ||
             m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Math)) {
            const double baseY = (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Text
                                      ? m_builderActivePiece.textItem.pos.y()
                                      : m_builderActivePiece.mathItem.pos.y()) +
                                 pieceBaselineOffset(m_builderActivePiece);
            considerCandidate(builderPieceBounds(pageIdx, m_builderActivePiece), baseY);
        }
        for (const auto& t : pg.texts) {
            if (!m_builderExcludedItemIds.contains(t.id)) {
                TextItem tmp = t;
                if (tmp.fontFamily.isEmpty()) tmp.fontFamily = m_textFontFamily;
                considerCandidate(textItemBounds(tmp, pg.width), tmp.pos.y() + textBaselineOffset(tmp));
            }
        }
        for (const auto& m : pg.maths) {
            if (!m_builderExcludedItemIds.contains(m.id)) {
                MathItem tmp = m;
                if (tmp.fontFamily.isEmpty()) tmp.fontFamily = m_textFontFamily;
                considerCandidate(MathLayout::bounds(tmp), tmp.pos.y() + MathLayout::baselineOffset(tmp));
            }
        }

        if (found) {
            desiredPos.setY(bestTargetY);
            snapOut->bottom = true;
            snapOut->bottomY = bestBaselineY;
            snapOut->bottomX0 = std::min(bestCandBox.left(), desiredLeft);
            snapOut->bottomX1 = std::max(bestCandBox.right(), desiredRight);
        }
    }
    return desiredPos;
}

void CanvasWidget::drawBuilderOverlay(QPainter& p, int pageIdx, const QRectF& pageWidgetRect) const {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const Page& pg = m_notebook->pages[pageIdx];

    auto drawOnePiece = [&](const BuilderOverlayPiece& piece, bool isActive) {
        const QRectF b = builderPieceBounds(pageIdx, piece).adjusted(-4.0, -3.0, 4.0, 3.0);
        const QColor strokeCol = isActive ? QColor(37, 99, 235) : QColor(22, 163, 74);
        const QColor fillCol = isActive ? QColor(219, 234, 254, piece.hasContent ? 58 : 130)
                                        : QColor(220, 252, 231, 68);
        p.setBrush(fillCol);
        p.setPen(QPen(strokeCol, (isActive ? 1.5 : 1.25) / m_zoom, Qt::DashLine));
        p.drawRoundedRect(b, 4.5, 4.5);

        if (piece.kind == BuilderOverlayPiece::Kind::Plane) {
            PlaneRenderer::render(p, piece.planeItem);
        } else if (piece.kind == BuilderOverlayPiece::Kind::Table) {
            TableRenderer::render(p, piece.tableItem, pg.width,
                                  isActive ? m_builderTableActiveRow : -1,
                                  isActive ? m_builderTableActiveCol : -1,
                                  isActive);
        } else if (!piece.hasContent) {
            const double rawFs = (piece.kind == BuilderOverlayPiece::Kind::Text) ? piece.textItem.fontSize : piece.mathItem.fontSize;
            const double fs = std::clamp(rawFs > 0.0 ? rawFs : (m_preferredFontSize > 0.0 ? m_preferredFontSize : 15.0), 8.0, 36.0);
            const QString fam = (piece.kind == BuilderOverlayPiece::Kind::Text && !piece.textItem.fontFamily.isEmpty())
                                    ? piece.textItem.fontFamily
                                    : ((piece.kind == BuilderOverlayPiece::Kind::Math && !piece.mathItem.fontFamily.isEmpty())
                                           ? piece.mathItem.fontFamily
                                           : m_textFontFamily);
            QFont f(fam);
            f.setPointSizeF(fs);
            f.setItalic(true);
            p.setFont(f);
            p.setPen(QColor(37, 99, 235, 225));
            p.drawText(b, Qt::AlignCenter, QStringLiteral("Aquí"));
        } else if (piece.kind == BuilderOverlayPiece::Kind::Text) {
            TextItem tmp = piece.textItem;
            if (tmp.fontFamily.isEmpty()) tmp.fontFamily = m_textFontFamily;
            renderTextItem(p, tmp, pg.width);
        } else {
            MathItem tmp = piece.mathItem;
            if (tmp.fontFamily.isEmpty()) tmp.fontFamily = m_textFontFamily;
            MathLayout::render(p, tmp);
        }
    };

    p.save();
    p.setClipRect(pageWidgetRect);
    p.translate(pageWidgetRect.topLeft());
    p.scale(m_zoom, m_zoom);

    p.fillRect(QRectF(0.0, 0.0, kLeftBindingMarginPt, pg.height), QColor(245, 158, 11, 24));
    p.setPen(QPen(QColor(217, 119, 6, 125), 0.9 / m_zoom, Qt::DashLine));
    p.drawLine(QPointF(kLeftBindingMarginPt, 0.0), QPointF(kLeftBindingMarginPt, pg.height));

    if (m_builderSnappedCenter) {
        const double midX = printableCenterX(pg.width);
        p.setPen(QPen(QColor(14, 165, 233, 220), 1.35 / m_zoom, Qt::DashLine));
        p.drawLine(QPointF(midX, 0.0), QPointF(midX, pg.height));
    }
    if (m_builderSnappedBottom) {
        // Draw directly along the aligned typographic baseline (bottom of letters / main math row).
        const double guideY = m_builderSnapBottomY;
        const double x0 = std::max(kLeftBindingMarginPt, m_builderSnapBottomX0 - 6.0);
        const double x1 = std::min(pg.width - 4.0, m_builderSnapBottomX1 + 6.0);
        p.setPen(QPen(QColor(14, 165, 233, 235), 1.35 / m_zoom, Qt::DashLine));
        p.drawLine(QPointF(x0, guideY), QPointF(x1, guideY));
        p.setBrush(QColor(14, 165, 233, 240));
        p.setPen(Qt::NoPen);
        const double r = 2.1 / m_zoom;
        p.drawEllipse(QPointF(x0, guideY), r, r);
        p.drawEllipse(QPointF(x1, guideY), r, r);
    }

    for (const auto& staged : m_builderStaged) {
        drawOnePiece(staged, false);
    }
    drawOnePiece(m_builderActivePiece, true);
    p.restore();
}

bool CanvasWidget::beginBuilderOverlayPointer(int pageIdx, const QPointF& widgetPos, const QPointF& globalPos) {
    if (!m_builderOverlayActive || !m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return false;
    }
    const QPointF pagePos = widgetToPage(pageIdx, widgetPos);
    m_builderPointerDown = true;
    m_builderDraggingActive = false;
    m_builderDraggingStaged = false;
    m_builderPendingPanOrPlace = false;
    m_builderPressedPage = pageIdx;
    m_builderStagedIdx = -1;
    m_builderPressedTableRow = -1;
    m_builderPressedTableCol = -1;
    m_builderPressPagePos = pagePos;
    m_builderPressGlobalPos = globalPos;
    m_builderLastPanGlobal = globalPos;
    m_builderDragMoved = false;

    if (pageIdx == m_builderOverlayPage) {
        QRectF activeHit = builderPieceBounds(pageIdx, m_builderActivePiece).adjusted(-8.0, -6.0, 8.0, 6.0);
        if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Table) {
            // Include the drag handle pill rendered above the active table top-left corner.
            activeHit = activeHit.united(QRectF(m_builderActivePiece.tableItem.pos.x() - 4.0,
                                                m_builderActivePiece.tableItem.pos.y() - 20.0,
                                                114.0, 22.0));
        }
        if (activeHit.contains(pagePos)) {
            if (m_builderActivePiece.kind == BuilderOverlayPiece::Kind::Table) {
                int hr = -1, hc = -1;
                if (TableRenderer::hitTestCell(m_builderActivePiece.tableItem,
                                               m_notebook->pages[pageIdx].width,
                                               pagePos, &hr, &hc)) {
                    m_builderPressedTableRow = hr;
                    m_builderPressedTableCol = hc;
                }
            }
            m_builderDraggingActive = true;
            m_builderDragOffset = pagePos - m_builderOverlayAnchor;
            setCursor(m_builderPressedTableRow >= 0 ? Qt::PointingHandCursor : Qt::ClosedHandCursor);
            return true;
        }
        for (int idx = static_cast<int>(m_builderStaged.size()) - 1; idx >= 0; --idx) {
            const QRectF sh = builderPieceBounds(pageIdx, m_builderStaged[idx]).adjusted(-6.0, -5.0, 6.0, 5.0);
            if (sh.contains(pagePos)) {
                m_builderDraggingStaged = true;
                m_builderStagedIdx = idx;
                const auto& sp = m_builderStaged[idx];
                const QPointF spOrigin = (sp.kind == BuilderOverlayPiece::Kind::Text)
                                             ? sp.textItem.pos
                                             : (sp.kind == BuilderOverlayPiece::Kind::Math
                                                    ? sp.mathItem.pos
                                                    : (sp.kind == BuilderOverlayPiece::Kind::Table
                                                           ? sp.tableItem.pos
                                                           : sp.planeItem.originPage));
                m_builderDragOffset = pagePos - spOrigin;
                return true;
            }
        }
    }

    m_builderPendingPanOrPlace = true;
    return true;
}

void CanvasWidget::moveBuilderOverlayPointer(const QPointF& widgetPos, const QPointF& globalPos) {
    if (!m_builderPointerDown || !m_notebook) {
        return;
    }
    if ((globalPos - m_builderPressGlobalPos).manhattanLength() > 5.0) {
        m_builderDragMoved = true;
    }
    if (m_builderDraggingActive && m_builderOverlayPage >= 0 && m_builderOverlayPage < m_notebook->pages.size()) {
        // If user tapped inside a Table cell, wait until drag exceeds threshold before sliding the table.
        if (m_builderPressedTableRow >= 0 && !m_builderDragMoved) {
            return;
        }
        setCursor(Qt::ClosedHandCursor);
        const QPointF pagePos = widgetToPage(m_builderOverlayPage, widgetPos);
        BuilderSnapInfo snapInfo;
        const QPointF target = clampBuilderPiecePos(m_builderOverlayPage, m_builderActivePiece, pagePos - m_builderDragOffset, &snapInfo, -1);
        m_builderSnappedCenter = snapInfo.center;
        m_builderSnappedBottom = snapInfo.bottom;
        m_builderSnapBottomY = snapInfo.bottomY;
        m_builderSnapBottomX0 = snapInfo.bottomX0;
        m_builderSnapBottomX1 = snapInfo.bottomX1;
        setBuilderOverlayAnchor(m_builderOverlayPage, target);
        emit builderAnchorMoved(m_builderOverlayPage, m_builderOverlayAnchor);
        return;
    }
    if (m_builderDraggingStaged && m_builderDragMoved && m_builderStagedIdx >= 0 && m_builderStagedIdx < m_builderStaged.size()) {
        setCursor(Qt::ClosedHandCursor);
        const QPointF pagePos = widgetToPage(m_builderOverlayPage, widgetPos);
        BuilderSnapInfo snapInfo;
        auto& sp = m_builderStaged[m_builderStagedIdx];
        const QPointF target = clampBuilderPiecePos(m_builderOverlayPage, sp, pagePos - m_builderDragOffset, &snapInfo, m_builderStagedIdx);
        m_builderSnappedCenter = snapInfo.center;
        m_builderSnappedBottom = snapInfo.bottom;
        m_builderSnapBottomY = snapInfo.bottomY;
        m_builderSnapBottomX0 = snapInfo.bottomX0;
        m_builderSnapBottomX1 = snapInfo.bottomX1;
        if (sp.kind == BuilderOverlayPiece::Kind::Text) {
            sp.textItem.pos = target;
        } else if (sp.kind == BuilderOverlayPiece::Kind::Math) {
            sp.mathItem.pos = target;
        } else if (sp.kind == BuilderOverlayPiece::Kind::Table) {
            sp.tableItem.pos = target;
        } else {
            sp.planeItem.originPage = target;
        }
        update();
        return;
    }
    if (m_builderPendingPanOrPlace && m_builderDragMoved) {
        setCursor(Qt::ClosedHandCursor);
        const QPointF delta = (globalPos - m_builderLastPanGlobal) * 2.0;
        m_builderLastPanGlobal = globalPos;
        m_panAccum += delta;
        const int stepX = static_cast<int>(m_panAccum.x());
        const int stepY = static_cast<int>(m_panAccum.y());
        m_panAccum -= QPointF(stepX, stepY);
        if (auto* sa = findParentScrollArea()) {
            sa->horizontalScrollBar()->setValue(sa->horizontalScrollBar()->value() - stepX);
            sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->value() - stepY);
        }
    }
}

void CanvasWidget::endBuilderOverlayPointer() {
    if (!m_builderPointerDown) {
        return;
    }
    if (m_builderDraggingActive && !m_builderDragMoved && m_builderPressedTableRow >= 0 && m_builderPressedTableCol >= 0) {
        emit builderTableCellClicked(m_builderPressedTableRow, m_builderPressedTableCol);
    } else if (m_builderDraggingStaged && !m_builderDragMoved && m_builderStagedIdx >= 0 && m_builderStagedIdx < m_builderStaged.size()) {
        emit builderStagedPieceClicked(m_builderStagedIdx);
    } else if (m_builderPendingPanOrPlace && !m_builderDragMoved && m_builderPressedPage >= 0 && m_notebook &&
               m_builderPressedPage < m_notebook->pages.size()) {
        setBuilderOverlayAnchor(m_builderPressedPage, m_builderPressPagePos);
        if (m_currentPage != m_builderPressedPage) {
            m_currentPage = m_builderPressedPage;
            emit currentPageChanged(m_currentPage);
        }
        emit builderAnchorMoved(m_builderOverlayPage, m_builderOverlayAnchor);
    }
    m_builderPointerDown = false;
    m_builderDraggingActive = false;
    m_builderDraggingStaged = false;
    m_builderPendingPanOrPlace = false;
    m_builderSnappedCenter = false;
    m_builderSnappedBottom = false;
    m_builderStagedIdx = -1;
    m_builderPressedTableRow = -1;
    m_builderPressedTableCol = -1;
    setCursor(Qt::CrossCursor);
    update();
}

void CanvasWidget::commitBuilderTexts(int pageIdx, const QVector<TextItem>& items, const QVector<uint64_t>& replaceIds) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    if (items.isEmpty() && replaceIds.isEmpty()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const Page before = pg;
    if (!replaceIds.isEmpty()) {
        const QSet<uint64_t> skip(replaceIds.begin(), replaceIds.end());
        pg.texts.erase(std::remove_if(pg.texts.begin(), pg.texts.end(),
                                      [&](const TextItem& t) { return skip.contains(t.id); }),
                       pg.texts.end());
    }
    for (TextItem item : items) {
        item.id = nextItemId();
        if (item.fontFamily.isEmpty()) item.fontFamily = m_textFontFamily;
        item.pos.setX(std::clamp(item.pos.x(), kLeftBindingMarginPt, std::max(kLeftBindingMarginPt, pg.width - 24.0)));
        pg.texts.push_back(std::move(item));
    }
    m_pageCache.remove(pageIdx);
    pushPageSnapshot(pageIdx, replaceIds.isEmpty() ? QStringLiteral("Insertar texto") : QStringLiteral("Editar texto"), before);
    emit documentModified();
    update();
}

void CanvasWidget::commitBuilderMaths(int pageIdx, const QVector<MathItem>& items, const QVector<uint64_t>& replaceIds) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    if (items.isEmpty() && replaceIds.isEmpty()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const Page before = pg;
    if (!replaceIds.isEmpty()) {
        const QSet<uint64_t> skip(replaceIds.begin(), replaceIds.end());
        pg.maths.erase(std::remove_if(pg.maths.begin(), pg.maths.end(),
                                      [&](const MathItem& m) { return skip.contains(m.id); }),
                       pg.maths.end());
    }
    for (MathItem item : items) {
        item.id = nextItemId();
        if (item.fontFamily.isEmpty()) item.fontFamily = m_textFontFamily;
        item.pos.setX(std::clamp(item.pos.x(), kLeftBindingMarginPt, std::max(kLeftBindingMarginPt, pg.width - 24.0)));
        pg.maths.push_back(std::move(item));
    }
    m_pageCache.remove(pageIdx);
    pushPageSnapshot(pageIdx, replaceIds.isEmpty() ? QStringLiteral("Insertar fórmula") : QStringLiteral("Editar fórmula"), before);
    emit documentModified();
    update();
}

void CanvasWidget::commitBuilderPlane(int pageIdx, const PlaneItem& plane, uint64_t replaceId) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const Page before = pg;
    PlaneItem stored = plane;
    if (replaceId != 0) {
        bool updated = false;
        for (auto& pl : pg.planes) {
            if (pl.id == replaceId) {
                stored.id = replaceId;
                pl = stored;
                updated = true;
                break;
            }
        }
        if (!updated) {
            stored.id = nextItemId();
            pg.planes.push_back(stored);
        }
    } else {
        stored.id = nextItemId();
        pg.planes.push_back(stored);
    }
    m_pageCache.remove(pageIdx);
    pushPageSnapshot(pageIdx, replaceId != 0 ? QStringLiteral("Editar plano") : QStringLiteral("Insertar plano"), before);
    emit documentModified();
    update();
}

void CanvasWidget::commitBuilderSession(int pageIdx,
                                        const QVector<TextItem>& texts,
                                        const QVector<MathItem>& maths,
                                        const QVector<PlaneItem>& planes,
                                        const QVector<TableItem>& tables,
                                        const QSet<uint64_t>& replaceTextIds,
                                        const QSet<uint64_t>& replaceMathIds,
                                        const QSet<uint64_t>& replacePlaneIds,
                                        const QSet<uint64_t>& replaceTableIds) {
    if (!m_notebook || pageIdx < 0 || pageIdx >= m_notebook->pages.size()) {
        return;
    }
    const bool anyAdd = !texts.isEmpty() || !maths.isEmpty() || !planes.isEmpty() || !tables.isEmpty();
    const bool anyReplace = !replaceTextIds.isEmpty() || !replaceMathIds.isEmpty() ||
                            !replacePlaneIds.isEmpty() || !replaceTableIds.isEmpty();
    if (!anyAdd && !anyReplace) {
        return;
    }
    Page& pg = m_notebook->pages[pageIdx];
    const Page before = pg;

    if (!replaceTextIds.isEmpty()) {
        pg.texts.erase(std::remove_if(pg.texts.begin(), pg.texts.end(),
                                      [&](const TextItem& t) { return replaceTextIds.contains(t.id); }),
                       pg.texts.end());
    }
    if (!replaceMathIds.isEmpty()) {
        pg.maths.erase(std::remove_if(pg.maths.begin(), pg.maths.end(),
                                      [&](const MathItem& m) { return replaceMathIds.contains(m.id); }),
                       pg.maths.end());
    }
    if (!replacePlaneIds.isEmpty()) {
        pg.planes.erase(std::remove_if(pg.planes.begin(), pg.planes.end(),
                                       [&](const PlaneItem& pl) { return replacePlaneIds.contains(pl.id); }),
                        pg.planes.end());
    }
    if (!replaceTableIds.isEmpty()) {
        pg.tables.erase(std::remove_if(pg.tables.begin(), pg.tables.end(),
                                       [&](const TableItem& tbl) { return replaceTableIds.contains(tbl.id); }),
                        pg.tables.end());
    }

    for (TextItem item : texts) {
        item.id = nextItemId();
        if (item.fontFamily.isEmpty()) item.fontFamily = m_textFontFamily;
        item.pos.setX(std::clamp(item.pos.x(), kLeftBindingMarginPt, std::max(kLeftBindingMarginPt, pg.width - 24.0)));
        pg.texts.push_back(std::move(item));
    }
    for (MathItem item : maths) {
        item.id = nextItemId();
        if (item.fontFamily.isEmpty()) item.fontFamily = m_textFontFamily;
        item.pos.setX(std::clamp(item.pos.x(), kLeftBindingMarginPt, std::max(kLeftBindingMarginPt, pg.width - 24.0)));
        pg.maths.push_back(std::move(item));
    }
    for (PlaneItem pl : planes) {
        pl.id = nextItemId();
        if (pl.fontFamily.isEmpty()) pl.fontFamily = m_textFontFamily;
        pg.planes.push_back(std::move(pl));
    }
    for (TableItem tbl : tables) {
        tbl.id = nextItemId();
        if (tbl.fontFamily.isEmpty()) tbl.fontFamily = m_textFontFamily;
        tbl.pos.setX(std::clamp(tbl.pos.x(), kLeftBindingMarginPt, std::max(kLeftBindingMarginPt, pg.width - 48.0)));
        TableRenderer::ensureGridShape(tbl);
        pg.tables.push_back(std::move(tbl));
    }

    const QString label = anyReplace ? QStringLiteral("Editar en constructor") : QStringLiteral("Insertar desde constructor");
    m_pageCache.remove(pageIdx);
    pushPageSnapshot(pageIdx, label, before);
    emit documentModified();
    update();
}

}  // namespace judanotes
