#include "model/TableRenderer.h"

#include "model/MathLayout.h"

#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QRegularExpression>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace judanotes {

namespace {

const QImage& dpi72RefDevice() {
    static const QImage ref = []() {
        QImage img(1, 1, QImage::Format_RGB32);
        img.setDotsPerMeterX(2835);
        img.setDotsPerMeterY(2835);
        return img;
    }();
    return ref;
}

QFont makeTableFont(const QString& family, double ptSize, bool isHeader, const QPaintDevice* dev) {
    QFont f(family.isEmpty() ? QStringLiteral("Coming Soon") : family);
    const double dpiY = dev ? std::max(72.0, static_cast<double>(dev->logicalDpiY())) : 72.0;
    f.setPointSizeF(std::max(5.5, ptSize * 72.0 / dpiY));
    f.setWeight(isHeader ? QFont::Bold : QFont::Light);
    return f;
}

QList<QTextLayout::FormatRange> buildParaBoldFormats(const QVector<TextRange>& boldSpans,
                                                    int offset,
                                                    int paraLen) {
    QList<QTextLayout::FormatRange> formats;
    for (const auto& br : boldSpans) {
        if (br.length <= 0) continue;
        const int s0 = std::max(offset, br.start);
        const int s1 = std::min(offset + paraLen, br.start + br.length);
        if (s1 > s0) {
            QTextLayout::FormatRange fr;
            fr.start = s0 - offset;
            fr.length = s1 - s0;
            fr.format.setFontWeight(QFont::Bold);
            formats.push_back(fr);
        }
    }
    return formats;
}

double measureWrappedTextHeight(const QString& text,
                                const QFont& font,
                                double maxInnerW,
                                const QVector<TextRange>& boldSpans = {}) {
    const QFontMetricsF fm(font, &dpi72RefDevice());
    const double lineH = std::max(9.0, fm.lineSpacing());
    if (text.isEmpty()) {
        return lineH;
    }
    const double safeW = std::max(8.0, maxInnerW);
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    double totalH = 0.0;
    int offset = 0;
    const QStringList paras = text.split(QLatin1Char('\n'));
    for (const QString& para : paras) {
        const int paraLen = para.size();
        if (paraLen == 0) {
            totalH += lineH;
            ++offset;
            continue;
        }
        QTextLayout layout(para, font, &dpi72RefDevice());
        layout.setTextOption(opt);
        if (!boldSpans.isEmpty()) {
            const auto fmts = buildParaBoldFormats(boldSpans, offset, paraLen);
            if (!fmts.isEmpty()) {
                layout.setFormats(fmts);
            }
        }
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(safeW);
            line.setPosition(QPointF(0.0, totalH));
            totalH += std::max(lineH, line.height());
        }
        layout.endLayout();
        offset += paraLen + 1;
    }
    return std::max(lineH, totalH);
}

double measureNaturalTextWidth(const QString& text,
                               const QFont& font,
                               const QVector<TextRange>& boldSpans = {}) {
    if (text.isEmpty()) {
        return 0.0;
    }
    if (!boldSpans.isEmpty()) {
        double maxW = 0.0;
        int offset = 0;
        for (const QString& para : text.split(QLatin1Char('\n'))) {
            const int paraLen = para.size();
            if (paraLen > 0) {
                QTextLayout layout(para, font, &dpi72RefDevice());
                const auto fmts = buildParaBoldFormats(boldSpans, offset, paraLen);
                if (!fmts.isEmpty()) layout.setFormats(fmts);
                layout.beginLayout();
                QTextLine line = layout.createLine();
                if (line.isValid()) {
                    line.setLineWidth(100000.0);
                    maxW = std::max(maxW, line.naturalTextWidth());
                }
                layout.endLayout();
            }
            offset += paraLen + 1;
        }
        return maxW;
    }
    const QFontMetricsF fm(font, &dpi72RefDevice());
    double maxW = 0.0;
    for (const QString& line : text.split(QLatin1Char('\n'))) {
        maxW = std::max(maxW, fm.horizontalAdvance(line));
    }
    return maxW;
}

double measureMinWordWidth(const QString& text,
                           const QFont& font,
                           const QVector<TextRange>& boldSpans = {}) {
    if (text.isEmpty()) {
        return 0.0;
    }
    const QFontMetricsF fm(font, &dpi72RefDevice());
    QFont boldFont = font;
    boldFont.setWeight(QFont::Bold);
    const QFontMetricsF fmBold(boldFont, &dpi72RefDevice());
    double maxWordW = 0.0;
    int offset = 0;
    for (const QString& para : text.split(QLatin1Char('\n'))) {
        int i = 0;
        while (i < para.size()) {
            while (i < para.size() && para.at(i).isSpace()) ++i;
            const int ws = i;
            while (i < para.size() && !para.at(i).isSpace()) ++i;
            if (i > ws) {
                bool anyBold = false;
                for (const auto& br : boldSpans) {
                    if (br.length > 0 && br.start < offset + i && br.start + br.length > offset + ws) {
                        anyBold = true;
                        break;
                    }
                }
                const QString word = para.mid(ws, i - ws);
                maxWordW = std::max(maxWordW, (anyBold ? fmBold : fm).horizontalAdvance(word));
            }
        }
        offset += para.size() + 1;
    }
    return maxWordW;
}

MathItem makeCellMathItem(const TableItem& table, const TableCell& cell, double ptSize) {
    MathItem mi;
    mi.latex = cell.text.trimmed();
    mi.color = cell.color.isValid() ? cell.color : table.textColor;
    mi.fontSize = std::max(6.0, ptSize);
    mi.fontFamily = table.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : table.fontFamily;
    mi.pos = QPointF(0.0, 0.0);
    return mi;
}

void drawRichTextInRect(QPainter& p,
                        const QRectF& innerRect,
                        const QString& text,
                        const QVector<TextColorSpan>& spans,
                        const QVector<TextRange>& boldSpans,
                        const QVector<TextColorSpan>& highlightSpans,
                        const QColor& baseColor,
                        const QFont& devFont,
                        Qt::AlignmentFlag hAlign,
                        double contentHeight) {
    if (text.isEmpty()) {
        return;
    }
    const QFontMetricsF fm(devFont, p.device());
    const double lineH = std::max(8.0, fm.lineSpacing());
    const double glyphTopOff = std::max(0.0, fm.ascent() - fm.capHeight() * 1.15);
    const double glyphBotOff = fm.ascent() + fm.descent() * 0.55;
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    opt.setAlignment(hAlign);

    const double safeW = std::max(8.0, innerRect.width());
    double curY = innerRect.top() + std::max(0.0, (innerRect.height() - contentHeight) * 0.5);

    p.save();
    p.setClipRect(innerRect.adjusted(-2.5, -2.0, 2.5, 2.0), Qt::IntersectClip);
    p.setFont(devFont);
    p.setPen(baseColor);

    int offset = 0;
    const QStringList paras = text.split(QLatin1Char('\n'));
    for (const QString& para : paras) {
        const int paraLen = para.size();
        if (paraLen == 0) {
            curY += lineH;
            ++offset;
            continue;
        }
        QTextLayout layout(para, devFont, p.device());
        layout.setTextOption(opt);

        QList<QTextLayout::FormatRange> formats;
        for (const auto& sp : spans) {
            if (!sp.color.isValid() || sp.length <= 0) continue;
            const int s0 = std::max(offset, sp.start);
            const int s1 = std::min(offset + paraLen, sp.start + sp.length);
            if (s1 > s0) {
                QTextLayout::FormatRange fr;
                fr.start = s0 - offset;
                fr.length = s1 - s0;
                fr.format.setForeground(sp.color);
                formats.push_back(fr);
            }
        }
        for (const auto& br : boldSpans) {
            if (br.length <= 0) continue;
            const int s0 = std::max(offset, br.start);
            const int s1 = std::min(offset + paraLen, br.start + br.length);
            if (s1 > s0) {
                QTextLayout::FormatRange fr;
                fr.start = s0 - offset;
                fr.length = s1 - s0;
                fr.format.setFontWeight(QFont::Bold);
                formats.push_back(fr);
            }
        }
        if (!formats.isEmpty()) {
            layout.setFormats(formats);
        }

        layout.beginLayout();
        double localY = 0.0;
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(safeW);
            line.setPosition(QPointF(0.0, localY));
            localY += std::max(lineH, line.height());
        }
        layout.endLayout();

        // Draw soft highlighter bands directly behind highlighted words/letters before drawing glyphs.
        if (!highlightSpans.isEmpty()) {
            p.save();
            p.setPen(Qt::NoPen);
            for (int li = 0; li < layout.lineCount(); ++li) {
                const QTextLine line = layout.lineAt(li);
                const int ls = offset + line.textStart();
                const int le = ls + line.textLength();
                const double lineTopY = curY + line.position().y();
                for (const auto& hp : highlightSpans) {
                    if (!hp.color.isValid() || hp.length <= 0) continue;
                    const int s0 = std::max(ls, hp.start);
                    const int s1 = std::min(le, hp.start + hp.length);
                    if (s1 <= s0) continue;
                    const double x0 = innerRect.left() + line.cursorToX(s0 - offset);
                    const double x1 = innerRect.left() + line.cursorToX(s1 - offset);
                    QColor hc = hp.color;
                    hc.setAlpha(156);
                    p.setBrush(hc);
                    const QRectF hr(std::min(x0, x1) - 1.5,
                                    lineTopY + glyphTopOff - 1.0,
                                    std::max(4.0, std::abs(x1 - x0) + 3.0),
                                    std::max(8.0, glyphBotOff - glyphTopOff + 2.0));
                    p.drawRoundedRect(hr, 2.8, 2.8);
                }
            }
            p.restore();
        }

        layout.draw(&p, QPointF(innerRect.left(), curY));
        curY += localY;
        offset += paraLen + 1;
    }
    p.restore();
}

}  // namespace

TableItem TableRenderer::makeDefaultTable(int rows,
                                          int cols,
                                          QPointF pos,
                                          const QColor& textColor,
                                          double fontSize,
                                          const QString& fontFamily) {
    TableItem t;
    t.pos = QPointF(std::max(kLeftBindingMarginPt, pos.x()), std::max(12.0, pos.y()));
    t.rows = std::max(1, rows);
    t.cols = std::max(1, cols);
    t.textColor = textColor.isValid() ? textColor : QColor(18, 22, 32);
    t.fontSize = std::clamp(fontSize > 0.0 ? fontSize : 12.0, 7.0, 32.0);
    t.fontFamily = fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : fontFamily;
    t.headerRow = true;
    t.showOuterBorder = true;
    t.showInnerGrid = true;
    t.zebraRows = false;
    t.borderColor = QColor(51, 65, 85);
    t.headerFillColor = QColor(188, 216, 200);  // Soft Salvia fresca green
    t.borderWidth = 0.9;
    t.cellPadX = 6.5;
    t.cellPadY = 4.5;
    t.userScale = 1.0;
    ensureGridShape(t);
    return t;
}

void TableRenderer::ensureGridShape(TableItem& table) {
    table.rows = std::clamp(table.rows, 1, 40);
    table.cols = std::clamp(table.cols, 1, 16);
    const int needed = table.rows * table.cols;
    if (table.cells.size() != needed) {
        table.cells.resize(needed);
    }
}

TableCell& TableRenderer::cellAt(TableItem& table, int row, int col) {
    ensureGridShape(table);
    const int r = std::clamp(row, 0, table.rows - 1);
    const int c = std::clamp(col, 0, table.cols - 1);
    return table.cells[r * table.cols + c];
}

const TableCell& TableRenderer::cellAt(const TableItem& table, int row, int col) {
    static const TableCell kEmpty;
    if (table.rows <= 0 || table.cols <= 0 || table.cells.isEmpty()) {
        return kEmpty;
    }
    const int r = std::clamp(row, 0, table.rows - 1);
    const int c = std::clamp(col, 0, table.cols - 1);
    const int idx = r * table.cols + c;
    return (idx >= 0 && idx < table.cells.size()) ? table.cells[idx] : kEmpty;
}

void TableRenderer::addRow(TableItem& table, int insertAt) {
    ensureGridShape(table);
    if (table.rows >= 40) return;
    const int rPos = (insertAt < 0 || insertAt > table.rows) ? table.rows : insertAt;
    QVector<TableCell> next((table.rows + 1) * table.cols);
    for (int r = 0; r < table.rows; ++r) {
        const int dstR = (r < rPos) ? r : (r + 1);
        for (int c = 0; c < table.cols; ++c) {
            next[dstR * table.cols + c] = table.cells[r * table.cols + c];
        }
    }
    ++table.rows;
    table.cells = std::move(next);
}

void TableRenderer::removeRow(TableItem& table, int rowIdx) {
    ensureGridShape(table);
    if (table.rows <= 1) return;
    const int rm = std::clamp(rowIdx, 0, table.rows - 1);
    QVector<TableCell> next((table.rows - 1) * table.cols);
    for (int r = 0; r < table.rows; ++r) {
        if (r == rm) continue;
        const int dstR = (r < rm) ? r : (r - 1);
        for (int c = 0; c < table.cols; ++c) {
            next[dstR * table.cols + c] = table.cells[r * table.cols + c];
        }
    }
    --table.rows;
    table.cells = std::move(next);
}

void TableRenderer::addColumn(TableItem& table, int insertAt) {
    ensureGridShape(table);
    if (table.cols >= 16) return;
    const int cPos = (insertAt < 0 || insertAt > table.cols) ? table.cols : insertAt;
    QVector<TableCell> next(table.rows * (table.cols + 1));
    for (int r = 0; r < table.rows; ++r) {
        for (int c = 0; c < table.cols; ++c) {
            const int dstC = (c < cPos) ? c : (c + 1);
            next[r * (table.cols + 1) + dstC] = table.cells[r * table.cols + c];
        }
    }
    ++table.cols;
    table.cells = std::move(next);
}

void TableRenderer::removeColumn(TableItem& table, int colIdx) {
    ensureGridShape(table);
    if (table.cols <= 1) return;
    const int rm = std::clamp(colIdx, 0, table.cols - 1);
    QVector<TableCell> next(table.rows * (table.cols - 1));
    for (int r = 0; r < table.rows; ++r) {
        for (int c = 0; c < table.cols; ++c) {
            if (c == rm) continue;
            const int dstC = (c < rm) ? c : (c - 1);
            next[r * (table.cols - 1) + dstC] = table.cells[r * table.cols + c];
        }
    }
    --table.cols;
    table.cells = std::move(next);
}

bool TableRenderer::hasAnyContent(const TableItem& table) {
    for (const auto& cell : table.cells) {
        if (!cell.text.trimmed().isEmpty()) {
            return true;
        }
    }
    return false;
}

TableLayout TableRenderer::computeLayout(const TableItem& table, double pageWidth) {
    TableLayout lay;
    lay.rows = std::clamp(table.rows, 1, 40);
    lay.cols = std::clamp(table.cols, 1, 16);
    lay.scale = std::clamp(table.userScale > 0.0 ? table.userScale : 1.0, 0.45, 2.8);

    const double baseFs = std::clamp(table.fontSize > 0.0 ? table.fontSize : 12.0, 6.0, 36.0);
    const double padX = std::clamp(table.cellPadX, 2.0, 18.0);
    const double padY = std::clamp(table.cellPadY, 2.0, 16.0);
    const QString fam = table.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : table.fontFamily;

    const double leftX = std::max(kLeftBindingMarginPt, table.pos.x());
    const double rightMargin = 16.0;
    const double pageAvailW = std::max(96.0, (pageWidth - leftX - rightMargin) / lay.scale);
    const double usableMaxW = (table.maxWidthPt > 40.0)
                                  ? std::min(pageAvailW, table.maxWidthPt / lay.scale)
                                  : pageAvailW;

    // 1) Measure natural unwrapped column widths and word-level floors.
    QVector<double> natW(lay.cols, 0.0);
    QVector<double> minW(lay.cols, 0.0);
    const double emptyColW = std::max(46.0, baseFs * 3.4 + 2.0 * padX);
    const double hardMinColW = std::min(std::max(28.0, baseFs * 1.9 + 2.0 * padX),
                                        std::max(20.0, usableMaxW / lay.cols));

    for (int c = 0; c < lay.cols; ++c) {
        double colNat = emptyColW;
        double colMin = hardMinColW;
        bool colHasAnyText = false;
        for (int r = 0; r < lay.rows; ++r) {
            const TableCell& cell = cellAt(table, r, c);
            const double cfs = (cell.fontSize > 0.0) ? cell.fontSize : baseFs;
            const bool isHdr = table.headerRow && (r == 0);
            if (!cell.text.trimmed().isEmpty()) {
                colHasAnyText = true;
            }
            if (cell.kind == TableCellKind::Math && !cell.text.trimmed().isEmpty()) {
                const MathItem mi = makeCellMathItem(table, cell, cfs);
                const QRectF mb = MathLayout::bounds(mi);
                const double cw = std::max(36.0, mb.width() + 2.0 * padX + 4.0);
                colNat = std::max(colNat, cw);
                colMin = std::max(colMin, std::min(cw, std::max(hardMinColW, 38.0)));
            } else {
                const QFont f = makeTableFont(fam, cfs, isHdr, &dpi72RefDevice());
                const double w = measureNaturalTextWidth(cell.text, f, cell.boldSpans) + 2.0 * padX + 6.0;
                const double mw = std::min(w, std::max(hardMinColW, measureMinWordWidth(cell.text, f, cell.boldSpans) + 2.0 * padX + 4.0));
                if (!cell.text.isEmpty()) {
                    colNat = std::max(colNat, w);
                    colMin = std::max(colMin, mw);
                }
            }
        }
        // Keep empty columns tidy and compact when many columns exist.
        if (!colHasAnyText) {
            colNat = std::min(emptyColW, std::max(hardMinColW, usableMaxW / std::max(1, lay.cols)));
        }
        natW[c] = colNat;
        minW[c] = std::min(colNat, colMin);
    }

    // 2) Allocate column widths: hug natural sizes if they fit, otherwise water-fill shrink wide
    //    columns proportionally so narrow columns remain readable and wide columns wrap downward.
    lay.colWidths = natW;
    double sumW = std::accumulate(lay.colWidths.begin(), lay.colWidths.end(), 0.0);
    if (sumW > usableMaxW) {
        QVector<bool> locked(lay.cols, false);
        double remainingBudget = usableMaxW;
        // Clamp per-column floor so total floors never exceed usableMaxW.
        double sumMin = std::accumulate(minW.begin(), minW.end(), 0.0);
        if (sumMin > usableMaxW) {
            const double floorRatio = usableMaxW / std::max(1.0, sumMin);
            for (int c = 0; c < lay.cols; ++c) {
                minW[c] *= floorRatio;
            }
        }
        for (int iter = 0; iter < lay.cols; ++iter) {
            double freeNatSum = 0.0;
            int freeCount = 0;
            for (int c = 0; c < lay.cols; ++c) {
                if (!locked[c]) {
                    freeNatSum += natW[c];
                    ++freeCount;
                }
            }
            if (freeCount == 0 || freeNatSum <= 1e-3) break;
            bool lockedAny = false;
            for (int c = 0; c < lay.cols; ++c) {
                if (locked[c]) continue;
                const double proposed = remainingBudget * (natW[c] / freeNatSum);
                if (proposed <= minW[c] + 1e-3) {
                    lay.colWidths[c] = minW[c];
                    remainingBudget -= minW[c];
                    locked[c] = true;
                    lockedAny = true;
                }
            }
            if (!lockedAny) {
                for (int c = 0; c < lay.cols; ++c) {
                    if (!locked[c]) {
                        lay.colWidths[c] = remainingBudget * (natW[c] / freeNatSum);
                    }
                }
                break;
            }
        }
        // Guarantee strict fit within usableMaxW against floating-point drift.
        const double finalSum = std::accumulate(lay.colWidths.begin(), lay.colWidths.end(), 0.0);
        if (finalSum > usableMaxW && finalSum > 1e-3) {
            const double s = usableMaxW / finalSum;
            for (double& w : lay.colWidths) w *= s;
        }
    }

    // 3) Compute column offsets.
    lay.colOffsets.resize(lay.cols);
    double cx = 0.0;
    for (int c = 0; c < lay.cols; ++c) {
        lay.colOffsets[c] = cx;
        cx += lay.colWidths[c];
    }
    const double unscaledTotalW = cx;

    // 4) Compute row heights after final column widths (wrapping text downward and scaling math cleanly).
    lay.rowHeights.resize(lay.rows);
    lay.rowOffsets.resize(lay.rows);
    lay.cellMathScale.assign(lay.rows * lay.cols, 1.0);
    const QFont baseFont = makeTableFont(fam, baseFs, false, &dpi72RefDevice());
    const double minRowH = std::max(20.0, QFontMetricsF(baseFont, &dpi72RefDevice()).lineSpacing() + 2.0 * padY);

    double ry = 0.0;
    for (int r = 0; r < lay.rows; ++r) {
        double rh = minRowH;
        const bool isHdr = table.headerRow && (r == 0);
        for (int c = 0; c < lay.cols; ++c) {
            const TableCell& cell = cellAt(table, r, c);
            const double innerW = std::max(10.0, lay.colWidths[c] - 2.0 * padX);
            const double cfs = (cell.fontSize > 0.0) ? cell.fontSize : baseFs;
            if (cell.kind == TableCellKind::Math && !cell.text.trimmed().isEmpty()) {
                const MathItem mi = makeCellMathItem(table, cell, cfs);
                const QRectF mb = MathLayout::bounds(mi);
                double ms = 1.0;
                if (mb.width() > innerW && mb.width() > 1e-3) {
                    ms = std::clamp(innerW / mb.width(), 0.35, 1.0);
                }
                lay.cellMathScale[r * lay.cols + c] = ms;
                rh = std::max(rh, mb.height() * ms + 2.0 * padY + 2.0);
            } else {
                const QFont f = makeTableFont(fam, cfs, isHdr, &dpi72RefDevice());
                const double th = measureWrappedTextHeight(cell.text, f, innerW, cell.boldSpans);
                rh = std::max(rh, th + 2.0 * padY);
            }
        }
        lay.rowOffsets[r] = ry;
        lay.rowHeights[r] = rh;
        ry += rh;
    }
    const double unscaledTotalH = ry;

    lay.totalWidth = unscaledTotalW * lay.scale;
    lay.totalHeight = unscaledTotalH * lay.scale;
    lay.cellRects.resize(lay.rows * lay.cols);
    for (int r = 0; r < lay.rows; ++r) {
        for (int c = 0; c < lay.cols; ++c) {
            lay.cellRects[r * lay.cols + c] = QRectF(
                table.pos.x() + lay.colOffsets[c] * lay.scale,
                table.pos.y() + lay.rowOffsets[r] * lay.scale,
                lay.colWidths[c] * lay.scale,
                lay.rowHeights[r] * lay.scale);
        }
    }
    return lay;
}

QRectF TableRenderer::bounds(const TableItem& table, double pageWidth) {
    const TableLayout lay = computeLayout(table, pageWidth);
    return QRectF(table.pos.x(), table.pos.y(), lay.totalWidth, lay.totalHeight);
}

bool TableRenderer::hitTestCell(const TableItem& table,
                                double pageWidth,
                                QPointF pagePos,
                                int* rowOut,
                                int* colOut) {
    const TableLayout lay = computeLayout(table, pageWidth);
    for (int r = 0; r < lay.rows; ++r) {
        for (int c = 0; c < lay.cols; ++c) {
            if (lay.cellRects[r * lay.cols + c].contains(pagePos)) {
                if (rowOut) *rowOut = r;
                if (colOut) *colOut = c;
                return true;
            }
        }
    }
    return false;
}

void TableRenderer::render(QPainter& p,
                           const TableItem& table,
                           double pageWidth,
                           int activeRow,
                           int activeCol,
                           bool showDragHandleHint) {
    const TableLayout lay = computeLayout(table, pageWidth);
    if (lay.rows <= 0 || lay.cols <= 0) return;

    const double baseFs = std::clamp(table.fontSize > 0.0 ? table.fontSize : 12.0, 6.0, 36.0);
    const double padX = std::clamp(table.cellPadX, 2.0, 18.0);
    const double padY = std::clamp(table.cellPadY, 2.0, 16.0);
    const QString fam = table.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : table.fontFamily;
    const double unscaledW = lay.totalWidth / lay.scale;
    const double unscaledH = lay.totalHeight / lay.scale;

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.translate(table.pos);
    p.scale(lay.scale, lay.scale);

    // 1) Crisp white backing so background grid lines stay tidy outside the table.
    p.fillRect(QRectF(0.0, 0.0, unscaledW, unscaledH), QColor(255, 255, 255, 245));

    // 2) Header row / zebra row / active editing cell fills.
    for (int r = 0; r < lay.rows; ++r) {
        const QRectF rowRect(0.0, lay.rowOffsets[r], unscaledW, lay.rowHeights[r]);
        if (table.headerRow && r == 0) {
            const QColor hf = table.headerFillColor.isValid() ? table.headerFillColor : QColor(188, 216, 200);
            p.fillRect(rowRect, hf);
        } else if (table.zebraRows && (r % 2 == 0)) {
            p.fillRect(rowRect, QColor(241, 245, 249, 190));
        }
    }
    if (activeRow >= 0 && activeRow < lay.rows && activeCol >= 0 && activeCol < lay.cols) {
        const QRectF acRect(lay.colOffsets[activeCol], lay.rowOffsets[activeRow],
                            lay.colWidths[activeCol], lay.rowHeights[activeRow]);
        p.fillRect(acRect, QColor(59, 130, 246, 38));
    }

    // 3) Cell contents (mixed rich text + LaTeX math).
    for (int r = 0; r < lay.rows; ++r) {
        const bool isHdr = table.headerRow && (r == 0);
        for (int c = 0; c < lay.cols; ++c) {
            const TableCell& cell = cellAt(table, r, c);
            const QRectF cellRect(lay.colOffsets[c], lay.rowOffsets[r],
                                  lay.colWidths[c], lay.rowHeights[r]);
            const QRectF inner = cellRect.adjusted(padX, padY, -padX, -padY);
            if (inner.width() <= 2.0 || inner.height() <= 2.0) continue;
            const double cfs = (cell.fontSize > 0.0) ? cell.fontSize : baseFs;
            const QColor baseCol = cell.color.isValid() ? cell.color : table.textColor;

            if (cell.text.isEmpty()) {
                if (activeRow == r && activeCol == c) {
                    const QFont hintFont = makeTableFont(fam, std::max(8.0, baseFs * 0.85), false, p.device());
                    p.save();
                    p.setFont(hintFont);
                    p.setPen(QColor(37, 99, 235, 160));
                    p.drawText(inner, Qt::AlignCenter, QStringLiteral("F%1·C%2").arg(r + 1).arg(c + 1));
                    p.restore();
                }
                continue;
            }

            if (cell.kind == TableCellKind::Math && !cell.text.trimmed().isEmpty()) {
                const MathItem mi = makeCellMathItem(table, cell, cfs);
                const QRectF mb = MathLayout::bounds(mi);
                const double ms = lay.cellMathScale[r * lay.cols + c];
                const double drawW = mb.width() * ms;
                const double drawH = mb.height() * ms;
                double dx = inner.left();
                if (cell.hAlign == Qt::AlignHCenter) {
                    dx = inner.left() + (inner.width() - drawW) * 0.5;
                } else if (cell.hAlign == Qt::AlignRight) {
                    dx = inner.right() - drawW;
                }
                const double dy = inner.top() + (inner.height() - drawH) * 0.5;

                p.save();
                p.setClipRect(inner.adjusted(-2.5, -2.0, 2.5, 2.0), Qt::IntersectClip);
                if (cell.mathHighlightColor.isValid()) {
                    QColor hc = cell.mathHighlightColor;
                    hc.setAlpha(156);
                    p.setPen(Qt::NoPen);
                    p.setBrush(hc);
                    p.drawRoundedRect(QRectF(dx - 2.0, dy - 1.5, drawW + 4.0, drawH + 3.0), 3.0, 3.0);
                }
                p.translate(dx, dy);
                p.scale(ms, ms);
                p.translate(-mb.topLeft());
                MathLayout::render(p, mi, false);
                p.restore();
            } else {
                const QFont refFont = makeTableFont(fam, cfs, isHdr, &dpi72RefDevice());
                const double ch = measureWrappedTextHeight(cell.text, refFont, inner.width(), cell.boldSpans);
                const QFont devFont = makeTableFont(fam, cfs, isHdr, p.device());
                const Qt::AlignmentFlag ha = static_cast<Qt::AlignmentFlag>(
                    (cell.hAlign == Qt::AlignHCenter || cell.hAlign == Qt::AlignRight) ? cell.hAlign : Qt::AlignLeft);
                drawRichTextInRect(p, inner, cell.text, cell.colorSpans, cell.boldSpans, cell.highlightSpans, baseCol, devFont, ha, ch);
            }
        }
    }

    // 4) Grid & outer borders.
    const QColor bCol = table.borderColor.isValid() ? table.borderColor : QColor(51, 65, 85);
    const double bw = std::clamp(table.borderWidth, 0.4, 4.0);
    if (table.showInnerGrid) {
        p.setPen(QPen(bCol, bw));
        for (int c = 1; c < lay.cols; ++c) {
            const double x = lay.colOffsets[c];
            p.drawLine(QPointF(x, 0.0), QPointF(x, unscaledH));
        }
        for (int r = 1; r < lay.rows; ++r) {
            const double y = lay.rowOffsets[r];
            if (table.headerRow && r == 1) {
                p.setPen(QPen(bCol, bw * 1.45));
            } else {
                p.setPen(QPen(bCol, bw));
            }
            p.drawLine(QPointF(0.0, y), QPointF(unscaledW, y));
        }
    }
    if (table.showOuterBorder) {
        p.setPen(QPen(bCol, bw * 1.15));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(0.0, 0.0, unscaledW, unscaledH));
    }

    // 5) Active cell crisp focus border & optional drag hint pill in builder mode.
    if (activeRow >= 0 && activeRow < lay.rows && activeCol >= 0 && activeCol < lay.cols) {
        const QRectF acRect(lay.colOffsets[activeCol], lay.rowOffsets[activeRow],
                            lay.colWidths[activeCol], lay.rowHeights[activeRow]);
        p.setPen(QPen(QColor(37, 99, 235), 1.85 / lay.scale));
        p.setBrush(Qt::NoBrush);
        p.drawRect(acRect.adjusted(0.5, 0.5, -0.5, -0.5));
    }
    if (showDragHandleHint) {
        const QFont tagFont = makeTableFont(QStringLiteral("Sans Serif"), 7.5, true, p.device());
        const double tagW = 104.0 / lay.scale;
        const double tagH = 14.0 / lay.scale;
        const QRectF tagRect(0.0, -tagH - 2.0 / lay.scale, tagW, tagH);
        p.setBrush(QColor(37, 99, 235, 225));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(tagRect, 3.0 / lay.scale, 3.0 / lay.scale);
        p.setFont(tagFont);
        p.setPen(Qt::white);
        p.drawText(tagRect, Qt::AlignCenter, QStringLiteral("⠿ Tabla · arrastra"));
    }

    p.restore();
}

bool TableRenderer::applyWordHighlightToTable(TableItem& table,
                                              double pageWidth,
                                              const QRectF& dragRect,
                                              const QColor& hlColor) {
    if (!hlColor.isValid()) {
        return false;
    }
    const TableLayout lay = computeLayout(table, pageWidth);
    if (lay.rows <= 0 || lay.cols <= 0) {
        return false;
    }
    const QRectF tblBox(table.pos.x(), table.pos.y(), lay.totalWidth, lay.totalHeight);
    if (!tblBox.intersects(dragRect)) {
        return false;
    }

    const double baseFs = std::clamp(table.fontSize > 0.0 ? table.fontSize : 12.0, 6.0, 36.0);
    const double padX = std::clamp(table.cellPadX, 2.0, 18.0);
    const double padY = std::clamp(table.cellPadY, 2.0, 16.0);
    const QString fam = table.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : table.fontFamily;
    bool changed = false;

    for (int r = 0; r < lay.rows; ++r) {
        const bool isHdr = table.headerRow && (r == 0);
        for (int c = 0; c < lay.cols; ++c) {
            const QRectF scaledCellRect = lay.cellRects[r * lay.cols + c];
            if (!scaledCellRect.intersects(dragRect)) {
                continue;
            }
            TableCell& cell = cellAt(table, r, c);
            if (cell.text.trimmed().isEmpty()) {
                continue;
            }
            const double cfs = (cell.fontSize > 0.0) ? cell.fontSize : baseFs;
            const QRectF localCell(lay.colOffsets[c], lay.rowOffsets[r], lay.colWidths[c], lay.rowHeights[r]);
            const QRectF inner = localCell.adjusted(padX, padY, -padX, -padY);
            if (inner.width() <= 2.0 || inner.height() <= 2.0) {
                continue;
            }
            if (cell.kind == TableCellKind::Math) {
                const MathItem mi = makeCellMathItem(table, cell, cfs);
                const QRectF mb = MathLayout::bounds(mi);
                const double ms = lay.cellMathScale[r * lay.cols + c];
                const double drawW = mb.width() * ms;
                const double drawH = mb.height() * ms;
                double dx = inner.left();
                if (cell.hAlign == Qt::AlignHCenter) dx = inner.left() + (inner.width() - drawW) * 0.5;
                else if (cell.hAlign == Qt::AlignRight) dx = inner.right() - drawW;
                const double dy = inner.top() + (inner.height() - drawH) * 0.5;
                const QRectF mathPageRect(table.pos.x() + (dx - 2.0) * lay.scale,
                                          table.pos.y() + (dy - 1.5) * lay.scale,
                                          (drawW + 4.0) * lay.scale,
                                          (drawH + 3.0) * lay.scale);
                if (mathPageRect.intersects(dragRect) || scaledCellRect.contains(dragRect.center())) {
                    cell.mathHighlightColor = hlColor;
                    changed = true;
                }
                continue;
            }

            // Text cell: hit-test words with the exact same QTextLayout geometry used for rendering.
            const QFont refFont = makeTableFont(fam, cfs, isHdr, &dpi72RefDevice());
            const double ch = measureWrappedTextHeight(cell.text, refFont, inner.width(), cell.boldSpans);
            const QFontMetricsF fm(refFont, &dpi72RefDevice());
            const double lineH = std::max(8.0, fm.lineSpacing());
            const double glyphTopOff = std::max(0.0, fm.ascent() - fm.capHeight() * 1.15);
            const double glyphBotOff = fm.ascent() + fm.descent() * 0.55;
            const Qt::AlignmentFlag ha = static_cast<Qt::AlignmentFlag>(
                (cell.hAlign == Qt::AlignHCenter || cell.hAlign == Qt::AlignRight) ? cell.hAlign : Qt::AlignLeft);
            QTextOption opt;
            opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            opt.setAlignment(ha);
            double curY = inner.top() + std::max(0.0, (inner.height() - ch) * 0.5);
            int offset = 0;
            static const QRegularExpression wordRe(QStringLiteral("\\S+"));
            for (const QString& para : cell.text.split(QLatin1Char('\n'))) {
                const int paraLen = para.size();
                if (paraLen == 0) {
                    curY += lineH;
                    ++offset;
                    continue;
                }
                QTextLayout layout(para, refFont, &dpi72RefDevice());
                layout.setTextOption(opt);
                if (!cell.boldSpans.isEmpty()) {
                    const auto fmts = buildParaBoldFormats(cell.boldSpans, offset, paraLen);
                    if (!fmts.isEmpty()) layout.setFormats(fmts);
                }
                layout.beginLayout();
                double localY = 0.0;
                while (true) {
                    QTextLine line = layout.createLine();
                    if (!line.isValid()) break;
                    line.setLineWidth(std::max(8.0, inner.width()));
                    line.setPosition(QPointF(0.0, localY));
                    localY += std::max(lineH, line.height());
                }
                layout.endLayout();

                for (int li = 0; li < layout.lineCount(); ++li) {
                    const QTextLine line = layout.lineAt(li);
                    const double lineTopY = curY + line.position().y();
                    const QString lineTxt = para.mid(line.textStart(), line.textLength());
                    auto it = wordRe.globalMatch(lineTxt);
                    while (it.hasNext()) {
                        const auto m = it.next();
                        const int localS = line.textStart() + m.capturedStart();
                        const int localE = localS + m.capturedLength();
                        const double wx0 = inner.left() + line.cursorToX(localS);
                        const double wx1 = inner.left() + line.cursorToX(localE);
                        const QRectF wordPageRect(
                            table.pos.x() + std::min(wx0, wx1) * lay.scale,
                            table.pos.y() + (lineTopY + glyphTopOff) * lay.scale,
                            std::max(4.0, std::abs(wx1 - wx0) * lay.scale),
                            std::max(8.0, (glyphBotOff - glyphTopOff) * lay.scale));
                        if (!wordPageRect.intersects(dragRect)) {
                            continue;
                        }
                        const int absS = offset + localS;
                        const int absLen = localE - localS;
                        // Replace any pre-existing highlight overlapping this word so colors never stack darkly.
                        for (int hi = cell.highlightSpans.size() - 1; hi >= 0; --hi) {
                            const auto& ex = cell.highlightSpans[hi];
                            if (ex.start < absS + absLen && ex.start + ex.length > absS) {
                                cell.highlightSpans.removeAt(hi);
                            }
                        }
                        cell.highlightSpans.push_back({absS, absLen, hlColor});
                        changed = true;
                    }
                }
                curY += localY;
                offset += paraLen + 1;
            }
        }
    }
    return changed;
}

bool TableRenderer::removeHighlightsInTable(TableItem& table,
                                            double pageWidth,
                                            const QRectF& dragRect) {
    const TableLayout lay = computeLayout(table, pageWidth);
    if (lay.rows <= 0 || lay.cols <= 0) {
        return false;
    }
    const QRectF tblBox(table.pos.x(), table.pos.y(), lay.totalWidth, lay.totalHeight);
    if (!tblBox.intersects(dragRect)) {
        return false;
    }

    const double baseFs = std::clamp(table.fontSize > 0.0 ? table.fontSize : 12.0, 6.0, 36.0);
    const double padX = std::clamp(table.cellPadX, 2.0, 18.0);
    const double padY = std::clamp(table.cellPadY, 2.0, 16.0);
    const QString fam = table.fontFamily.isEmpty() ? QStringLiteral("Coming Soon") : table.fontFamily;
    bool changed = false;

    for (int r = 0; r < lay.rows; ++r) {
        const bool isHdr = table.headerRow && (r == 0);
        for (int c = 0; c < lay.cols; ++c) {
            const QRectF scaledCellRect = lay.cellRects[r * lay.cols + c];
            if (!scaledCellRect.intersects(dragRect)) {
                continue;
            }
            TableCell& cell = cellAt(table, r, c);
            if (cell.kind == TableCellKind::Math) {
                if (cell.mathHighlightColor.isValid()) {
                    cell.mathHighlightColor = QColor();
                    changed = true;
                }
                continue;
            }
            if (cell.highlightSpans.isEmpty()) {
                continue;
            }
            const double cfs = (cell.fontSize > 0.0) ? cell.fontSize : baseFs;
            const QRectF localCell(lay.colOffsets[c], lay.rowOffsets[r], lay.colWidths[c], lay.rowHeights[r]);
            const QRectF inner = localCell.adjusted(padX, padY, -padX, -padY);
            const QFont refFont = makeTableFont(fam, cfs, isHdr, &dpi72RefDevice());
            const double ch = measureWrappedTextHeight(cell.text, refFont, inner.width(), cell.boldSpans);
            const QFontMetricsF fm(refFont, &dpi72RefDevice());
            const double lineH = std::max(8.0, fm.lineSpacing());
            const double glyphTopOff = std::max(0.0, fm.ascent() - fm.capHeight() * 1.15);
            const double glyphBotOff = fm.ascent() + fm.descent() * 0.55;
            const Qt::AlignmentFlag ha = static_cast<Qt::AlignmentFlag>(
                (cell.hAlign == Qt::AlignHCenter || cell.hAlign == Qt::AlignRight) ? cell.hAlign : Qt::AlignLeft);
            QTextOption opt;
            opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            opt.setAlignment(ha);
            double curY = inner.top() + std::max(0.0, (inner.height() - ch) * 0.5);
            int offset = 0;
            QSet<int> toRemove;
            for (const QString& para : cell.text.split(QLatin1Char('\n'))) {
                const int paraLen = para.size();
                if (paraLen == 0) {
                    curY += lineH;
                    ++offset;
                    continue;
                }
                QTextLayout layout(para, refFont, &dpi72RefDevice());
                layout.setTextOption(opt);
                if (!cell.boldSpans.isEmpty()) {
                    const auto fmts = buildParaBoldFormats(cell.boldSpans, offset, paraLen);
                    if (!fmts.isEmpty()) layout.setFormats(fmts);
                }
                layout.beginLayout();
                double localY = 0.0;
                while (true) {
                    QTextLine line = layout.createLine();
                    if (!line.isValid()) break;
                    line.setLineWidth(std::max(8.0, inner.width()));
                    line.setPosition(QPointF(0.0, localY));
                    localY += std::max(lineH, line.height());
                }
                layout.endLayout();
                for (int li = 0; li < layout.lineCount(); ++li) {
                    const QTextLine line = layout.lineAt(li);
                    const int ls = offset + line.textStart();
                    const int le = ls + line.textLength();
                    const double lineTopY = curY + line.position().y();
                    for (int hi = 0; hi < cell.highlightSpans.size(); ++hi) {
                        const auto& hp = cell.highlightSpans[hi];
                        const int s0 = std::max(ls, hp.start);
                        const int s1 = std::min(le, hp.start + hp.length);
                        if (s1 <= s0) continue;
                        const double x0 = inner.left() + line.cursorToX(s0 - offset);
                        const double x1 = inner.left() + line.cursorToX(s1 - offset);
                        const QRectF hPageRect(
                            table.pos.x() + (std::min(x0, x1) - 1.5) * lay.scale,
                            table.pos.y() + (lineTopY + glyphTopOff - 1.0) * lay.scale,
                            std::max(4.0, (std::abs(x1 - x0) + 3.0) * lay.scale),
                            std::max(8.0, (glyphBotOff - glyphTopOff + 2.0) * lay.scale));
                        if (hPageRect.intersects(dragRect)) {
                            toRemove.insert(hi);
                        }
                    }
                }
                curY += localY;
                offset += paraLen + 1;
            }
            if (!toRemove.isEmpty()) {
                QVector<TextColorSpan> kept;
                for (int hi = 0; hi < cell.highlightSpans.size(); ++hi) {
                    if (!toRemove.contains(hi)) kept.push_back(cell.highlightSpans[hi]);
                }
                cell.highlightSpans = std::move(kept);
                changed = true;
            }
        }
    }
    return changed;
}

QString TableRenderer::searchableText(const TableItem& table) {
    QStringList parts;
    for (const auto& cell : table.cells) {
        const QString s = cell.text.trimmed();
        if (!s.isEmpty()) {
            parts << s;
        }
    }
    return parts.join(QStringLiteral(" | "));
}

}  // namespace judanotes
