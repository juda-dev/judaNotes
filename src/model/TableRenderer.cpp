#include "model/TableRenderer.h"

#include "model/MathLayout.h"

#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPen>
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

double measureWrappedTextHeight(const QString& text, const QFont& font, double maxInnerW) {
    const QFontMetricsF fm(font, &dpi72RefDevice());
    const double lineH = std::max(9.0, fm.lineSpacing());
    if (text.isEmpty()) {
        return lineH;
    }
    const double safeW = std::max(8.0, maxInnerW);
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    double totalH = 0.0;
    const QStringList paras = text.split(QLatin1Char('\n'));
    for (const QString& para : paras) {
        if (para.isEmpty()) {
            totalH += lineH;
            continue;
        }
        QTextLayout layout(para, font, &dpi72RefDevice());
        layout.setTextOption(opt);
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(safeW);
            line.setPosition(QPointF(0.0, totalH));
            totalH += std::max(lineH, line.height());
        }
        layout.endLayout();
    }
    return std::max(lineH, totalH);
}

double measureNaturalTextWidth(const QString& text, const QFont& font) {
    if (text.isEmpty()) {
        return 0.0;
    }
    const QFontMetricsF fm(font, &dpi72RefDevice());
    double maxW = 0.0;
    for (const QString& line : text.split(QLatin1Char('\n'))) {
        maxW = std::max(maxW, fm.horizontalAdvance(line));
    }
    return maxW;
}

double measureMinWordWidth(const QString& text, const QFont& font) {
    if (text.isEmpty()) {
        return 0.0;
    }
    const QFontMetricsF fm(font, &dpi72RefDevice());
    double maxWordW = 0.0;
    for (const QString& para : text.split(QLatin1Char('\n'))) {
        for (const QString& word : para.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            maxWordW = std::max(maxWordW, fm.horizontalAdvance(word));
        }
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
                        const QColor& baseColor,
                        const QFont& devFont,
                        Qt::AlignmentFlag hAlign,
                        double contentHeight) {
    if (text.isEmpty()) {
        return;
    }
    const QFontMetricsF fm(devFont, p.device());
    const double lineH = std::max(8.0, fm.lineSpacing());
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    opt.setAlignment(hAlign);

    const double safeW = std::max(8.0, innerRect.width());
    double curY = innerRect.top() + std::max(0.0, (innerRect.height() - contentHeight) * 0.5);

    p.save();
    p.setClipRect(innerRect.adjusted(-1.0, -1.0, 1.0, 1.0), Qt::IntersectClip);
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
    t.headerFillColor = QColor(226, 232, 240);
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
                const double w = measureNaturalTextWidth(cell.text, f) + 2.0 * padX + 6.0;
                const double mw = std::min(w, std::max(hardMinColW, measureMinWordWidth(cell.text, f) + 2.0 * padX + 4.0));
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
                const double th = measureWrappedTextHeight(cell.text, f, innerW);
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
            const QColor hf = table.headerFillColor.isValid() ? table.headerFillColor : QColor(226, 232, 240);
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
                p.setClipRect(inner.adjusted(-2.0, -2.0, 2.0, 2.0), Qt::IntersectClip);
                p.translate(dx, dy);
                p.scale(ms, ms);
                p.translate(-mb.topLeft());
                MathLayout::render(p, mi, false);
                p.restore();
            } else {
                const QFont refFont = makeTableFont(fam, cfs, isHdr, &dpi72RefDevice());
                const double ch = measureWrappedTextHeight(cell.text, refFont, inner.width());
                const QFont devFont = makeTableFont(fam, cfs, isHdr, p.device());
                const Qt::AlignmentFlag ha = static_cast<Qt::AlignmentFlag>(
                    (cell.hAlign == Qt::AlignHCenter || cell.hAlign == Qt::AlignRight) ? cell.hAlign : Qt::AlignLeft);
                drawRichTextInRect(p, inner, cell.text, cell.colorSpans, baseCol, devFont, ha, ch);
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
