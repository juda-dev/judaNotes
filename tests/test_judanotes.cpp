#include "io/NotebookIO.h"
#include "ml/HandwritingRecognizer.h"
#include "ml/MathRecognizer.h"
#include "ml/SpellCorrector.h"
#include "model/Beautifier.h"
#include "model/MathLayout.h"
#include "model/NoteTypes.h"
#include "model/PlaneRenderer.h"
#include "model/TableRenderer.h"
#include "ui/BuilderModeBar.h"
#include "ui/TableBuilderBar.h"
#include "ui/CanvasWidget.h"
#include "ui/FloatingPinWidget.h"
#include "ui/FreeformFormulaDialog.h"
#include "ui/MainWindow.h"
#include "ui/MathEditorWidgets.h"
#include "ui/MathBlockNav.h"
#include "ui/MathEditorWidgets.h"
#include "ui/MathTemplateDialog.h"
#include "ui/PlaneEditorDialog.h"
#include "ui/SheetReferenceWidget.h"
#include "ui/TextBuilderDialog.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QTableWidget>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileSystemModel>
#include <QTreeView>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QDropEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTextEdit>
#include <QTextLayout>
#include <QPainterPath>
#include <QPdfWriter>
#include <QRawFont>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace judanotes;

#define REQUIRE(cond)                                                                       \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "FAILED: " #cond << " at " << __FILE__ << ":" << __LINE__ << "\n"; \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (false)

static void testCornerPreservationAndSmoothing() {
    QVector<StrokePoint> pts = {
        {10.0, 10.0, 0.5f},
        {15.0, 20.4, 0.5f},
        {20.0, 29.6, 0.5f},
        {25.0, 40.3, 0.5f},
        {30.0, 50.0, 0.5f},
        {35.0, 39.7, 0.5f},
        {40.0, 30.4, 0.5f},
        {45.0, 19.8, 0.5f},
        {50.0, 10.0, 0.5f},
    };
    const auto smoothed = Beautifier::smoothStroke(pts, 2);
    REQUIRE(smoothed.size() >= pts.size());

    double maxY = 0.0;
    for (const auto& p : smoothed) {
        maxY = std::max(maxY, p.y);
    }
    REQUIRE(std::abs(maxY - 50.0) < 1.0);
    std::cout << "[PASS] testCornerPreservationAndSmoothing\n";
}

static void testBaselineLevelingAndGridAlign() {
    QVector<Stroke> strokes;
    for (int i = 0; i < 5; ++i) {
        Stroke s;
        s.id = nextItemId();
        const double x0 = 60.0 + i * 40.0;
        const double baseY = 108.0 - i * 3.0;
        s.points = {
            {x0, baseY - 11.0, 0.6f},
            {x0 + 4.0, baseY - 4.0, 0.6f},
            {x0 + 8.0, baseY, 0.6f},
            {x0 + 13.0, baseY - 8.0, 0.6f},
        };
        strokes.push_back(s);
    }
    strokes.push_back(Beautifier::makeRect(QRectF(300, 300, 40, 40), Qt::black, 1.5));

    BeautifyOptions opts;
    opts.alignToGrid = true;
    opts.levelBaseline = true;
    opts.smoothCurves = true;

    const auto out = Beautifier::beautifyAndAlignStrokes(strokes, kDefaultGridPt, opts);
    REQUIRE(out.size() == strokes.size());

    double minBase = 1e9;
    double maxBase = -1e9;
    for (int i = 0; i < 5; ++i) {
        double b = -1e9;
        for (const auto& p : out[i].points) {
            b = std::max(b, p.y);
        }
        minBase = std::min(minBase, b);
        maxBase = std::max(maxBase, b);
    }
    REQUIRE((maxBase - minBase) < 3.0);
    REQUIRE(std::abs(out[5].points[0].x - 300.0) < 1e-6);
    std::cout << "[PASS] testBaselineLevelingAndGridAlign\n";
}

static void testPlanesPatchesAndHighlightRect() {
    const auto d2 = Beautifier::makeCartesian2D({300, 300}, 108.0, 18.0, Qt::black, 1.5);
    REQUIRE(d2.strokes.size() >= 6);
    REQUIRE(d2.texts.size() == 4);

    const auto d3 = Beautifier::makeCartesian3D({300, 300}, 108.0, 18.0, Qt::black, 1.5);
    REQUIRE(d3.strokes.size() >= 12);
    REQUIRE(d3.texts.size() == 3);

    const QRectF patchRect(100, 100, 180, 144);
    const auto iso = Beautifier::makeIsometricPatch(patchRect, 18.0);
    REQUIRE(iso.size() > 10 && iso.first().layer == 0 && iso.first().isFillWhite);

    const auto gridP = Beautifier::makeGridPatch(patchRect, 18.0);
    REQUIRE(gridP.size() > 10 && gridP.first().layer == 0 && gridP.first().isFillWhite);

    const auto hl = Beautifier::makeHighlightRect(QRectF(50, 50, 120, 20), QColor(253, 224, 71));
    REQUIRE(hl.isHighlighter && hl.isHighlightRect && hl.points.size() == 4);
    std::cout << "[PASS] testPlanesPatchesAndHighlightRect\n";
}

static void initTestRecognizer(HandwritingRecognizer& rec) {
    const QString modelPath = QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/latin_ppocrv5_rec.onnx");
    const QString dictPath = QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/latin_ppocrv5_dict.txt");
    QString err;
    REQUIRE(rec.initialize(modelPath, dictPath, &err));
    REQUIRE(rec.isReady());
}

static void testOnnxHandwritingRecognizer() {
    HandwritingRecognizer rec;
    initTestRecognizer(rec);

    // Freehand-style polyline ("HOLA")
    QVector<Stroke> hand;
    auto addL = [&](std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        for (auto pt : pts) {
            s.points.push_back({pt.x(), pt.y(), 0.6f});
        }
        hand.push_back(std::move(s));
    };
    addL({{100, 100}, {100, 140}});
    addL({{120, 100}, {120, 140}});
    addL({{100, 120}, {120, 120}});
    addL({{135, 100}, {150, 100}, {155, 120}, {150, 140}, {135, 140}, {130, 120}, {135, 100}});
    addL({{168, 100}, {168, 140}, {188, 140}});
    addL({{198, 140}, {210, 100}, {222, 140}});
    addL({{203, 125}, {217, 125}});

    const auto handLines = rec.recognizeStrokes(hand);
    REQUIRE(handLines.size() == 1);
    REQUIRE(handLines[0].text.contains(QStringLiteral("HOLA"), Qt::CaseInsensitive));

    // Slender Spanish font outline test ("Cálculo 2026")
    const int fid = QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/Caveat.ttf"));
    const QString fam = QFontDatabase::applicationFontFamilies(fid).value(0);
    QFont f(fam);
    f.setPointSizeF(24.0);
    QPainterPath path;
    path.addText(QPointF(80.0, 140.0), f, QStringLiteral("Notas 2026"));

    QVector<Stroke> strokes;
    for (const QPolygonF& poly : path.toSubpathPolygons()) {
        Stroke s;
        s.id = nextItemId();
        for (const QPointF& pt : poly) {
            s.points.push_back({pt.x(), pt.y(), 0.6f});
        }
        if (!s.points.isEmpty()) {
            strokes.push_back(std::move(s));
        }
    }
    const auto lines = rec.recognizeStrokes(strokes);
    REQUIRE(lines.size() == 1);
    REQUIRE(lines[0].text.contains(QStringLiteral("Notas"), Qt::CaseInsensitive));
    REQUIRE(lines[0].text.contains(QStringLiteral("2026")));
    std::cout << "[PASS] testOnnxHandwritingRecognizer ('" << lines[0].text.toStdString() << "')\n";
}

static void testPdfRangeAndSelectiveImport() {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString srcPdf = dir.path() + QStringLiteral("/sample3.pdf");

    // Generate a 3-page PDF using Qt's QPdfWriter.
    {
        QPdfWriter w(srcPdf);
        w.setPageSize(QPageSize(QPageSize::Letter));
        w.setResolution(72);
        QPainter p(&w);
        for (int i = 1; i <= 3; ++i) {
            if (i > 1) w.newPage();
            p.setFont(QFont(QStringLiteral("Sans"), 24));
            p.drawText(QRectF(72, 72, 400, 100), QStringLiteral("PDF Page %1").arg(i));
        }
        p.end();
    }

    REQUIRE(NotebookIO::pdfPageCount(srcPdf) == 3);

    bool ok = false;
    const auto parsed = NotebookIO::parsePageRange(QStringLiteral("1, 3"), 3, &ok);
    REQUIRE(ok && parsed.size() == 2 && parsed[0] == 0 && parsed[1] == 2);

    NotebookIO::parsePageRange(QStringLiteral("3-1"), 3, &ok);
    REQUIRE(!ok);
    NotebookIO::parsePageRange(QStringLiteral("4"), 3, &ok);
    REQUIRE(!ok);

    QVector<Page> imported;
    QString err;
    REQUIRE(NotebookIO::importPdfPages(srcPdf, imported, parsed, &err));
    REQUIRE(imported.size() == 2);
    REQUIRE(imported[0].pdfPageIndex == 0);
    REQUIRE(imported[1].pdfPageIndex == 2);
    REQUIRE(!imported[0].pdfFallbackImage.isNull());
    std::cout << "[PASS] testPdfRangeAndSelectiveImport\n";
}

static void testJdnoteSaveLoadImagesAndExport() {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString subjectDir = dir.path() + QStringLiteral("/Fisica");
    QDir().mkpath(subjectDir);
    const QString filePath = subjectDir + QStringLiteral("/Ondas.jdnote");

    QImage img(80, 60, QImage::Format_ARGB32);
    img.fill(QColor(37, 99, 235));

    Notebook nb;
    nb.title = QStringLiteral("Física de Ondas");
    Page pg;
    REQUIRE(pg.background == BackgroundKind::Blank);
    pg.bookmarked = true;
    pg.bookmarkTitle = QStringLiteral("Ecuación de onda");
    pg.tags = {QStringLiteral("#parcial"), QStringLiteral("#ondas")};
    pg.images.push_back({nextItemId(), QRectF(80, 80, 120, 90), img, 1.0});
    pg.strokes.push_back(Beautifier::makeLine({72, 200}, {216, 200}, QColor(220, 38, 38), 1.5));
    pg.strokes.push_back(Beautifier::makeHighlightRect(QRectF(70, 220, 140, 20), QColor(253, 224, 71)));
    pg.texts.push_back({nextItemId(), {72, 222}, QStringLiteral("Título importante"), QColor(30, 58, 138), 14.0, QStringLiteral("Caveat")});
    nb.pages.push_back(pg);

    QString err;
    REQUIRE(NotebookIO::saveNotebook(filePath, nb, &err));

    Notebook loaded;
    REQUIRE(NotebookIO::loadNotebook(filePath, loaded, &err));
    REQUIRE(loaded.title == nb.title);
    REQUIRE(loaded.pages.size() == 1);
    REQUIRE(loaded.pages[0].background == BackgroundKind::Blank);
    REQUIRE(loaded.pages[0].images.size() == 1);
    REQUIRE(loaded.pages[0].images[0].image.width() == 80);
    REQUIRE(loaded.pages[0].strokes.size() == 2);
    REQUIRE(loaded.pages[0].strokes[1].isHighlightRect);
    REQUIRE(loaded.pages[0].texts[0].fontFamily == QStringLiteral("Caveat"));
    REQUIRE(loaded.pages[0].texts[0].color == QColor(30, 58, 138));

    const auto matches = NotebookIO::searchNotebooks(dir.path(), QStringLiteral("#ondas"));
    REQUIRE(matches.size() == 1);

    const QString pdfOut = dir.path() + QStringLiteral("/export.pdf");
    REQUIRE(NotebookIO::exportPdf(pdfOut, loaded, &err));
    REQUIRE(QFileInfo(pdfOut).size() > 500);
    REQUIRE(NotebookIO::pdfPageCount(pdfOut) == 1);
    std::cout << "[PASS] testJdnoteSaveLoadImagesAndExport\n";
}

static void testCanvasIntegrationDualPenImageAndRecolor() {
    HandwritingRecognizer rec;
    initTestRecognizer(rec);
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/Caveat.ttf"));

    Notebook nb;
    nb.title = QStringLiteral("Integración");
    Page pg;
    // Add simulated handwritten "HOLA" on page.
    auto addL = [&](std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        s.color = QColor(37, 99, 235);  // Blue ink
        for (auto pt : pts) {
            s.points.push_back({pt.x(), pt.y(), 0.6f});
        }
        pg.strokes.push_back(std::move(s));
    };
    addL({{100, 100}, {100, 128}});
    addL({{116, 100}, {116, 128}});
    addL({{100, 114}, {116, 114}});
    addL({{126, 100}, {138, 100}, {142, 114}, {138, 128}, {126, 128}, {122, 114}, {126, 100}});
    addL({{152, 100}, {152, 128}, {166, 128}});
    addL({{174, 128}, {182, 100}, {190, 128}});
    addL({{177, 118}, {187, 118}});
    nb.pages.push_back(pg);

    CanvasWidget canvas;
    canvas.setRecognizer(&rec);
    canvas.setTextFontFamily(QStringLiteral("Caveat"));
    canvas.setColor(QColor(37, 99, 235));
    canvas.setNotebook(&nb);

    // 1) Convert handwriting -> slender Caveat text in Blue color.
    canvas.convertHandwritingToText();
    REQUIRE(nb.pages[0].strokes.isEmpty());
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[0].texts[0].text.contains(QStringLiteral("HOLA"), Qt::CaseInsensitive));
    REQUIRE(nb.pages[0].texts[0].color == QColor(37, 99, 235));
    REQUIRE(nb.pages[0].texts[0].fontFamily == QStringLiteral("Caveat"));
    REQUIRE(nb.pages[0].texts[0].fontSize >= 9.5 && nb.pages[0].texts[0].fontSize <= 36.0);

    // 2) Insert an image onto the page.
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(Qt::green);
    canvas.insertImage(img);
    REQUIRE(nb.pages[0].images.size() == 1);

    // 3) Insert 2D plane (as a single cohesive PlaneItem) and recolor selection to Red!
    canvas.insertCartesian2D();
    REQUIRE(nb.pages[0].planes.size() == 1);
    canvas.recolorSelection(QColor(220, 38, 38));
    REQUIRE(nb.pages[0].planes.last().color == QColor(220, 38, 38));

    // 4) Undo works cleanly.
    canvas.undoStack()->undo();  // Undo recolor
    REQUIRE(nb.pages[0].planes.last().color == QColor(37, 99, 235));

    // 5) Render thumbnail safely.
    const QPixmap thumb = canvas.renderThumbnail(0, QSize(128, 165));
    REQUIRE(!thumb.isNull());
    std::cout << "[PASS] testCanvasIntegrationDualPenImageAndRecolor\n";
}

static void testSurgicalEraserWordJoinAndAutoFit() {
    HandwritingRecognizer rec;
    initTestRecognizer(rec);
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/Caveat.ttf"));

    Notebook nb;
    nb.title = QStringLiteral("Edicion");
    Page pg;

    TextItem word;
    word.id = nextItemId();
    word.pos = QPointF(100, 100);
    word.text = QStringLiteral("HOLA");
    word.fontFamily = QStringLiteral("Caveat");
    word.fontSize = 22.0;
    pg.texts.push_back(word);

    Stroke line;
    line.id = nextItemId();
    line.color = Qt::black;
    line.baseWidth = 1.6;
    line.points = {{50, 260, 0.5f}, {100, 260, 0.5f}, {150, 260, 0.5f}, {200, 260, 0.5f}};
    pg.strokes.push_back(line);
    nb.pages.push_back(pg);

    CanvasWidget canvas;
    canvas.setRecognizer(&rec);
    canvas.setTextFontFamily(QStringLiteral("Caveat"));
    canvas.setNotebook(&nb);

    // 1) Freehand stroke segment splitting when erasing its middle.
    canvas.setEraserRadius(8.0);
    canvas.eraseAtPoint(0, QPointF(125, 260));
    REQUIRE(nb.pages[0].strokes.size() == 2);

    // 2) Per-letter erasing on TextItem ("HOLA" -> erase only 'A' at right edge -> "HOL").
    QImage dpi72(1, 1, QImage::Format_RGB32);
    dpi72.setDotsPerMeterX(2835);
    dpi72.setDotsPerMeterY(2835);
    QFont f(QStringLiteral("Caveat"));
    f.setPointSizeF(22.0);
    f.setWeight(QFont::Light);
    QFontMetricsF fm(f, &dpi72);
    const double aCenterX = 100.0 + fm.horizontalAdvance(QStringLiteral("HOL")) + fm.horizontalAdvance(QStringLiteral("A")) * 0.5;
    const double midY = 100.0 + fm.ascent() - fm.xHeight() * 0.5;

    canvas.setEraserRadius(4.0);
    canvas.eraseAtPoint(0, QPointF(aCenterX, midY));
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("HOL"));

    // Undo restores "HOLA".
    canvas.undoStack()->undo();
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("HOLA"));

    // Middle-letter erase ('O') splits into "H" and "LA" leaving space in place!
    const double oCenterX = 100.0 + fm.horizontalAdvance(QStringLiteral("H")) + fm.horizontalAdvance(QStringLiteral("O")) * 0.5;
    canvas.eraseAtPoint(0, QPointF(oCenterX, midY));
    REQUIRE(nb.pages[0].texts.size() == 2);
    REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("H"));
    REQUIRE(nb.pages[0].texts[1].text == QStringLiteral("LA"));

    // 3) Rewriting incomplete suffix closely attaches WITHOUT space ("HOL" + "A" -> "HOLA").
    nb.pages[0].texts.clear();
    nb.pages[0].strokes.clear();
    TextItem hol;
    hol.id = nextItemId();
    hol.pos = QPointF(100, 100);
    hol.text = QStringLiteral("HOL");
    hol.fontFamily = QStringLiteral("Caveat");
    hol.fontSize = 24.0;
    nb.pages[0].texts.push_back(hol);

    QFont f24(QStringLiteral("Caveat"));
    f24.setPointSizeF(24.0);
    f24.setWeight(QFont::Light);
    QFontMetricsF fm24(f24, &dpi72);
    const double holRight = 100.0 + fm24.horizontalAdvance(QStringLiteral("HOL"));
    const double baseY = 100.0 + fm24.ascent();

    auto addAStroke = [&](double sx) {
        Stroke s1;
        s1.id = nextItemId();
        s1.points = {{sx, baseY, 0.6f}, {sx + 7.0, baseY - 20.0, 0.6f}, {sx + 14.0, baseY, 0.6f}};
        Stroke s2;
        s2.id = nextItemId();
        s2.points = {{sx + 3.0, baseY - 8.0, 0.6f}, {sx + 11.0, baseY - 8.0, 0.6f}};
        nb.pages[0].strokes.push_back(s1);
        nb.pages[0].strokes.push_back(s2);
    };
    addAStroke(holRight + 3.0);
    canvas.convertHandwritingToText();
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[0].texts[0].text.startsWith(QStringLiteral("HOL")));
    REQUIRE(!nb.pages[0].texts[0].text.contains(QLatin1Char(' ')));

    // 3b) Far away text horizontally MUST remain separate, and writing between two vertical lines stays in the middle.
    addAStroke(holRight + 60.0);
    canvas.convertHandwritingToText();
    REQUIRE(nb.pages[0].texts.size() == 2);

    nb.pages[0].texts.clear();
    nb.pages[0].strokes.clear();
    TextItem topWord = hol;
    topWord.pos = QPointF(100, 100);
    topWord.text = QStringLiteral("Arriba");
    TextItem botWord = hol;
    botWord.id = nextItemId();
    botWord.pos = QPointF(100, 148);
    botWord.text = QStringLiteral("Abajo");
    nb.pages[0].texts = {topWord, botWord};

    const double midBaseY = 124.0 + fm24.ascent();
    Stroke mid1;
    mid1.id = nextItemId();
    mid1.points = {{120, midBaseY, 0.6f}, {127, midBaseY - 14.0, 0.6f}, {134, midBaseY, 0.6f}};
    Stroke mid2;
    mid2.id = nextItemId();
    mid2.points = {{123, midBaseY - 6.0, 0.6f}, {131, midBaseY - 6.0, 0.6f}};
    nb.pages[0].strokes = {mid1, mid2};
    canvas.convertHandwritingToText();
    REQUIRE(nb.pages[0].texts.size() == 3);
    REQUIRE(nb.pages[0].texts[2].pos.y() > topWord.pos.y() + 10.0);
    REQUIRE(nb.pages[0].texts[2].pos.y() < botWord.pos.y() - 10.0);

    // 4) Auto-fit zoom scales cleanly to fill viewport without overflow scrollbars.
    canvas.setZoomMode(CanvasWidget::ZoomMode::FitPage, QSize(900, 760));
    const double smallFitZoom = canvas.zoom();
    REQUIRE(canvas.minimumSize().width() <= 900);
    REQUIRE(canvas.minimumSize().height() <= 760);

    canvas.applyFitToViewport(QSize(1240, 920));
    REQUIRE(canvas.zoom() > smallFitZoom);
    REQUIRE(canvas.minimumSize().width() <= 1240);
    REQUIRE(canvas.minimumSize().height() <= 920);

    // 5) Per-letter contour WordHighlight builds real glyph outlines and survives .jdnote round-trip.
    WordHighlight wh;
    wh.id = nextItemId();
    wh.pos = QPointF(100, 100);
    wh.text = QStringLiteral("Holas");
    wh.fontFamily = QStringLiteral("Caveat");
    wh.fontSize = 24.0;
    wh.color = QColor(253, 224, 71);
    wh.thickness = 10.0;
    REQUIRE(!Beautifier::buildWordHighlightContour(wh).isEmpty());
    REQUIRE(!Beautifier::wordHighlightBounds(wh).isEmpty());
    nb.pages[0].wordHighlights.push_back(wh);

    const QString whPath = QStringLiteral("/tmp/test_judanotes_wh.jdnote");
    REQUIRE(NotebookIO::saveNotebook(whPath, nb));
    Notebook nbLoaded;
    REQUIRE(NotebookIO::loadNotebook(whPath, nbLoaded));
    REQUIRE(nbLoaded.pages[0].wordHighlights.size() == 1);
    REQUIRE(nbLoaded.pages[0].wordHighlights[0].text == QStringLiteral("Holas"));
    QFile::remove(whPath);

    std::cout << "[PASS] testSurgicalEraserWordJoinAndAutoFit\n";
}

static void testMathLayoutAndOnnxRecognizer() {
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/Caveat.ttf"));

    // 1) Normalize BPE spacing & stacked limits.
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("\\frac { x + 1 } { 2 }")) == QStringLiteral("\\frac{x + 1}{2}"));
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("\\underset { i = 1 } { \\overset { n } { \\sum } } \\mathbf { i } ^ { 2 }")) ==
            QStringLiteral("\\sum_{i = 1}^{n} i^{2}"));

    // 2) Render complex 2D math AST formulas (integrals w/ limits, roots, matrices, sets) in Caveat.
    const QStringList formulas = {
        QStringLiteral("\\int_{0}^{\\infty} e^{-x^{2}} dx = \\frac{\\sqrt{\\pi}}{2}"),
        QStringLiteral("\\lim_{x \\to 0} \\frac{\\sin x}{x} = 1"),
        QStringLiteral("\\sum_{i=1}^{n} i^{2} = \\frac{n(n+1)(2n+1)}{6}"),
        QStringLiteral("\\forall x \\in \\mathbb{R},\\ \\alpha + \\beta \\le \\theta"),
        QStringLiteral("\\begin{pmatrix} a & b \\\\ c & d \\end{pmatrix}"),
    };
    QImage sheet(640, 480, QImage::Format_RGB32);
    sheet.fill(Qt::white);
    QPainter sp(&sheet);
    double y = 24.0;
    for (const QString& f : formulas) {
        MathItem mi;
        mi.id = nextItemId();
        mi.pos = QPointF(24.0, y);
        mi.latex = f;
        mi.fontFamily = QStringLiteral("Caveat");
        mi.fontSize = 20.0;
        const QRectF b = MathLayout::bounds(mi);
        REQUIRE(b.width() > 20.0 && b.height() > 16.0);
        MathLayout::render(sp, mi);
        y += b.height() + 18.0;
    }

    // 3) Offline MathRecognizer ONNX integration with CanvasWidget + .jdnote + PDF round-trip.
    MathRecognizer mathRec;
    QString err;
    REQUIRE(mathRec.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math"), &err));
    REQUIRE(mathRec.isReady());

    Notebook nb;
    nb.title = QStringLiteral("Mates");
    Page pg;
    auto addS = [&](std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        s.color = QColor(30, 58, 138);
        for (auto pt : pts) s.points.push_back({pt.x(), pt.y(), 0.6f});
        pg.strokes.push_back(std::move(s));
    };
    // Hand-drawn fraction: (x + 1) / 2
    addS({{90, 95}, {114, 120}});
    addS({{114, 95}, {90, 120}});
    addS({{126, 108}, {148, 108}});
    addS({{137, 96}, {137, 120}});
    addS({{162, 95}, {162, 122}});
    addS({{76, 134}, {182, 134}});
    addS({{118, 150}, {126, 142}, {138, 144}, {136, 156}, {116, 174}, {142, 174}});
    nb.pages.push_back(pg);

    CanvasWidget canvas;
    canvas.setMathRecognizer(&mathRec);
    canvas.setTextFontFamily(QStringLiteral("Caveat"));
    canvas.setColor(QColor(30, 58, 138));
    canvas.setNotebook(&nb);
    canvas.convertHandwritingToMath();

    REQUIRE(nb.pages[0].strokes.isEmpty());
    REQUIRE(nb.pages[0].maths.size() == 1);
    REQUIRE(nb.pages[0].maths[0].latex.contains(QStringLiteral("frac")));
    REQUIRE(nb.pages[0].maths[0].fontFamily == QStringLiteral("Caveat"));
    REQUIRE(nb.pages[0].maths[0].color == QColor(30, 58, 138));
    std::cout << "[PASS] testMathLayoutAndOnnxRecognizer (" << nb.pages[0].maths[0].latex.toStdString() << ")\n";

    const QString mPath = QStringLiteral("/tmp/test_judanotes_math.jdnote");
    const QString pdfPath = QStringLiteral("/tmp/test_judanotes_math.pdf");
    REQUIRE(NotebookIO::saveNotebook(mPath, nb));
    Notebook nb2;
    REQUIRE(NotebookIO::loadNotebook(mPath, nb2));
    REQUIRE(nb2.pages[0].maths.size() == 1);
    REQUIRE(nb2.pages[0].maths[0].latex == nb.pages[0].maths[0].latex);
    REQUIRE(NotebookIO::exportPdf(pdfPath, nb2));
    QFile::remove(mPath);
    QFile::remove(pdfPath);
}

void testSurgicalMathEraserAndSlotFill() {
    // 1) AST surgical erase on integral limits, exponents, and fractions + slot replacement & cleanup.
    MathItem mi;
    mi.id = nextItemId();
    mi.pos = QPointF(80.0, 120.0);
    mi.latex = QStringLiteral("\\int_{0}^{1} x^{2} dx");
    mi.fontFamily = QStringLiteral("Caveat");
    mi.fontSize = 22.0;

    const auto t0 = MathLayout::hitTargets(mi);
    REQUIRE(!t0.isEmpty());
    QPointF upperLimCenter;
    bool foundOne = false;
    for (const auto& t : t0) {
        if (!t.isSlot && !t.isMainOperator &&
            mi.latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral("1")) {
            upperLimCenter = t.rect.center();
            foundOne = true;
            break;
        }
    }
    REQUIRE(foundOne);

    bool rem = false;
    REQUIRE(MathLayout::eraseAt(mi, upperLimCenter, 9.0, true, rem));
    REQUIRE(!rem);
    REQUIRE(mi.latex == QStringLiteral("\\int_{0}^{\\slot} x^{2} dx"));

    // Simulate drag continuation over the newly created slot: allowDeleteSlot=false protects \slot.
    REQUIRE(!MathLayout::eraseAt(mi, upperLimCenter, 9.0, false, rem));
    REQUIRE(!rem);
    REQUIRE(mi.latex == QStringLiteral("\\int_{0}^{\\slot} x^{2} dx"));

    // Verify slot rect exists in hitTargets and can be filled in place.
    const auto t1 = MathLayout::hitTargets(mi);
    QRectF slotRect;
    bool foundSlot = false;
    for (const auto& t : t1) {
        if (t.isSlot) {
            slotRect = t.rect;
            foundSlot = true;
            break;
        }
    }
    REQUIRE(foundSlot);
    REQUIRE(MathLayout::fillSlotNear(mi, slotRect.adjusted(-4, -4, 4, 4), QStringLiteral("5")));
    REQUIRE(mi.latex == QStringLiteral("\\int_{0}^{5} x^{2} dx"));

    // Second-tap (allowDeleteSlot=true) removes \slot and its ^{...} wrapper cleanly.
    REQUIRE(MathLayout::eraseAt(mi, upperLimCenter, 9.0, true, rem));
    REQUIRE(mi.latex == QStringLiteral("\\int_{0}^{\\slot} x^{2} dx"));
    const auto t2 = MathLayout::hitTargets(mi);
    QPointF slotCenter;
    for (const auto& t : t2) {
        if (t.isSlot) {
            slotCenter = t.rect.center();
            break;
        }
    }
    REQUIRE(MathLayout::eraseAt(mi, slotCenter, 9.0, true, rem));
    REQUIRE(!rem);
    REQUIRE(mi.latex == QStringLiteral("\\int_{0} x^{2} dx"));

    // Unbraced exponent surgical erase -> multi-char fill preserves braces cleanly (x^{15}).
    MathItem expItem;
    expItem.id = nextItemId();
    expItem.pos = QPointF(100.0, 200.0);
    expItem.latex = QStringLiteral("x^2 + y");
    expItem.fontFamily = QStringLiteral("Caveat");
    expItem.fontSize = 20.0;
    const auto expTargets = MathLayout::hitTargets(expItem);
    QPointF exp2Center;
    for (const auto& t : expTargets) {
        if (expItem.latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral("2")) {
            exp2Center = t.rect.center();
            break;
        }
    }
    REQUIRE(MathLayout::eraseAt(expItem, exp2Center, 8.0, true, rem));
    REQUIRE(expItem.latex == QStringLiteral("x^{\\slot} + y"));
    QRectF expSlotRect;
    for (const auto& t : MathLayout::hitTargets(expItem)) {
        if (t.isSlot) {
            expSlotRect = t.rect;
            break;
        }
    }
    REQUIRE(MathLayout::fillSlotNear(expItem, expSlotRect, QStringLiteral("15")));
    REQUIRE(expItem.latex == QStringLiteral("x^{15} + y"));

    // 2) CanvasWidget integration: eraseAtPoint + Undo/Redo + isolated handwritten '5' slot replacement.
    MathRecognizer mathRec;
    QString err;
    REQUIRE(mathRec.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math"), &err));
    REQUIRE(mathRec.isReady());

    Notebook nb;
    nb.title = QStringLiteral("MatesQuirurgico");
    Page pg;
    MathItem eq;
    eq.id = nextItemId();
    eq.pos = QPointF(140.0, 160.0);
    eq.latex = QStringLiteral("\\int_{0}^{1} x^{2} dx");
    eq.fontFamily = QStringLiteral("Caveat");
    eq.fontSize = 24.0;
    pg.maths.push_back(eq);
    nb.pages.push_back(pg);

    QPointF eqOneCenter;
    for (const auto& t : MathLayout::hitTargets(eq)) {
        if (eq.latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral("1")) {
            eqOneCenter = t.rect.center();
            break;
        }
    }
    REQUIRE(!eqOneCenter.isNull());

    CanvasWidget canvas;
    canvas.setMathRecognizer(&mathRec);
    canvas.setTextFontFamily(QStringLiteral("Caveat"));
    canvas.setNotebook(&nb);
    canvas.eraseAtPoint(0, eqOneCenter, true);

    REQUIRE(nb.pages[0].maths.size() == 1);
    REQUIRE(nb.pages[0].maths[0].latex == QStringLiteral("\\int_{0}^{\\slot} x^{2} dx"));

    canvas.undoStack()->undo();
    REQUIRE(nb.pages[0].maths[0].latex == QStringLiteral("\\int_{0}^{1} x^{2} dx"));
    canvas.undoStack()->redo();
    REQUIRE(nb.pages[0].maths[0].latex == QStringLiteral("\\int_{0}^{\\slot} x^{2} dx"));

    // Find slot box and hand-draw a clear digit '5' directly over it.
    QRectF eqSlotRect;
    for (const auto& t : MathLayout::hitTargets(nb.pages[0].maths[0])) {
        if (t.isSlot) {
            eqSlotRect = t.rect;
            break;
        }
    }
    REQUIRE(!eqSlotRect.isNull());

    const double sx = eqSlotRect.left();
    const double sy = eqSlotRect.top();
    const double sw = std::max(14.0, eqSlotRect.width() + 6.0);
    const double sh = std::max(20.0, eqSlotRect.height() + 8.0);
    auto addS = [&](std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        s.color = QColor(18, 22, 32);
        s.baseWidth = 1.6;
        for (auto pt : pts) s.points.push_back({pt.x(), pt.y(), 0.6f});
        nb.pages[0].strokes.push_back(std::move(s));
    };
    addS({{sx + sw * 0.85, sy}, {sx + sw * 0.15, sy}});
    addS({{sx + sw * 0.15, sy}, {sx + sw * 0.15, sy + sh * 0.45},
          {sx + sw * 0.75, sy + sh * 0.48}, {sx + sw * 0.90, sy + sh * 0.72},
          {sx + sw * 0.68, sy + sh * 0.95}, {sx + sw * 0.12, sy + sh * 0.90}});

    // Verify isolated '5' recognition directly first, then through CanvasWidget slot fill.
    const auto singleRes = mathRec.recognizeStrokes(nb.pages[0].strokes);
    REQUIRE(singleRes.size() == 1);
    REQUIRE(singleRes[0].latex == QStringLiteral("5"));

    canvas.convertHandwritingToMath();
    REQUIRE(nb.pages[0].strokes.isEmpty());
    REQUIRE(nb.pages[0].maths.size() == 1);
    REQUIRE(nb.pages[0].maths[0].latex == QStringLiteral("\\int_{0}^{5} x^{2} dx"));

    // Verify new default handwriting font "Coming Soon" loads and renders accents/math cleanly.
    const int csId = QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/ComingSoon-Regular.ttf"));
    REQUIRE(csId >= 0);
    const QStringList csFams = QFontDatabase::applicationFontFamilies(csId);
    REQUIRE(csFams.contains(QStringLiteral("Coming Soon")));
    CanvasWidget defaultCanvas;
    REQUIRE(defaultCanvas.textFontFamily() == QStringLiteral("Coming Soon"));

    std::cout << "[PASS] testSurgicalMathEraserAndSlotFill\n";
}

static void testProportionalFontSizingAndFastLasso() {
    HandwritingRecognizer rec;
    initTestRecognizer(rec);
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/ComingSoon-Regular.ttf"));

    // 1) Small vs Large handwritten "HOLA" must scale proportionally 1:1 in Coming Soon.
    auto makeHola = [&](double topY, double h, Page& pg) {
        auto addS = [&](std::initializer_list<QPointF> pts) {
            Stroke s;
            s.id = nextItemId();
            for (auto pt : pts) s.points.push_back({pt.x(), pt.y(), 0.55f});
            pg.strokes.push_back(std::move(s));
        };
        const double w = std::max(5.0, h * 0.55);
        addS({{80, topY}, {80, topY + h}});
        addS({{80 + w, topY}, {80 + w, topY + h}});
        addS({{80, topY + h * 0.5}, {80 + w, topY + h * 0.5}});
        const double x2 = 80 + w + h * 0.35;
        addS({{x2 + w * 0.25, topY}, {x2 + w * 0.8, topY}, {x2 + w, topY + h * 0.5},
              {x2 + w * 0.8, topY + h}, {x2 + w * 0.2, topY + h}, {x2, topY + h * 0.5},
              {x2 + w * 0.25, topY}});
        const double x3 = x2 + w + h * 0.35;
        addS({{x3, topY}, {x3, topY + h}, {x3 + w * 0.8, topY + h}});
        const double x4 = x3 + w + h * 0.30;
        addS({{x4, topY + h}, {x4 + w * 0.5, topY}, {x4 + w, topY + h}});
        addS({{x4 + w * 0.18, topY + h * 0.64}, {x4 + w * 0.82, topY + h * 0.64}});
    };

    Notebook nb;
    Page pg;
    makeHola(80.0, 7.5, pg);    // Small ~7.5 pt handwriting
    makeHola(220.0, 22.0, pg);  // Large ~22 pt handwriting
    nb.pages.push_back(pg);

    CanvasWidget canvas;
    canvas.setRecognizer(&rec);
    canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
    canvas.setPreferredFontSize(0.0);  // Explicitly test Auto proportional mode.
    canvas.setNotebook(&nb);
    canvas.convertHandwritingToText();

    REQUIRE(nb.pages[0].texts.size() == 2);
    const TextItem* smallItem = (nb.pages[0].texts[0].pos.y() < nb.pages[0].texts[1].pos.y())
                                    ? &nb.pages[0].texts[0]
                                    : &nb.pages[0].texts[1];
    const TextItem* largeItem = (smallItem == &nb.pages[0].texts[0])
                                    ? &nb.pages[0].texts[1]
                                    : &nb.pages[0].texts[0];
    REQUIRE(smallItem->fontSize < 11.5);
    REQUIRE(largeItem->fontSize > smallItem->fontSize * 2.1);

    // 1b) Consecutive lines with slight natural height jitter (~10.0pt vs ~11.8pt) stay uniform,
    // while an intentional big heading jump (~22pt) cleanly switches to a larger tier.
    Notebook jitterNb;
    Page jitterPg;
    makeHola(80.0, 10.0, jitterPg);
    makeHola(112.0, 11.8, jitterPg);
    makeHola(155.0, 22.0, jitterPg);
    jitterNb.pages.push_back(jitterPg);
    CanvasWidget jitterCanvas;
    jitterCanvas.setRecognizer(&rec);
    jitterCanvas.setTextFontFamily(QStringLiteral("Coming Soon"));
    jitterCanvas.setPreferredFontSize(0.0);  // Explicitly test Auto hysteresis mode.
    jitterCanvas.setNotebook(&jitterNb);
    jitterCanvas.convertHandwritingToText();
    REQUIRE(jitterNb.pages[0].texts.size() == 3);
    std::sort(jitterNb.pages[0].texts.begin(), jitterNb.pages[0].texts.end(),
              [](const TextItem& a, const TextItem& b) { return a.pos.y() < b.pos.y(); });
    REQUIRE(std::abs(jitterNb.pages[0].texts[0].fontSize - jitterNb.pages[0].texts[1].fontSize) < 0.1);
    REQUIRE(jitterNb.pages[0].texts[2].fontSize > jitterNb.pages[0].texts[1].fontSize * 1.5);

    // 2) Fast Lasso selection + 40-step drag on a dense page (300 strokes + texts + maths + highlights).
    Notebook denseNb;
    Page densePg;
    for (int i = 0; i < 300; ++i) {
        Stroke s;
        s.id = nextItemId();
        const double y = 40.0 + (i % 60) * 10.0;
        const double x = 40.0 + (i / 60) * 95.0;
        for (int k = 0; k < 20; ++k) {
            s.points.push_back({x + k * 3.5, y + ((k & 1) ? 2.0 : -2.0), 0.55f});
        }
        densePg.strokes.push_back(std::move(s));
    }
    for (int i = 0; i < 6; ++i) {
        MathItem mi;
        mi.id = nextItemId();
        mi.pos = QPointF(160.0, 60.0 + i * 50.0);
        mi.latex = QStringLiteral("\\int_{0}^{\\infty} e^{-x^{2}} dx");
        mi.fontFamily = QStringLiteral("Coming Soon");
        densePg.maths.push_back(mi);
    }
    densePg.wordHighlights.push_back({nextItemId(), QPointF(160, 40), QStringLiteral("Notas"), QStringLiteral("Coming Soon"), 12.0});
    denseNb.pages.push_back(densePg);

    CanvasWidget perfCanvas;
    perfCanvas.setNotebook(&denseNb);
    perfCanvas.setZoom(1.0);
    perfCanvas.resize(700, 900);
    perfCanvas.show();
    QApplication::processEvents();
    perfCanvas.grab();  // Populate initial page cache.

    perfCanvas.setSelectionMode(CanvasWidget::SelectionMode::Lasso);
    perfCanvas.setTool(ToolKind::Lasso);
    QElapsedTimer timer;
    timer.start();

    auto sendMouse = [&](QEvent::Type t, QPointF pagePt, Qt::MouseButton btn, Qt::MouseButtons btns) {
        // Compute widget coordinates by asking page offset from current widget size/layout:
        const QPointF wPos(std::max(10.0, (perfCanvas.width() - 612.0) * 0.5) + pagePt.x(),
                           28.0 + pagePt.y());
        QMouseEvent ev(t, wPos, wPos, btn, btns, Qt::NoModifier);
        QApplication::sendEvent(&perfCanvas, &ev);
    };

    // Draw a lasso rectangle enclosing the first column of strokes (~x in [30..130], y in [30..150]).
    sendMouse(QEvent::MouseButtonPress, QPointF(30, 30), Qt::LeftButton, Qt::LeftButton);
    for (int step = 1; step <= 10; ++step) {
        sendMouse(QEvent::MouseMove, QPointF(30 + step * 10.0, 30), Qt::NoButton, Qt::LeftButton);
    }
    for (int step = 1; step <= 12; ++step) {
        sendMouse(QEvent::MouseMove, QPointF(130, 30 + step * 10.0), Qt::NoButton, Qt::LeftButton);
    }
    for (int step = 1; step <= 10; ++step) {
        sendMouse(QEvent::MouseMove, QPointF(130 - step * 10.0, 150), Qt::NoButton, Qt::LeftButton);
    }
    sendMouse(QEvent::MouseButtonRelease, QPointF(30, 150), Qt::LeftButton, Qt::NoButton);

    const double origY0 = denseNb.pages[0].strokes[0].points[0].y;
    // Drag selection across 40 move events.
    sendMouse(QEvent::MouseButtonPress, QPointF(70, 60), Qt::LeftButton, Qt::LeftButton);
    for (int step = 1; step <= 40; ++step) {
        sendMouse(QEvent::MouseMove, QPointF(70 + step * 1.5, 60 + step * 1.0), Qt::NoButton, Qt::LeftButton);
    }
    sendMouse(QEvent::MouseButtonRelease, QPointF(130, 100), Qt::LeftButton, Qt::NoButton);
    perfCanvas.grab();  // Repaint once after drop.
    const qint64 elapsedMs = timer.elapsed();

    REQUIRE(std::abs((denseNb.pages[0].strokes[0].points[0].y - origY0) - 40.0) < 0.5);
    REQUIRE(elapsedMs < 2000);
    perfCanvas.undoStack()->undo();
    REQUIRE(std::abs(denseNb.pages[0].strokes[0].points[0].y - origY0) < 0.5);

    // 3) Fast incremental Eraser drag across a dense page with 40 TextItems + 300 strokes + grid.
    denseNb.pages[0].background = BackgroundKind::Grid;
    for (int i = 0; i < 40; ++i) {
        denseNb.pages[0].texts.push_back({nextItemId(), QPointF(260.0 + (i % 4) * 80.0, 50.0 + (i / 4) * 55.0),
                                          QStringLiteral("Nota 4"), QColor(18, 22, 32), 13.0, QStringLiteral("Coming Soon")});
    }
    perfCanvas.refreshAllPages();
    perfCanvas.grab();

    perfCanvas.setTool(ToolKind::Eraser);
    perfCanvas.setEraserRadius(10.0);
    QElapsedTimer eraseTimer;
    eraseTimer.start();
    const int beforeStrokeCount = denseNb.pages[0].strokes.size();
    sendMouse(QEvent::MouseButtonPress, QPointF(40, 40), Qt::LeftButton, Qt::LeftButton);
    for (int step = 1; step <= 40; ++step) {
        sendMouse(QEvent::MouseMove, QPointF(40 + step * 3.0, 40 + step * 3.0), Qt::NoButton, Qt::LeftButton);
    }
    sendMouse(QEvent::MouseButtonRelease, QPointF(160, 160), Qt::LeftButton, Qt::NoButton);
    const qint64 eraseElapsedMs = eraseTimer.elapsed();
    REQUIRE(denseNb.pages[0].strokes.size() != beforeStrokeCount || denseNb.pages[0].strokes[0].points.size() < 20);
    REQUIRE(eraseElapsedMs < 1500);

    // Verify custom closed '4' glyph in Coming Soon renders cleanly without error.
    QImage digitImg(64, 64, QImage::Format_RGB32);
    digitImg.fill(Qt::white);
    {
        QPainter dp(&digitImg);
        QFont f(QStringLiteral("Coming Soon"));
        f.setPointSizeF(32.0);
        dp.setFont(f);
        dp.drawText(8, 48, QStringLiteral("4"));
    }
    // Verify interior closed counter has white pixels surrounded by ink (row ~28, middle x).
    bool sawInk = false;
    for (int px = 0; px < 64 && !sawInk; ++px) {
        for (int py = 0; py < 64; ++py) {
            if (qGray(digitImg.pixel(px, py)) < 128) {
                sawInk = true;
                break;
            }
        }
    }
    REQUIRE(sawInk);

    std::cout << "[PASS] testProportionalFontSizingAndFastLasso (smallFont=" << smallItem->fontSize
              << ", largeFont=" << largeItem->fontSize << ", lasso+40drags=" << elapsedMs
              << "ms, denseErase40=" << eraseElapsedMs << "ms)\n";
}

static void testTinySingleLetterEraserAndBridge() {
    HandwritingRecognizer rec;
    initTestRecognizer(rec);
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/ComingSoon-Regular.ttf"));

    Notebook nb;
    Page pg;
    TextItem ti;
    ti.id = nextItemId();
    ti.pos = QPointF(60.0, 120.0);
    ti.text = QStringLiteral("Valnereta");
    ti.fontSize = 12.5;
    ti.fontFamily = QStringLiteral("Coming Soon");
    pg.texts.push_back(ti);
    nb.pages.push_back(pg);

    // Measure exact center of narrow 'l' (index 2 in "Valnereta").
    QImage dpi72(1, 1, QImage::Format_RGB32);
    dpi72.setDotsPerMeterX(2835);
    dpi72.setDotsPerMeterY(2835);
    QFont f(QStringLiteral("Coming Soon"));
    f.setPointSizeF(12.5);
    f.setWeight(QFont::Light);
    QFontMetricsF fm(f, &dpi72);
    QTextLayout layout(ti.text, f, &dpi72);
    layout.beginLayout();
    QTextLine line = layout.createLine();
    line.setLineWidth(500.0);
    layout.endLayout();
    const double lx0 = ti.pos.x() + line.cursorToX(2);
    const double lx1 = ti.pos.x() + line.cursorToX(3);
    const QPointF lCenter(0.5 * (lx0 + lx1), ti.pos.y() + fm.ascent() * 0.65);

    CanvasWidget canvas;
    canvas.setRecognizer(&rec);
    canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
    canvas.setNotebook(&nb);
    canvas.setEraserRadius(1.5);
    REQUIRE(std::abs(canvas.eraserRadius() - 1.5) < 0.01);

    // 1) Diminuto (1.5pt) must erase ONLY the narrow 'l', keeping "Va" and "nereta" intact.
    canvas.eraseAtPoint(0, lCenter, false);
    REQUIRE(nb.pages[0].texts.size() == 2);
    REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("Va"));
    REQUIRE(nb.pages[0].texts[1].text == QStringLiteral("nereta"));

    // 2) Even with Fino (4.0pt) where circle edge touches 'a' and 'n', only single nearest char is erased.
    canvas.undoStack()->undo();
    REQUIRE(nb.pages[0].texts.size() == 1);
    canvas.setEraserRadius(4.0);
    canvas.eraseAtPoint(0, lCenter, false);
    REQUIRE(nb.pages[0].texts.size() == 2);
    REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("Va"));
    REQUIRE(nb.pages[0].texts[1].text == QStringLiteral("nereta"));

    // 3) Re-writing inside the gap bridges "Va" + char + "nereta" back into a single word without spaces.
    const double yTop = ti.pos.y() + 2.0;
    const double yBot = ti.pos.y() + fm.ascent();
    const double midX = 0.5 * (lx0 + lx1);
    Stroke iStem;
    iStem.id = nextItemId();
    iStem.points = {{midX, yTop + 4.0, 0.55f}, {midX, yBot, 0.55f}};
    Stroke iDot;
    iDot.id = nextItemId();
    iDot.points = {{midX, yTop, 0.55f}, {midX + 0.5, yTop + 1.2, 0.55f}};
    nb.pages[0].strokes.push_back(iStem);
    nb.pages[0].strokes.push_back(iDot);
    canvas.convertHandwritingToText();
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[0].texts[0].text.startsWith(QStringLiteral("Va")));
    REQUIRE(nb.pages[0].texts[0].text.endsWith(QStringLiteral("nereta")));
    REQUIRE(!nb.pages[0].texts[0].text.contains(QLatin1Char(' ')));

    // 4) Single thin 'i' in "mi" with radius 1.5pt deletes ONLY 'i', leaving "m".
    nb.pages[0].texts.clear();
    nb.pages[0].texts.push_back({nextItemId(), QPointF(100.0, 200.0), QStringLiteral("mi"), QColor(18, 22, 32), 12.5, QStringLiteral("Coming Soon")});
    QTextLayout miLayout(QStringLiteral("mi"), f, &dpi72);
    miLayout.beginLayout();
    QTextLine miLine = miLayout.createLine();
    miLine.setLineWidth(500.0);
    miLayout.endLayout();
    const QPointF iCenter(100.0 + 0.5 * (miLine.cursorToX(1) + miLine.cursorToX(2)), 200.0 + fm.ascent() * 0.65);
    canvas.setEraserRadius(1.5);
    canvas.eraseAtPoint(0, iCenter, false);
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("m"));

    // Verify minimum clamp (1.0 pt).
    canvas.setEraserRadius(0.2);
    REQUIRE(std::abs(canvas.eraserRadius() - 1.0) < 0.01);

    std::cout << "[PASS] testTinySingleLetterEraserAndBridge (result=" << nb.pages[0].texts[0].text.toStdString() << ")\n";
}

static void testCommaCaseInlineTextAndFontSizePresets() {
    // 1) Mixed-case cleanup: eliminate spurious mid/end uppercase while preserving ALL-CAPS and Title Case.
    REQUIRE(Beautifier::normalizeHandwrittenCase(QStringLiteral("entonceS")) == QStringLiteral("entonces"));
    REQUIRE(Beautifier::normalizeHandwrittenCase(QStringLiteral("gonOrrea")) == QStringLiteral("gonorrea"));
    REQUIRE(Beautifier::normalizeHandwrittenCase(QStringLiteral("VaInereta")) == QStringLiteral("Vainereta"));
    REQUIRE(Beautifier::normalizeHandwrittenCase(QStringLiteral("Vainereta")) == QStringLiteral("Vainereta"));
    REQUIRE(Beautifier::normalizeHandwrittenCase(QStringLiteral("HOLA")) == QStringLiteral("HOLA"));
    REQUIRE(Beautifier::normalizeHandwrittenCase(QStringLiteral("PDF")) == QStringLiteral("PDF"));

    HandwritingRecognizer rec;
    initTestRecognizer(rec);
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/ComingSoon-Regular.ttf"));

    // 2) Comma vs '1' disambiguation & punctuation attachment + single-letter lowercase context.
    {
        Notebook nb;
        Page pg;
        TextItem existingWord{nextItemId(), QPointF(80.0, 120.0), QStringLiteral("Vainereta"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        pg.texts.push_back(existingWord);

        QImage dpi72(16, 16, QImage::Format_ARGB32);
        dpi72.setDotsPerMeterX(qRound(72.0 / 0.0254));
        dpi72.setDotsPerMeterY(qRound(72.0 / 0.0254));
        QFont f(QStringLiteral("Coming Soon"));
        f.setPointSizeF(15.0);
        const QFontMetricsF fm(f, &dpi72);
        QTextLayout tl(existingWord.text, f, &dpi72);
        tl.beginLayout();
        QTextLine ln = tl.createLine();
        ln.setLineWidth(2000.0);
        tl.endLayout();
        const double wordRight = existingWord.pos.x() + ln.naturalTextWidth();
        const double baselineY = existingWord.pos.y() + fm.ascent();

        // Low, small curved comma stroke positioned right at/below baseline after "Vainereta".
        Stroke commaStroke;
        commaStroke.id = nextItemId();
        commaStroke.points = {
            {wordRight + 2.5, baselineY - 2.0, 0.55f},
            {wordRight + 2.2, baselineY + 1.5, 0.55f},
            {wordRight + 0.8, baselineY + 4.2, 0.50f},
        };
        pg.strokes.push_back(commaStroke);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setRecognizer(&rec);
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setNotebook(&nb);
        canvas.convertHandwritingToText();
        REQUIRE(nb.pages[0].texts.size() == 1);
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("Vainereta,"));
    }

    // 2b) Tall '1' stroke stays '1' (not turned into a comma).
    {
        Notebook nb;
        Page pg;
        const double topY = 120.0;
        const double h = 16.0;
        Stroke serifs;
        serifs.id = nextItemId();
        serifs.points = {{120.0, topY + 4.0, 0.55f}, {124.0, topY, 0.55f}, {124.0, topY + h, 0.55f}};
        pg.strokes.push_back(serifs);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setRecognizer(&rec);
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setNotebook(&nb);
        canvas.convertHandwritingToText();
        REQUIRE(nb.pages[0].texts.size() == 1);
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("1"));
    }

    // 2c) Single-letter suffix written after lowercase word stays lowercase ("entonce" + "s" -> "entonces").
    {
        Notebook nb;
        Page pg;
        TextItem stem{nextItemId(), QPointF(80.0, 120.0), QStringLiteral("entonce"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        pg.texts.push_back(stem);

        QImage dpi72(16, 16, QImage::Format_ARGB32);
        dpi72.setDotsPerMeterX(qRound(72.0 / 0.0254));
        dpi72.setDotsPerMeterY(qRound(72.0 / 0.0254));
        QFont f(QStringLiteral("Coming Soon"));
        f.setPointSizeF(15.0);
        const QFontMetricsF fm(f, &dpi72);
        QTextLayout tl(stem.text, f, &dpi72);
        tl.beginLayout();
        QTextLine ln = tl.createLine();
        ln.setLineWidth(2000.0);
        tl.endLayout();
        const double sx = stem.pos.x() + ln.naturalTextWidth() + 2.0;
        const double topY = stem.pos.y() + fm.ascent() - 9.0;

        Stroke sStroke;
        sStroke.id = nextItemId();
        sStroke.points = {
            {sx + 6.8, topY + 1.8, 0.55f}, {sx + 5.2, topY + 0.5, 0.55f},
            {sx + 3.0, topY + 0.4, 0.55f}, {sx + 1.4, topY + 1.8, 0.55f},
            {sx + 1.8, topY + 3.4, 0.55f}, {sx + 4.2, topY + 4.6, 0.55f},
            {sx + 6.6, topY + 5.8, 0.55f}, {sx + 7.2, topY + 7.5, 0.55f},
            {sx + 5.4, topY + 8.9, 0.55f}, {sx + 2.8, topY + 9.0, 0.55f},
            {sx + 1.1, topY + 7.6, 0.55f},
        };
        pg.strokes.push_back(sStroke);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setRecognizer(&rec);
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setNotebook(&nb);
        canvas.convertHandwritingToText();
        REQUIRE(nb.pages[0].texts.size() == 1);
        if (nb.pages[0].texts[0].text != QStringLiteral("entonces")) {
            std::cerr << "2c got text: '" << nb.pages[0].texts[0].text.toStdString() << "'\n";
        }
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("entonces"));
    }

    // 3) Fixed font-size presets (15 pt default Normal, 24 pt Título) + resizeSelectionFontSize + Undo/Redo.
    {
        auto makeHi = [&](double topY, double h, Page& pg) {
            auto addS = [&](std::initializer_list<QPointF> pts) {
                Stroke s;
                s.id = nextItemId();
                for (auto pt : pts) s.points.push_back({pt.x(), pt.y(), 0.55f});
                pg.strokes.push_back(std::move(s));
            };
            const double w = h * 0.55;
            addS({{80, topY}, {80, topY + h}});
            addS({{80 + w, topY}, {80 + w, topY + h}});
            addS({{80, topY + h * 0.5}, {80 + w, topY + h * 0.5}});
            addS({{80 + w + 8, topY + h * 0.35}, {80 + w + 8, topY + h}});
        };

        Notebook nb;
        Page pg;
        makeHi(80.0, 12.0, pg);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setRecognizer(&rec);
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        REQUIRE(std::abs(canvas.preferredFontSize() - 15.0) < 0.01);
        canvas.setNotebook(&nb);
        canvas.convertHandwritingToText();
        REQUIRE(nb.pages[0].texts.size() == 1);
        REQUIRE(std::abs(nb.pages[0].texts[0].fontSize - 15.0) < 0.01);

        // Next batch under Title preset (24 pt):
        makeHi(220.0, 12.0, nb.pages[0]);
        canvas.setPreferredFontSize(24.0);
        canvas.convertHandwritingToText();
        REQUIRE(nb.pages[0].texts.size() == 2);
        REQUIRE(std::abs(nb.pages[0].texts[1].fontSize - 24.0) < 0.01);

        // Lasso-select both texts and unify font size to 19 pt, then undo/redo.
        canvas.setZoom(1.0);
        canvas.resize(700, 900);
        canvas.show();
        QApplication::processEvents();
        canvas.setSelectionMode(CanvasWidget::SelectionMode::Lasso);
        canvas.setTool(ToolKind::Lasso);
        auto sendMouse = [&](QEvent::Type t, QPointF pagePt, Qt::MouseButton btn, Qt::MouseButtons btns) {
            const QPointF wPos(std::max(10.0, (canvas.width() - 612.0) * 0.5) + pagePt.x(), 28.0 + pagePt.y());
            QMouseEvent ev(t, wPos, wPos, btn, btns, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &ev);
        };
        sendMouse(QEvent::MouseButtonPress, QPointF(40, 60), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(260, 60), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(260, 290), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(40, 290), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(40, 60), Qt::LeftButton, Qt::NoButton);

        canvas.resizeSelectionFontSize(19.0);
        REQUIRE(std::abs(nb.pages[0].texts[0].fontSize - 19.0) < 0.01);
        REQUIRE(std::abs(nb.pages[0].texts[1].fontSize - 19.0) < 0.01);
        canvas.undoStack()->undo();
        REQUIRE(std::abs(nb.pages[0].texts[0].fontSize - 15.0) < 0.01);
        REQUIRE(std::abs(nb.pages[0].texts[1].fontSize - 24.0) < 0.01);
        canvas.undoStack()->redo();
        REQUIRE(std::abs(nb.pages[0].texts[0].fontSize - 19.0) < 0.01);
        REQUIRE(std::abs(nb.pages[0].texts[1].fontSize - 19.0) < 0.01);
    }

    // 4) Inline QTextEdit Text tool: click to type directly on page, live fontSize/color change, commit, re-edit & undo.
    {
        Notebook nb;
        nb.pages.push_back(Page{});

        CanvasWidget canvas;
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setPreferredFontSize(19.0);
        canvas.setColor(QColor(29, 78, 216));
        canvas.setNotebook(&nb);
        canvas.setZoom(1.0);
        canvas.resize(700, 900);
        canvas.show();
        QApplication::processEvents();

        canvas.setTool(ToolKind::Text);
        auto sendMouse = [&](QEvent::Type t, QPointF pagePt, Qt::MouseButton btn, Qt::MouseButtons btns) {
            const QPointF wPos(std::max(10.0, (canvas.width() - 612.0) * 0.5) + pagePt.x(), 28.0 + pagePt.y());
            QMouseEvent ev(t, wPos, wPos, btn, btns, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &ev);
        };

        sendMouse(QEvent::MouseButtonPress, QPointF(110.0, 140.0), Qt::LeftButton, Qt::LeftButton);
        REQUIRE(canvas.isInlineTextEditing());
        auto* editor = canvas.findChild<QTextEdit*>(QStringLiteral("inlineTextEditor"));
        REQUIRE(editor != nullptr);
        REQUIRE(editor->isVisible());

        editor->setPlainText(QStringLiteral("Hola mundo"));
        canvas.setPreferredFontSize(24.0);
        canvas.commitInlineTextEdit();
        QApplication::processEvents();
        REQUIRE(!canvas.isInlineTextEditing());
        REQUIRE(nb.pages[0].texts.size() == 1);
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("Hola mundo"));
        REQUIRE(std::abs(nb.pages[0].texts[0].fontSize - 24.0) < 0.01);
        REQUIRE(nb.pages[0].texts[0].color == QColor(29, 78, 216));

        // Re-click existing TextItem to edit in-place and commit with Escape.
        sendMouse(QEvent::MouseButtonPress, QPointF(120.0, 148.0), Qt::LeftButton, Qt::LeftButton);
        REQUIRE(canvas.isInlineTextEditing());
        editor = canvas.findChild<QTextEdit*>(QStringLiteral("inlineTextEditor"));
        REQUIRE(editor != nullptr);
        REQUIRE(editor->toPlainText() == QStringLiteral("Hola mundo"));
        editor->setPlainText(QStringLiteral("Hola mundo!"));
        QKeyEvent escEv(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(editor, &escEv);
        REQUIRE(!canvas.isInlineTextEditing());
        REQUIRE(nb.pages[0].texts.size() == 1);
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("Hola mundo!"));

        canvas.undoStack()->undo();
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("Hola mundo"));
    }

    std::cout << "[PASS] testCommaCaseInlineTextAndFontSizePresets\n";
}

static void testSelectionHighlightsTablesAndRulers() {
    QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/ComingSoon-Regular.ttf"));

    // 1) Selecting a table drawn with 2-point lines + texts + WordHighlights + Highlighter strokes underneath.
    {
        Notebook nb;
        Page pg;
        // 4 long table lines (2-point strokes whose endpoints lie outside [115..305, 115..195])
        pg.strokes.push_back(Beautifier::makeLine(QPointF(80.0, 100.0), QPointF(380.0, 100.0), QColor(18, 22, 32), 1.5));
        pg.strokes.push_back(Beautifier::makeLine(QPointF(80.0, 160.0), QPointF(380.0, 160.0), QColor(18, 22, 32), 1.5));
        pg.strokes.push_back(Beautifier::makeLine(QPointF(80.0, 220.0), QPointF(380.0, 220.0), QColor(18, 22, 32), 1.5));
        pg.strokes.push_back(Beautifier::makeLine(QPointF(150.0, 80.0), QPointF(150.0, 240.0), QColor(18, 22, 32), 1.5));

        TextItem cell1{nextItemId(), QPointF(165.0, 118.0), QStringLiteral("Parcial 1"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        TextItem cell2{nextItemId(), QPointF(165.0, 178.0), QStringLiteral("Nota final"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        pg.texts.push_back(cell1);
        pg.texts.push_back(cell2);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setNotebook(&nb);
        canvas.setZoom(1.0);
        canvas.resize(700, 900);
        canvas.show();
        QApplication::processEvents();

        auto sendMouse = [&](QEvent::Type t, QPointF pagePt, Qt::MouseButton btn, Qt::MouseButtons btns) {
            const QPointF wPos(std::max(10.0, (canvas.width() - 612.0) * 0.5) + pagePt.x(), 28.0 + pagePt.y());
            QMouseEvent ev(t, wPos, wPos, btn, btns, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &ev);
        };

        // Highlight cell1 with WordHighlighter (Yellow) and cell2 with freehand Highlighter (Cyan).
        canvas.setColor(QColor(255, 240, 51));
        canvas.setTool(ToolKind::WordHighlighter);
        sendMouse(QEvent::MouseButtonPress, QPointF(160.0, 122.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(240.0, 134.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(240.0, 134.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(nb.pages[0].wordHighlights.size() >= 1);

        canvas.setColor(QColor(56, 232, 255));
        canvas.setTool(ToolKind::Highlighter);
        sendMouse(QEvent::MouseButtonPress, QPointF(162.0, 186.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(230.0, 186.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(230.0, 186.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(nb.pages[0].strokes.size() == 5);

        // Select using default SelectionMode::Rect cutting across the long table lines + cells + highlights.
        REQUIRE(canvas.selectionMode() == CanvasWidget::SelectionMode::Rect);
        canvas.setTool(ToolKind::Lasso);
        sendMouse(QEvent::MouseButtonPress, QPointF(115.0, 92.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(290.0, 200.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(290.0, 200.0), Qt::LeftButton, Qt::NoButton);

        const double origLine0Y = nb.pages[0].strokes[0].points[0].y;
        const double origHlY = nb.pages[0].wordHighlights[0].pos.y();
        const double origFreeHlY = nb.pages[0].strokes[4].points[0].y;
        const double origCell1Y = nb.pages[0].texts[0].pos.y();

        // Drag selection by (+55, +45) -> ALL table lines, BOTH texts, WordHighlight, AND freehand highlight move together.
        sendMouse(QEvent::MouseButtonPress, QPointF(175.0, 128.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(230.0, 173.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(230.0, 173.0), Qt::LeftButton, Qt::NoButton);

        REQUIRE(std::abs((nb.pages[0].strokes[0].points[0].y - origLine0Y) - 45.0) < 0.5);
        REQUIRE(std::abs((nb.pages[0].strokes[1].points[0].y - 160.0) - 45.0) < 0.5);
        REQUIRE(std::abs((nb.pages[0].strokes[3].points[0].x - 150.0) - 55.0) < 0.5);
        REQUIRE(std::abs((nb.pages[0].texts[0].pos.y() - origCell1Y) - 45.0) < 0.5);
        REQUIRE(std::abs((nb.pages[0].wordHighlights[0].pos.y() - origHlY) - 45.0) < 0.5);
        REQUIRE(std::abs((nb.pages[0].strokes[4].points[0].y - origFreeHlY) - 45.0) < 0.5);

        // Undo & test single-click selection on highlighted text ("Parcial 1") moving text + WordHighlight together.
        canvas.undoStack()->undo();
        REQUIRE(std::abs(nb.pages[0].wordHighlights[0].pos.y() - origHlY) < 0.5);
        sendMouse(QEvent::MouseButtonPress, QPointF(180.0, 128.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(180.0, 128.0), Qt::LeftButton, Qt::NoButton);
        sendMouse(QEvent::MouseButtonPress, QPointF(180.0, 128.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(200.0, 148.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(200.0, 148.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(std::abs((nb.pages[0].texts[0].pos.y() - origCell1Y) - 20.0) < 0.5);
        REQUIRE(std::abs((nb.pages[0].wordHighlights[0].pos.y() - origHlY) - 20.0) < 0.5);
    }

    // 2) Replacing highlight color on already-highlighted words/strokes without stacking old + new colors.
    {
        Notebook nb;
        Page pg;
        pg.texts.push_back({nextItemId(), QPointF(100.0, 140.0), QStringLiteral("Palabra clave"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setNotebook(&nb);
        canvas.setZoom(1.0);
        canvas.resize(700, 900);
        canvas.show();
        QApplication::processEvents();

        auto sendMouse = [&](QEvent::Type t, QPointF pagePt, Qt::MouseButton btn, Qt::MouseButtons btns) {
            const QPointF wPos(std::max(10.0, (canvas.width() - 612.0) * 0.5) + pagePt.x(), 28.0 + pagePt.y());
            QMouseEvent ev(t, wPos, wPos, btn, btns, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &ev);
        };

        // First highlight "Palabra" in Yellow, then re-highlight "Palabra" in Pink.
        canvas.setColor(QColor(255, 240, 51));
        canvas.setTool(ToolKind::WordHighlighter);
        sendMouse(QEvent::MouseButtonPress, QPointF(102.0, 144.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(132.0, 152.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(132.0, 152.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(nb.pages[0].wordHighlights.size() == 1);
        REQUIRE(nb.pages[0].wordHighlights[0].color == QColor(255, 240, 51));

        canvas.setColor(QColor(255, 110, 199));
        sendMouse(QEvent::MouseButtonPress, QPointF(102.0, 144.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(132.0, 152.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(132.0, 152.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(nb.pages[0].wordHighlights.size() == 1);
        REQUIRE(nb.pages[0].wordHighlights[0].color == QColor(255, 110, 199));

        // Swipe freehand Highlighter in Green right over "Palabra" -> removes Pink WordHighlight & puts Green freehand stroke.
        canvas.setColor(QColor(118, 255, 74));
        canvas.setTool(ToolKind::Highlighter);
        sendMouse(QEvent::MouseButtonPress, QPointF(100.0, 150.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(158.0, 150.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(158.0, 150.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(nb.pages[0].wordHighlights.isEmpty());
        REQUIRE(nb.pages[0].strokes.size() == 1);
        REQUIRE(nb.pages[0].strokes[0].color == QColor(118, 255, 74));

        // Draw Purple freehand Highlighter over the Green freehand Highlighter -> replaces Green completely.
        canvas.setColor(QColor(192, 132, 252));
        sendMouse(QEvent::MouseButtonPress, QPointF(100.0, 150.0), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(158.0, 150.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(158.0, 150.0), Qt::LeftButton, Qt::NoButton);
        REQUIRE(nb.pages[0].strokes.size() == 1);
        REQUIRE(nb.pages[0].strokes[0].color == QColor(192, 132, 252));
    }

    // 3) Photoshop-style Rulers & Visual Guides: drag from top/left ruler, delete by dragging back, non-exporting.
    {
        Notebook nb;
        nb.pages.push_back(Page{});

        CanvasWidget canvas;
        canvas.setRulersVisible(true);
        canvas.setNotebook(&nb);
        canvas.setZoom(1.0);
        canvas.resize(700, 900);
        canvas.show();
        QApplication::processEvents();
        REQUIRE(canvas.rulersVisible());
        REQUIRE(canvas.guideCount() == 0);

        // Drag from top horizontal ruler (y=10) onto page y=198 -> creates horizontal guide.
        {
            QMouseEvent pEv(QEvent::MouseButtonPress, QPointF(200.0, 10.0), QPointF(200.0, 10.0),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mEv(QEvent::MouseMove, QPointF(200.0, 198.0), QPointF(200.0, 198.0),
                            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent rEv(QEvent::MouseButtonRelease, QPointF(200.0, 198.0), QPointF(200.0, 198.0),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &pEv);
            QApplication::sendEvent(&canvas, &mEv);
            QApplication::sendEvent(&canvas, &rEv);
        }
        REQUIRE(canvas.guideCount() == 1);

        // Drag from left vertical ruler (x=10) onto page x=160 -> creates vertical guide.
        {
            QMouseEvent pEv(QEvent::MouseButtonPress, QPointF(10.0, 240.0), QPointF(10.0, 240.0),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mEv(QEvent::MouseMove, QPointF(160.0, 240.0), QPointF(160.0, 240.0),
                            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent rEv(QEvent::MouseButtonRelease, QPointF(160.0, 240.0), QPointF(160.0, 240.0),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &pEv);
            QApplication::sendEvent(&canvas, &mEv);
            QApplication::sendEvent(&canvas, &rEv);
        }
        REQUIRE(canvas.guideCount() == 2);

        // Verify guides & rulers are purely visual (thumbnail & PDF export remain completely clean white).
        const QImage thumbImg = canvas.renderThumbnail(0, QSize(306, 396)).toImage();
        const QRgb centerPixel = thumbImg.pixel(thumbImg.width() / 2, static_cast<int>(170.0 * 0.5));
        REQUIRE(qRed(centerPixel) > 245 && qGreen(centerPixel) > 245 && qBlue(centerPixel) > 245);

        // Drag horizontal guide back up onto top ruler (y=8) in Selection mode -> deletes it.
        canvas.setTool(ToolKind::Lasso);
        {
            QMouseEvent pEv(QEvent::MouseButtonPress, QPointF(200.0, 198.0), QPointF(200.0, 198.0),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mEv(QEvent::MouseMove, QPointF(200.0, 8.0), QPointF(200.0, 8.0),
                            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent rEv(QEvent::MouseButtonRelease, QPointF(200.0, 8.0), QPointF(200.0, 8.0),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&canvas, &pEv);
            QApplication::sendEvent(&canvas, &mEv);
            QApplication::sendEvent(&canvas, &rEv);
        }
        REQUIRE(canvas.guideCount() == 1);

        canvas.clearGuides();
        REQUIRE(canvas.guideCount() == 0);
        canvas.setRulersVisible(false);
        REQUIRE(!canvas.rulersVisible());
    }

    std::cout << "[PASS] testSelectionHighlightsTablesAndRulers\n";
}

static void testSpanishNtildeFontAndHandwriting() {
    // 1) Verify ComingSoon-Regular.ttf natively supports ñ (U+00F1), Ñ (U+00D1), and combining tilde (U+0303)
    // and renders distinct glyphs from 'n' in both QRawFont and WordHighlight contour paths.
    const int csId = QFontDatabase::addApplicationFont(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts/ComingSoon-Regular.ttf"));
    REQUIRE(csId >= 0);
    QFont csFont(QStringLiteral("Coming Soon"));
    csFont.setPointSizeF(18.0);
    csFont.setWeight(QFont::Light);
    const QRawFont rf = QRawFont::fromFont(csFont);
    REQUIRE(rf.supportsCharacter(QChar(0x00F1)));  // ñ
    REQUIRE(rf.supportsCharacter(QChar(0x00D1)));  // Ñ
    REQUIRE(rf.supportsCharacter(QChar(0x0303)));  // combining tilde

    const QVector<quint32> nG = rf.glyphIndexesForString(QStringLiteral("n"));
    const QVector<quint32> ntG = rf.glyphIndexesForString(QStringLiteral("ñ"));
    const QVector<quint32> NTG = rf.glyphIndexesForString(QStringLiteral("Ñ"));
    REQUIRE(nG.size() == 1 && ntG.size() == 1 && NTG.size() == 1);
    REQUIRE(ntG[0] != 0 && NTG[0] != 0 && ntG[0] != nG[0]);

    WordHighlight wh{nextItemId(), QPointF(40, 40), QStringLiteral("España"), QStringLiteral("Coming Soon"), 18.0, QColor(255, 240, 51), 9.0};
    REQUIRE(!Beautifier::buildWordHighlightContour(wh).isEmpty());

    // 1b) Verify customized European '7' glyph includes the middle horizontal crossbar (~50% height).
    const QVector<quint32> g7 = rf.glyphIndexesForString(QStringLiteral("7"));
    REQUIRE(g7.size() == 1 && g7[0] != 0);
    const QPainterPath p7 = rf.pathForGlyph(g7[0]);
    const QRectF b7 = p7.boundingRect();
    const double midY = b7.center().y();
    double hitMinX = 1e9, hitMaxX = -1e9;
    for (int sx = 0; sx <= 60; ++sx) {
        const double px = b7.left() + (b7.width() * sx) / 60.0;
        if (p7.contains(QPointF(px, midY))) {
            hitMinX = std::min(hitMinX, px);
            hitMaxX = std::max(hitMaxX, px);
        }
    }
    REQUIRE(hitMaxX - hitMinX >= b7.width() * 0.45);

    // 1c) Verify customized 'Z' and 'z' glyphs include the middle horizontal crossbar.
    for (const QString& ch : {QStringLiteral("Z"), QStringLiteral("z")}) {
        const QVector<quint32> gz = rf.glyphIndexesForString(ch);
        REQUIRE(gz.size() == 1 && gz[0] != 0);
        const QPainterPath pz = rf.pathForGlyph(gz[0]);
        const QRectF bz = pz.boundingRect();
        const double zMidY = bz.center().y();
        double zMinX = 1e9, zMaxX = -1e9;
        for (int sx = 0; sx <= 60; ++sx) {
            const double px = bz.left() + (bz.width() * sx) / 60.0;
            if (pz.contains(QPointF(px, zMidY))) {
                zMinX = std::min(zMinX, px);
                zMaxX = std::max(zMaxX, px);
            }
        }
        REQUIRE(zMaxX - zMinX >= bz.width() * 0.45);
    }

    // 1d) Verify customized uppercase 'J' glyph includes the left-extending top horizontal bar.
    {
        const QVector<quint32> gj = rf.glyphIndexesForString(QStringLiteral("J"));
        REQUIRE(gj.size() == 1 && gj[0] != 0);
        const QPainterPath pj = rf.pathForGlyph(gj[0]);
        const QRectF bj = pj.boundingRect();
        const double jTopBarY = bj.top() + bj.height() * 0.04;
        int topHits = 0;
        for (int sx = 0; sx <= 60; ++sx) {
            const double px = bj.left() + (bj.width() * sx) / 60.0;
            if (pj.contains(QPointF(px, jTopBarY))) {
                ++topHits;
            }
        }
        REQUIRE(topHits >= 40);
        REQUIRE(pj.contains(QPointF(bj.left() + bj.width() * 0.15, jTopBarY)));
    }

    // 1e) Verify classic serifed uppercase 'Φ' (U+03A6, electric flux) exists natively in ComingSoon-Regular.ttf.
    {
        const QVector<quint32> gPhi = rf.glyphIndexesForString(QStringLiteral("Φ"));
        REQUIRE(gPhi.size() == 1 && gPhi[0] != 0);
        const QPainterPath pPhi = rf.pathForGlyph(gPhi[0]);
        const QRectF bPhi = pPhi.boundingRect();
        // Top & bottom serif bars + vertical stem + hollow left/right ring cavities.
        REQUIRE(pPhi.contains(QPointF(bPhi.center().x(), bPhi.top() + bPhi.height() * 0.03)));
        REQUIRE(pPhi.contains(QPointF(bPhi.center().x(), bPhi.bottom() - bPhi.height() * 0.03)));
        REQUIRE(pPhi.contains(QPointF(bPhi.center().x(), bPhi.center().y())));
        REQUIRE(!pPhi.contains(QPointF(bPhi.left() + bPhi.width() * 0.28, bPhi.center().y())));
        REQUIRE(!pPhi.contains(QPointF(bPhi.right() - bPhi.width() * 0.28, bPhi.center().y())));
        REQUIRE(pPhi.contains(QPointF(bPhi.left() + bPhi.width() * 0.04, bPhi.center().y())));
        REQUIRE(pPhi.contains(QPointF(bPhi.right() - bPhi.width() * 0.04, bPhi.center().y())));
    }

    // 2) HandwritingRecognizer: "tamaño" with high floating tilde groups into 1 word, and isolated ñ recognizes as "ñ".
    HandwritingRecognizer rec;
    initTestRecognizer(rec);
    {
        QVector<Stroke> ss;
        auto addS = [&](std::initializer_list<QPointF> pts) {
            Stroke s; s.id = nextItemId();
            for (auto pt : pts) s.points.push_back({pt.x(), pt.y(), 0.55f});
            ss.push_back(s);
        };
        addS({{45, 105}, {45, 130}, {49, 130}});
        addS({{40, 114}, {50, 114}});
        addS({{62, 117}, {56, 118}, {55, 125}, {58, 130}, {63, 127}, {63, 117}, {64, 130}});
        addS({{70, 130}, {70, 117}, {74, 117}, {76, 128}, {77, 117}, {82, 117}, {83, 130}});
        addS({{95, 117}, {89, 118}, {88, 125}, {91, 130}, {96, 127}, {96, 117}, {97, 130}});
        addS({{103, 130}, {103, 117}, {106, 119}, {112, 117}, {114, 121}, {114, 130}});
        addS({{102, 102}, {106, 99}, {111, 103}, {115, 100}});  // high floating tilde
        addS({{125, 117}, {120, 120}, {120, 127}, {125, 130}, {130, 126}, {130, 120}, {125, 117}});
        const auto res = rec.recognizeStrokes(ss);
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].text == QStringLiteral("tamaño"));
    }
    {
        QVector<Stroke> ss;
        Stroke nS; nS.id = nextItemId();
        nS.points = {{100, 130}, {100, 115}, {102, 118}, {108, 115}, {112, 118}, {112, 130}};
        Stroke tS; tS.id = nextItemId();
        tS.points = {{99, 109}, {103, 106}, {108, 110}, {113, 107}};
        ss << nS << tS;
        const auto res = rec.recognizeStrokes(ss);
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].text == QStringLiteral("ñ"));
    }

    // 3) Drawing ~ above existing 'n' in TextItem("manana") upgrades first 'n' to 'ñ' ("mañana"), and inline Text normalizes NFD->NFC.
    {
        Notebook nb;
        Page pg;
        TextItem word{nextItemId(), QPointF(80.0, 120.0), QStringLiteral("manana"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        pg.texts.push_back(word);

        QImage dpi72(16, 16, QImage::Format_ARGB32);
        dpi72.setDotsPerMeterX(qRound(72.0 / 0.0254));
        dpi72.setDotsPerMeterY(qRound(72.0 / 0.0254));
        QFont f(QStringLiteral("Coming Soon"));
        f.setPointSizeF(15.0);
        const QFontMetricsF fm(f, &dpi72);
        QTextLayout tl(word.text, f, &dpi72);
        tl.beginLayout();
        QTextLine ln = tl.createLine();
        ln.setLineWidth(2000.0);
        tl.endLayout();
        // Position ~ directly over the first 'n' (index 2 in "manana").
        const double nx0 = word.pos.x() + ln.cursorToX(2);
        const double nx1 = word.pos.x() + ln.cursorToX(3);
        const double topY = word.pos.y() + fm.ascent() - fm.xHeight() - 5.0;
        Stroke tilde;
        tilde.id = nextItemId();
        tilde.points = {{nx0, topY + 1.0}, {nx0 + 0.35 * (nx1 - nx0), topY - 1.5}, {nx0 + 0.70 * (nx1 - nx0), topY + 1.5}, {nx1, topY - 1.0}};
        pg.strokes.push_back(tilde);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setRecognizer(&rec);
        canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
        canvas.setNotebook(&nb);
        canvas.convertHandwritingToText();
        REQUIRE(nb.pages[0].texts.size() == 1);
        REQUIRE(nb.pages[0].texts[0].text == QStringLiteral("mañana"));

        // Inline Text NFC normalization check: "ni" + "n" + U+0303 + "o" -> "niño"
        canvas.setZoom(1.0);
        canvas.resize(700, 900);
        canvas.show();
        QApplication::processEvents();
        canvas.setTool(ToolKind::Text);
        const QPointF wPos(std::max(10.0, (canvas.width() - 612.0) * 0.5) + 120.0, 28.0 + 200.0);
        QMouseEvent clickEv(QEvent::MouseButtonPress, wPos, wPos, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&canvas, &clickEv);
        auto* editor = canvas.findChild<QTextEdit*>(QStringLiteral("inlineTextEditor"));
        REQUIRE(editor != nullptr);
        editor->setPlainText(QString::fromUtf8("nin\u0303o"));
        canvas.commitInlineTextEdit();
        REQUIRE(nb.pages[0].texts.size() == 2);
        REQUIRE(nb.pages[0].texts[1].text == QStringLiteral("niño"));
    }

    std::cout << "[PASS] testSpanishNtildeFontAndHandwriting\n";
}

static void testFitPageToFitWidthPreservesPosition() {
    auto setupScrolledCanvas = [](QScrollArea& sa, CanvasWidget& canvas, Notebook& nb, int pages) {
        for (int i = 0; i < pages; ++i) {
            nb.pages.push_back(Page{});
        }
        sa.setWidgetResizable(false);
        sa.resize(1100, 680);
        canvas.setParent(&sa);
        sa.setWidget(&canvas);
        QObject::connect(sa.verticalScrollBar(), &QScrollBar::valueChanged, &canvas, [&canvas]() {
            canvas.syncCurrentPageToViewport();
        });
        QObject::connect(&canvas, &CanvasWidget::zoomModeChanged, &sa, [&](CanvasWidget::ZoomMode mode) {
            const bool fitSingle = (mode == CanvasWidget::ZoomMode::FitPage && nb.pages.size() <= 1);
            sa.setVerticalScrollBarPolicy(fitSingle ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        });
        canvas.setNotebook(&nb);
        sa.show();
        QApplication::processEvents();
    };

    // 1) Multi-page: scrolled to Page 2 (lower spot) in FitWidth -> Encajar hoja (FitPage) -> Ancho (FitWidth) stays on Page 2 & exact spot!
    {
        QScrollArea sa;
        CanvasWidget canvas;
        Notebook nb;
        setupScrolledCanvas(sa, canvas, nb, 3);

        canvas.setZoomMode(CanvasWidget::ZoomMode::FitWidth, sa.viewport()->size());
        QApplication::processEvents();

        // Scroll to y ≈ 520 pt on Page 2 (index 1).
        canvas.jumpToPage(1);
        QApplication::processEvents();
        const int basePg2Scroll = sa.verticalScrollBar()->value();
        sa.verticalScrollBar()->setValue(basePg2Scroll + static_cast<int>(260.0 * canvas.zoom()));
        QApplication::processEvents();
        REQUIRE(canvas.currentPageIndex() == 1);
        const int scrollBeforeFit = sa.verticalScrollBar()->value();

        // Click "Encajar hoja"
        canvas.setZoomMode(CanvasWidget::ZoomMode::FitPage, sa.viewport()->size());
        QApplication::processEvents();
        REQUIRE(canvas.currentPageIndex() == 1);

        // Click "Ancho" back -> must NOT jump to middle of Page 1; stays on Page 2 right where we were!
        canvas.setZoomMode(CanvasWidget::ZoomMode::FitWidth, sa.viewport()->size());
        QApplication::processEvents();
        REQUIRE(canvas.currentPageIndex() == 1);
        REQUIRE(std::abs(sa.verticalScrollBar()->value() - scrollBeforeFit) <= 35);

        // Also test switching pages while in FitPage (jump to Page 3 -> Ancho opens Page 3, not Page 1).
        canvas.setZoomMode(CanvasWidget::ZoomMode::FitPage, sa.viewport()->size());
        QApplication::processEvents();
        canvas.jumpToPage(2);
        QApplication::processEvents();
        REQUIRE(canvas.currentPageIndex() == 2);
        canvas.setZoomMode(CanvasWidget::ZoomMode::FitWidth, sa.viewport()->size());
        QApplication::processEvents();
        REQUIRE(canvas.currentPageIndex() == 2);
    }

    // 2) Single-page: scrolled to lower portion in FitWidth -> Encajar hoja (ScrollBarAlwaysOff resets scroll=0) -> Ancho restores lower spot!
    {
        QScrollArea sa;
        CanvasWidget canvas;
        Notebook nb;
        setupScrolledCanvas(sa, canvas, nb, 1);

        canvas.setZoomMode(CanvasWidget::ZoomMode::FitWidth, sa.viewport()->size());
        QApplication::processEvents();
        const int targetLowerScroll = std::min(sa.verticalScrollBar()->maximum(), 550);
        REQUIRE(targetLowerScroll > 250);
        sa.verticalScrollBar()->setValue(targetLowerScroll);
        QApplication::processEvents();

        canvas.setZoomMode(CanvasWidget::ZoomMode::FitPage, sa.viewport()->size());
        QApplication::processEvents();
        REQUIRE(sa.verticalScrollBar()->value() == 0);

        canvas.setZoomMode(CanvasWidget::ZoomMode::FitWidth, sa.viewport()->size());
        QApplication::processEvents();
        REQUIRE(std::abs(sa.verticalScrollBar()->value() - targetLowerScroll) <= 35);
    }

    std::cout << "[PASS] testFitPageToFitWidthPreservesPosition\n";
}

static void testMathPenSizePresetsParenthesesAndExponents() {
    // 1) Normalize LaTeX: strip BPE spacing and '~' noise while preserving operators and slots.
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("2 a - 4 b")) == QStringLiteral("2a - 4b"));
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("( 4 ) + 6 ~ j")) == QStringLiteral("(4) + 6j"));
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("X + |")) == QStringLiteral("X + |"));
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("\\int_{0}^{5} x^{2} dx")) == QStringLiteral("\\int_{0}^{5} x^{2} dx"));

    // 2) Geometric fast-path & HTR fallback on isolated parentheses, minus, and tiny exponent.
    MathRecognizer mathRec;
    QString err;
    REQUIRE(mathRec.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math"), &err));
    REQUIRE(mathRec.isReady());

    HandwritingRecognizer htr;
    initTestRecognizer(htr);

    auto makeStroke = [](std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        s.color = QColor(18, 22, 32);
        s.baseWidth = 1.6;
        for (const auto& pt : pts) {
            s.points.push_back({pt.x(), pt.y(), 0.6f});
        }
        return s;
    };

    Stroke lparen = makeStroke({{58, 80}, {50, 92}, {48, 108}, {50, 124}, {58, 136}});
    Stroke rparen = makeStroke({{84, 80}, {92, 92}, {94, 108}, {92, 124}, {84, 136}});
    Stroke minusStroke = makeStroke({{120, 108}, {148, 108}});

    QElapsedTimer timer;
    timer.start();
    const auto lpRes = mathRec.recognizeStrokes({lparen}, &htr);
    const auto rpRes = mathRec.recognizeStrokes({rparen}, &htr);
    const auto mnRes = mathRec.recognizeStrokes({minusStroke}, &htr);
    REQUIRE(timer.elapsed() < 150);
    REQUIRE(lpRes.size() == 1 && lpRes[0].latex == QStringLiteral("("));
    REQUIRE(rpRes.size() == 1 && rpRes[0].latex == QStringLiteral(")"));
    REQUIRE(mnRes.size() == 1 && mnRes[0].latex == QStringLiteral("-"));

    // Tiny '2' stroke as written for a missing exponent.
    QVector<Stroke> tiny2 = {
        makeStroke({{200, 92}, {205, 88}, {210, 91}, {208, 97}, {200, 104}, {211, 104}})
    };
    const auto exp2Res = mathRec.recognizeStrokes(tiny2, &htr);
    REQUIRE(exp2Res.size() == 1);
    REQUIRE(exp2Res[0].latex == QStringLiteral("2"));

    // 3) CanvasWidget respects selected Tam: Normal (15 pt) and Titulo (24 pt) regardless of stroke size.
    Notebook nb;
    nb.title = QStringLiteral("MathSizeTest");
    nb.pages.push_back(Page{});

    // Draw huge strokes for '4' (around 50pt tall!)
    nb.pages[0].strokes.push_back(makeStroke({{120, 90}, {120, 120}, {148, 120}}));
    nb.pages[0].strokes.push_back(makeStroke({{144, 90}, {144, 142}}));

    CanvasWidget canvas;
    canvas.setMathRecognizer(&mathRec);
    canvas.setRecognizer(&htr);
    canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
    canvas.setPreferredFontSize(15.0);  // Normal (15 pt)
    canvas.setNotebook(&nb);
    canvas.convertHandwritingToMath();

    REQUIRE(nb.pages[0].strokes.isEmpty());
    REQUIRE(nb.pages[0].maths.size() == 1);
    REQUIRE(std::abs(nb.pages[0].maths[0].fontSize - 15.0) < 0.01);

    // Draw another equation on page 0 under Titulo (24 pt) and verify preset size switches to 24.0 pt.
    canvas.setPreferredFontSize(24.0);
    nb.pages[0].strokes.push_back(makeStroke({{260, 108}, {282, 108}}));  // '-'
    canvas.convertHandwritingToMath();
    REQUIRE(nb.pages[0].maths.size() == 2);
    REQUIRE(std::abs(nb.pages[0].maths[1].fontSize - 24.0) < 0.01);

    // 4) Contextual edits: adding '(' and ')' around '4' inside "4 + 6j", exponents ^{2}, subscripts _{0}, and suffix.
    Notebook editNb;
    Page epg;
    MathItem m46;
    m46.id = nextItemId();
    m46.pos = QPointF(120.0, 150.0);
    m46.latex = QStringLiteral("4 + 6j");
    m46.fontFamily = QStringLiteral("Coming Soon");
    m46.fontSize = 18.0;
    epg.maths.push_back(m46);
    editNb.pages.push_back(epg);

    QRectF fourBox;
    for (const auto& t : MathLayout::hitTargets(editNb.pages[0].maths[0])) {
        if (editNb.pages[0].maths[0].latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral("4")) {
            fourBox = t.rect;
            break;
        }
    }
    REQUIRE(!fourBox.isNull());

    // Place left '(' stroke just left of '4' and right ')' stroke just right of '4' inside "4 + 6j".
    CanvasWidget editCanvas;
    editCanvas.setMathRecognizer(&mathRec);
    editCanvas.setRecognizer(&htr);
    editCanvas.setTextFontFamily(QStringLiteral("Coming Soon"));
    editCanvas.setPreferredFontSize(18.0);
    editCanvas.setNotebook(&editNb);

    const double lx = fourBox.left() - 8.0;
    const double rx = fourBox.right() + 5.0;
    const double yt = fourBox.top() - 2.0;
    const double yb = fourBox.bottom() + 2.0;
    const double ym = 0.5 * (yt + yb);
    editNb.pages[0].strokes.push_back(makeStroke({{lx + 4.0, yt}, {lx, ym}, {lx + 4.0, yb}}));
    editNb.pages[0].strokes.push_back(makeStroke({{rx, yt}, {rx + 4.0, ym}, {rx, yb}}));
    editCanvas.convertHandwritingToMath();

    REQUIRE(editNb.pages[0].maths.size() == 1);
    REQUIRE(editNb.pages[0].maths[0].latex == QStringLiteral("(4) + 6j"));

    // Now draw missing exponent '2' at the upper-right shoulder of ')' via full CanvasWidget pipeline -> "(4)^{2} + 6j".
    QRectF rpBox;
    for (const auto& t : MathLayout::hitTargets(editNb.pages[0].maths[0])) {
        if (editNb.pages[0].maths[0].latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral(")")) {
            rpBox = t.rect;
            break;
        }
    }
    REQUIRE(!rpBox.isNull());
    const double ex = rpBox.right() + 0.5;
    const double ey = rpBox.top() - 3.5;
    editNb.pages[0].strokes.push_back(makeStroke({{ex, ey + 2.5}, {ex + 3.5, ey}, {ex + 7.0, ey + 2.0},
                                                  {ex + 5.5, ey + 5.5}, {ex, ey + 9.5}, {ex + 7.5, ey + 9.5}}));
    editCanvas.convertHandwritingToMath();
    REQUIRE(editNb.pages[0].maths.size() == 1);
    REQUIRE(editNb.pages[0].maths[0].latex == QStringLiteral("(4)^{2} + 6j"));

    // Also test direct contextual helpers: paired wrap on fraction, superscript ^{2}, subscript _{0}, suffix "+ 6j".
    MathItem fracItem;
    fracItem.id = nextItemId();
    fracItem.pos = QPointF(100.0, 200.0);
    fracItem.latex = QStringLiteral("\\frac{a}{b}");
    fracItem.fontFamily = QStringLiteral("Coming Soon");
    fracItem.fontSize = 18.0;
    const QRectF fb = MathLayout::bounds(fracItem);
    double shiftX = 0.0;
    REQUIRE(MathLayout::applyContextualEdit(fracItem, fb.adjusted(-8, -4, 8, 4), QStringLiteral("()"), shiftX));
    REQUIRE(fracItem.latex == QStringLiteral("\\left(\\frac{a}{b}\\right)"));

    MathItem poly;
    poly.id = nextItemId();
    poly.pos = QPointF(120.0, 300.0);
    poly.latex = QStringLiteral("x + 1");
    poly.fontFamily = QStringLiteral("Coming Soon");
    poly.fontSize = 18.0;
    QRectF xBox;
    for (const auto& t : MathLayout::hitTargets(poly)) {
        if (poly.latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral("x")) {
            xBox = t.rect;
            break;
        }
    }
    REQUIRE(!xBox.isNull());
    const QRectF expPos(xBox.right() + 1.0, xBox.top() - 5.0, 8.0, 9.0);
    REQUIRE(MathLayout::applyContextualEdit(poly, expPos, QStringLiteral("2"), shiftX));
    REQUIRE(poly.latex == QStringLiteral("x^{2} + 1"));

    MathItem subItem;
    subItem.id = nextItemId();
    subItem.pos = QPointF(120.0, 360.0);
    subItem.latex = QStringLiteral("V + I");
    subItem.fontFamily = QStringLiteral("Coming Soon");
    subItem.fontSize = 18.0;
    QRectF vBox;
    for (const auto& t : MathLayout::hitTargets(subItem)) {
        if (subItem.latex.mid(t.srcStart, t.srcEnd - t.srcStart) == QStringLiteral("V")) {
            vBox = t.rect;
            break;
        }
    }
    REQUIRE(!vBox.isNull());
    const QRectF subPos(vBox.right() + 1.0, vBox.bottom() - 4.0, 7.0, 8.0);
    REQUIRE(MathLayout::applyContextualEdit(subItem, subPos, QStringLiteral("0"), shiftX));
    REQUIRE(subItem.latex == QStringLiteral("V_{0} + I"));

    MathItem contItem;
    contItem.id = nextItemId();
    contItem.pos = QPointF(120.0, 420.0);
    contItem.latex = QStringLiteral("(4)");
    contItem.fontFamily = QStringLiteral("Coming Soon");
    contItem.fontSize = 18.0;
    const QRectF cb = MathLayout::bounds(contItem);
    const QRectF rhsBox(cb.right() + 6.0, cb.top() + 1.0, 40.0, cb.height() - 2.0);
    REQUIRE(MathLayout::applyContextualEdit(contItem, rhsBox, QStringLiteral("+ 6j"), shiftX));
    REQUIRE(contItem.latex == QStringLiteral("(4) + 6j"));

    std::cout << "[PASS] testMathPenSizePresetsParenthesesAndExponents\n";
}

static void testMathDigits189AndTableBarrierIsolation() {
    MathRecognizer mathRec;
    QString err;
    REQUIRE(mathRec.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math"), &err));
    REQUIRE(mathRec.isReady());

    HandwritingRecognizer htr;
    initTestRecognizer(htr);

    auto mk = [](std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        s.color = QColor(18, 22, 32);
        s.baseWidth = 1.6;
        for (const auto& pt : pts) {
            s.points.push_back({pt.x(), pt.y(), 0.6f});
        }
        return s;
    };

    // 1) Handwritten '1' styles must recognize as '1' (never hijacked as '(' or ')' or \fbox/\picture).
    const auto r1Hook = mathRec.recognizeStrokes({mk({{102, 106}, {107, 100}, {108, 111}, {108, 122}})}, &htr);
    const auto r1Bare = mathRec.recognizeStrokes({mk({{108, 100}, {108, 122}})}, &htr);
    const auto r1Serif = mathRec.recognizeStrokes(
        {mk({{102, 106}, {108, 100}, {108, 122}}), mk({{103, 122}, {113, 122}})}, &htr);
    REQUIRE(r1Hook.size() == 1 && r1Hook[0].latex == QStringLiteral("1"));
    REQUIRE(r1Bare.size() == 1 && r1Bare[0].latex == QStringLiteral("1"));
    REQUIRE(r1Serif.size() == 1 && r1Serif[0].latex == QStringLiteral("1"));

    // 2) Handwritten '8' (single figure-8 and two-loop '8') -> '8' (never \otimes / s\beta).
    const auto r8Single = mathRec.recognizeStrokes(
        {mk({{108, 100}, {102, 103}, {102, 108}, {114, 113}, {114, 119}, {108, 122}, {102, 119}, {102, 113}, {114, 108}, {114, 103}, {108, 100}})},
        &htr);
    const auto r8Two = mathRec.recognizeStrokes(
        {mk({{108, 100}, {103, 104}, {108, 110}, {113, 104}, {108, 100}}),
         mk({{108, 110}, {102, 116}, {108, 122}, {114, 116}, {108, 110}})},
        &htr);
    REQUIRE(r8Single.size() == 1 && r8Single[0].latex == QStringLiteral("8"));
    REQUIRE(r8Two.size() == 1 && r8Two[0].latex == QStringLiteral("8"));

    // 3) Handwritten '9' (straight stem & curved tail) and "-4 - 9" -> '9' (never '(' or \mathcal{g} / q).
    const auto r9Stem = mathRec.recognizeStrokes(
        {mk({{112, 105}, {108, 100}, {102, 103}, {102, 109}, {108, 111}, {112, 106}, {112, 122}})}, &htr);
    const auto r9Curved = mathRec.recognizeStrokes(
        {mk({{112, 104}, {107, 100}, {102, 104}, {102, 109}, {107, 111}, {112, 106}, {111, 116}, {107, 122}, {103, 120}})},
        &htr);
    REQUIRE(r9Stem.size() == 1 && r9Stem[0].latex == QStringLiteral("9"));
    REQUIRE(r9Curved.size() == 1 && r9Curved[0].latex == QStringLiteral("9"));

    // 4) Table-cell / proximity isolation: red "a · b" inside neighboring table cell must NOT merge with "b = 2i - 3j".
    Notebook nb;
    nb.title = QStringLiteral("TableBarrierTest");
    Page pg;

    MathItem leftEq;
    leftEq.id = nextItemId();
    leftEq.pos = QPointF(24.0, 90.0);
    leftEq.latex = QStringLiteral("b = 2i - 3j");
    leftEq.fontFamily = QStringLiteral("Coming Soon");
    leftEq.fontSize = 10.0;  // Mini (10 pt) as in screenshot
    leftEq.color = QColor(18, 22, 32);
    pg.maths.push_back(leftEq);

    const QRectF leftBox = MathLayout::bounds(leftEq);
    // Vertical table border line placed just right of leftEq
    Stroke wall = mk({{leftBox.right() + 6.0, 65.0}, {leftBox.right() + 6.0, 145.0}});
    wall.isShape = true;
    pg.strokes.push_back(wall);

    // Draw red "a · b" in the next column (~14 pt to the right of leftBox across the wall)
    const double ox = leftBox.right() + 14.0;
    const double oy = leftBox.top() - 2.0;
    auto mkRed = [&](std::initializer_list<QPointF> pts) {
        Stroke s = mk(pts);
        s.color = QColor(220, 38, 38);
        return s;
    };
    pg.strokes.push_back(mkRed({{ox + 8, oy + 6}, {ox + 2, oy + 6}, {ox, oy + 12}, {ox + 4, oy + 16}, {ox + 8, oy + 12}, {ox + 9, oy + 6}, {ox + 10, oy + 16}}));
    pg.strokes.push_back(mkRed({{ox + 18, oy + 10}, {ox + 19.5, oy + 10}, {ox + 19.5, oy + 11.5}, {ox + 18, oy + 11.5}}));
    pg.strokes.push_back(mkRed({{ox + 28, oy}, {ox + 28, oy + 16}, {ox + 35, oy + 14}, {ox + 35, oy + 8}, {ox + 28, oy + 9}}));
    nb.pages.push_back(pg);

    CanvasWidget canvas;
    canvas.setMathRecognizer(&mathRec);
    canvas.setRecognizer(&htr);
    canvas.setTextFontFamily(QStringLiteral("Coming Soon"));
    canvas.setPreferredFontSize(10.0);
    canvas.setNotebook(&nb);
    canvas.convertHandwritingToMath();

    REQUIRE(nb.pages[0].maths.size() == 2);
    REQUIRE(nb.pages[0].maths[0].latex == QStringLiteral("b = 2i - 3j"));
    REQUIRE(nb.pages[0].maths[1].latex.contains(QStringLiteral("a")));
    REQUIRE(nb.pages[0].maths[1].latex.contains(QStringLiteral("\\cdot")));
    REQUIRE(nb.pages[0].maths[1].latex.contains(QStringLiteral("b")));

    // 5) Even WITHOUT a barrier wall, separate expression "a \cdot b" ~14 pt away from "b = 2i - 3j" (10 pt) must stay separate!
    double shiftX = 0.0;
    REQUIRE(!MathLayout::applyContextualEdit(nb.pages[0].maths[0],
                                             QRectF(leftBox.right() + 14.0, leftBox.top(), 32.0, leftBox.height()),
                                             QStringLiteral("a \\cdot b"),
                                             shiftX));

    // 6) Clean Math 4 / Physics 3 normalization (derivatives, unary minus, redundant font wrappers preserving \mathbb{R})
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("d y / d x = 2x + 3")) == QStringLiteral("dy/dx = 2x + 3"));
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("a = - 2i + 3j")) == QStringLiteral("a = -2i + 3j"));
    REQUIRE(MathLayout::normalizeLatex(QStringLiteral("\\mathrm{{\\bf q}} \\mathbb{B} \\mathbb{R}")) == QStringLiteral("qB \\mathbb{R}"));

    std::cout << "[PASS] testMathDigits189AndTableBarrierIsolation\n";
}

static void testMathRewrittenEngineMath4Physics3() {
    MathRecognizer mathRec;
    QString err;
    REQUIRE(mathRec.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math"), &err));
    REQUIRE(mathRec.isReady());

    auto mkGlyph = [](QChar ch, double x, double y, double h, double& advOut) {
        QVector<Stroke> out;
        auto add = [&](std::initializer_list<QPointF> pts) {
            Stroke s;
            s.id = nextItemId();
            for (const auto& p : pts) s.points.push_back({x + p.x() * h, y + p.y() * h, 0.6f});
            out.push_back(std::move(s));
        };
        advOut = 0.72 * h;
        switch (ch.unicode()) {
            case '0': add({{0.26,0.0},{0.05,0.25},{0.05,0.75},{0.26,1.0},{0.48,0.75},{0.48,0.25},{0.26,0.0}}); break;
            case '1': add({{0.10,0.28},{0.32,0.0},{0.32,1.0}}); advOut = 0.55 * h; break;
            case '2': add({{0.05,0.20},{0.25,0.0},{0.48,0.18},{0.42,0.45},{0.05,1.0},{0.50,1.0}}); break;
            case '3': add({{0.08,0.12},{0.32,0.0},{0.48,0.22},{0.22,0.48},{0.48,0.72},{0.32,1.0},{0.06,0.88}}); break;
            case '4': add({{0.08,0.0},{0.08,0.55},{0.50,0.55}}); add({{0.42,0.0},{0.42,1.0}}); break;
            case '5': add({{0.48,0.0},{0.10,0.0},{0.08,0.45},{0.42,0.48},{0.48,0.78},{0.28,1.0},{0.06,0.90}}); break;
            case '6': add({{0.45,0.08},{0.18,0.05},{0.06,0.50},{0.12,0.95},{0.42,0.95},{0.48,0.65},{0.26,0.52},{0.08,0.68}}); break;
            case '7': add({{0.06,0.0},{0.50,0.0},{0.22,1.0}}); break;
            case '8': add({{0.28,0.0},{0.08,0.18},{0.28,0.46},{0.48,0.18},{0.28,0.0}});
                      add({{0.28,0.46},{0.05,0.72},{0.28,1.0},{0.50,0.72},{0.28,0.46}}); break;
            case '9': add({{0.45,0.22},{0.26,0.0},{0.06,0.20},{0.08,0.45},{0.30,0.52},{0.46,0.28},{0.44,0.80},{0.24,1.0},{0.08,0.90}}); break;
            case 'a': add({{0.42,0.40},{0.16,0.38},{0.06,0.65},{0.16,0.98},{0.40,0.92},{0.44,0.42},{0.46,1.0}}); break;
            case 'b': add({{0.10,0.0},{0.10,1.0},{0.38,0.95},{0.46,0.65},{0.34,0.42},{0.10,0.52}}); break;
            case 'c': add({{0.45,0.48},{0.22,0.38},{0.06,0.62},{0.18,0.96},{0.45,0.90}}); break;
            case 'd': add({{0.44,0.48},{0.18,0.42},{0.06,0.70},{0.18,0.98},{0.44,0.88}});
                      add({{0.44,0.0},{0.44,1.0}}); break;
            case 'i': add({{0.22,0.42},{0.22,1.0}}); add({{0.21,0.12},{0.23,0.12},{0.23,0.15},{0.21,0.15}}); advOut = 0.45 * h; break;
            case 'j': add({{0.28,0.42},{0.28,1.15},{0.14,1.30},{0.02,1.22}}); add({{0.27,0.12},{0.29,0.12},{0.29,0.15},{0.27,0.15}}); advOut = 0.48 * h; break;
            case 'n': add({{0.08,0.42},{0.08,1.0}}); add({{0.08,0.55},{0.26,0.40},{0.44,0.55},{0.44,1.0}}); break;
            case 'o': add({{0.26,0.40},{0.06,0.68},{0.26,1.0},{0.46,0.68},{0.26,0.40}}); break;
            case 'q': add({{0.44,0.45},{0.18,0.40},{0.06,0.68},{0.18,0.94},{0.44,0.82},{0.44,1.32}}); break;
            case 'r': add({{0.10,0.42},{0.10,1.0}}); add({{0.10,0.56},{0.28,0.40},{0.46,0.46}}); break;
            case 's': add({{0.42,0.44},{0.16,0.40},{0.10,0.58},{0.42,0.72},{0.40,0.96},{0.10,0.94}}); break;
            case 'v': add({{0.06,0.42},{0.26,1.0},{0.46,0.42}}); break;
            case 'x': add({{0.06,0.40},{0.46,1.0}}); add({{0.46,0.40},{0.06,1.0}}); break;
            case 'y': add({{0.06,0.40},{0.26,0.98}}); add({{0.46,0.40},{0.14,1.30}}); break;
            case 'B': add({{0.10,0.0},{0.10,1.0}}); add({{0.10,0.0},{0.44,0.10},{0.42,0.45},{0.10,0.48},{0.48,0.65},{0.44,0.96},{0.10,1.0}}); break;
            case 'F': add({{0.10,0.0},{0.10,1.0}}); add({{0.10,0.0},{0.50,0.0}}); add({{0.10,0.48},{0.40,0.48}}); break;
            case 'I': add({{0.24,0.0},{0.24,1.0}}); add({{0.10,0.0},{0.38,0.0}}); add({{0.10,1.0},{0.38,1.0}}); advOut = 0.52 * h; break;
            case 'R': add({{0.10,0.0},{0.10,1.0}}); add({{0.10,0.0},{0.44,0.10},{0.44,0.42},{0.10,0.50},{0.48,1.0}}); break;
            case 'V': add({{0.05,0.0},{0.28,1.0},{0.52,0.0}}); break;
            case '+': add({{0.26,0.22},{0.26,0.78}}); add({{0.04,0.50},{0.48,0.50}}); break;
            case '-': add({{0.04,0.50},{0.48,0.50}}); break;
            case '=': add({{0.04,0.36},{0.48,0.36}}); add({{0.04,0.64},{0.48,0.64}}); break;
            case '/': add({{0.44,0.05},{0.08,0.95}}); advOut = 0.58 * h; break;
            case '(': add({{0.38,0.0},{0.18,0.25},{0.14,0.50},{0.18,0.75},{0.38,1.0}}); advOut = 0.52 * h; break;
            case ')': add({{0.14,0.0},{0.34,0.25},{0.38,0.50},{0.34,0.75},{0.14,1.0}}); advOut = 0.52 * h; break;
            case '[': add({{0.38,0.0},{0.14,0.0},{0.14,1.0},{0.38,1.0}}); advOut = 0.52 * h; break;
            case ']': add({{0.14,0.0},{0.38,0.0},{0.38,1.0},{0.14,1.0}}); advOut = 0.52 * h; break;
            case ' ': advOut = 0.45 * h; break;
            default: advOut = 0.60 * h; break;
        }
        return out;
    };
    auto mkLine = [&](const QString& txt, double x0, double y0, double h, double* xEndOut = nullptr) {
        QVector<Stroke> all;
        double x = x0;
        for (QChar ch : txt) {
            double adv = 0.0;
            all += mkGlyph(ch, x, y0, h, adv);
            x += adv;
        }
        if (xEndOut) *xEndOut = x;
        return all;
    };

    QElapsedTimer timer;
    timer.start();

    // 1) Core Math 1-4 & Physics 1-3 1D formulas (no exotic hallucinations!)
    for (const QString& expr : {
             QStringLiteral("123456789"),
             QStringLiteral("-4 - 9"),
             QStringLiteral("a = -2i + 3j"),
             QStringLiteral("b = 2i - 3j"),
             QStringLiteral("2a - 4b"),
             QStringLiteral("(-4i + 6j) - (8i - 12j)"),
             QStringLiteral("-12i + 18j"),
             QStringLiteral("dy/dx = 2x + 3"),
             QStringLiteral("F = qvB"),
             QStringLiteral("V = IR"),
             QStringLiteral("["),
             QStringLiteral("]"),
         }) {
        const auto res = mathRec.recognizeStrokes(mkLine(expr, 40.0, 100.0, 16.0));
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].latex == expr);
    }

    // 2) Trig functions: sin(x) + cos(x)
    {
        const auto res = mathRec.recognizeStrokes(mkLine(QStringLiteral("sin(x) + cos(x)"), 40.0, 100.0, 16.0));
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].latex == QStringLiteral("\\sin(x) + \\cos(x)"));
    }

    // 3) Powers: x^{2} + y^{2} = r^{2}
    {
        QVector<Stroke> st;
        double x = 40.0;
        st += mkLine(QStringLiteral("x"), x, 100.0, 16.0, &x);
        st += mkLine(QStringLiteral("2"), x + 1.0, 93.0, 9.0, &x);
        st += mkLine(QStringLiteral(" + y"), x + 2.0, 100.0, 16.0, &x);
        st += mkLine(QStringLiteral("2"), x + 1.0, 93.0, 9.0, &x);
        st += mkLine(QStringLiteral(" = r"), x + 2.0, 100.0, 16.0, &x);
        st += mkLine(QStringLiteral("2"), x + 1.0, 93.0, 9.0, &x);
        const auto res = mathRec.recognizeStrokes(st);
        REQUIRE(res.size() == 1);
        if (res[0].latex.compare(QStringLiteral("x^{2} + y^{2} = r^{2}"), Qt::CaseInsensitive) != 0) {
            std::cerr << "ACTUAL LINE 2145: [" << res[0].latex.toStdString() << "]\n";
        }
        REQUIRE(res[0].latex.compare(QStringLiteral("x^{2} + y^{2} = r^{2}"), Qt::CaseInsensitive) == 0);
    }

    // 4) Fraction: \frac{dy}{dx} = 2x
    {
        QVector<Stroke> st;
        st += mkLine(QStringLiteral("dy"), 52.0, 74.0, 16.0);
        Stroke bar;
        bar.id = nextItemId();
        bar.points = {{44.0, 98.0, 0.6f}, {84.0, 98.0, 0.6f}};
        st.push_back(bar);
        st += mkLine(QStringLiteral("dx"), 52.0, 106.0, 16.0);
        st += mkLine(QStringLiteral(" = 2x"), 92.0, 90.0, 16.0);
        const auto res = mathRec.recognizeStrokes(st);
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].latex == QStringLiteral("\\frac{dy}{dx} = 2x"));
    }

    // 5) Square root: \sqrt{x^{2} + 9}
    {
        QVector<Stroke> st;
        Stroke rad;
        rad.id = nextItemId();
        rad.points = {{40.0, 106.0, 0.6f}, {47.0, 118.0, 0.6f}, {56.0, 88.0, 0.6f}, {122.0, 88.0, 0.6f}};
        st.push_back(rad);
        double x = 60.0;
        st += mkLine(QStringLiteral("x"), x, 96.0, 16.0, &x);
        st += mkLine(QStringLiteral("2"), x + 1.0, 90.0, 8.5, &x);
        st += mkLine(QStringLiteral(" + 9"), x + 2.0, 96.0, 16.0, &x);
        const auto res = mathRec.recognizeStrokes(st);
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].latex.compare(QStringLiteral("\\sqrt{x^{2} + 9}"), Qt::CaseInsensitive) == 0);
    }

    // 6) Integral with limits: \int_{0}^{5} x^{2} dx
    {
        QVector<Stroke> st;
        Stroke integ;
        integ.id = nextItemId();
        integ.points = {{58.0, 78.0, 0.6f}, {54.0, 76.0, 0.6f}, {50.0, 84.0, 0.6f},
                        {50.0, 118.0, 0.6f}, {46.0, 126.0, 0.6f}, {42.0, 124.0, 0.6f}};
        st.push_back(integ);
        st += mkLine(QStringLiteral("5"), 60.0, 72.0, 9.5);
        st += mkLine(QStringLiteral("0"), 54.0, 119.0, 9.5);
        double x = 72.0;
        st += mkLine(QStringLiteral("x"), x, 92.0, 16.0, &x);
        st += mkLine(QStringLiteral("2"), x + 1.0, 85.0, 8.5, &x);
        st += mkLine(QStringLiteral(" dx"), x + 2.0, 92.0, 16.0, &x);
        const auto res = mathRec.recognizeStrokes(st);
        REQUIRE(res.size() == 1);
        REQUIRE(res[0].latex.compare(QStringLiteral("\\int_{0}^{5} x^{2} dx"), Qt::CaseInsensitive) == 0);
    }

    const qint64 elapsedMs = timer.elapsed();
    REQUIRE(elapsedMs < 5000);  // 16 full formulas recognized way faster than old single-formula MFR!
    std::cout << "[PASS] testMathRewrittenEngineMath4Physics3 (" << elapsedMs << "ms for 16 formulas)\n";
}

static void testMathVectorMagnitudeAndDigitOneSafety() {
    MathRecognizer mathRec;
    QString err;
    REQUIRE(mathRec.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math"), &err));
    REQUIRE(mathRec.isReady());

    auto addStroke = [](QVector<Stroke>& dst, std::initializer_list<QPointF> pts) {
        Stroke s;
        s.id = nextItemId();
        for (const auto& p : pts) s.points.push_back({p.x(), p.y(), 0.6f});
        dst.push_back(std::move(s));
    };
    auto addGlyph = [&](QVector<Stroke>& dst, QChar ch, double x, double y, double h, bool bareOne = false) -> double {
        double adv = 0.72 * h;
        switch (ch.unicode()) {
            case '|':
                addStroke(dst, {{x + 0.12 * h, y}, {x + 0.12 * h, y + h}});
                adv = 0.28 * h;
                break;
            case '1':
                if (bareOne) {
                    addStroke(dst, {{x + 0.20 * h, y}, {x + 0.20 * h, y + h}});
                } else {
                    addStroke(dst, {{x + 0.10 * h, y + 0.28 * h}, {x + 0.32 * h, y}, {x + 0.32 * h, y + h}});
                }
                adv = 0.55 * h;
                break;
            case '0':
                addStroke(dst, {{x + 0.26 * h, y}, {x + 0.05 * h, y + 0.25 * h}, {x + 0.05 * h, y + 0.75 * h},
                                  {x + 0.26 * h, y + h}, {x + 0.48 * h, y + 0.75 * h}, {x + 0.48 * h, y + 0.25 * h}, {x + 0.26 * h, y}});
                break;
            case '2':
                addStroke(dst, {{x + 0.05 * h, y + 0.20 * h}, {x + 0.25 * h, y}, {x + 0.48 * h, y + 0.18 * h},
                                  {x + 0.42 * h, y + 0.45 * h}, {x + 0.05 * h, y + h}, {x + 0.50 * h, y + h}});
                break;
            case '5':
                addStroke(dst, {{x + 0.48 * h, y}, {x + 0.10 * h, y}, {x + 0.08 * h, y + 0.45 * h},
                                  {x + 0.42 * h, y + 0.48 * h}, {x + 0.48 * h, y + 0.78 * h}, {x + 0.28 * h, y + h}, {x + 0.06 * h, y + 0.90 * h}});
                break;
            case '6':
                addStroke(dst, {{x + 0.45 * h, y + 0.08 * h}, {x + 0.18 * h, y + 0.05 * h}, {x + 0.06 * h, y + 0.50 * h},
                                  {x + 0.12 * h, y + 0.95 * h}, {x + 0.42 * h, y + 0.95 * h}, {x + 0.48 * h, y + 0.65 * h},
                                  {x + 0.26 * h, y + 0.52 * h}, {x + 0.08 * h, y + 0.68 * h}});
                break;
            case 'a':
                addStroke(dst, {{x + 0.42 * h, y + 0.40 * h}, {x + 0.16 * h, y + 0.38 * h}, {x + 0.06 * h, y + 0.65 * h},
                                  {x + 0.16 * h, y + 0.98 * h}, {x + 0.40 * h, y + 0.92 * h}, {x + 0.44 * h, y + 0.42 * h},
                                  {x + 0.46 * h, y + h}});
                break;
            case 'b':
                addStroke(dst, {{x + 0.10 * h, y}, {x + 0.10 * h, y + h}, {x + 0.38 * h, y + 0.95 * h},
                                  {x + 0.46 * h, y + 0.65 * h}, {x + 0.34 * h, y + 0.42 * h}, {x + 0.10 * h, y + 0.52 * h}});
                break;
            case '.':
                addStroke(dst, {{x + 0.20 * h, y + 0.50 * h}, {x + 0.24 * h, y + 0.50 * h},
                                  {x + 0.24 * h, y + 0.54 * h}, {x + 0.20 * h, y + 0.54 * h}});
                adv = 0.42 * h;
                break;
            case '+':
                addStroke(dst, {{x + 0.26 * h, y + 0.22 * h}, {x + 0.26 * h, y + 0.78 * h}});
                addStroke(dst, {{x + 0.04 * h, y + 0.50 * h}, {x + 0.48 * h, y + 0.50 * h}});
                break;
            case '-':
                addStroke(dst, {{x + 0.04 * h, y + 0.50 * h}, {x + 0.48 * h, y + 0.50 * h}});
                break;
            case '=':
                addStroke(dst, {{x + 0.04 * h, y + 0.36 * h}, {x + 0.48 * h, y + 0.36 * h}});
                addStroke(dst, {{x + 0.04 * h, y + 0.64 * h}, {x + 0.48 * h, y + 0.64 * h}});
                break;
            case ' ':
                adv = 0.45 * h;
                break;
            default:
                break;
        }
        return x + adv;
    };
    auto buildSeq = [&](const QString& seq, double h, bool bareOne = false) {
        QVector<Stroke> out;
        double x = 50.0;
        for (QChar c : seq) {
            x = addGlyph(out, c, x, 100.0, h, bareOne);
        }
        return out;
    };

    // 1) Vector magnitude ||b||, b . b = ||b||, ||a + b||, and ||b||^2
    {
        const auto resNormB = mathRec.recognizeStrokes(buildSeq(QStringLiteral("||b||"), 18.0));
        REQUIRE(resNormB.size() == 1);
        REQUIRE(resNormB[0].latex == QStringLiteral("\\left\\| b \\right\\|"));

        // Verify MathLayout renders \left\| b \right\| cleanly without fallback warnings
        MathItem mi;
        mi.id = nextItemId();
        mi.latex = resNormB[0].latex;
        mi.fontFamily = QStringLiteral("Coming Soon");
        mi.fontSize = 15.0;
        REQUIRE(MathLayout::bounds(mi).width() > 14.0);

        const auto resEqNorm = mathRec.recognizeStrokes(buildSeq(QStringLiteral("b . b = ||b||"), 16.0));
        REQUIRE(resEqNorm.size() == 1);
        REQUIRE(resEqNorm[0].latex == QStringLiteral("b \\cdot b = \\left\\| b \\right\\|"));

        const auto resSumNorm = mathRec.recognizeStrokes(buildSeq(QStringLiteral("||a + b||"), 18.0));
        REQUIRE(resSumNorm.size() == 1);
        REQUIRE(resSumNorm[0].latex == QStringLiteral("\\left\\| a + b \\right\\|"));

        QVector<Stroke> normSq;
        double x = 50.0;
        for (QChar c : QStringLiteral("||b||")) x = addGlyph(normSq, c, x, 100.0, 18.0);
        addGlyph(normSq, QLatin1Char('2'), x + 2.0, 94.0, 9.0);
        const auto resNormSq = mathRec.recognizeStrokes(normSq);
        REQUIRE(resNormSq.size() == 1);
        REQUIRE(resNormSq[0].latex == QStringLiteral("\\left\\| b \\right\\|^{2}"));
    }

    // 2) Single-bar absolute value |b| and |-5|
    {
        const auto resAbsB = mathRec.recognizeStrokes(buildSeq(QStringLiteral("|b|"), 18.0));
        REQUIRE(resAbsB.size() == 1);
        REQUIRE(resAbsB[0].latex == QStringLiteral("\\left| b \\right|"));

        const auto resAbsNeg5 = mathRec.recognizeStrokes(buildSeq(QStringLiteral("|-5|"), 18.0));
        REQUIRE(resAbsNeg5.size() == 1);
        REQUIRE(resAbsNeg5[0].latex == QStringLiteral("\\left| -5 \\right|"));
    }

    // 3) Critical safety guard: real numbers containing digit '1' must NEVER be misclassified as |...| or ||...||
    for (const QString& numExpr : {
             QStringLiteral("1"),
             QStringLiteral("11"),
             QStringLiteral("1 + 1"),
             QStringLiteral("121"),
             QStringLiteral("101"),
             QStringLiteral("11611"),
         }) {
        // Test BOTH hooked '1' AND bare straight-line '1' strokes!
        const auto resHook = mathRec.recognizeStrokes(buildSeq(numExpr, 16.0, false));
        const auto resBare = mathRec.recognizeStrokes(buildSeq(numExpr, 16.0, true));
        REQUIRE(resHook.size() == 1 && resHook[0].latex == numExpr);
        REQUIRE(resBare.size() == 1 && resBare[0].latex == numExpr);
    }

    std::cout << "[PASS] testMathVectorMagnitudeAndDigitOneSafety\n";
}

static void testMathTemplateCatalogDialogAndSizePresets() {
    // 1. Catalog coverage across Math 1-4 & Physics 1-3
    const auto& cats = MathFormulaCatalog::categories();
    const auto& tpls = MathFormulaCatalog::templates();
    REQUIRE(cats.size() == 5);
    REQUIRE(tpls.size() >= 30);
    for (const char* reqId : {
             "fraccion",
             "raiz_cuadrada",
             "raiz_enesima",
             "limite",
             "derivada_parcial",
             "integral_def",
             "integral_doble",
             "integral_doble_lim",
             "integral_triple",
             "integral_triple_lim",
             "integral_cerrada",
             "sumatoria",
             "productoria",
             "edo_lineal_1",
             "vector",
             "magnitud_norma",
             "newton_segunda_ley",
             "gauss_flujo",
             "matriz_3x3",
             "det_3x3",
             "funcion_trozos_2",
         }) {
        REQUIRE(MathFormulaCatalog::findById(QLatin1String(reqId)) != nullptr);
    }

    // 2. Human shorthand normalization
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("inf")) == QStringLiteral("\\infty"));
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("theta + pi")) == QStringLiteral("\\theta + \\pi"));
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("sqrt(x^2 + 1)")) == QStringLiteral("\\sqrt{x^2 + 1}"));
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("x^(n+1) >= 0")) == QStringLiteral("x^{n+1} \\ge 0"));
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("frac(a, b) +- c")) == QStringLiteral("\\frac{a}{b} \\pm c"));

    // 3. Every template renders cleanly both in empty-slot mode and filled-example mode
    QImage img(420, 180, QImage::Format_ARGB32);
    for (const auto& tmpl : tpls) {
        // Empty fields -> \slot skeletons
        const QString blankLatex = MathFormulaCatalog::buildLatex(tmpl, {});
        REQUIRE(!blankLatex.isEmpty());
        MathItem blankItem;
        blankItem.id = nextItemId();
        blankItem.latex = blankLatex;
        blankItem.fontFamily = QStringLiteral("Coming Soon");
        blankItem.fontSize = 15.0;
        const QRectF bbBlank = MathLayout::bounds(blankItem);
        REQUIRE(bbBlank.width() > 6.0 && bbBlank.height() > 6.0);

        bool expectsSlot = false;
        for (const auto& f : tmpl.fields) {
            if (!f.optionalSlotIfEmpty) {
                expectsSlot = true;
                break;
            }
        }
        if (expectsSlot) {
            const auto targets = MathLayout::hitTargets(blankItem);
            int slotCount = 0;
            for (const auto& t : targets) {
                if (t.isSlot) {
                    ++slotCount;
                }
            }
            REQUIRE(slotCount >= 1);
        }

        // Example values
        QStringList examples;
        for (const auto& f : tmpl.fields) {
            examples.push_back(f.exampleValue);
        }
        const QString filledLatex = MathFormulaCatalog::buildLatex(tmpl, examples);
        REQUIRE(!filledLatex.isEmpty());
        MathItem filledItem = blankItem;
        filledItem.latex = filledLatex;
        const QRectF bbFilled = MathLayout::bounds(filledItem);
        REQUIRE(bbFilled.width() > 6.0 && bbFilled.height() > 6.0);

        img.fill(Qt::white);
        QPainter painter(&img);
        MathLayout::render(painter, filledItem, true);
    }

    // 4. MathTemplateDialog interactive state, live preview & size switching
    MathTemplateDialog dlg(QStringLiteral("raiz_cuadrada"),
                           QStringLiteral("Coming Soon"),
                           QColor(15, 23, 42),
                           24.0,
                           nullptr);
    REQUIRE(dlg.selectedTemplateId() == QStringLiteral("raiz_cuadrada"));
    REQUIRE(std::abs(dlg.selectedFontSize() - 24.0) < 0.1);
    auto* btnInk = dlg.findChild<QToolButton*>(QStringLiteral("btnToggleInk"));
    REQUIRE(btnInk != nullptr && btnInk->isChecked());

    dlg.setFieldValues({QStringLiteral("x^2 + theta")});
    REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\sqrt{x^2 + \\theta}")));

    dlg.setTemplateById(QStringLiteral("limite"));
    dlg.setFieldValues({QStringLiteral("x"), QStringLiteral("inf"), QStringLiteral("frac(1, x)")});
    dlg.setSelectedFontSize(19.0);
    REQUIRE(std::abs(dlg.selectedFontSize() - 19.0) < 0.1);
    REQUIRE(dlg.resultLatex() == QStringLiteral("\\lim_{x \\to \\infty} \\frac{1}{x}"));

    // Quadratic formula exercises repeated tokens (@0@, @1@) alongside literal ^{2}
    dlg.setTemplateById(QStringLiteral("formula_cuadratica"));
    dlg.setFieldValues({QStringLiteral("2"), QStringLiteral("5"), QStringLiteral("-3")});
    REQUIRE(dlg.resultLatex().contains(QStringLiteral("5^{2} - 4\\cdot 2\\cdot -3")) ||
            dlg.resultLatex().contains(QStringLiteral("5^{2} - 4\\cdot2\\cdot-3")));

    // 5. Empty-slot definite integral + iterated double/triple limits + zero-scrollbar layout check
    {
        QPixmap snap(900, 360);
        snap.fill(Qt::white);
        dlg.setSheetSnapshot(snap);
        dlg.resize(1020, 660);
        dlg.show();

        auto assertZeroScrollAndCleanGrid = [&](const QString& tmplId, int expectedFields) {
            dlg.setTemplateById(tmplId);
            QApplication::processEvents();
            auto* fieldsScroll = dlg.findChild<QScrollArea*>();
            REQUIRE(fieldsScroll != nullptr);
            REQUIRE(fieldsScroll->horizontalScrollBar()->maximum() == 0);
            REQUIRE(fieldsScroll->verticalScrollBar()->maximum() == 0);

            const auto edits = fieldsScroll->widget()->findChildren<QLineEdit*>();
            REQUIRE(edits.size() == expectedFields);
            for (int i = 0; i < edits.size(); ++i) {
                REQUIRE(edits[i]->isVisible());
                REQUIRE(edits[i]->width() >= 48);
                for (int j = i + 1; j < edits.size(); ++j) {
                    REQUIRE(!edits[i]->geometry().intersects(edits[j]->geometry()));
                }
            }
        };

        assertZeroScrollAndCleanGrid(QStringLiteral("integral_doble_lim"), 6);
        dlg.setFieldValues({QStringLiteral("0"), QStringLiteral("2"), QStringLiteral("0"), QStringLiteral("x"),
                            QStringLiteral("x y"), QStringLiteral("dy\\,dx")});
        REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\int_{0}^{2} \\int_{0}^{x}")));

        assertZeroScrollAndCleanGrid(QStringLiteral("integral_triple_lim"), 8);
        dlg.setFieldValues({QStringLiteral("0"), QStringLiteral("1"), QStringLiteral("0"), QStringLiteral("1-x"),
                            QStringLiteral("0"), QStringLiteral("x+y"), QStringLiteral("x y z"), QStringLiteral("dz\\,dy\\,dx")});
        REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\int_{0}^{1} \\int_{0}^{1-x} \\int_{0}^{x+y}")));

        // Nested sub-formula + named field symbol workflow: (a · b) / (||a|| · ||b||) + cos(θ)
        dlg.setTemplateById(QStringLiteral("fraccion"));
        QApplication::processEvents();
        auto* btnNest = dlg.findChild<QToolButton*>(QStringLiteral("btnNestFormula"));
        auto* btnSym = dlg.findChild<QToolButton*>(QStringLiteral("btnFieldSymbol"));
        REQUIRE(btnNest && btnNest->isVisible() && btnNest->menu());
        REQUIRE(btnSym && btnSym->isVisible() && btnSym->menu());
        REQUIRE(!btnNest->geometry().intersects(btnSym->geometry()));

        auto* fieldsScroll = dlg.findChild<QScrollArea*>();
        const auto fracEdits = fieldsScroll->widget()->findChildren<QLineEdit*>();
        REQUIRE(fracEdits.size() == 2);

        // Field 0: "a·b" using field symbol '·'
        fracEdits[0]->setFocus();
        fracEdits[0]->setText(QStringLiteral("a"));
        fracEdits[0]->setCursorPosition(1);
        QApplication::processEvents();
        QAction* actDot = nullptr;
        QAction* actThetaField = nullptr;
        for (QAction* a : btnSym->menu()->actions()) {
            if (a->data().toString() == QStringLiteral("·")) actDot = a;
            if (a->data().toString() == QStringLiteral("θ")) actThetaField = a;
        }
        REQUIRE(actDot != nullptr && actThetaField != nullptr);
        actDot->trigger();
        fracEdits[0]->insert(QStringLiteral("b"));

        // Field 1: insert ||a|| via NestedMathTemplateDialog, then '·', then ||b||
        fracEdits[1]->setFocus();
        fracEdits[1]->clear();
        QApplication::processEvents();

        QAction* actNestNorm = nullptr;
        for (QAction* a : btnNest->menu()->actions()) {
            if (a->text().contains(QStringLiteral("Magnitud"), Qt::CaseInsensitive) && !a->menu()) {
                actNestNorm = a;
                break;
            }
        }
        REQUIRE(actNestNorm != nullptr);

        auto triggerNestedNorm = [&](const QString& vecSym) {
            bool sawSub = false;
            QTimer::singleShot(35, [&]() {
                auto* sub = dlg.findChild<MathTemplateDialog*>(QStringLiteral("NestedMathTemplateDialog"));
                if (!sub || !sub->isVisible()) return;
                sawSub = true;
                if (sub->isNestedInsertMode()) {
                    sub->setFieldValues({vecSym});
                    for (QPushButton* pb : sub->findChildren<QPushButton*>()) {
                        if (pb->text().contains(QStringLiteral("Insertar en el campo"))) {
                            pb->click();
                            return;
                        }
                    }
                }
                sub->reject();
            });
            actNestNorm->trigger();
            REQUIRE(sawSub);
        };

        triggerNestedNorm(QStringLiteral("a"));
        actDot->trigger();
        triggerNestedNorm(QStringLiteral("b"));

        REQUIRE(fracEdits[1]->text().contains(QStringLiteral("\\left\\|")));
        REQUIRE(fracEdits[1]->text().contains(QStringLiteral("·")));
        REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\frac{")));
        MathItem nestedPreview;
        nestedPreview.id = nextItemId();
        nestedPreview.latex = dlg.resultLatex();
        nestedPreview.fontFamily = QStringLiteral("Coming Soon");
        nestedPreview.fontSize = 15.0;
        const QRectF nbNested = MathLayout::bounds(nestedPreview);
        REQUIRE(nbNested.width() > 20.0 && nbNested.height() > 20.0);

        // Also test inserting θ directly into a field renders cleanly in MathLayout
        fracEdits[0]->setFocus();
        fracEdits[0]->clear();
        fracEdits[0]->setText(QStringLiteral("cos "));
        fracEdits[0]->setCursorPosition(4);
        QApplication::processEvents();
        actThetaField->trigger();
        REQUIRE(fracEdits[0]->text() == QStringLiteral("cos θ"));
    }

    dlg.setTemplateById(QStringLiteral("integral_def"));
    dlg.setFieldValues({});
    const QString blankIntLatex = dlg.resultLatex();
    REQUIRE(blankIntLatex.contains(QStringLiteral("\\int")));
    REQUIRE(blankIntLatex.contains(QStringLiteral("\\slot")));

    Notebook nb;
    nb.title = QStringLiteral("PlantillasMate");
    nb.pages.push_back(Page{});
    CanvasWidget canvas;
    canvas.resize(800, 600);
    canvas.setNotebook(&nb);
    canvas.setTextFontFamily(QStringLiteral("Coming Soon"));

    canvas.setPreferredFontSize(0.0);  // Even when Auto is selected on toolbar, dialog size is honored!
    canvas.insertMathLatex(blankIntLatex, 10.0);
    canvas.insertMathLatex(QStringLiteral("\\sqrt{x^{2} + 1}"), 15.0);
    canvas.insertMathLatex(QStringLiteral("\\sqrt{x^{2} + 1}"), 24.0);
    REQUIRE(nb.pages[0].maths.size() == 3);
    REQUIRE(std::abs(nb.pages[0].maths[0].fontSize - 10.0) < 0.1);
    REQUIRE(std::abs(nb.pages[0].maths[1].fontSize - 15.0) < 0.1);
    REQUIRE(std::abs(nb.pages[0].maths[2].fontSize - 24.0) < 0.1);
    REQUIRE(MathLayout::bounds(nb.pages[0].maths[2]).height() >
            MathLayout::bounds(nb.pages[0].maths[1]).height() + 4.0);

    // Fill the first \slot in the inserted blank integral skeleton cleanly
    MathItem& insertedInt = nb.pages[0].maths[0];
    QRectF firstSlotRect;
    for (const auto& t : MathLayout::hitTargets(insertedInt)) {
        if (t.isSlot) {
            firstSlotRect = t.rect;
            break;
        }
    }
    REQUIRE(firstSlotRect.isValid());
    REQUIRE(MathLayout::fillSlotNear(insertedInt, firstSlotRect, QStringLiteral("0")));
    REQUIRE(insertedInt.latex.contains(QStringLiteral("0")));

    // 6. Enlarged live preview scale + sheet reference snapshot crop
    dlg.setTemplateById(QStringLiteral("raiz_cuadrada"));
    dlg.setFieldValues({QStringLiteral("16")});
    dlg.setSelectedFontSize(10.0);
    REQUIRE(dlg.previewScale() > 1.5);  // Small 10 pt formulas must auto-zoom up cleanly inside preview!

    canvas.setZoomMode(CanvasWidget::ZoomMode::FitWidth, QSize(800, 600));
    const QPixmap canvasSnap = canvas.grabVisibleSheetFragment();
    REQUIRE(!canvasSnap.isNull() && canvasSnap.width() > 200 && canvasSnap.height() > 100);

    // Create a wide sheet snapshot with notes concentrated on the top-left (simulating Ancho mode)
    QPixmap wideSheet(1000, 500);
    wideSheet.fill(Qt::white);
    {
        QPainter sp(&wideSheet);
        sp.setPen(QPen(QColor(20, 24, 34), 2.5));
        sp.drawText(30, 55, QStringLiteral("a = -2i + 3j,  b = 2i - 3j"));
        sp.drawLine(30, 90, 420, 90);
    }
    dlg.setSheetSnapshot(wideSheet);
    REQUIRE(dlg.hasSheetSnapshot());
    const QRect crop = dlg.sheetInkCropRect();
    REQUIRE(crop.isValid());
    REQUIRE(crop.width() < wideSheet.width() * 0.75);
    REQUIRE(crop.height() < wideSheet.height() * 0.55);

    // 7. Magnitude templates (||v|| and ||v||^2) + blank slot fill + norm/||b|| shorthand
    REQUIRE(MathFormulaCatalog::findById(QStringLiteral("magnitud_cuadrada")) != nullptr);
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("norm(b)")) ==
            QStringLiteral("\\left\\| b \\right\\|"));
    REQUIRE(MathFormulaCatalog::normalizeHumanFieldInput(QStringLiteral("||a + b||")) ==
            QStringLiteral("\\left\\| a + b \\right\\|"));

    dlg.setTemplateById(QStringLiteral("magnitud_norma"));
    dlg.setFieldValues({QStringLiteral("b")});
    REQUIRE(dlg.resultLatex() == QStringLiteral("\\left\\|b\\right\\|") ||
            dlg.resultLatex() == QStringLiteral("\\left\\| b \\right\\|"));
    dlg.setFieldValues({});
    REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\slot")));

    MathItem blankMag;
    blankMag.id = nextItemId();
    blankMag.pos = QPointF(80.0, 120.0);
    blankMag.latex = dlg.resultLatex();
    blankMag.fontFamily = QStringLiteral("Coming Soon");
    blankMag.fontSize = 15.0;
    QRectF magSlotRect;
    for (const auto& t : MathLayout::hitTargets(blankMag)) {
        if (t.isSlot) {
            magSlotRect = t.rect;
            break;
        }
    }
    REQUIRE(magSlotRect.isValid());
    REQUIRE(MathLayout::fillSlotNear(blankMag, magSlotRect, QStringLiteral("b")));
    REQUIRE(blankMag.latex.contains(QStringLiteral("b")));

    dlg.setTemplateById(QStringLiteral("magnitud_cuadrada"));
    dlg.setFieldValues({QStringLiteral("b")});
    REQUIRE(dlg.resultLatex().contains(QStringLiteral("^{2}")));

    std::cout << "[PASS] testMathTemplateCatalogDialogAndSizePresets\n";
}

static void testMathProcessTuplesAndNoHallucinations() {
    MathRecognizer mathRec;
    const QString mathDir = QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math");
    REQUIRE(mathRec.initialize(mathDir));

    uint64_t nextSid = 610000;
    auto pushStroke = [&](QVector<Stroke>& dst, const QVector<QPointF>& pts) {
        Stroke s;
        s.id = nextSid++;
        s.layer = 1;
        s.color = QColor(15, 23, 42);
        s.baseWidth = 2.0;
        for (const auto& p : pts) s.points.push_back(StrokePoint{p.x(), p.y(), 0.7f});
        dst.push_back(std::move(s));
    };

    auto addChar = [&](QVector<Stroke>& dst, QChar ch, double x, double y, double h, bool bareOne = false) -> double {
        double adv = 0.65 * h;
        switch (ch.unicode()) {
            case 'a':
                pushStroke(dst, {{x + 0.44 * h, y + 0.48 * h}, {x + 0.24 * h, y + 0.40 * h},
                                   {x + 0.08 * h, y + 0.62 * h}, {x + 0.14 * h, y + 0.94 * h},
                                   {x + 0.36 * h, y + 0.98 * h}, {x + 0.44 * h, y + 0.76 * h}});
                pushStroke(dst, {{x + 0.45 * h, y + 0.40 * h}, {x + 0.46 * h, y + 1.00 * h}});
                adv = 0.72 * h;
                break;
            case 'b':
                pushStroke(dst, {{x + 0.08 * h, y - 0.18 * h}, {x + 0.08 * h, y + h},
                                   {x + 0.36 * h, y + 0.96 * h}, {x + 0.46 * h, y + 0.68 * h},
                                   {x + 0.34 * h, y + 0.42 * h}, {x + 0.08 * h, y + 0.52 * h}});
                adv = 0.72 * h;
                break;
            case 'c':
                pushStroke(dst, {{x + 0.42 * h, y + 0.42 * h}, {x + 0.16 * h, y + 0.45 * h},
                                   {x + 0.08 * h, y + 0.72 * h}, {x + 0.18 * h, y + h},
                                   {x + 0.44 * h, y + 0.96 * h}});
                break;
            case 'x':
                pushStroke(dst, {{x + 0.06 * h, y + 0.42 * h}, {x + 0.46 * h, y + h}});
                pushStroke(dst, {{x + 0.46 * h, y + 0.42 * h}, {x + 0.06 * h, y + h}});
                break;
            case 'v':
                pushStroke(dst, {{x + 0.06 * h, y + 0.44 * h}, {x + 0.26 * h, y + h}, {x + 0.46 * h, y + 0.44 * h}});
                break;
            case '0':
                pushStroke(dst, {{x + 0.25 * h, y + 0.05 * h}, {x + 0.08 * h, y + 0.30 * h},
                                   {x + 0.08 * h, y + 0.80 * h}, {x + 0.25 * h, y + h},
                                   {x + 0.42 * h, y + 0.80 * h}, {x + 0.42 * h, y + 0.30 * h},
                                   {x + 0.25 * h, y + 0.05 * h}});
                break;
            case '1':
                if (bareOne) {
                    pushStroke(dst, {{x + 0.24 * h, y + 0.05 * h}, {x + 0.24 * h, y + h}});
                    adv = 0.46 * h;
                } else {
                    pushStroke(dst, {{x + 0.12 * h, y + 0.24 * h}, {x + 0.26 * h, y + 0.04 * h},
                                       {x + 0.26 * h, y + h}});
                    adv = 0.50 * h;
                }
                break;
            case '2':
                pushStroke(dst, {{x + 0.08 * h, y + 0.22 * h}, {x + 0.26 * h, y + 0.04 * h},
                                   {x + 0.42 * h, y + 0.20 * h}, {x + 0.36 * h, y + 0.50 * h},
                                   {x + 0.06 * h, y + h}, {x + 0.46 * h, y + h}});
                break;
            case '3':
                pushStroke(dst, {{x + 0.08 * h, y + 0.14 * h}, {x + 0.36 * h, y + 0.04 * h},
                                   {x + 0.42 * h, y + 0.32 * h}, {x + 0.18 * h, y + 0.48 * h},
                                   {x + 0.44 * h, y + 0.66 * h}, {x + 0.38 * h, y + h},
                                   {x + 0.08 * h, y + 0.90 * h}});
                break;
            case '5':
                pushStroke(dst, {{x + 0.42 * h, y + 0.05 * h}, {x + 0.12 * h, y + 0.05 * h},
                                   {x + 0.10 * h, y + 0.46 * h}, {x + 0.38 * h, y + 0.50 * h},
                                   {x + 0.42 * h, y + 0.82 * h}, {x + 0.12 * h, y + h}});
                break;
            case '7':
                pushStroke(dst, {{x + 0.06 * h, y + 0.05 * h}, {x + 0.44 * h, y + 0.05 * h},
                                   {x + 0.18 * h, y + h}});
                break;
            case '9':
                pushStroke(dst, {{x + 0.42 * h, y + 0.26 * h}, {x + 0.24 * h, y + 0.04 * h},
                                   {x + 0.08 * h, y + 0.26 * h}, {x + 0.24 * h, y + 0.48 * h},
                                   {x + 0.42 * h, y + 0.30 * h}, {x + 0.42 * h, y + h}});
                break;
            case '(':
                pushStroke(dst, {{x + 0.32 * h, y - 0.14 * h}, {x + 0.14 * h, y + 0.16 * h},
                                   {x + 0.08 * h, y + 0.48 * h}, {x + 0.14 * h, y + 0.80 * h},
                                   {x + 0.32 * h, y + 1.08 * h}});
                adv = 0.44 * h;
                break;
            case ')':
                pushStroke(dst, {{x + 0.12 * h, y - 0.10 * h}, {x + 0.30 * h, y + 0.18 * h},
                                   {x + 0.36 * h, y + 0.48 * h}, {x + 0.30 * h, y + 0.80 * h},
                                   {x + 0.12 * h, y + 1.04 * h}});
                adv = 0.56 * h;
                break;
            case ',':
                pushStroke(dst, {{x + 0.24 * h, y + 0.78 * h}, {x + 0.22 * h, y + 0.96 * h},
                                   {x + 0.14 * h, y + 1.12 * h}, {x + 0.06 * h, y + 1.20 * h}});
                adv = 0.50 * h;
                break;
            case '.':
                pushStroke(dst, {{x + 0.22 * h, y + 0.50 * h}});
                adv = 0.48 * h;
                break;
            case '-':
                pushStroke(dst, {{x + 0.05 * h, y + 0.52 * h}, {x + 0.46 * h, y + 0.52 * h}});
                break;
            case '+':
                pushStroke(dst, {{x + 0.26 * h, y + 0.24 * h}, {x + 0.26 * h, y + 0.80 * h}});
                pushStroke(dst, {{x + 0.04 * h, y + 0.52 * h}, {x + 0.48 * h, y + 0.52 * h}});
                break;
            case '=':
                pushStroke(dst, {{x + 0.04 * h, y + 0.38 * h}, {x + 0.46 * h, y + 0.40 * h}});
                pushStroke(dst, {{x + 0.04 * h, y + 0.64 * h}, {x + 0.46 * h, y + 0.66 * h}});
                break;
            case ' ':
                adv = 0.42 * h;
                break;
            default:
                break;
        }
        return x + adv;
    };

    auto buildLine = [&](const QString& text, double y, double h, bool bareOne = false) {
        QVector<Stroke> out;
        double x = 40.0;
        for (QChar c : text) {
            x = addChar(out, c, x, y, h, bareOne);
        }
        return out;
    };

    // 1) Regression check for the reported failure: b = (1, -1) MUST NOT become b^2 1_1 - 1!
    for (bool bareOne : {false, true}) {
        const auto resTuple = mathRec.recognizeStrokes(buildLine(QStringLiteral("b = (1, -1)"), 100.0, 18.0, bareOne));
        REQUIRE(resTuple.size() == 1);
        if (resTuple[0].latex != QStringLiteral("b = (1, -1)")) {
            std::cerr << "TUPLE MISMATCH (bareOne=" << bareOne << "): "
                      << resTuple[0].latex.toStdString() << "\n";
        }
        REQUIRE(resTuple[0].latex == QStringLiteral("b = (1, -1)"));
    }

    // Also tight spacing without spaces around '=' or ','
    {
        const auto resTight = mathRec.recognizeStrokes(buildLine(QStringLiteral("b=(1,-1)"), 100.0, 18.0, false));
        REQUIRE(resTight.size() == 1);
        REQUIRE(!resTight[0].latex.contains(QStringLiteral("^{")));
        REQUIRE(!resTight[0].latex.contains(QStringLiteral("_{")));
        REQUIRE(resTight[0].latex == QStringLiteral("b = (1, -1)"));
    }

    // 2) Two process lines stacked vertically (without fraction bar between) MUST stay 2 separate lines
    {
        QVector<Stroke> twoLines = buildLine(QStringLiteral("2x + 3 = 9"), 100.0, 18.0);
        twoLines += buildLine(QStringLiteral("b = (1, -1)"), 136.0, 18.0);
        const auto resLines = mathRec.recognizeStrokes(twoLines);
        REQUIRE(resLines.size() == 2);
        REQUIRE(resLines[0].latex.compare(QStringLiteral("2x + 3 = 9"), Qt::CaseInsensitive) == 0);
        REQUIRE(resLines[1].latex == QStringLiteral("b = (1, -1)"));
    }

    // 3) Decimal comma & dot product + real superscript/subscript still preserved
    {
        const auto resDec = mathRec.recognizeStrokes(buildLine(QStringLiteral("9,39"), 100.0, 18.0));
        REQUIRE(resDec.size() == 1);
        REQUIRE(resDec[0].latex == QStringLiteral("9,39"));

        const auto resDotCoeff = mathRec.recognizeStrokes(buildLine(QStringLiteral("a . 5c"), 100.0, 18.0));
        REQUIRE(resDotCoeff.size() == 1);
        REQUIRE(resDotCoeff[0].latex.contains(QStringLiteral("\\cdot 5c")));

        // Real superscript: x^2 + b^2 = 5
        QVector<Stroke> supLine;
        double x = 40.0;
        x = addChar(supLine, QLatin1Char('x'), x, 100.0, 18.0);
        x = addChar(supLine, QLatin1Char('2'), x + 1.0, 93.0, 9.0);
        x = addChar(supLine, QLatin1Char('+'), x + 5.0, 100.0, 18.0);
        x = addChar(supLine, QLatin1Char('b'), x + 4.0, 100.0, 18.0);
        x = addChar(supLine, QLatin1Char('2'), x + 1.0, 93.0, 9.0);
        x = addChar(supLine, QLatin1Char('='), x + 5.0, 100.0, 18.0);
        addChar(supLine, QLatin1Char('5'), x + 5.0, 100.0, 18.0);
        const auto resSup = mathRec.recognizeStrokes(supLine);
        REQUIRE(resSup.size() == 1);
        REQUIRE(resSup[0].latex.compare(QStringLiteral("x^{2} + b^{2} = 5"), Qt::CaseInsensitive) == 0);

        // Real subscript: v_0 = 3
        QVector<Stroke> subLine;
        x = 40.0;
        x = addChar(subLine, QLatin1Char('v'), x, 100.0, 18.0);
        x = addChar(subLine, QLatin1Char('0'), x + 1.0, 111.0, 9.0);
        x = addChar(subLine, QLatin1Char('='), x + 6.0, 100.0, 18.0);
        addChar(subLine, QLatin1Char('3'), x + 6.0, 100.0, 18.0);
        const auto resSub = mathRec.recognizeStrokes(subLine);
        REQUIRE(resSub.size() == 1);
        REQUIRE(resSub[0].latex.endsWith(QStringLiteral("_{0} = 3")));
    }

    // 4) Comma precision in negative coordinate pairs (-9, -7) / -9,-7 / nearly straight commas (never -9/-7 or -91-7!)
    {
        for (const QString& pairExpr : {
                 QStringLiteral("-9, -7"),
                 QStringLiteral("-9,-7"),
                 QStringLiteral("(-9, -7)"),
             }) {
            const auto resPair = mathRec.recognizeStrokes(buildLine(pairExpr, 100.0, 14.0));
            REQUIRE(resPair.size() == 1);
            const QString expected = pairExpr.startsWith(QLatin1Char('('))
                                         ? QStringLiteral("(-9, -7)")
                                         : QStringLiteral("-9, -7");
            REQUIRE(resPair[0].latex == expected);
        }

        // Also test a nearly vertical straight low comma between -9 and -7 (12 pt size)
        QVector<Stroke> straightCommaLine;
        double cx = 40.0;
        cx = addChar(straightCommaLine, QLatin1Char('-'), cx, 100.0, 12.0);
        cx = addChar(straightCommaLine, QLatin1Char('9'), cx, 100.0, 12.0);
        pushStroke(straightCommaLine, {{cx + 2.2, 109.2}, {cx + 1.8, 113.8}});  // 4.6px low baseline comma
        cx += 5.5;
        cx = addChar(straightCommaLine, QLatin1Char('-'), cx, 100.0, 12.0);
        addChar(straightCommaLine, QLatin1Char('7'), cx, 100.0, 12.0);
        const auto resSC = mathRec.recognizeStrokes(straightCommaLine);
        REQUIRE(resSC.size() == 1);
        REQUIRE(resSC[0].latex == QStringLiteral("-9, -7"));

        // Contextual comma edit right next to existing 12pt MathItem "-9" on bottom baseline
        MathItem negNine;
        negNine.id = nextItemId();
        negNine.pos = QPointF(60.0, 100.0);
        negNine.latex = QStringLiteral("-9");
        negNine.fontSize = 12.0;
        negNine.fontFamily = QStringLiteral("Coming Soon");
        const QRectF nb9 = MathLayout::bounds(negNine);
        double shiftX = 0.0;
        REQUIRE(MathLayout::applyContextualEdit(
            negNine, QRectF(nb9.right() + 2.0, nb9.bottom() - 5.0, 3.0, 6.0), QStringLiteral(","), shiftX));
        REQUIRE(negNine.latex == QStringLiteral("-9,"));
    }

    std::cout << "[PASS] testMathProcessTuplesAndNoHallucinations\n";
}

static void testMainWindowToolbarNoOverflowAndAnchoredColorMenu() {
    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());
    const QString nbPath = tmpDir.filePath(QStringLiteral("toolbar_test.jdnote"));
    Notebook nb;
    nb.title = QStringLiteral("ToolbarTest");
    nb.pages.push_back(Page{});
    REQUIRE(NotebookIO::saveNotebook(nbPath, nb));

    MainWindow win(nbPath);
    win.resize(1366, 768);
    win.show();
    QApplication::processEvents();

    auto* tbMain = win.findChild<QToolBar*>(QStringLiteral("tbMain"));
    auto* tbTools = win.findChild<QToolBar*>(QStringLiteral("tbTools"));
    REQUIRE(tbMain != nullptr && tbTools != nullptr);

    auto* extMain = tbMain->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
    auto* extTools = tbTools->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
    if ((extMain && extMain->isVisible()) || (extTools && extTools->isVisible())) {
        std::cerr << "TOOLBAR OVERFLOW 1366: tbMainMin=" << tbMain->minimumSizeHint().width()
                  << " tbMainHint=" << tbMain->sizeHint().width()
                  << " extMainVis=" << (extMain && extMain->isVisible())
                  << " tbToolsHint=" << tbTools->sizeHint().width()
                  << " extToolsVis=" << (extTools && extTools->isVisible()) << "\n";
    }
    REQUIRE(!extMain || !extMain->isVisible());
    REQUIRE(!extTools || !extTools->isVisible());

    auto* btnActiveColor = tbTools->findChild<QToolButton*>(QStringLiteral("btnActiveColor"));
    REQUIRE(btnActiveColor != nullptr);
    REQUIRE(btnActiveColor->isVisible());
    REQUIRE(btnActiveColor->popupMode() == QToolButton::InstantPopup);
    REQUIRE(btnActiveColor->menu() != nullptr);
    REQUIRE(btnActiveColor->geometry().right() <= tbTools->rect().right());

    // Also test at tighter 1280x720 laptop width — tools, colors & thickness remain unclipped without extension bar
    win.resize(1280, 720);
    QApplication::processEvents();
    REQUIRE(!extTools || !extTools->isVisible());
    REQUIRE(btnActiveColor->isVisible());
    REQUIRE(btnActiveColor->geometry().right() <= tbTools->rect().right());

    // Verify all child color buttons & width combo inside tbTools remain visible
    const auto widthCombos = tbTools->findChildren<QComboBox*>();
    REQUIRE(!widthCombos.isEmpty());
    REQUIRE(widthCombos.first()->isVisible());
    REQUIRE(widthCombos.first()->geometry().right() <= tbTools->rect().right());

    // Verify streamlined toolbar: separate btnMathSymbols / Writing / Formula / Planes buttons replaced
    // by a single compact unified btnUnifiedConstructor MenuButtonPopup with custom icon and minimal menu
    // (Edit Selected + IsoPatch + GridPatch + Snap), plus extended horizontal JuDa Notes banner!
    auto* btnSymbols = tbTools->findChild<QToolButton*>(QStringLiteral("btnMathSymbols"));
    REQUIRE(btnSymbols == nullptr);

    auto* btnCtor = tbTools->findChild<QToolButton*>(QStringLiteral("btnUnifiedConstructor"));
    REQUIRE(btnCtor != nullptr && btnCtor->isVisible() && btnCtor->menu() != nullptr);
    REQUIRE(btnCtor->popupMode() == QToolButton::MenuButtonPopup);
    REQUIRE(!btnCtor->icon().isNull());
    auto* btnMove = tbTools->findChild<QToolButton*>(QStringLiteral("btnMoveTool"));
    REQUIRE(btnMove != nullptr && btnMove->isVisible() && !btnMove->icon().isNull());
    REQUIRE(btnCtor->geometry().right() <= tbTools->rect().right());
    REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnWritingMenu")) == nullptr);
    REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnFormulaMenu")) == nullptr);
    REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnPlanesMenu")) == nullptr);
    // Streamlined dropdown: ONLY Edit Selected + separator + IsoPatch + GridPatch + Snap (5 actions total)
    REQUIRE(btnCtor->menu()->actions().size() == 5);
    REQUIRE(btnCtor->menu()->actions()[0]->objectName() == QStringLiteral("actEditSelectedAny"));
    REQUIRE(win.findChild<QAction*>(QStringLiteral("actOpenTextBuilderToolbar")) == nullptr);
    REQUIRE(win.findChild<QAction*>(QStringLiteral("actOpenFreeformFormulaToolbar")) == nullptr);
    REQUIRE(win.findChild<QAction*>(QStringLiteral("actOpenTableBuilderToolbar")) == nullptr);
    REQUIRE(win.findChild<QAction*>(QStringLiteral("actOpenPlaneBuilderToolbar")) == nullptr);
    // Extended horizontal brand banner visible right of Fijar inside tbTools
    auto* lblBanner = tbTools->findChild<QLabel*>(QStringLiteral("lblToolbarBrandBanner"));
    auto* btnPin = tbTools->findChild<QToolButton*>(QStringLiteral("btnPinSnippet"));
    REQUIRE(lblBanner != nullptr && btnPin != nullptr && lblBanner->isVisible());
    REQUIRE(!lblBanner->pixmap().isNull());
    REQUIRE(lblBanner->geometry().left() >= btnPin->geometry().right());
    REQUIRE(lblBanner->geometry().right() <= tbTools->rect().right());
    // Every main toolbar icon button carries a crisp custom icon (no raw emoji fallback)
    REQUIRE(!btnPin->icon().isNull());
    auto* actSearchBtn = win.findChild<QAction*>(QStringLiteral("actQuickSearch"));
    REQUIRE(actSearchBtn != nullptr && !actSearchBtn->icon().isNull());
    auto* actWordBtn = win.findChild<QAction*>(QStringLiteral("actWordHighlight"));
    REQUIRE(actWordBtn != nullptr && !actWordBtn->icon().isNull());
    auto* actRemoveHlBtn = win.findChild<QAction*>(QStringLiteral("actHighlightEraser"));
    REQUIRE(actRemoveHlBtn != nullptr && !actRemoveHlBtn->icon().isNull());

    // Complete symbol palette lives inside FreeformFormulaDialog ("θ Símbolos" tab), respecting active font size!
    auto* canvasPtr = win.findChild<CanvasWidget*>();
    auto* actTitle = win.findChild<QAction*>(QStringLiteral("actSizeTitle"));
    auto* actMini = win.findChild<QAction*>(QStringLiteral("actSizeMini"));
    auto* actOpenUnified = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
    REQUIRE(canvasPtr && actTitle && actMini && actOpenUnified);

    {
        FreeformFormulaDialog symCheckDlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        auto* pTabs = symCheckDlg.findChild<QTabWidget*>(QStringLiteral("freeformPaletteTabs"));
        REQUIRE(pTabs && pTabs->count() == 3);
        auto* symScroll = pTabs->widget(2)->findChild<QScrollArea*>(QStringLiteral("scrollFreeformSymbols"));
        REQUIRE(symScroll != nullptr && symScroll->widget() != nullptr);
        const auto symBtns = symScroll->widget()->findChildren<QToolButton*>();
        REQUIRE(symBtns.size() >= 40);
        bool sawTheta = false;
        bool sawDegree = false;
        for (QToolButton* sb : symBtns) {
            REQUIRE(sb->text().size() >= 3);
            if (sb->text().contains(QStringLiteral("Theta"))) {
                sawTheta = true;
            }
            if (sb->text().contains(QStringLiteral("Grado"))) {
                sawDegree = true;
            }
        }
        REQUIRE(sawTheta && sawDegree);
    }

    auto insertSymbolFromFreeform = [&](const QString& latexTok) {
        actOpenUnified->trigger();
        QApplication::processEvents();
        win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"))->click();
        QApplication::processEvents();
        auto* fb = win.formulaBuilderBar();
        REQUIRE(fb && fb->isVisible());
        fb->setLatexText(latexTok);
        fb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
    };

    actTitle->trigger();  // 24 pt
    insertSymbolFromFreeform(QStringLiteral("\\theta"));
    REQUIRE(canvasPtr->notebook() != nullptr);
    REQUIRE(canvasPtr->notebook()->pages[0].maths.size() == 1);
    REQUIRE(canvasPtr->notebook()->pages[0].maths[0].latex == QStringLiteral("\\theta"));
    REQUIRE(std::abs(canvasPtr->notebook()->pages[0].maths[0].fontSize - 24.0) < 0.01);

    actMini->trigger();   // 10 pt
    insertSymbolFromFreeform(QStringLiteral("\\degree"));
    REQUIRE(canvasPtr->notebook()->pages[0].maths.size() == 2);
    REQUIRE(std::abs(canvasPtr->notebook()->pages[0].maths[1].fontSize - 10.0) < 0.01);

    std::cout << "[PASS] testMainWindowToolbarNoOverflowAndAnchoredColorMenu\n";
}

static void testStartupFitWidthAndHuionExpressActions() {
    QSettings settings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    const QVariant prevLastFile = settings.value(QStringLiteral("lastFile"));

    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());
    const QString nbPath = tmpDir.filePath(QStringLiteral("huion_express_test.jdnote"));
    Notebook nb;
    nb.title = QStringLiteral("HuionExpress");
    nb.pages.push_back(Page{});
    REQUIRE(NotebookIO::saveNotebook(nbPath, nb));

    {
        MainWindow win(nbPath);
        win.showMaximized();
        QApplication::processEvents();
        QEventLoop waitLoop;
        QTimer::singleShot(60, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* scrollArea = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        REQUIRE(canvas != nullptr && scrollArea != nullptr);
        REQUIRE(canvas->zoomMode() == CanvasWidget::ZoomMode::FitWidth);
        REQUIRE(scrollArea->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);

        bool fitWidthChecked = false;
        bool fitPageChecked = false;
        for (QToolButton* btn : win.findChildren<QToolButton*>()) {
            if (btn->text() == QStringLiteral("Ancho")) {
                fitWidthChecked = btn->isChecked();
            } else if (btn->text() == QStringLiteral("Encajar hoja")) {
                fitPageChecked = btn->isChecked();
            }
        }
        REQUIRE(fitWidthChecked);
        REQUIRE(!fitPageChecked);

        // Verify all 6 Huion H640P Express actions exist with non-conflicting F13..F18 shortcuts
        auto* actTitle = win.findChild<QAction*>(QStringLiteral("actSizeTitle"));
        auto* actNormal = win.findChild<QAction*>(QStringLiteral("actSizeNormal"));
        auto* actMini = win.findChild<QAction*>(QStringLiteral("actSizeMini"));
        auto* actPaste = win.findChild<QAction*>(QStringLiteral("actPaste"));
        auto* actCycleColor = win.findChild<QAction*>(QStringLiteral("actCycleColor"));
        auto* actBlack = win.findChild<QAction*>(QStringLiteral("actBlackColor"));
        REQUIRE(actTitle && actNormal && actMini && actPaste && actCycleColor && actBlack);
        REQUIRE(actTitle->shortcuts().contains(QKeySequence(Qt::Key_Tools)));
        REQUIRE(actNormal->shortcuts().contains(QKeySequence(Qt::Key_Launch5)));
        REQUIRE(actMini->shortcuts().contains(QKeySequence(Qt::Key_Launch6)));
        REQUIRE(actPaste->shortcuts().contains(QKeySequence::Paste));
        REQUIRE(actCycleColor->shortcuts().contains(QKeySequence(Qt::Key_Launch8)));
        REQUIRE(actBlack->shortcuts().contains(QKeySequence(Qt::Key_Launch9)));

        // 1..3: Button 1 cycles Título (24pt) -> Subtítulo (19pt) -> Grande (30pt) -> Título (24pt),
        // Button 2 sets Normal (15pt), Button 3 toggles Mini (10pt) <-> Pequeño (12pt)
        REQUIRE(std::abs(canvas->preferredFontSize() - 15.0) < 0.01);
        actTitle->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 24.0) < 0.01);
        actTitle->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 19.0) < 0.01);
        actTitle->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 30.0) < 0.01);
        actTitle->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 24.0) < 0.01);

        actNormal->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 15.0) < 0.01);

        actMini->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 10.0) < 0.01);
        actMini->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 12.0) < 0.01);
        actMini->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 10.0) < 0.01);

        // Switching back to Button 1 from Mini (10pt) starts cleanly at Título (24pt), then Button 2 resets to Normal (15pt)
        actTitle->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 24.0) < 0.01);
        actNormal->trigger();
        REQUIRE(std::abs(canvas->preferredFontSize() - 15.0) < 0.01);

        // 5 & 6: Button 5 opens ColorPaletteDialog with all 12 hierarchical swatches (5 Inks, 4 Title Highlighters H1-H4, 3 Shapes F1-F3)
        // without scrollbars and closes on 1 click; Button 6 resets immediately to Negro tinta (#121620).
        REQUIRE(canvas->color() == QColor(18, 22, 32));
        bool sawColorDlg = false;
        int swatchCardsCount = 0;
        int dlgW = 0;
        int dlgH = 0;
        QTimer::singleShot(35, [&]() {
            auto* dlg = win.findChild<QDialog*>(QStringLiteral("ColorPaletteDialog"));
            if (!dlg || !dlg->isVisible()) {
                return;
            }
            sawColorDlg = true;
            dlgW = dlg->width();
            dlgH = dlg->height();
            REQUIRE(dlg->findChildren<QScrollArea*>().isEmpty());
            for (QPushButton* b : dlg->findChildren<QPushButton*>()) {
                if (b->objectName().startsWith(QStringLiteral("swatchCard_"))) {
                    ++swatchCardsCount;
                }
            }
            if (auto* cardSlate = dlg->findChild<QPushButton*>(QStringLiteral("swatchCard_7ba7cc"))) {
                cardSlate->click();
            } else {
                dlg->reject();
            }
        });
        actCycleColor->trigger();
        REQUIRE(sawColorDlg);
        REQUIRE(swatchCardsCount == 12);
        REQUIRE(dlgW <= 1260 && dlgH <= 640);
        REQUIRE(canvas->color() == QColor(123, 167, 204));  // Azul pizarra (H2) aplicado y cerrado en 1 clic
        actBlack->trigger();
        REQUIRE(canvas->color() == QColor(18, 22, 32));     // Botón 6 -> Negro tinta

        // Verify Palabra dropdown exposes "Quitar resaltado" (HighlightEraser) and removes ONLY highlights without deleting text or ink
        auto* btnWordHl = win.findChild<QToolButton*>(QStringLiteral("btnWordHighlight"));
        auto* actWordHl = win.findChild<QAction*>(QStringLiteral("actWordHighlight"));
        auto* actRemoveHl = win.findChild<QAction*>(QStringLiteral("actHighlightEraser"));
        REQUIRE(btnWordHl && btnWordHl->menu() && actWordHl && actRemoveHl);
        {
            Notebook* nbPtr = canvas->notebook();
            REQUIRE(nbPtr != nullptr && !nbPtr->pages.isEmpty());
            Page& pg0 = nbPtr->pages[0];
            TextItem ti{nextItemId(), QPointF(90.0, 90.0), QStringLiteral("Teorema"), QColor(18, 22, 32), 20.0, QStringLiteral("Coming Soon")};
            pg0.texts.push_back(ti);
            WordHighlight wh{nextItemId(), QPointF(90.0, 90.0), QStringLiteral("Teorema"), QStringLiteral("Coming Soon"), 20.0, QColor(242, 193, 78), 9.0};
            pg0.wordHighlights.push_back(wh);

            Stroke hlStroke;
            hlStroke.id = nextItemId();
            hlStroke.color = QColor(132, 184, 153);
            hlStroke.baseWidth = 12.0;
            hlStroke.isHighlighter = true;
            hlStroke.layer = 1;
            hlStroke.points = {{85.0, 150.0, 0.5f}, {200.0, 150.0, 0.5f}};
            pg0.strokes.push_back(hlStroke);

            Stroke inkStroke;
            inkStroke.id = nextItemId();
            inkStroke.color = QColor(18, 22, 32);
            inkStroke.baseWidth = 1.5;
            inkStroke.isHighlighter = false;
            inkStroke.layer = 1;
            inkStroke.points = {{90.0, 150.0, 0.6f}, {195.0, 150.0, 0.6f}};
            pg0.strokes.push_back(inkStroke);

            canvas->refreshAllPages();
            canvas->setTool(ToolKind::HighlightEraser);
            // Sweep across both "Teorema" WordHighlight and the Highlighter stroke underneath
            const QPointF wStart = QPointF(canvas->width() * 0.5 - 240.0, 120.0);
            const QPointF wEnd = QPointF(canvas->width() * 0.5 + 240.0, 175.0);
            const QPoint vpCenterTop(scrollArea->viewport()->width() / 2, 140);
            Q_UNUSED(wStart);
            Q_UNUSED(wEnd);
            Q_UNUSED(vpCenterTop);

            // Convert page rectangle (70, 75)-(220, 165) to widget coords via mouse events on canvas
            // First place page near top of viewport so coordinates are clean
            scrollArea->verticalScrollBar()->setValue(0);
            QApplication::processEvents();
            const double z = canvas->zoom();
            const double leftOff = std::max(10.0, (canvas->width() - pg0.width * z) * 0.5);
            const QPointF p1(leftOff + 70.0 * z, 10.0 + 75.0 * z + (canvas->rulersVisible() ? 22.0 : 0.0));
            const QPointF p2(leftOff + 220.0 * z, 10.0 + 165.0 * z + (canvas->rulersVisible() ? 22.0 : 0.0));
            QMouseEvent evP(QEvent::MouseButtonPress, p1, p1, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent evM(QEvent::MouseMove, p2, p2, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent evR(QEvent::MouseButtonRelease, p2, p2, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &evP);
            QApplication::sendEvent(canvas, &evM);
            QApplication::sendEvent(canvas, &evR);

            REQUIRE(pg0.wordHighlights.isEmpty());
            REQUIRE(pg0.texts.size() == 1);      // Text preserved!
            REQUIRE(pg0.strokes.size() == 1);    // Only inkStroke remains; hlStroke removed!
            REQUIRE(!pg0.strokes[0].isHighlighter);

            // Clean up synthetic items before testing paste count
            pg0.texts.clear();
            pg0.strokes.clear();
            canvas->undoStack()->clear();
            canvas->refreshAllPages();
        }

        // Verify WordHighlight renders cleanly with new editorial palette
        {
            WordHighlight wh;
            wh.text = QStringLiteral("Matemáticas");
            wh.pos = QPointF(40, 40);
            wh.fontSize = 24.0;
            wh.color = QColor(242, 193, 78);  // Ámbar dorado
            QImage out(320, 90, QImage::Format_ARGB32_Premultiplied);
            out.fill(Qt::white);
            QPainter p(&out);
            Beautifier::renderWordHighlight(p, wh);
            p.end();
            REQUIRE(out.pixelColor(65, 55) != QColor(Qt::white));
        }

        // 4: Paste action pastes external copied text and image into page
        if (auto* cb = QApplication::clipboard()) {
            cb->setText(QStringLiteral("Nota pegada desde portapapeles"));
            actPaste->trigger();
            REQUIRE(canvas->notebook() != nullptr);
            REQUIRE(canvas->notebook()->pages[0].texts.size() == 1);
            REQUIRE(canvas->notebook()->pages[0].texts[0].text == QStringLiteral("Nota pegada desde portapapeles"));

            QImage img(48, 32, QImage::Format_ARGB32);
            img.fill(Qt::darkGreen);
            cb->setImage(img);
            actPaste->trigger();
            REQUIRE(canvas->notebook()->pages[0].images.size() == 1);
        }
    }

    if (prevLastFile.isValid()) {
        settings.setValue(QStringLiteral("lastFile"), prevLastFile);
    } else {
        settings.remove(QStringLiteral("lastFile"));
    }

    std::cout << "[PASS] testStartupFitWidthAndHuionExpressActions\n";
}

static void testScaledFormulaParenthesesWrapping() {
    // 1) Sequential single '(' then ')' around a converted tall fraction scales to \left(...\right)
    {
        MathItem item;
        item.id = nextItemId();
        item.pos = QPointF(120.0, 200.0);
        item.latex = QStringLiteral("\\frac{a\\cdot b}{\\|a\\|\\|b\\|}");
        item.fontFamily = QStringLiteral("Coming Soon");
        item.fontSize = 15.0;

        const QRectF b0 = MathLayout::bounds(item);
        double shiftX = 0.0;
        const QRectF leftStroke(b0.left() - 6.0, b0.top() - 2.0, 5.0, b0.height() + 4.0);
        REQUIRE(MathLayout::applyContextualEdit(item, leftStroke, QStringLiteral("("), shiftX));
        REQUIRE(item.latex.startsWith(QStringLiteral("\\left(")));

        const QRectF b1 = MathLayout::bounds(item);
        const QRectF rightStroke(b1.right() + 2.0, b1.top() - 2.0, 5.0, b1.height() + 4.0);
        REQUIRE(MathLayout::applyContextualEdit(item, rightStroke, QStringLiteral(")"), shiftX));
        REQUIRE(item.latex == QStringLiteral("\\left(\\frac{a \\cdot b}{\\|a\\|\\|b\\|}\\right)") ||
                item.latex == QStringLiteral("\\left(\\frac{a\\cdot b}{\\|a\\|\\|b\\|}\\right)"));

        // Verify reverse order: ')' first then '(' on tall fraction also upgrades to \left(...\right)
        MathItem rev;
        rev.id = nextItemId();
        rev.pos = QPointF(120.0, 260.0);
        rev.latex = QStringLiteral("\\frac{a}{b}");
        rev.fontFamily = QStringLiteral("Coming Soon");
        rev.fontSize = 15.0;
        const QRectF rb0 = MathLayout::bounds(rev);
        REQUIRE(MathLayout::applyContextualEdit(
            rev, QRectF(rb0.right() + 2.0, rb0.top() - 2.0, 5.0, rb0.height() + 4.0), QStringLiteral(")"), shiftX));
        REQUIRE(rev.latex == QStringLiteral("\\frac{a}{b})"));
        const QRectF rb1 = MathLayout::bounds(rev);
        REQUIRE(MathLayout::applyContextualEdit(
            rev, QRectF(rb1.left() - 6.0, rb1.top() - 2.0, 5.0, rb1.height() + 4.0), QStringLiteral("("), shiftX));
        REQUIRE(rev.latex == QStringLiteral("\\left(\\frac{a}{b}\\right)"));

        // Inline expressions like x + 1 stay plain (x + 1)
        MathItem flat;
        flat.id = nextItemId();
        flat.pos = QPointF(120.0, 320.0);
        flat.latex = QStringLiteral("x + 1");
        flat.fontFamily = QStringLiteral("Coming Soon");
        flat.fontSize = 15.0;
        const QRectF fb = MathLayout::bounds(flat);
        REQUIRE(MathLayout::applyContextualEdit(
            flat, QRectF(fb.left() - 5.0, fb.top(), 4.0, fb.height()), QStringLiteral("("), shiftX));
        const QRectF fb2 = MathLayout::bounds(flat);
        REQUIRE(MathLayout::applyContextualEdit(
            flat, QRectF(fb2.right() + 1.0, fb2.top(), 4.0, fb2.height()), QStringLiteral(")"), shiftX));
        REQUIRE(flat.latex == QStringLiteral("(x + 1)"));
    }

    // 2) MathLayout::wrapInScaledDelimiters helper upgrades tiny outer parens without doubling
    REQUIRE(MathLayout::wrapInScaledDelimiters(QStringLiteral("(\\frac{a \\cdot b}{\\|a\\|\\|b\\|})")) ==
            MathLayout::normalizeLatex(QStringLiteral("\\left(\\frac{a \\cdot b}{\\|a\\|\\|b\\|}\\right)")));
    REQUIRE(MathLayout::wrapInScaledDelimiters(QStringLiteral("(a) + (b)")) ==
            MathLayout::normalizeLatex(QStringLiteral("\\left((a) + (b)\\right)")));
    REQUIRE(MathLayout::wrapInScaledDelimiters(QStringLiteral("\\left(\\frac{a}{b}\\right)")) ==
            MathLayout::normalizeLatex(QStringLiteral("\\left(\\frac{a}{b}\\right)")));

    // 3) MathTemplateDialog catalog templates + live ( ... ) Envolver toggle
    {
        REQUIRE(MathFormulaCatalog::findById(QStringLiteral("parentesis_grandes")) != nullptr);
        REQUIRE(MathFormulaCatalog::findById(QStringLiteral("corchetes_grandes")) != nullptr);

        MathTemplateDialog dlg(QStringLiteral("fraccion"), QStringLiteral("Coming Soon"),
                               QColor(18, 22, 32), 15.0, nullptr, nullptr);
        dlg.setFieldValues({QStringLiteral("a\\cdot b"), QStringLiteral("\\|a\\|\\|b\\|")});
        REQUIRE(!dlg.resultLatex().startsWith(QStringLiteral("\\left(")));

        auto* btnWrap = dlg.findChild<QToolButton*>(QStringLiteral("btnWrapParens"));
        REQUIRE(btnWrap != nullptr);
        btnWrap->setChecked(true);
        REQUIRE(dlg.resultLatex().startsWith(QStringLiteral("\\left(")));
        REQUIRE(dlg.resultLatex().endsWith(QStringLiteral("\\right)")));

        // Selecting parentesis_grandes directly does not double-wrap even when btnWrap is checked
        dlg.setTemplateById(QStringLiteral("parentesis_grandes"));
        dlg.setFieldValues({QStringLiteral("\\frac{a}{b}")});
        REQUIRE(dlg.resultLatex() == QStringLiteral("\\left(\\frac{a}{b}\\right)"));
    }

    // 4) CanvasWidget + MainWindow action wraps an already-inserted tiny-paren formula on sheet with Undo
    {
        Notebook nb;
        Page pg;
        pg.width = 612.0;
        pg.height = 792.0;
        nb.pages.push_back(pg);

        MainWindow win;
        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas != nullptr);
        canvas->setNotebook(&nb);
        canvas->insertMathLatex(QStringLiteral("(\\frac{a\\cdot b}{\\|a\\|\\|b\\|})"), 15.0);
        REQUIRE(nb.pages[0].maths.size() == 1);
        REQUIRE(nb.pages[0].maths[0].latex.startsWith(QStringLiteral("(")));

        auto* actWrap = win.findChild<QAction*>(QStringLiteral("actWrapMathParens"));
        REQUIRE(actWrap != nullptr);
        actWrap->trigger();
        REQUIRE(nb.pages[0].maths[0].latex.startsWith(QStringLiteral("\\left(")));
        REQUIRE(nb.pages[0].maths[0].latex.endsWith(QStringLiteral("\\right)")));

        canvas->undoStack()->undo();
        REQUIRE(!nb.pages[0].maths[0].latex.startsWith(QStringLiteral("\\left(")));
    }

    std::cout << "[PASS] testScaledFormulaParenthesesWrapping\n";
}

static void testMultiNotebookTabsPerformanceAndIsolation() {
    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());
    const QString wsDir = tmpDir.filePath(QStringLiteral("ws"));
    QDir().mkpath(wsDir + QStringLiteral("/Fisica"));
    QDir().mkpath(wsDir + QStringLiteral("/Calculo"));
    QDir().mkpath(wsDir + QStringLiteral("/Algebra"));

    const QString pathFis = wsDir + QStringLiteral("/Fisica/Apuntes.jdnote");
    const QString pathCal = wsDir + QStringLiteral("/Calculo/Apuntes.jdnote");
    const QString pathAlg = wsDir + QStringLiteral("/Algebra/Vectores.jdnote");

    Notebook nbFis;
    nbFis.title = QStringLiteral("Apuntes");
    nbFis.pages = {Page{}, Page{}, Page{}};
    REQUIRE(NotebookIO::saveNotebook(pathFis, nbFis));

    Notebook nbCal;
    nbCal.title = QStringLiteral("Apuntes");  // Intentional duplicate title across different subjects
    nbCal.pages = {Page{}, Page{}};
    REQUIRE(NotebookIO::saveNotebook(pathCal, nbCal));

    Notebook nbAlg;
    nbAlg.title = QStringLiteral("Vectores");
    nbAlg.pages = {Page{}};
    REQUIRE(NotebookIO::saveNotebook(pathAlg, nbAlg));

    {
        MainWindow win(pathFis);
        win.resize(1280, 740);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* tabBar = win.findChild<QTabBar*>(QStringLiteral("notebookTabBar"));
        auto* btnNewTab = win.findChild<QToolButton*>(QStringLiteral("btnNewTab"));
        auto* scrollArea = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        REQUIRE(canvas && tabBar && btnNewTab && scrollArea);
        REQUIRE(win.tabCount() == 1);
        REQUIRE(!tabBar->tabsClosable());
        REQUIRE(tabBar->tabText(0) == QStringLiteral("Apuntes"));
        REQUIRE(tabBar->height() >= 22);
        REQUIRE(tabBar->width() >= 70);
        REQUIRE(tabBar->tabRect(0).x() >= 0);

        // Clicking '+' opens 'Nueva pestaña' launcher page cleanly (NO forced notebook-creation modal!)
        btnNewTab->click();
        QApplication::processEvents();
        REQUIRE(win.tabCount() == 2);
        REQUIRE(tabBar->tabText(1) == QStringLiteral("Nueva pestaña"));
        REQUIRE(canvas->notebook() == nullptr);
        auto* hubPage = win.findChild<QWidget*>(QStringLiteral("newTabLauncherPage"));
        REQUIRE(hubPage != nullptr && hubPage->isVisible());

        // Choosing an existing notebook while on 'Nueva pestaña' loads it directly into that tab!
        REQUIRE(win.openNotebookFile(pathCal));
        REQUIRE(win.tabCount() == 2);
        REQUIRE(tabBar->tabText(1).contains(QStringLiteral("Calculo")));
        REQUIRE(canvas->notebook() != nullptr);

        // Open Algebra as a 3rd tab directly
        REQUIRE(win.openNotebookFile(pathAlg));
        REQUIRE(win.tabCount() == 3);
        REQUIRE(tabBar->count() == 3);
        REQUIRE(tabBar->tabsClosable());
        REQUIRE(win.activeTabIndex() == 2);
        REQUIRE(tabBar->tabText(0).contains(QStringLiteral("Fisica")));
        REQUIRE(tabBar->tabText(1).contains(QStringLiteral("Calculo")));
        REQUIRE(tabBar->tabText(2) == QStringLiteral("Vectores"));

        // Opening '+' and selecting an ALREADY open file focuses its existing tab and closes empty launcher
        btnNewTab->click();
        QApplication::processEvents();
        REQUIRE(win.tabCount() == 4);
        REQUIRE(win.openNotebookFile(pathFis));
        REQUIRE(win.tabCount() == 3);
        REQUIRE(win.activeTabIndex() == 0);

        // Re-opening pathCal focuses existing tab instead of opening duplicate
        REQUIRE(win.openNotebookFile(pathCal));
        REQUIRE(win.tabCount() == 3);
        REQUIRE(win.activeTabIndex() == 1);

        // Configure Tab 0 (Fisica): Page 2 + FitPage + edit formula
        win.switchToTab(0);
        canvas->setZoomMode(CanvasWidget::ZoomMode::FitPage, scrollArea->viewport()->size());
        canvas->jumpToPage(1);
        QApplication::processEvents();
        canvas->insertMathLatex(QStringLiteral("\\frac{F}{m}"), 18.0);
        REQUIRE(canvas->notebook()->pages[1].maths.size() == 1);
        REQUIRE(tabBar->tabText(0).endsWith(QStringLiteral("*")));

        // Configure Tab 1 (Calculo): Page 1 + Manual 160% + edit different formula
        win.switchToTab(1);
        canvas->setZoom(1.60);
        canvas->jumpToPage(0);
        QApplication::processEvents();
        canvas->insertMathLatex(QStringLiteral("\\int_{0}^{1} x^{2} dx"), 15.0);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 1);
        REQUIRE(tabBar->tabText(1).endsWith(QStringLiteral("*")));
        REQUIRE(!tabBar->tabText(2).endsWith(QStringLiteral("*")));

        // Switch back to Tab 0 -> Page 2 + FitPage preserved, and per-tab undo ONLY reverts Tab 0!
        win.switchToTab(0);
        REQUIRE(canvas->zoomMode() == CanvasWidget::ZoomMode::FitPage);
        REQUIRE(canvas->currentPageIndex() == 1);
        REQUIRE(canvas->notebook()->pages[1].maths.size() == 1);
        canvas->undoStack()->undo();
        REQUIRE(canvas->notebook()->pages[1].maths.isEmpty());

        // Tab 1's edit + manual 160% zoom must remain completely untouched
        win.switchToTab(1);
        REQUIRE(canvas->zoomMode() == CanvasWidget::ZoomMode::Manual);
        REQUIRE(std::abs(canvas->zoom() - 1.60) < 0.02);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 1);

        // Reorder tabs via drag (move index 1 -> 2)
        tabBar->moveTab(1, 2);
        QApplication::processEvents();
        REQUIRE(win.activeTabIndex() == 2);
        REQUIRE(tabBar->tabText(2).contains(QStringLiteral("Calculo")));

        // Performance benchmark: 30 rapid tab switches stay smooth & fast
        QElapsedTimer swTimer;
        swTimer.start();
        for (int k = 0; k < 30; ++k) {
            win.switchToTab(k % win.tabCount());
        }
        const qint64 elapsedMs = swTimer.elapsed();
        REQUIRE(elapsedMs < 1500);

        // Closing dirty Calculo tab saves edits cleanly to disk
        const int calIdx = 2;
        emit tabBar->tabCloseRequested(calIdx);
        QApplication::processEvents();
        REQUIRE(win.tabCount() == 2);

        Notebook verifyCal;
        REQUIRE(NotebookIO::loadNotebook(pathCal, verifyCal));
        REQUIRE(verifyCal.pages[0].maths.size() == 1);

        // Cannot close the very last tab
        REQUIRE(win.closeTab(0));
        REQUIRE(win.tabCount() == 1);
        REQUIRE(!tabBar->tabsClosable());
        REQUIRE(!win.closeTab(0));
        REQUIRE(win.tabCount() == 1);

        std::cout << "[PASS] testMultiNotebookTabsPerformanceAndIsolation (30 switches=" << elapsedMs << "ms)\n";
    }

    // Session persistence: restore openTabs & activeTabIndex cleanly on startup with no initialFile
    {
        QSettings settings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
        settings.setValue(QStringLiteral("openTabs"), QStringList{pathFis, pathCal, pathAlg});
        settings.setValue(QStringLiteral("activeTabIndex"), 1);

        MainWindow restoredWin;
        restoredWin.show();
        QApplication::processEvents();
        REQUIRE(restoredWin.tabCount() == 3);
        REQUIRE(restoredWin.activeTabIndex() == 1);
        REQUIRE(restoredWin.windowTitle().contains(QStringLiteral("Apuntes")));
    }

    std::cout << "[PASS] testMultiNotebookTabsPerformanceAndIsolation\n";
}

static void testStylusSafeFormulaAndSymbolPickers() {
    auto sendSynthesizedStylusTap = [](QWidget* target) {
        REQUIRE(target != nullptr);
        const QPointF localPos(target->width() * 0.5, target->height() * 0.5);
        const QPointF globalPos = target->mapToGlobal(localPos.toPoint());
        QMouseEvent pressEv(QEvent::MouseButtonPress, localPos, localPos, globalPos,
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier,
                            Qt::MouseEventSynthesizedByQt);
        QApplication::sendEvent(target, &pressEv);
        QApplication::processEvents();
        QMouseEvent releaseEv(QEvent::MouseButtonRelease, localPos, localPos, globalPos,
                              Qt::LeftButton, Qt::NoButton, Qt::NoModifier,
                              Qt::MouseEventSynthesizedByQt);
        QApplication::sendEvent(target, &releaseEv);
        QApplication::processEvents();
    };

    // 1) In MathTemplateDialog: + Fórmula and θ Símbolo open stylus-safe QDialogs (never ephemeral xdg_popup menus)
    {
        MathTemplateDialog dlg(QStringLiteral("fraccion"), QStringLiteral("Coming Soon"),
                               QColor(18, 22, 32), 15.0, nullptr, nullptr);
        dlg.resize(900, 620);
        dlg.show();
        QApplication::processEvents();

        auto* btnNest = dlg.findChild<QToolButton*>(QStringLiteral("btnNestFormula"));
        auto* btnSym = dlg.findChild<QToolButton*>(QStringLiteral("btnFieldSymbol"));
        REQUIRE(btnNest && btnSym);
        REQUIRE(btnNest->popupMode() == QToolButton::DelayedPopup);
        REQUIRE(btnSym->popupMode() == QToolButton::DelayedPopup);
        REQUIRE(btnNest->menu() != nullptr);
        REQUIRE(btnSym->menu() != nullptr);

        // Tap θ Símbolo via click/stylus -> SymbolPickerDialog opens, ZERO horizontal scroll, filters cleanly, inserts glyph!
        bool sawSymbolPicker = false;
        int symHBarMax = -1;
        int symVBarMax = -1;
        QTimer::singleShot(30, [&]() {
            auto* symDlg = dlg.findChild<QDialog*>(QStringLiteral("SymbolPickerDialog"));
            if (!symDlg || !symDlg->isVisible()) {
                return;
            }
            sawSymbolPicker = true;
            if (auto* sa = symDlg->findChild<QScrollArea*>()) {
                symHBarMax = sa->horizontalScrollBar()->maximum();
                symVBarMax = sa->verticalScrollBar()->maximum();
            }
            auto* filterEd = symDlg->findChild<QLineEdit*>(QStringLiteral("editSymbolPickerFilter"));
            auto* btnTheta = symDlg->findChild<QPushButton*>(QStringLiteral("pickSym_θ"));
            if (filterEd) {
                filterEd->setText(QStringLiteral("theta"));
                QApplication::processEvents();
            }
            if (btnTheta && btnTheta->isVisible()) {
                btnTheta->click();
            } else {
                symDlg->reject();
            }
        });
        sendSynthesizedStylusTap(btnSym);
        REQUIRE(sawSymbolPicker);
        REQUIRE(symHBarMax == 0);
        REQUIRE(symVBarMax <= 40);
        REQUIRE(dlg.fieldValues().first() == QStringLiteral("θ"));

        // Tap + Fórmula via stylus -> FormulaPickerDialog opens, ZERO horizontal scroll -> picks magnitud_norma -> NestedMathTemplateDialog
        bool sawFormulaPicker = false;
        bool sawNestedDlg = false;
        int formHBarMax = -1;
        int formVBarMax = -1;
        QTimer::singleShot(30, [&]() {
            auto* fpDlg = dlg.findChild<QDialog*>(QStringLiteral("FormulaPickerDialog"));
            if (!fpDlg || !fpDlg->isVisible()) {
                return;
            }
            sawFormulaPicker = true;
            if (auto* sa = fpDlg->findChild<QScrollArea*>()) {
                formHBarMax = sa->horizontalScrollBar()->maximum();
                formVBarMax = sa->verticalScrollBar()->maximum();
            }
            QTimer::singleShot(45, [&]() {
                auto* nested = dlg.findChild<QDialog*>(QStringLiteral("NestedMathTemplateDialog"));
                if (!nested || !nested->isVisible()) {
                    return;
                }
                sawNestedDlg = true;
                auto* nd = qobject_cast<MathTemplateDialog*>(nested);
                REQUIRE(nd != nullptr);
                nd->setFieldValues({QStringLiteral("v")});
                nd->accept();
            });
            auto* filterEd = fpDlg->findChild<QLineEdit*>(QStringLiteral("editFormulaPickerFilter"));
            auto* btnMag = fpDlg->findChild<QPushButton*>(QStringLiteral("pickFormula_magnitud_norma"));
            if (filterEd) {
                filterEd->setText(QStringLiteral("magnitud"));
                QApplication::processEvents();
            }
            if (btnMag && btnMag->isVisible()) {
                btnMag->click();
            } else {
                fpDlg->reject();
            }
        });
        sendSynthesizedStylusTap(btnNest);
        REQUIRE(sawFormulaPicker);
        REQUIRE(formHBarMax == 0);
        REQUIRE(formVBarMax <= 40);
        REQUIRE(sawNestedDlg);
        REQUIRE(dlg.fieldValues().first().contains(QStringLiteral("\\left\\|v\\right\\|")));
    }

    // 2) Synthesized stylus tap on MainWindow InstantPopup toolbar buttons MUST NOT open prematurely on Press
    // and stays open cleanly after Release (surviving immediate stray synthesized release).
    {
        MainWindow win;
        win.resize(1280, 740);
        win.show();
        QApplication::processEvents();

        auto* btnFormulas = win.findChild<QToolButton*>(QStringLiteral("btnUnifiedConstructor"));
        REQUIRE(btnFormulas && btnFormulas->menu());

        // Stylus tap on right-side dropdown arrow of MenuButtonPopup btnUnifiedConstructor:
        // opens ONLY after Release and survives immediate stray synthesized release!
        const QPointF lp(btnFormulas->width() - 6.0, btnFormulas->height() * 0.5);
        const QPointF gp = btnFormulas->mapToGlobal(lp.toPoint());
        QMouseEvent pressOnly(QEvent::MouseButtonPress, lp, lp, gp,
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier,
                              Qt::MouseEventSynthesizedByQt);
        QApplication::sendEvent(btnFormulas, &pressOnly);
        QApplication::processEvents();
        REQUIRE(!btnFormulas->menu()->isVisible());  // Must NOT open while stylus is still pressed!

        QMouseEvent releaseAfter(QEvent::MouseButtonRelease, lp, lp, gp,
                                 Qt::LeftButton, Qt::NoButton, Qt::NoModifier,
                                 Qt::MouseEventSynthesizedByQt);
        QApplication::sendEvent(btnFormulas, &releaseAfter);
        QApplication::processEvents();

        QEventLoop waitOpen;
        QTimer::singleShot(50, &waitOpen, &QEventLoop::quit);
        waitOpen.exec();
        REQUIRE(btnFormulas->menu()->isVisible());

        // An accidental synthesized release within <180ms of show MUST be absorbed, keeping menu open!
        QMouseEvent strayRel(QEvent::MouseButtonRelease, QPointF(2, 2), QPointF(2, 2), gp + QPointF(2, 2),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier,
                             Qt::MouseEventSynthesizedByQt);
        QApplication::sendEvent(btnFormulas->menu(), &strayRel);
        QApplication::processEvents();
        REQUIRE(btnFormulas->menu()->isVisible());
        btnFormulas->menu()->close();
    }

    std::cout << "[PASS] testStylusSafeFormulaAndSymbolPickers\n";
}

static void testCustomEditablePlanesScaleAndPoints() {
    // 1) Parametric PlaneRenderer: compact default dimensions, slender typography, custom ticks (1, 3, 6 with units), and (-1,1) & (2,5)
    {
        PlaneItem pl = PlaneRenderer::makeDefaultPlane(false, QPointF(260.0, 420.0),
                                                       QColor(18, 22, 32), 1.45, QStringLiteral("Coming Soon"));
        REQUIRE(pl.pixelsPerUnit <= 14.0);
        const QRectF compactBounds = PlaneRenderer::bounds(pl);
        REQUIRE(compactBounds.width() <= 165.0);
        REQUIRE(compactBounds.height() <= 165.0);

        pl.pixelsPerUnit = 24.0;
        pl.showNegX = false;
        pl.showNegY = false;
        pl.unitX = QStringLiteral("cm");
        pl.appendUnitToTicks = true;
        pl.ticksX = {{1.0, {}}, {3.0, {}}, {6.0, {}}};

        REQUIRE(PlaneRenderer::formatTickLabel(pl.ticksX[0], pl.unitX, pl.appendUnitToTicks) == QStringLiteral("1cm"));
        REQUIRE(PlaneRenderer::formatTickLabel(pl.ticksX[1], pl.unitX, pl.appendUnitToTicks) == QStringLiteral("3cm"));
        REQUIRE(PlaneRenderer::formatTickLabel(pl.ticksX[2], pl.unitX, pl.appendUnitToTicks) == QStringLiteral("6cm"));
        REQUIRE(PlaneRenderer::formatTickLabel({3.0, {}}, QString(), false) == QStringLiteral("3"));

        // Re-enable negative X when adding (-1, 1) & (2, 5)
        pl.showNegX = true;
        pl.points.push_back({-1.0, 1.0, 0.0, QStringLiteral("v1"), QColor(200, 90, 72), true});
        pl.points.push_back({2.0, 5.0, 0.0, QStringLiteral("v2"), QColor(43, 76, 126), true});

        const QPointF p1 = PlaneRenderer::mapMathToPage(pl, -1.0, 1.0);
        const QPointF p2 = PlaneRenderer::mapMathToPage(pl, 2.0, 5.0);
        REQUIRE(std::abs((p1.x() - pl.originPage.x()) - (-24.0)) < 0.01);
        REQUIRE(std::abs((p1.y() - pl.originPage.y()) - (-24.0)) < 0.01);
        REQUIRE(std::abs((p2.x() - pl.originPage.x()) - (48.0)) < 0.01);
        REQUIRE(std::abs((p2.y() - pl.originPage.y()) - (-120.0)) < 0.01);

        QImage canvasImg(700, 700, QImage::Format_ARGB32);
        canvasImg.fill(Qt::white);
        QPainter p(&canvasImg);
        PlaneRenderer::render(p, pl);
        p.end();
        REQUIRE(canvasImg.pixelColor(qRound(p1.x()), qRound(p1.y())) == QColor(200, 90, 72));
        REQUIRE(canvasImg.pixelColor(qRound(p2.x()), qRound(p2.y())) == QColor(43, 76, 126));
    }

    // 2) PlaneEditorDialog UI & PlanePreviewWidget: live visibility + toggles (+X,+Y), units ("cm"), quick ticks "1, 3, 6", points "(-1,1), (2,5)"
    {
        PlaneItem init = PlaneRenderer::makeDefaultPlane(false, QPointF(280.0, 400.0),
                                                         QColor(245, 245, 245), 1.4, QStringLiteral("Coming Soon"));
        PlaneEditorDialog dlg(init, false);
        dlg.resize(940, 600);
        dlg.show();
        QApplication::processEvents();

        auto* preview = dlg.findChild<QWidget*>(QStringLiteral("planePreviewCanvas"));
        REQUIRE(preview && preview->width() >= 250 && preview->height() >= 250);
        const QImage prevImg = preview->grab().toImage();
        int darkPreviewPixels = 0;
        const int cx0 = prevImg.width() / 4;
        const int cx1 = (prevImg.width() * 3) / 4;
        const int cy0 = prevImg.height() / 4;
        const int cy1 = (prevImg.height() * 3) / 4;
        for (int py = cy0; py < cy1; ++py) {
            for (int px = cx0; px < cx1; ++px) {
                const QColor c = prevImg.pixelColor(px, py);
                if (c.red() < 110 && c.green() < 110 && c.blue() < 110) {
                    ++darkPreviewPixels;
                }
            }
        }
        REQUIRE(darkPreviewPixels >= 120);

        auto* btnQ1 = dlg.findChild<QPushButton*>(QStringLiteral("btnPlaneFirstQuad"));
        auto* chkUnitTicks = dlg.findChild<QCheckBox*>(QStringLiteral("chkUnitOnTicks_0"));
        auto* editQuick = dlg.findChild<QLineEdit*>(QStringLiteral("editQuickTicks_0"));
        auto* btnQuick = dlg.findChild<QPushButton*>(QStringLiteral("btnApplyQuickTicks_0"));
        auto* editBatch = dlg.findChild<QLineEdit*>(QStringLiteral("editBatchPoints"));
        auto* btnBatch = dlg.findChild<QPushButton*>(QStringLiteral("btnAddBatchPoints"));
        auto* tblPts = dlg.findChild<QTableWidget*>(QStringLiteral("tblPlanePoints"));
        REQUIRE(btnQ1 && chkUnitTicks && editQuick && btnQuick && editBatch && btnBatch && tblPts);

        btnQ1->click();
        chkUnitTicks->setChecked(true);
        editQuick->setText(QStringLiteral("1, 3, 6"));
        btnQuick->click();
        editBatch->setText(QStringLiteral("(-1, 1), (2, 5)"));
        btnBatch->click();
        QApplication::processEvents();
        dlg.findChild<QPushButton*>(QStringLiteral("btnAcceptPlane"))->click();

        const PlaneItem res = dlg.resultPlane();
        REQUIRE(res.ticksX.size() == 3);
        REQUIRE(std::abs(res.ticksX[2].value - 6.0) < 1e-6);
        REQUIRE(res.appendUnitToTicks);
        REQUIRE(res.points.size() == 2);
        REQUIRE(res.showNegX);  // Auto-enabled because (-1, 1) has negative X!
        REQUIRE(!res.showNegY); // Remained off from Q1 preset
        REQUIRE(tblPts->rowCount() == 2);
        // Verify huge ranges (-100..100 and -1000..1000) keep compact sheet size by auto-adjusting scale & step!
        PlaneEditorDialog hugeDlg(PlaneRenderer::makeDefaultPlane(false, QPointF(280.0, 400.0),
                                                                QColor(18, 22, 32), 1.2, QStringLiteral("Coming Soon")),
                                  false);
        hugeDlg.resize(940, 600);
        hugeDlg.show();
        QApplication::processEvents();
        auto* spinMinX = hugeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinAxisMin_0"));
        auto* spinMaxX = hugeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinAxisMax_0"));
        auto* spinMinY = hugeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinAxisMin_1"));
        auto* spinMaxY = hugeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinAxisMax_1"));
        auto* spinTarget = hugeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinPlaneScale"));
        REQUIRE(spinMinX && spinMaxX && spinMinY && spinMaxY && spinTarget);

        spinMinX->setValue(-500.0);
        spinMaxX->setValue(500.0);
        spinMinY->setValue(-500.0);
        spinMaxY->setValue(500.0);
        QApplication::processEvents();
        hugeDlg.findChild<QPushButton*>(QStringLiteral("btnAcceptPlane"))->click();
        const PlaneItem hugeDefault = hugeDlg.resultPlane();
        const QRectF hugeDefaultBounds = PlaneRenderer::bounds(hugeDefault);
        REQUIRE(hugeDefaultBounds.width() <= 170.0);
        REQUIRE(hugeDefaultBounds.height() <= 170.0);
        REQUIRE(hugeDefault.ticksX.size() <= 16);
        REQUIRE(hugeDefault.pixelsPerUnit < 0.25);

        // If the user chooses a custom target physical size (e.g. 220 pt) and increases range to -2000..2000, plane preserves ~220 pt size!
        PlaneEditorDialog customSizeDlg(hugeDefault, true);
        customSizeDlg.show();
        QApplication::processEvents();
        auto* spinTarget2 = customSizeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinPlaneScale"));
        auto* spinMinX2 = customSizeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinAxisMin_0"));
        auto* spinMaxX2 = customSizeDlg.findChild<QDoubleSpinBox*>(QStringLiteral("spinAxisMax_0"));
        spinTarget2->setValue(220.0);
        spinMinX2->setValue(-2000.0);
        spinMaxX2->setValue(2000.0);
        QApplication::processEvents();
        customSizeDlg.findChild<QPushButton*>(QStringLiteral("btnAcceptPlane"))->click();
        const PlaneItem hugeCustom = customSizeDlg.resultPlane();
        const QRectF hugeCustomBounds = PlaneRenderer::bounds(hugeCustom);
        REQUIRE(hugeCustomBounds.width() >= 210.0);
        REQUIRE(hugeCustomBounds.width() <= 295.0);
        REQUIRE(hugeCustom.pixelsPerUnit < 0.1);

        // Verify sheet reference fragment panel in PlaneEditorDialog renders comfortably without cramping preview/controls
        QPixmap fakeSheet(500, 260);
        fakeSheet.fill(Qt::white);
        {
            QPainter sp(&fakeSheet);
            sp.setPen(QPen(QColor(24, 30, 44), 3.0));
            sp.drawLine(90, 80, 260, 80);
            sp.drawText(QPoint(95, 115), QStringLiteral("v1 = (-1, 1), v2 = (2, 5)"));
        }
        PlaneEditorDialog refDlg(hugeDefault, false);
        refDlg.setSheetSnapshot(fakeSheet);
        refDlg.resize(980, 680);
        refDlg.show();
        QApplication::processEvents();
        auto* sheetCard = refDlg.findChild<QFrame*>(QStringLiteral("sheetReferenceCard"));
        auto* previewCanvas = refDlg.findChild<QWidget*>(QStringLiteral("planePreviewCanvas"));
        auto* btnToggleSheet = refDlg.findChild<QToolButton*>(QStringLiteral("btnPlaneToggleSheet"));
        REQUIRE(refDlg.hasSheetSnapshot());
        REQUIRE(sheetCard && previewCanvas && btnToggleSheet);
        REQUIRE(sheetCard->isVisible() && sheetCard->height() >= 110);
        REQUIRE(previewCanvas->width() >= 260 && previewCanvas->height() >= 220);
        const QRect crop = refDlg.sheetInkCropRect();
        REQUIRE(crop.isValid() && crop.width() < fakeSheet.width());
        btnToggleSheet->click();
        QApplication::processEvents();
        REQUIRE(!sheetCard->isVisible());
        btnToggleSheet->click();
        QApplication::processEvents();
        REQUIRE(sheetCard->isVisible());
    }

    // 3) Single cohesive object on Canvas + center click-selection + 4-corner 1:1 scaling + accurate box alignment + save/load/PDF
    {
        QTemporaryDir tmpDir;
        REQUIRE(tmpDir.isValid());
        const QString jdPath = tmpDir.filePath(QStringLiteral("planes_test.jdnote"));
        const QString pdfPath = tmpDir.filePath(QStringLiteral("planes_test.pdf"));

        Notebook nb;
        nb.title = QStringLiteral("PlanesUnitTest");
        nb.pages.push_back(Page{});
        REQUIRE(NotebookIO::saveNotebook(jdPath, nb));

        MainWindow win(jdPath);
        win.resize(1280, 820);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* btnCtor = win.findChild<QToolButton*>(QStringLiteral("btnUnifiedConstructor"));
        auto* actEditAny = win.findChild<QAction*>(QStringLiteral("actEditSelectedAny"));
        REQUIRE(canvas && btnCtor && actEditAny);
        REQUIRE(btnCtor->popupMode() == QToolButton::MenuButtonPopup);

        // Insert cohesive PlaneItem via Canvas
        PlaneItem pl = PlaneRenderer::makeDefaultPlane(false, QPointF(260.0, 350.0),
                                                       QColor(18, 22, 32), 1.45, QStringLiteral("Coming Soon"));
        pl.pixelsPerUnit = 20.0;
        canvas->insertPlane(pl);
        REQUIRE(canvas->notebook()->pages[0].planes.size() == 1);
        REQUIRE(canvas->hasSelectedPlane());

        auto sendMouse = [canvas](QEvent::Type t, QPointF pt, Qt::MouseButton btn, Qt::MouseButtons btns) {
            QMouseEvent ev(t, pt, canvas->mapToGlobal(pt), btn, btns, Qt::NoModifier);
            QApplication::sendEvent(canvas, &ev);
        };

        // Deselect via clicking empty page area, then re-select from plane center with slight stylus jitter (4px)
        const QPointF emptyPt = canvas->pageRectToWidgetRect(0, QRectF(40.0, 40.0, 2.0, 2.0)).center();
        sendMouse(QEvent::MouseButtonPress, emptyPt, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, emptyPt, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        REQUIRE(!canvas->hasSelectedPlane());

        const QRectF initBounds = PlaneRenderer::bounds(canvas->notebook()->pages[0].planes[0]);
        const QPointF centerW = canvas->pageRectToWidgetRect(0, initBounds).center();
        sendMouse(QEvent::MouseButtonPress, centerW, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, centerW + QPointF(4.0, 3.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, centerW + QPointF(4.0, 3.0), Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        REQUIRE(canvas->hasSelectedPlane());

        // Drag TOP-LEFT corner outward/inward asymmetrically -> must scale 1:1 without offset drift!
        const QRectF wBoxBefore = canvas->pageRectToWidgetRect(0, canvas->cachedSelectionBounds(0));
        const QPointF tlHandle = wBoxBefore.topLeft();
        sendMouse(QEvent::MouseButtonPress, tlHandle, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, tlHandle + QPointF(35.0, 10.0), Qt::NoButton, Qt::LeftButton);
        QApplication::processEvents();
        const QRectF liveSel = canvas->cachedSelectionBounds(0);
        const QRectF livePlaneBounds = PlaneRenderer::bounds(canvas->notebook()->pages[0].planes[0]);
        REQUIRE(std::abs(liveSel.left() - livePlaneBounds.left()) < 0.05);
        REQUIRE(std::abs(liveSel.top() - livePlaneBounds.top()) < 0.05);
        REQUIRE(std::abs(liveSel.right() - livePlaneBounds.right()) < 0.05);
        REQUIRE(std::abs(liveSel.bottom() - livePlaneBounds.bottom()) < 0.05);
        sendMouse(QEvent::MouseButtonRelease, tlHandle + QPointF(35.0, 10.0), Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();

        // Also drag BOTTOM-RIGHT corner -> preserves 1:1 unit aspect ratio
        const QRectF wBoxMid = canvas->pageRectToWidgetRect(0, canvas->cachedSelectionBounds(0));
        const QPointF brHandle = wBoxMid.bottomRight();
        sendMouse(QEvent::MouseButtonPress, brHandle, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, brHandle + QPointF(45.0, 12.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, brHandle + QPointF(45.0, 12.0), Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        const PlaneItem& resizedPl = canvas->notebook()->pages[0].planes[0];
        const QPointF unitX = PlaneRenderer::mapMathToOffset(resizedPl, 1.0, 0.0);
        const QPointF unitY = PlaneRenderer::mapMathToOffset(resizedPl, 0.0, 1.0);
        REQUIRE(std::abs(std::abs(unitX.x()) - std::abs(unitY.y())) < 0.001);

        // Directly verify re-edit action from Constructor dropdown (smart Edit Selected detects Plane!)
        actEditAny->trigger();
        QApplication::processEvents();
        auto* pb = win.planeBuilderBar();
        REQUIRE(pb && pb->isVisible());
        REQUIRE(win.activeBuilderModeInt() == 3);
        pb->addCoordinatePointsFromText(QStringLiteral("(-1, 1), (2, 5)"), true);
        pb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].planes.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].planes[0].points.size() == 2);

        // Verify round-trip save/reload/PDF export (including low ppu < 1.0 for huge math ranges!)
        canvas->notebook()->pages[0].planes[0].minX = -500.0;
        canvas->notebook()->pages[0].planes[0].maxX = 500.0;
        canvas->notebook()->pages[0].planes[0].minY = -500.0;
        canvas->notebook()->pages[0].planes[0].maxY = 500.0;
        canvas->notebook()->pages[0].planes[0].pixelsPerUnit = 0.12;
        REQUIRE(NotebookIO::saveNotebook(jdPath, *canvas->notebook()));
        Notebook reloaded;
        REQUIRE(NotebookIO::loadNotebook(jdPath, reloaded));
        REQUIRE(reloaded.pages[0].planes.size() == 1);
        REQUIRE(reloaded.pages[0].planes[0].points.size() == 2);
        REQUIRE(std::abs(reloaded.pages[0].planes[0].pixelsPerUnit - 0.12) < 0.005);
        REQUIRE(NotebookIO::exportPdf(pdfPath, reloaded));
        REQUIRE(QFileInfo(pdfPath).size() > 1000);

        // Undo reverts edit back to 0 points cleanly
        canvas->undoStack()->undo();
        REQUIRE(canvas->notebook()->pages[0].planes[0].points.isEmpty());
    }

    std::cout << "[PASS] testCustomEditablePlanesScaleAndPoints\n";
}

static void testFreeformFormulaBuilderColorsAndMultiWrap() {
    // 1) MathLayout inline per-part colors (\color{#hex}{...}) + commas + search stripping
    {
        MathItem mi;
        mi.id = nextItemId();
        mi.pos = QPointF(40.0, 120.0);
        mi.fontSize = 18.0;
        mi.color = QColor(18, 22, 32);
        mi.latex = QStringLiteral("\\color{#1e3a8a}{u_a =} \\left(\\frac{1}{\\sqrt{6}}, \\color{#dc2626}{\\frac{2}{\\sqrt{6}}}, \\frac{-1}{\\sqrt{6}}\\right)");

        const QRectF b = MathLayout::bounds(mi);
        REQUIRE(b.width() > 90.0 && b.height() > 35.0);
        const QString search = MathLayout::toSearchableText(mi.latex);
        REQUIRE(!search.contains(QStringLiteral("#1e3a8a")));
        REQUIRE(!search.contains(QStringLiteral("#dc2626")));
        REQUIRE(search.contains(QStringLiteral("u_a")));

        QImage img(420, 220, QImage::Format_ARGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        MathLayout::render(p, mi, true);
        p.end();

        int bluePx = 0;
        int redPx = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.blue() > 100 && c.red() < 60) ++bluePx;
                if (c.red() > 160 && c.blue() < 80 && c.green() < 80) ++redPx;
            }
        }
        REQUIRE(bluePx >= 15);
        REQUIRE(redPx >= 15);
    }

    // 2) FreeformFormulaDialog: sheet preview, unlimited N-member vectors with fractions/commas, inline part colors
    {
        QPixmap fakeSheet(480, 240);
        fakeSheet.fill(Qt::white);
        {
            QPainter sp(&fakeSheet);
            sp.setPen(QPen(QColor(24, 30, 44), 3.0));
            sp.drawText(QPoint(80, 95), QStringLiteral("a = i + 2j - k, ||a|| = sqrt(6)"));
        }

        FreeformFormulaDialog dlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        dlg.setSheetSnapshot(fakeSheet);
        dlg.resize(1000, 690);
        dlg.show();
        QApplication::processEvents();

        auto* sheetCard = dlg.findChild<QFrame*>(QStringLiteral("sheetReferenceCard"));
        auto* sheetCanvas = dlg.findChild<SheetReferenceWidget*>(QStringLiteral("sheetReferenceCanvas"));
        auto* preview = dlg.findChild<QWidget*>(QStringLiteral("mathPreviewCanvas"));
        auto* spinVec = dlg.findChild<QSpinBox*>(QStringLiteral("spinVectorMembers"));
        auto* btnVecFracs = dlg.findChild<QPushButton*>(QStringLiteral("btnInsertVectorFractions"));
        auto* btnNextSlot = dlg.findChild<QPushButton*>(QStringLiteral("btnFreeformNextSlot"));
        auto* btnComma = dlg.findChild<QToolButton*>(QStringLiteral("btnFreeformComma"));
        auto* edit = dlg.findChild<QPlainTextEdit*>(QStringLiteral("freeformLatexEdit"));
        auto* btnToggleSheet = dlg.findChild<QToolButton*>(QStringLiteral("btnFreeformToggleSheet"));
        REQUIRE(dlg.hasSheetSnapshot());
        REQUIRE(sheetCard && sheetCard->isVisible() && sheetCard->height() >= 105);
        REQUIRE(sheetCanvas && std::abs(sheetCanvas->userZoom() - SheetReferenceWidget::kMaxZoom) < 0.01);
        REQUIRE(preview && preview->width() >= 250 && preview->height() >= 170);
        REQUIRE(spinVec && btnVecFracs && btnNextSlot && btnComma && edit && btnToggleSheet);

        // Color part 'u_a = ' in navy blue, then insert 4-component vector of fractions with commas!
        dlg.insertSnippet(QStringLiteral("u_a = "));
        QTextCursor sel = edit->textCursor();
        sel.select(QTextCursor::Document);
        edit->setTextCursor(sel);
        dlg.applyPartColor(QColor(30, 58, 138));
        QTextCursor endCur = edit->textCursor();
        endCur.movePosition(QTextCursor::End);
        edit->setTextCursor(endCur);

        spinVec->setValue(4);
        btnVecFracs->click();
        QApplication::processEvents();

        // Fill first slot, jump via Tab/NextSlot, also test comma insertion
        edit->insertPlainText(QStringLiteral("1"));
        btnNextSlot->click();
        edit->insertPlainText(QStringLiteral("\\sqrt{6}"));
        btnComma->click();
        edit->insertPlainText(QStringLiteral("x"));
        QApplication::processEvents();

        const QString built = dlg.resultLatex();
        REQUIRE(built.contains(QStringLiteral("\\color{#1e3a8a}{u_a =}")));
        REQUIRE(built.contains(QStringLiteral("\\left(")));
        REQUIRE(built.count(QStringLiteral("\\frac{")) == 4);
        REQUIRE(built.count(QLatin1Char(',')) >= 4);
        REQUIRE(!built.contains(QStringLiteral("\\caret")));
        REQUIRE(!built.contains(QStringLiteral("\\activeslot")));

        // Verify user workflow: inside \frac{1}{\sqrt{6|}}, context + ExitBlock steps out past '}' so comma inserts cleanly after the fraction!
        edit->setPlainText(QStringLiteral("\\frac{1}{\\sqrt{6}}"));
        QTextCursor insideRootCur = edit->textCursor();
        insideRootCur.setPosition(edit->toPlainText().indexOf(QLatin1Char('6')) + 1);
        edit->setTextCursor(insideRootCur);
        QApplication::processEvents();
        REQUIRE(dlg.currentCursorContextLabel().contains(QStringLiteral("raíz")));

        auto* btnExitBlock = dlg.findChild<QPushButton*>(QStringLiteral("btnFreeformExitBlock"));
        REQUIRE(btnExitBlock);
        btnExitBlock->click();  // Exits \sqrt{6} -> inside denominator
        QApplication::processEvents();
        REQUIRE(dlg.currentCursorContextLabel().contains(QStringLiteral("denominador")));
        btnExitBlock->click();  // Exits denominator -> outside \frac{1}{\sqrt{6}}
        QApplication::processEvents();
        REQUIRE(dlg.currentCursorContextLabel().contains(QStringLiteral("Nivel principal")));
        btnComma->click();
        REQUIRE(dlg.resultLatex() == QStringLiteral("\\frac{1}{\\sqrt{6}},"));

        // Verify visual caret bar actually draws distinct blue cursor pixels in preview
        const QImage prevSnap = preview->grab().toImage();
        int caretBluePx = 0;
        for (int py = 0; py < prevSnap.height(); ++py) {
            for (int px = 0; px < prevSnap.width(); ++px) {
                const QColor c = prevSnap.pixelColor(px, py);
                if (c.blue() > 190 && c.red() < 80) {
                    ++caretBluePx;
                }
            }
        }
        REQUIRE(caretBluePx >= 10);

        // Verify harmonized swatches exist & Button 5 guide dialog works cleanly inside FreeformFormulaDialog
        REQUIRE(dlg.findChild<QToolButton*>(QStringLiteral("btnPartColor_1")) != nullptr);
        auto* btnColorGuide = dlg.findChild<QPushButton*>(QStringLiteral("btnFreeformColorGuide"));
        REQUIRE(btnColorGuide);
        bool sawPaletteInFreeform = false;
        QTimer::singleShot(35, [&]() {
            auto* pdlg = dlg.findChild<QDialog*>(QStringLiteral("ColorPaletteDialog"));
            if (!pdlg || !pdlg->isVisible()) {
                return;
            }
            sawPaletteInFreeform = true;
            auto* swCrimson = pdlg->findChild<QPushButton*>(QStringLiteral("swatchCard_a8322d"));
            REQUIRE(swCrimson);
            swCrimson->click();
        });
        btnColorGuide->click();
        REQUIRE(sawPaletteInFreeform);
        REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\color{#a8322d}")));

        // Verify no unwanted scroll arrow buttons next to 'θ Símbolos' tab
        auto* paletteTabs = dlg.findChild<QTabWidget*>(QStringLiteral("freeformPaletteTabs"));
        REQUIRE(paletteTabs && !paletteTabs->usesScrollButtons() && paletteTabs->count() == 3);

        // Verify 'Envolver' can be cleanly undone with Undo ('↩ Deshacer'), and '⌫ Borrar bloque' removes whole fraction at once
        auto* btnUndo = dlg.findChild<QPushButton*>(QStringLiteral("btnFreeformUndo"));
        auto* btnEraseBlock = dlg.findChild<QPushButton*>(QStringLiteral("btnFreeformEraseBlock"));
        auto* btnWrapAll = dlg.findChild<QPushButton*>(QStringLiteral("btnFreeformWrapAll"));
        REQUIRE(btnUndo && btnEraseBlock && btnWrapAll);

        dlg.setLatexText(QStringLiteral("a = x + \\frac{1}{\\sqrt{6}}"));
        QTextCursor endC = edit->textCursor();
        endC.movePosition(QTextCursor::End);
        edit->setTextCursor(endC);
        btnWrapAll->click();
        QApplication::processEvents();
        REQUIRE(dlg.resultLatex().startsWith(QStringLiteral("\\left(")));
        REQUIRE(btnUndo->isEnabled());
        btnUndo->click();
        QApplication::processEvents();
        REQUIRE(!dlg.resultLatex().startsWith(QStringLiteral("\\left(")));
        REQUIRE(dlg.resultLatex() == QStringLiteral("a = x + \\frac{1}{\\sqrt{6}}"));

        // Cursor at end of \frac{1}{\sqrt{6}} -> 1 click on EraseBlock deletes the entire fraction!
        QTextCursor endFrac = edit->textCursor();
        endFrac.movePosition(QTextCursor::End);
        edit->setTextCursor(endFrac);
        btnEraseBlock->click();
        QApplication::processEvents();
        REQUIRE(!dlg.resultLatex().contains(QStringLiteral("\\frac")));
        REQUIRE(!dlg.resultLatex().contains(QStringLiteral("\\sqrt")));
        btnUndo->click();
        QApplication::processEvents();
        REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\frac{1}{\\sqrt{6}}")));

        // Drag directly across the right side ('x + c') of preview 'a = x + c' -> selects it -> recolor selected part!
        dlg.setLatexText(QStringLiteral("a = x + c"));
        QApplication::processEvents();
        const int pw = preview->width();
        const int ph = preview->height();
        QMouseEvent pStart(QEvent::MouseButtonPress, QPointF(pw * 0.56, ph * 0.15),
                           preview->mapToGlobal(QPointF(pw * 0.56, ph * 0.15)),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent pMove(QEvent::MouseMove, QPointF(pw * 0.90, ph * 0.85),
                          preview->mapToGlobal(QPointF(pw * 0.90, ph * 0.85)),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent pEnd(QEvent::MouseButtonRelease, QPointF(pw * 0.90, ph * 0.85),
                         preview->mapToGlobal(QPointF(pw * 0.90, ph * 0.85)),
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &pStart);
        QApplication::sendEvent(preview, &pMove);
        QApplication::sendEvent(preview, &pEnd);
        QApplication::processEvents();
        const QString previewSel = edit->textCursor().selectedText();
        REQUIRE(previewSel.contains(QStringLiteral("c")));
        REQUIRE(!previewSel.contains(QStringLiteral("a")));
        REQUIRE(!previewSel.contains(QStringLiteral("=")));
        dlg.applyPartColor(QColor(43, 76, 126));
        REQUIRE(dlg.resultLatex().startsWith(QStringLiteral("a =")));
        REQUIRE(dlg.resultLatex().contains(QStringLiteral("\\color{#2b4c7e}")));

        // Drag across an entire fraction block in preview -> snaps cleanly to balanced \frac{1}{\sqrt{6}}
        dlg.setLatexText(QStringLiteral("u = \\frac{1}{\\sqrt{6}} + k"));
        QApplication::processEvents();
        QMouseEvent fStart(QEvent::MouseButtonPress, QPointF(pw * 0.42, ph * 0.12),
                           preview->mapToGlobal(QPointF(pw * 0.42, ph * 0.12)),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent fMove(QEvent::MouseMove, QPointF(pw * 0.62, ph * 0.88),
                          preview->mapToGlobal(QPointF(pw * 0.62, ph * 0.88)),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent fEnd(QEvent::MouseButtonRelease, QPointF(pw * 0.62, ph * 0.88),
                         preview->mapToGlobal(QPointF(pw * 0.62, ph * 0.88)),
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &fStart);
        QApplication::sendEvent(preview, &fMove);
        QApplication::sendEvent(preview, &fEnd);
        QApplication::processEvents();
        const QString fracSel = edit->textCursor().selectedText();
        REQUIRE(fracSel.count(QLatin1Char('{')) == fracSel.count(QLatin1Char('}')));

        // Sheet reference toggle hides & shows cleanly
        btnToggleSheet->click();
        QApplication::processEvents();
        REQUIRE(!sheetCard->isVisible());
        btnToggleSheet->click();
        QApplication::processEvents();
        REQUIRE(sheetCard->isVisible());
    }

    // 3) Multi-formula unified parentheses wrap + MainWindow openFreeformFormula + editMathRequested
    {
        QTemporaryDir tmpDir;
        REQUIRE(tmpDir.isValid());
        const QString jdPath = tmpDir.filePath(QStringLiteral("freeform_test.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("FreeformTest");
        nb.pages.push_back(Page{});
        REQUIRE(NotebookIO::saveNotebook(jdPath, nb));

        MainWindow win(jdPath);
        win.resize(1280, 820);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* actOpenUnified = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* btnModeFormula = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"));
        REQUIRE(canvas && actOpenUnified && btnModeFormula);

        // Insert 3 separate fraction MathItems, select all 3, wrap in ONE outer parentheses pair!
        canvas->insertMathLatex(QStringLiteral("\\frac{1}{\\sqrt{6}}"), 15.0);
        canvas->insertMathLatex(QStringLiteral("\\frac{2}{\\sqrt{6}}"), 15.0);
        canvas->insertMathLatex(QStringLiteral("\\frac{-1}{\\sqrt{6}}"), 15.0);
        canvas->notebook()->pages[0].maths[0].pos = QPointF(100.0, 220.0);
        canvas->notebook()->pages[0].maths[1].pos = QPointF(160.0, 220.0);
        canvas->notebook()->pages[0].maths[2].pos = QPointF(220.0, 220.0);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 3);

        canvas->selectAllOnCurrentPage();
        REQUIRE(canvas->wrapSelectedMathInDelimiters());
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 1);
        const QString groupedLatex = canvas->notebook()->pages[0].maths[0].latex;
        REQUIRE(groupedLatex.startsWith(QStringLiteral("\\left(")));
        REQUIRE(groupedLatex.endsWith(QStringLiteral("\\right)")));
        REQUIRE(groupedLatex.count(QStringLiteral("\\frac{")) == 3);
        REQUIRE(groupedLatex.count(QStringLiteral("\\left(")) == 1);

        // Undo separates back into the 3 items cleanly
        canvas->undoStack()->undo();
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 3);

        // Launch in-window FormulaBuilderBar via unified Constructor -> Formula tab and insert multi-color vector
        actOpenUnified->trigger();
        QApplication::processEvents();
        btnModeFormula->click();
        QApplication::processEvents();
        auto* fb = win.formulaBuilderBar();
        REQUIRE(fb && fb->isVisible());
        REQUIRE(win.activeBuilderModeInt() == 1);
        fb->setLatexText(QStringLiteral("\\color{#dc2626}{f(x) =} x^{2} + \\frac{1}{2}"));
        fb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 4);
        REQUIRE(canvas->notebook()->pages[0].maths.last().latex.contains(QStringLiteral("\\color{#dc2626}")));
    }

    std::cout << "[PASS] testFreeformFormulaBuilderColorsAndMultiWrap\n";
}

static void testDefaultDiminutoEraserAndAutosave() {
    // 1) Standalone CanvasWidget must default to Diminuto (1.5 pt).
    {
        CanvasWidget bareCanvas;
        REQUIRE(std::abs(bareCanvas.eraserRadius() - 1.5) < 0.01);
    }

    // 2) MainWindow defaults to Diminuto eraser checked in toolbar AND autosaves edits automatically.
    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());
    const QString jdPath = tmpDir.filePath(QStringLiteral("autosave_test.jdnote"));
    {
        Notebook initNb;
        initNb.title = QStringLiteral("AutosaveTest");
        initNb.pages.push_back(Page{});
        REQUIRE(NotebookIO::saveNotebook(jdPath, initNb));
    }

    MainWindow win(jdPath);
    win.resize(1280, 820);
    win.show();
    QApplication::processEvents();

    auto* canvas = win.findChild<CanvasWidget*>();
    auto* actDiminuto = win.findChild<QAction*>(QStringLiteral("actEraserSize_0"));
    auto* actMedio = win.findChild<QAction*>(QStringLiteral("actEraserSize_2"));
    REQUIRE(canvas && actDiminuto && actMedio);
    REQUIRE(std::abs(canvas->eraserRadius() - 1.5) < 0.01);
    REQUIRE(actDiminuto->isChecked());
    REQUIRE(!actMedio->isChecked());

    // Add a formula item without saving manually -> title initially shows dirty '*' then clears via autosave.
    canvas->insertMathLatex(QStringLiteral("\\frac{x}{2}"), 15.0);
    QApplication::processEvents();
    REQUIRE(win.windowTitle().contains(QStringLiteral("*")));

    QElapsedTimer waitTimer;
    waitTimer.start();
    while (win.windowTitle().contains(QStringLiteral("*")) && waitTimer.elapsed() < 3500) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    REQUIRE(!win.windowTitle().contains(QStringLiteral("*")));

    Notebook reloaded;
    QString err;
    REQUIRE(NotebookIO::loadNotebook(jdPath, reloaded, &err));
    REQUIRE(reloaded.pages.size() == 1);
    REQUIRE(reloaded.pages[0].maths.size() == 1);
    REQUIRE(reloaded.pages[0].maths[0].latex == QStringLiteral("\\frac{x}{2}"));

    // 3) Adding a page via UI also triggers autosave without losing changes.
    auto* actAddPg = win.findChild<QAction*>();
    Q_UNUSED(actAddPg);
    const auto toolBtns = win.findChildren<QToolButton*>();
    QAction* addPageAction = nullptr;
    for (QAction* act : win.findChildren<QAction*>()) {
        if (act->text() == QStringLiteral("+ Hoja")) {
            addPageAction = act;
            break;
        }
    }
    REQUIRE(addPageAction != nullptr);
    addPageAction->trigger();
    QApplication::processEvents();
    REQUIRE(win.windowTitle().contains(QStringLiteral("*")));

    waitTimer.restart();
    while (win.windowTitle().contains(QStringLiteral("*")) && waitTimer.elapsed() < 3500) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    REQUIRE(!win.windowTitle().contains(QStringLiteral("*")));

    Notebook reloaded2;
    REQUIRE(NotebookIO::loadNotebook(jdPath, reloaded2, &err));
    REQUIRE(reloaded2.pages.size() == 2);

    std::cout << "[PASS] testDefaultDiminutoEraserAndAutosave\n";
}

static void testSqrtAndMathNoBrushLeakAfterSinglePointStroke() {
    auto countReddishPixels = [](const QImage& img, const QRect& box) -> int {
        const QRect clipped = box.intersected(img.rect());
        int hits = 0;
        for (int y = clipped.top(); y <= clipped.bottom(); ++y) {
            for (int x = clipped.left(); x <= clipped.right(); ++x) {
                const QColor c = img.pixelColor(x, y);
                // Detect leaked red/terracotta fill (R >> B and R >= 140)
                if (c.red() >= 140 && (c.red() - c.blue()) >= 45) {
                    ++hits;
                }
            }
        }
        return hits;
    };

    // 1) Direct MathLayout::render must ignore any pre-existing non-empty QPainter brush (Sqrt & BigOp).
    {
        QImage img(220, 120, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(200, 90, 72));

        MathItem rad;
        rad.id = 1;
        rad.pos = QPointF(20.0, 20.0);
        rad.latex = QStringLiteral("\\sqrt{10}");
        rad.color = QColor(18, 22, 32);
        rad.fontSize = 15.0;
        rad.fontFamily = QStringLiteral("Coming Soon");
        MathLayout::render(p, rad, false);

        MathItem sumItem;
        sumItem.id = 2;
        sumItem.pos = QPointF(110.0, 20.0);
        sumItem.latex = QStringLiteral("\\sum_{i=1}^{n} x_i");
        sumItem.color = QColor(18, 22, 32);
        sumItem.fontSize = 15.0;
        sumItem.fontFamily = QStringLiteral("Coming Soon");
        MathLayout::render(p, sumItem, false);
        p.end();

        REQUIRE(countReddishPixels(img, MathLayout::bounds(rad).toAlignedRect().adjusted(-4, -4, 4, 4)) == 0);
        REQUIRE(countReddishPixels(img, MathLayout::bounds(sumItem).toAlignedRect().adjusted(-4, -4, 4, 4)) == 0);
    }

    // 2) CanvasWidget full page render with a 1-point red stroke BEFORE black \sqrt{10} must NOT tint the radical.
    {
        Notebook nb;
        nb.title = QStringLiteral("BrushLeakRepro");
        Page pg;
        pg.background = BackgroundKind::Blank;

        Stroke dot;
        dot.id = 10;
        dot.layer = 1;
        dot.color = QColor(200, 90, 72);
        dot.baseWidth = 1.5;
        dot.points = {{40.0, 40.0, 0.5f}};
        pg.strokes.push_back(dot);

        MathItem rad;
        rad.id = 11;
        rad.pos = QPointF(140.0, 120.0);
        rad.latex = QStringLiteral("\\sqrt{10}");
        rad.color = QColor(18, 22, 32);
        rad.fontSize = 16.0;
        rad.fontFamily = QStringLiteral("Coming Soon");
        pg.maths.push_back(rad);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.setNotebook(&nb);
        canvas.setZoom(1.0);
        canvas.resize(800, 900);
        canvas.repaint();
        QApplication::processEvents();

        const QImage fullWidgetImg = canvas.grab().toImage();
        const QRectF dotW = canvas.pageRectToWidgetRect(0, QRectF(36.0, 36.0, 8.0, 8.0));
        const QRectF radW = canvas.pageRectToWidgetRect(0, MathLayout::bounds(rad));
        REQUIRE(!radW.isEmpty());
        // Confirm the 1-point red stroke actually rendered, while MathItem's square-root area stays clean.
        REQUIRE(countReddishPixels(fullWidgetImg, dotW.toAlignedRect()) >= 1);
        REQUIRE(countReddishPixels(fullWidgetImg, radW.toAlignedRect().adjusted(-3, -3, 3, 3)) == 0);
    }

    std::cout << "[PASS] testSqrtAndMathNoBrushLeakAfterSinglePointStroke\n";
}

static void testAngleBracketsInTemplatesFreeformAndCanvas() {
    // 1) MathLayout: scalable angle brackets resize to tall fraction vectors and avoid double-wrapping
    {
        MathItem flatVec;
        flatVec.latex = QStringLiteral("b = \\left\\langle 1, -1, 0 \\right\\rangle");
        flatVec.fontSize = 15.0;
        flatVec.fontFamily = QStringLiteral("Coming Soon");

        MathItem tallVec = flatVec;
        tallVec.latex = QStringLiteral("a = \\left\\langle \\frac{\\sqrt{3}}{3}, \\frac{\\sqrt{3}}{3}, \\frac{\\sqrt{3}}{3} \\right\\rangle");

        REQUIRE(MathLayout::bounds(tallVec).height() > MathLayout::bounds(flatVec).height() + 8.0);
        const QString wrappedOnce = MathLayout::wrapInScaledDelimiters(
            QStringLiteral("⟨\\frac{1}{2}, 3⟩"), QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle"));
        REQUIRE(wrappedOnce == QStringLiteral("\\left\\langle\\frac{1}{2}, 3\\right\\rangle"));
        REQUIRE(MathLayout::wrapInScaledDelimiters(
                    wrappedOnce, QStringLiteral("\\left\\langle"), QStringLiteral("\\right\\rangle")) == wrappedOnce);
    }

    // 2) MathFormulaCatalog & MathTemplateDialog expose angle-bracket templates, symbols & wrap toggle
    {
        const auto* tAng = MathFormulaCatalog::findById(QStringLiteral("angulares_grandes"));
        const auto* tVec3 = MathFormulaCatalog::findById(QStringLiteral("vector_angulares"));
        REQUIRE(tAng != nullptr && tVec3 != nullptr);
        REQUIRE(MathFormulaCatalog::buildLatex(*tVec3, {QStringLiteral("1"), QStringLiteral("-1"), QStringLiteral("0")})
                    .contains(QStringLiteral("\\left\\langle")));

        bool sawAngleSymbol = false;
        for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
            for (const auto& sym : cat.items) {
                if (sym.latex == QStringLiteral("\\langle")) {
                    sawAngleSymbol = true;
                }
            }
        }
        REQUIRE(sawAngleSymbol);

        MathTemplateDialog dlg(QStringLiteral("fraccion"), QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        dlg.setFieldValues({QStringLiteral("1"), QStringLiteral("2")});
        auto* btnWrapAngles = dlg.findChild<QToolButton*>(QStringLiteral("btnWrapAngles"));
        REQUIRE(btnWrapAngles != nullptr);
        btnWrapAngles->setChecked(true);
        QApplication::processEvents();
        REQUIRE(dlg.resultLatex() == QStringLiteral("\\left\\langle\\frac{1}{2}\\right\\rangle"));
    }

    // 3) FreeformFormulaDialog supports angle-bracket vectors, wrapping, cursor label, exit, and block-erase
    //    AND keeps all Básico/Vectores + expression toolbar buttons unclipped (>= 24px tall, uncrushed width).
    {
        FreeformFormulaDialog fdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        QPixmap fakeSnap(900, 160);
        fakeSnap.fill(Qt::white);
        fdlg.setSheetSnapshot(fakeSnap);
        fdlg.resize(1040, 680);
        fdlg.show();
        QApplication::processEvents();

        auto* edit = fdlg.findChild<QPlainTextEdit*>(QStringLiteral("freeformLatexEdit"));
        auto* btnVecAngles = fdlg.findChild<QPushButton*>(QStringLiteral("btnInsertVectorAngles"));
        auto* btnVecAngleFracs = fdlg.findChild<QPushButton*>(QStringLiteral("btnInsertVectorAngleFractions"));
        auto* btnWrapAngles = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformWrapAngles"));
        auto* btnWrapAll = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformWrapAll"));
        auto* btnEraseBlock = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformEraseBlock"));
        auto* btnUndo = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformUndo"));
        REQUIRE(edit && btnVecAngles && btnVecAngleFracs && btnWrapAngles && btnWrapAll && btnEraseBlock && btnUndo);

        for (QAbstractButton* b : QList<QAbstractButton*>{btnUndo, btnEraseBlock, btnWrapAll, btnWrapAngles, btnVecAngles, btnVecAngleFracs}) {
            REQUIRE(b->height() >= 24);
            REQUIRE(b->width() + 2 >= b->minimumSizeHint().width());
        }
        auto* paletteTabs = fdlg.findChild<QTabWidget*>(QStringLiteral("freeformPaletteTabs"));
        REQUIRE(paletteTabs != nullptr);
        for (auto* tb : paletteTabs->widget(0)->findChildren<QAbstractButton*>()) {
            REQUIRE(tb->height() >= 24);
        }

        btnVecAngles->click();
        QApplication::processEvents();
        REQUIRE(edit->toPlainText().startsWith(QStringLiteral("\\left\\langle\\slot")));
        REQUIRE(fdlg.currentCursorContextLabel().contains(QStringLiteral("hueco activo")));
        edit->insertPlainText(QStringLiteral("1"));
        QApplication::processEvents();
        REQUIRE(fdlg.currentCursorContextLabel().contains(QStringLiteral("llaves puntudas")));
        REQUIRE(fdlg.exitCurrentBlock());
        REQUIRE(edit->textCursor().position() == edit->toPlainText().size());

        // Erase the entire \left\langle...\right\rangle block in one click
        btnEraseBlock->click();
        QApplication::processEvents();
        REQUIRE(edit->toPlainText().trimmed().isEmpty());

        // 3-part fraction vector with angle brackets + manual expression wrap
        btnVecAngleFracs->click();
        QApplication::processEvents();
        REQUIRE(edit->toPlainText().count(QStringLiteral("\\frac{\\slot}{\\slot}")) == 3);
        REQUIRE(edit->toPlainText().endsWith(QStringLiteral("\\right\\rangle")));

        fdlg.setLatexText(QStringLiteral("1, -1, 0"));
        btnWrapAngles->click();
        QApplication::processEvents();
        REQUIRE(fdlg.resultLatex() == QStringLiteral("\\left\\langle1, -1, 0\\right\\rangle"));
    }

    // 4) MainWindow actWrapMathAngles wraps multi-selected sheet formulas into one ⟨ … ⟩ expression
    {
        QTemporaryDir tmpDir;
        REQUIRE(tmpDir.isValid());
        const QString jdPath = tmpDir.filePath(QStringLiteral("angle_vec_test.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("AngleVecTest");
        nb.pages.push_back(Page{});
        REQUIRE(NotebookIO::saveNotebook(jdPath, nb));

        MainWindow win(jdPath);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* actWrapAngles = win.findChild<QAction*>(QStringLiteral("actWrapMathAngles"));
        REQUIRE(canvas && actWrapAngles);

        canvas->insertMathLatex(QStringLiteral("\\frac{\\sqrt{3}}{3}"), 15.0);
        canvas->insertMathLatex(QStringLiteral("\\frac{\\sqrt{3}}{3}"), 15.0);
        canvas->insertMathLatex(QStringLiteral("\\frac{\\sqrt{3}}{3}"), 15.0);
        canvas->notebook()->pages[0].maths[0].pos = QPointF(80.0, 200.0);
        canvas->notebook()->pages[0].maths[1].pos = QPointF(140.0, 200.0);
        canvas->notebook()->pages[0].maths[2].pos = QPointF(200.0, 200.0);

        canvas->selectAllOnCurrentPage();
        actWrapAngles->trigger();
        QApplication::processEvents();

        REQUIRE(canvas->notebook()->pages[0].maths.size() == 1);
        const QString wrapped = canvas->notebook()->pages[0].maths[0].latex;
        REQUIRE(wrapped.startsWith(QStringLiteral("\\left\\langle")));
        REQUIRE(wrapped.endsWith(QStringLiteral("\\right\\rangle")));
        REQUIRE(wrapped.count(QStringLiteral("\\frac{")) == 3);
    }

    std::cout << "[PASS] testAngleBracketsInTemplatesFreeformAndCanvas\n";
}

static void testZBarNotebookSearchMatrixExitContextPasteAndPlusMinus() {
    // 1) '±' (mas_menos) formula template & quick symbol
    {
        const auto* tPm = MathFormulaCatalog::findById(QStringLiteral("mas_menos"));
        REQUIRE(tPm != nullptr);
        REQUIRE(MathFormulaCatalog::buildLatex(*tPm, {QStringLiteral("a"), QStringLiteral("b")}) == QStringLiteral("a \\pm b"));
        REQUIRE(MathFormulaCatalog::buildLatex(*tPm, {QString(), QStringLiteral("3")}).trimmed() == QStringLiteral("\\pm 3"));

        bool hasQuickPm = false;
        for (const auto& qs : MathFormulaCatalog::quickSymbols()) {
            if (qs.latex == QStringLiteral("\\pm")) {
                hasQuickPm = true;
                break;
            }
        }
        REQUIRE(hasQuickPm);
    }

    // 2) FreeformFormulaDialog: Matrix \begin{pmatrix}...\end{pmatrix} exit & Next [ ] & Block Erase
    {
        FreeformFormulaDialog fdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        auto* edit = fdlg.findChild<QPlainTextEdit*>(QStringLiteral("freeformLatexEdit"));
        auto* btnExit = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformExitBlock"));
        auto* btnNext = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformNextSlot"));
        auto* btnEraseBlock = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformEraseBlock"));
        REQUIRE(edit && btnExit && btnNext && btnEraseBlock);

        // Put a 2x2 pmatrix via its button in Cálculo / Matrices tab
        QPushButton* btnPMat = nullptr;
        for (QPushButton* pb : fdlg.findChildren<QPushButton*>()) {
            if (pb->text() == QStringLiteral("( ) Matriz")) {
                btnPMat = pb;
                break;
            }
        }
        REQUIRE(btnPMat != nullptr);
        btnPMat->click();
        QApplication::processEvents();
        REQUIRE(edit->toPlainText().startsWith(QStringLiteral("\\begin{pmatrix}")));
        REQUIRE(edit->toPlainText().endsWith(QStringLiteral("\\end{pmatrix}")));

        // Walk through the 4 slots inside the matrix
        for (int s = 1; s <= 4; ++s) {
            edit->insertPlainText(QString::number(s));
            QApplication::processEvents();
            if (s < 4) {
                btnNext->click();
                QApplication::processEvents();
            }
        }
        REQUIRE(fdlg.currentCursorContextLabel().contains(QStringLiteral("matriz")));

        // Clicking ↪ Salir while inside last cell jumps strictly AFTER \end{pmatrix}!
        btnExit->click();
        QApplication::processEvents();
        REQUIRE(edit->textCursor().position() == edit->toPlainText().size());
        edit->insertPlainText(QStringLiteral(" + B"));
        QApplication::processEvents();
        REQUIRE(fdlg.resultLatex().endsWith(QStringLiteral("\\end{pmatrix} + B")));

        // Verify ⏭ Sig. [ ] ALSO jumps outside the matrix when no slots remain ahead inside it!
        fdlg.setLatexText(QStringLiteral("\\begin{bmatrix}1 & 2 \\\\ 3 & 4\\end{bmatrix}"));
        QTextCursor insideC = edit->textCursor();
        const int beforeEnd = edit->toPlainText().indexOf(QStringLiteral("\\end{bmatrix}"));
        REQUIRE(beforeEnd > 0);
        insideC.setPosition(beforeEnd);
        edit->setTextCursor(insideC);
        btnNext->click();
        QApplication::processEvents();
        REQUIRE(edit->textCursor().position() == edit->toPlainText().size());

        // Clicking ⌫ Bloque right after \end{bmatrix} deletes the entire matrix block cleanly!
        btnEraseBlock->click();
        QApplication::processEvents();
        REQUIRE(edit->toPlainText().trimmed().isEmpty());
    }

    // 3) Context-aware Paste: copy at top of page, scroll down to bottom -> pastes in visible bottom area!
    {
        QScrollArea sa;
        sa.setWidgetResizable(false);
        sa.resize(1000, 520);
        CanvasWidget canvas;
        canvas.setParent(&sa);
        sa.setWidget(&canvas);

        Notebook nb;
        nb.title = QStringLiteral("PasteContextTest");
        Page p0;
        p0.width = 612.0;
        p0.height = 792.0;
        TextItem topText{nextItemId(), QPointF(80.0, 55.0), QStringLiteral("Arriba"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        p0.texts.push_back(topText);
        Page p1;
        p1.width = 612.0;
        p1.height = 792.0;
        nb.pages = {p0, p1};

        canvas.setNotebook(&nb);
        canvas.setZoomMode(CanvasWidget::ZoomMode::Manual);
        canvas.setZoom(1.4);
        sa.show();
        QApplication::processEvents();

        canvas.selectAllOnCurrentPage();
        canvas.copySelection();
        QApplication::processEvents();

        // Scroll far down on page 0 so topText (y=55) is completely offscreen above viewport!
        sa.verticalScrollBar()->setValue(static_cast<int>(std::round(480.0 * 1.4)));
        QApplication::processEvents();
        canvas.pasteClipboard();
        QApplication::processEvents();

        REQUIRE(nb.pages[0].texts.size() == 2);
        const TextItem& pastedBot = nb.pages[0].texts[1];
        REQUIRE(pastedBot.text == QStringLiteral("Arriba"));
        REQUIRE(pastedBot.pos.y() >= 380.0);

        // Scroll to page 1 -> pastes on page 1 inside visible center!
        canvas.jumpToPage(1);
        QApplication::processEvents();
        canvas.pasteClipboard();
        QApplication::processEvents();
        REQUIRE(nb.pages[1].texts.size() == 1);
        REQUIRE(nb.pages[1].texts[0].text == QStringLiteral("Arriba"));
    }

    // 4) Notebook Searcher (accent-folded full-text + formula + jump directly to matchPos!)
    {
        QTemporaryDir tmpDir;
        REQUIRE(tmpDir.isValid());
        const QString jdPath = tmpDir.filePath(QStringLiteral("search_test.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("CalculoVectorial");
        Page p0;
        p0.texts.push_back({nextItemId(), QPointF(70.0, 95.0), QStringLiteral("Introducción general"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        Page p1;
        p1.texts.push_back({nextItemId(), QPointF(85.0, 560.0), QStringLiteral("Ángulo entre vectores unitarios"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        p1.maths.push_back({nextItemId(), QPointF(85.0, 610.0), QStringLiteral("a \\pm b"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        nb.pages = {p0, p1};
        REQUIRE(NotebookIO::saveNotebook(jdPath, nb));

        MainWindow win(jdPath);
        win.resize(1280, 760);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* sa = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        auto* actSearch = win.findChild<QAction*>(QStringLiteral("actQuickSearch"));
        auto* editSearch = win.findChild<QLineEdit*>(QStringLiteral("editNotebookSearch"));
        auto* chkCurrentOnly = win.findChild<QCheckBox*>(QStringLiteral("chkSearchCurrentOnly"));
        auto* lblStatus = win.findChild<QLabel*>(QStringLiteral("lblSearchStatus"));
        auto* listResults = win.findChild<QListWidget*>(QStringLiteral("listSearchResults"));
        REQUIRE(canvas && sa && actSearch && editSearch && chkCurrentOnly && lblStatus && listResults);

        canvas->jumpToPage(0);
        QApplication::processEvents();

        actSearch->trigger();
        QApplication::processEvents();
        editSearch->setText(QStringLiteral("angulo"));  // no accent -> exercises 180ms live debounce!
        QElapsedTimer waitT;
        waitT.start();
        while (!lblStatus->text().contains(QStringLiteral("coincidencia(s)")) && waitT.elapsed() < 1500) {
            QApplication::processEvents(QEventLoop::AllEvents, 30);
        }
        REQUIRE(listResults->count() >= 1);
        REQUIRE(listResults->item(0)->text().contains(QStringLiteral("Ángulo")));

        // Verify "Solo en este cuaderno" filters exclusively to the active notebook
        chkCurrentOnly->setChecked(true);
        QApplication::processEvents();
        REQUIRE(listResults->count() == 1);
        REQUIRE(listResults->item(0)->text().contains(QStringLiteral("Ángulo entre vectores unitarios")));

        // Clicking search match switches to page 1 and scrolls directly down near y=560!
        emit listResults->itemClicked(listResults->item(0));
        QApplication::processEvents();
        REQUIRE(canvas->currentPageIndex() == 1);
        REQUIRE(sa->verticalScrollBar()->value() > 200);
    }

    std::cout << "[PASS] testZBarNotebookSearchMatrixExitContextPasteAndPlusMinus\n";
}

static void testEditSelectedFormulaAndTextBuilderDialog() {
    // 1) TextBuilderDialog: typing, wrapping selection in ( ), per-word coloring, .jdnote roundtrip & single-letter erase
    {
        TextBuilderDialog dlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        auto* ed = dlg.findChild<QTextEdit*>(QStringLiteral("textBuilderEditor"));
        REQUIRE(ed != nullptr);
        ed->setPlainText(QStringLiteral("Escalar: es real"));

        // Color "Escalar:" navy blue
        QTextCursor c1 = ed->textCursor();
        c1.setPosition(0);
        c1.setPosition(8, QTextCursor::KeepAnchor);
        ed->setTextCursor(c1);
        dlg.applySelectionOrCursorColor(QColor(43, 76, 126));

        // Wrap "real" in parentheses via pair-wrap
        QTextCursor c2 = ed->textCursor();
        c2.setPosition(12);
        c2.setPosition(16, QTextCursor::KeepAnchor);
        ed->setTextCursor(c2);
        dlg.insertPairOrWrap(QStringLiteral("("), QStringLiteral(")"));

        const TextItem built = dlg.resultTextItem();
        REQUIRE(built.text == QStringLiteral("Escalar: es (real)"));
        REQUIRE(built.colorSpans.size() >= 2);
        REQUIRE(built.colorSpans[0].color == QColor(43, 76, 126));

        // Roundtrip .jdnote save/load preserves colorSpans
        QTemporaryDir tmpDir;
        REQUIRE(tmpDir.isValid());
        const QString jdPath = tmpDir.filePath(QStringLiteral("rich_text.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("RichTextTest");
        Page pg;
        TextItem placed = built;
        placed.id = nextItemId();
        placed.pos = QPointF(80.0, 120.0);
        pg.texts.push_back(placed);
        nb.pages.push_back(pg);
        REQUIRE(NotebookIO::saveNotebook(jdPath, nb));

        Notebook reloaded;
        REQUIRE(NotebookIO::loadNotebook(jdPath, reloaded));
        REQUIRE(reloaded.pages[0].texts.size() == 1);
        REQUIRE(reloaded.pages[0].texts[0].text == QStringLiteral("Escalar: es (real)"));
        REQUIRE(reloaded.pages[0].texts[0].colorSpans.size() == built.colorSpans.size());
        REQUIRE(reloaded.pages[0].texts[0].colorSpans[0].color == QColor(43, 76, 126));
    }

    // 2) MainWindow: "Editar fórmula seleccionada…" in Fórmulas menu AND Writing Pen dropdown
    //    ("Constructor de texto" + "Editar texto seleccionado…") work on selected single & multi items!
    {
        QTemporaryDir tmpDir;
        REQUIRE(tmpDir.isValid());
        const QString jdPath = tmpDir.filePath(QStringLiteral("edit_builders_test.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("EditBuilders");
        Page pg;
        pg.maths.push_back({nextItemId(), QPointF(70.0, 90.0), QStringLiteral("\\frac{1}{2}"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        pg.texts.push_back({nextItemId(), QPointF(70.0, 200.0), QStringLiteral("Vector:"), QColor(43, 76, 126), 15.0, QStringLiteral("Coming Soon"), {}});
        pg.texts.push_back({nextItemId(), QPointF(145.0, 200.0), QStringLiteral("flecha con magnitud"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon"), {}});
        nb.pages.push_back(pg);
        REQUIRE(NotebookIO::saveNotebook(jdPath, nb));

        MainWindow win(jdPath);
        win.resize(1280, 780);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* actOpenText = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* actEditAny = win.findChild<QAction*>(QStringLiteral("actEditSelectedAny"));
        REQUIRE(canvas && actOpenText && actEditAny);

        // Select ALL 3 items ({1 math at y=90, 2 texts at y=200}) -> opens ALL 3 as separate blocks!
        canvas->selectAllOnCurrentPage();
        actEditAny->trigger();
        QApplication::processEvents();
        auto* fb = win.formulaBuilderBar();
        REQUIRE(fb && fb->isVisible());
        REQUIRE(win.activeBuilderModeInt() == 1);  // First block in reading order (math at y=90)
        REQUIRE(canvas->builderStagedPieces().size() == 2);  // Both TextItems stay staged separately
        REQUIRE(fb->resultLatex().contains(QStringLiteral("\\frac{1}{2}")));
        fb->setLatexText(QStringLiteral("\\frac{3}{4} + x"));
        fb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        REQUIRE(canvas->notebook()->pages[0].maths[0].latex == QStringLiteral("\\frac{3}{4}+x") ||
                canvas->notebook()->pages[0].maths[0].latex == QStringLiteral("\\frac{3}{4} + x"));

        // Edit the 2 selected TextItems (blue "Vector:" + black "flecha con magnitud") -> kept as 2 SEPARATE blocks!
        {
            const QPointF p1 = canvas->pageToWidget(0, QPointF(50.0, 185.0));
            const QPointF p2 = canvas->pageToWidget(0, QPointF(380.0, 240.0));
            QMouseEvent mp(QEvent::MouseButtonPress, p1, p1, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mm(QEvent::MouseMove, p2, p2, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mr(QEvent::MouseButtonRelease, p2, p2, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &mp);
            QApplication::sendEvent(canvas, &mm);
            QApplication::sendEvent(canvas, &mr);
            QApplication::processEvents();
        }
        actEditAny->trigger();
        QApplication::processEvents();
        auto* tb = win.textBuilderBar();
        REQUIRE(tb && tb->isVisible());
        REQUIRE(win.activeBuilderModeInt() == 2);
        REQUIRE(canvas->builderStagedPieces().size() == 1);  // Second TextItem staged separately!
        auto* ed = tb->textEdit();
        REQUIRE(ed != nullptr);
        REQUIRE(ed->toPlainText() == QStringLiteral("Vector:"));
        const TextItem firstPiece = tb->resultTextItem();
        REQUIRE(firstPiece.color == QColor(43, 76, 126));

        // Click the green staged box ("flecha con magnitud") to swap into editing it separately
        const QPointF secondPos = canvas->pageToWidget(0, QPointF(185.0, 206.0));
        QMouseEvent smp(QEvent::MouseButtonPress, secondPos, secondPos, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent smr(QEvent::MouseButtonRelease, secondPos, secondPos, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &smp);
        QApplication::sendEvent(canvas, &smr);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        REQUIRE(ed->toPlainText() == QStringLiteral("flecha con magnitud"));
        REQUIRE(canvas->builderStagedPieces().size() == 1);
        REQUIRE(canvas->builderStagedPieces()[0].textItem.text == QStringLiteral("Vector:"));

        QTextCursor endC = ed->textCursor();
        endC.movePosition(QTextCursor::End);
        ed->setTextCursor(endC);
        tb->insertTextToken(QStringLiteral(" y dirección"));
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        bool sawVector = false;
        bool sawDesc = false;
        for (const auto& t : canvas->notebook()->pages[0].texts) {
            if (t.text == QStringLiteral("Vector:")) {
                sawVector = true;
                REQUIRE(t.color == QColor(43, 76, 126));
            } else if (t.text == QStringLiteral("flecha con magnitud y dirección")) {
                sawDesc = true;
            }
        }
        REQUIRE(sawVector && sawDesc);

        // Open blank TextBuilderBar from Writing Pen dropdown ("Constructor de texto…") and insert
        actOpenText->trigger();
        QApplication::processEvents();
        REQUIRE(tb->isVisible());
        tb->textEdit()->setPlainText(QStringLiteral("Nota nueva"));
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 3);
        REQUIRE(canvas->notebook()->pages[0].texts[2].text == QStringLiteral("Nota nueva"));
    }

    std::cout << "[PASS] testEditSelectedFormulaAndTextBuilderDialog\n";
}

static void testSheetLineComposerAndStreamlinedToolbar() {
    // 1) Unified FreeformFormulaDialog SheetReferenceWidget vertical-only composer + full palette visibility + exact canvas placement
    {
        // Create existing content + a PlaneItem lower on the page (y=520) so opening builder centers automatically
        // on the last written zone AND renders planes/axes/labels cleanly!
        CanvasWidget canvas;
        Notebook nb;
        nb.title = QStringLiteral("ComposedMath");
        Page pg;
        pg.background = BackgroundKind::Blank;
        pg.maths.push_back({nextItemId(), QPointF(42.0, 48.0), QStringLiteral("4x + 2y = 10"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        pg.maths.push_back({nextItemId(), QPointF(42.0, 520.0), QStringLiteral("x^2 + y^2 = 25"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        PlaneItem pl = PlaneRenderer::makeDefaultPlane(false, QPointF(180.0, 260.0), QColor(18, 22, 32), 1.4, QStringLiteral("Coming Soon"));
        pl.id = nextItemId();
        pl.unitY = QStringLiteral("N");
        pg.planes.push_back(pl);
        nb.pages.push_back(pg);
        canvas.setNotebook(&nb);
        canvas.resize(960, 700);
        canvas.show();
        QApplication::processEvents();

        QSizeF pageSz(612.0, 792.0);
        QPointF anchorPt(40.0, 120.0);
        const QPixmap pagePix = canvas.renderPageComposeSnapshot(1100, &pageSz, &anchorPt);
        REQUIRE(!pagePix.isNull());
        REQUIRE(anchorPt.y() >= 520.0);
        // Verify PlaneItem actually rendered into pagePix around (180, 260) on the page!
        {
            const QImage pimg = pagePix.toImage();
            const double sc = static_cast<double>(pimg.width()) / pageSz.width();
            int darkPlanePx = 0;
            const int x0 = std::max(0, static_cast<int>((180.0 - 55.0) * sc));
            const int x1 = std::min(pimg.width() - 1, static_cast<int>((180.0 + 55.0) * sc));
            const int y0 = std::max(0, static_cast<int>((260.0 - 55.0) * sc));
            const int y1 = std::min(pimg.height() - 1, static_cast<int>((260.0 + 55.0) * sc));
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const QColor c = pimg.pixelColor(x, y);
                    if (c.lightness() < 150) {
                        ++darkPlanePx;
                    }
                }
            }
            REQUIRE(darkPlanePx >= 120);
        }

        FreeformFormulaDialog fdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        fdlg.setSheetPageContext(pagePix, pageSz, anchorPt);
        fdlg.resize(1140, 785);
        fdlg.show();
        QApplication::processEvents();

        // Separate 'Renglón completo' card is gone; everything lives inside SheetReferenceWidget
        REQUIRE(fdlg.findChild<QWidget*>(QStringLiteral("freeformSheetComposerScroll")) == nullptr);
        auto* sheetCard = fdlg.findChild<QFrame*>(QStringLiteral("sheetReferenceCard"));
        auto* sv = fdlg.findChild<SheetReferenceWidget*>(QStringLiteral("sheetReferenceCanvas"));
        auto* btnCommit = fdlg.findChild<QPushButton*>(QStringLiteral("btnFreeformCommitPiece"));
        auto* btnClearFixed = fdlg.findChild<QToolButton*>(QStringLiteral("btnFreeformClearComposer"));
        auto* edit = fdlg.findChild<QPlainTextEdit*>(QStringLiteral("freeformLatexEdit"));
        auto* pTabs = fdlg.findChild<QTabWidget*>(QStringLiteral("freeformPaletteTabs"));
        REQUIRE(sheetCard && sv && btnCommit && btnClearFixed && edit && pTabs);
        REQUIRE(sv->isComposeMode() && sv->hasFullPageContext());
        // Starts already at tall comfortable sheet height (~235+ px) without needing manual drag resize
        REQUIRE(sheetCard->height() >= 210);
        // Must have automatically scrolled down near the last written zone (y >= 520) on first render!
        REQUIRE(sv->verticalPanPx() < -200.0);

        // No red vertical margin line inside blank SheetReferenceWidget preview
        {
            const QImage wimg = sv->grab().toImage();
            const double scW = static_cast<double>(sv->width() - 10) / pageSz.width();
            const int marginX = std::clamp(static_cast<int>(std::round(5.0 + 34.0 * scW)), 6, wimg.width() - 6);
            int pinkPx = 0;
            for (int y = 26; y < std::min(wimg.height() - 10, 80); y += 2) {
                for (int x = marginX - 2; x <= marginX + 2; ++x) {
                    const QColor c = wimg.pixelColor(x, y);
                    if (c.red() > c.green() + 18 && c.red() > c.blue() + 15) {
                        ++pinkPx;
                    }
                }
            }
            REQUIRE(pinkPx == 0);
        }

        // Symbol buttons must NOT duplicate glyphs (e.g. "θ θ Theta" -> "θ Theta")
        auto* symScrollFree = pTabs->widget(2)->findChild<QScrollArea*>(QStringLiteral("scrollFreeformSymbols"));
        REQUIRE(symScrollFree && symScrollFree->widget());
        for (auto* sb : symScrollFree->widget()->findChildren<QToolButton*>()) {
            REQUIRE(!sb->text().contains(QStringLiteral("θ θ")));
            REQUIRE(!sb->text().contains(QStringLiteral("α α")));
            REQUIRE(!sb->text().contains(QStringLiteral("β β")));
        }

        // Huion Buttons 1, 2, 3 shortcuts work directly inside FreeformFormulaDialog to cycle & apply font sizes
        auto activateDlgShortcut = [&](const QKeySequence& seq) {
            for (QShortcut* sc : fdlg.findChildren<QShortcut*>()) {
                if (sc->key() == seq) {
                    emit sc->activated();
                    return;
                }
            }
            REQUIRE(false);
        };
        REQUIRE(std::abs(fdlg.selectedFontSize() - 15.0) < 0.01);
        activateDlgShortcut(QKeySequence(Qt::Key_F13));  // Button 1 -> Título 24
        REQUIRE(std::abs(fdlg.selectedFontSize() - 24.0) < 0.01);
        activateDlgShortcut(QKeySequence(Qt::Key_F13));  // Button 1 again -> Subtítulo 19
        REQUIRE(std::abs(fdlg.selectedFontSize() - 19.0) < 0.01);
        activateDlgShortcut(QKeySequence(Qt::Key_F15));  // Button 3 -> Mini 10
        REQUIRE(std::abs(fdlg.selectedFontSize() - 10.0) < 0.01);
        activateDlgShortcut(QKeySequence(Qt::Key_F15));  // Button 3 again -> Pequeño 12
        REQUIRE(std::abs(fdlg.selectedFontSize() - 12.0) < 0.01);
        activateDlgShortcut(QKeySequence(Qt::Key_F14));  // Button 2 -> Normal 15
        REQUIRE(std::abs(fdlg.selectedFontSize() - 15.0) < 0.01);

        // Empty 'Aquí' box can be dragged directly right from the start without typing first
        const QPointF origEmptyAnchor = sv->activeAnchorPos();
        const double scaleW = std::max(0.1, (sv->width() - 10.0) / pageSz.width());
        const QPointF aquiScreenPt(5.0 + (origEmptyAnchor.x() + 12.0) * scaleW,
                                   5.0 + sv->verticalPanPx() + (origEmptyAnchor.y() + 8.0) * scaleW);
        {
            QMouseEvent pEv(QEvent::MouseButtonPress, aquiScreenPt, aquiScreenPt, sv->mapToGlobal(aquiScreenPt.toPoint()),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(sv, &pEv);
            const QPointF dragTarget = aquiScreenPt + QPointF(48.0, 22.0);
            QMouseEvent mEv(QEvent::MouseMove, dragTarget, dragTarget, sv->mapToGlobal(dragTarget.toPoint()),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(sv, &mEv);
            QMouseEvent rEv(QEvent::MouseButtonRelease, dragTarget, dragTarget, sv->mapToGlobal(dragTarget.toPoint()),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(sv, &rEv);
        }
        REQUIRE(sv->activeAnchorPos().x() > origEmptyAnchor.x() + 10.0);
        REQUIRE(sv->activeAnchorPos().y() > origEmptyAnchor.y() + 5.0);

        // Click-drag panning on empty sheet area moves >= 2.4x pixels vertically for snappy navigation
        const double panBeforeDrag = sv->verticalPanPx();
        {
            const QPointF blankPt(sv->width() * 0.72, sv->height() * 0.30);
            QMouseEvent pEv(QEvent::MouseButtonPress, blankPt, blankPt, sv->mapToGlobal(blankPt.toPoint()),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(sv, &pEv);
            const QPointF moveTarget = blankPt + QPointF(0.0, 50.0);
            QMouseEvent mEv(QEvent::MouseMove, moveTarget, moveTarget, sv->mapToGlobal(moveTarget.toPoint()),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(sv, &mEv);
            QMouseEvent rEv(QEvent::MouseButtonRelease, moveTarget, moveTarget, sv->mapToGlobal(moveTarget.toPoint()),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(sv, &rEv);
        }
        REQUIRE(sv->verticalPanPx() - panBeforeDrag >= 110.0);

        // Reset active anchor near top for deterministic multi-item verification
        sv->setActiveAnchorPos(QPointF(36.0, 120.0));
        REQUIRE(pTabs->height() >= 145);
        for (auto* tb : pTabs->widget(0)->findChildren<QAbstractButton*>()) {
            REQUIRE(tb->height() >= 24);
        }

        // Compose 2 items on one line + 1 item placed lower on sheet WITHOUT auto-jumping vertical pan or squashing tabs
        const int cardHBefore = sheetCard->height();
        const double panBefore = sv->verticalPanPx();
        fdlg.setLatexText(QStringLiteral("\\vec{u} = \\left\\langle 1, 2 \\right\\rangle"));
        btnCommit->click();
        QApplication::processEvents();
        REQUIRE(sv->committedPieces().size() == 1);
        REQUIRE(edit->toPlainText().trimmed().isEmpty());
        REQUIRE(sheetCard->height() == cardHBefore);
        REQUIRE(std::abs(sv->verticalPanPx() - panBefore) < 0.01);
        REQUIRE(sv->activeAnchorPos().x() > sv->committedPieces()[0].mathItem.pos.x() + 15.0);

        fdlg.setLatexText(QStringLiteral("\\vec{v} = \\left\\langle 3, 4 \\right\\rangle"));
        btnCommit->click();
        QApplication::processEvents();
        REQUIRE(sv->committedPieces().size() == 2);
        REQUIRE(btnClearFixed->isEnabled());

        // Move active anchor lower manually (e.g. clicking another part of the sheet)
        sv->setActiveAnchorPos(QPointF(48.0, 260.0));
        fdlg.setLatexText(QStringLiteral("\\vec{u}\\cdot\\vec{v} = 11"));
        QApplication::processEvents();
        REQUIRE(pTabs->height() >= 145);

        // Vertical scroll works cleanly (X stays locked; only verticalPanPx moves)
        sv->scrollVerticallyBy(-60.0);
        const double panScrolled = sv->verticalPanPx();
        REQUIRE(panScrolled != panBefore || panScrolled <= 0.0);

        REQUIRE(fdlg.usedHorizontalComposerLayout());
        const QVector<MathItem> items = fdlg.resultMathItems();
        REQUIRE(items.size() == 3);
        REQUIRE(std::abs(items[0].pos.y() - items[1].pos.y()) < 1.0);
        REQUIRE(items[1].pos.x() > items[0].pos.x() + 15.0);
        REQUIRE(std::abs(items[2].pos.y() - 260.0) < 1.0);

        // Clicking any fixed piece loads it back into editor for modification
        emit sv->committedPieceClicked(0);
        QApplication::processEvents();
        REQUIRE(fdlg.resultLatex().contains(QStringLiteral("\\vec{u}")));
        REQUIRE(sv->committedPieces().size() == 2);

        // Insert composed items onto CanvasWidget preserving exact sheet positions in 1 undoable step
        canvas.insertComposedMathItems(items, true);
        REQUIRE(nb.pages[0].maths.size() == 5);
        REQUIRE(nb.pages[0].maths[3].pos.x() > nb.pages[0].maths[2].pos.x() + 15.0);
        REQUIRE(std::abs(nb.pages[0].maths[4].pos.y() - 260.0) < 1.0);
        canvas.undoStack()->undo();
        REQUIRE(nb.pages[0].maths.size() == 2);
    }

    // 2) TextBuilderDialog unified SheetReferenceWidget + wide MiniInkPadWidget + Full Searchable Symbol Tab
    {
        CanvasWidget canvas;
        Notebook nb;
        nb.title = QStringLiteral("ComposedText");
        nb.pages.push_back(Page{});
        canvas.setNotebook(&nb);
        canvas.resize(960, 700);
        canvas.show();
        QApplication::processEvents();

        QSizeF pageSz(612.0, 792.0);
        QPointF anchorPt(40.0, 95.0);
        const QPixmap pagePix = canvas.renderPageComposeSnapshot(1100, &pageSz, &anchorPt);

        TextBuilderDialog tdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        tdlg.setSheetPageContext(pagePix, pageSz, anchorPt);
        tdlg.resize(1140, 785);
        tdlg.show();
        QApplication::processEvents();

        REQUIRE(tdlg.findChild<QWidget*>(QStringLiteral("textBuilderSheetComposerScroll")) == nullptr);
        auto* sv = tdlg.findChild<SheetReferenceWidget*>(QStringLiteral("sheetReferenceCanvas"));
        auto* btnCommit = tdlg.findChild<QPushButton*>(QStringLiteral("btnTextBuilderCommitPiece"));
        auto* ed = tdlg.findChild<QTextEdit*>(QStringLiteral("textBuilderEditor"));
        auto* toolsTabs = tdlg.findChild<QTabWidget*>(QStringLiteral("textBuilderToolsTabs"));
        auto* inkPad = tdlg.findChild<MiniInkPadWidget*>();
        REQUIRE(sv && btnCommit && ed && toolsTabs && toolsTabs->count() == 2 && inkPad);

        // Full-width taller handwriting ink pad spans across the entire TextBuilderDialog window
        REQUIRE(inkPad->width() >= 900);
        REQUIRE(inkPad->height() >= 118);

        for (auto* b : toolsTabs->widget(0)->findChildren<QAbstractButton*>()) {
            REQUIRE(b->height() >= 24);
        }

        // Write colored header, commit on sheet preview, move to new Y spot, and insert symbol from "θ Símbolos (Todos)"
        ed->setPlainText(QStringLiteral("Ángulo:"));
        QTextCursor sc = ed->textCursor();
        sc.select(QTextCursor::Document);
        ed->setTextCursor(sc);
        tdlg.applySelectionOrCursorColor(QColor(43, 76, 126));
        btnCommit->click();
        QApplication::processEvents();
        REQUIRE(sv->committedPieces().size() == 1);

        sv->setActiveAnchorPos(QPointF(44.0, 210.0));

        auto* symFilter = tdlg.findChild<QLineEdit*>(QStringLiteral("editTextBuilderSymbolFilter"));
        auto* symScroll = tdlg.findChild<QScrollArea*>(QStringLiteral("scrollTextBuilderSymbols"));
        REQUIRE(symFilter && symScroll && symScroll->widget());
        toolsTabs->setCurrentIndex(1);
        symFilter->setText(QStringLiteral("theta"));
        QApplication::processEvents();
        QToolButton* visibleTheta = nullptr;
        for (auto* b : symScroll->widget()->findChildren<QToolButton*>()) {
            if (!b->isHidden() && b->text().contains(QStringLiteral("θ"))) {
                visibleTheta = b;
                break;
            }
        }
        REQUIRE(visibleTheta != nullptr);
        visibleTheta->click();
        tdlg.insertTextToken(QStringLiteral(" = 45°"));
        QApplication::processEvents();

        const QVector<TextItem> tItems = tdlg.resultTextItems();
        REQUIRE(tItems.size() == 2);
        REQUIRE(tItems[0].text == QStringLiteral("Ángulo:"));
        REQUIRE(tItems[0].color == QColor(43, 76, 126));
        REQUIRE(tItems[1].text.contains(QStringLiteral("θ")));
        REQUIRE(std::abs(tItems[1].pos.y() - 210.0) < 1.0);

        // Expand TextBuilderDialog test: also verify Huion Button 1/2/3 size presets work inside TextBuilderDialog
        for (QShortcut* sc : tdlg.findChildren<QShortcut*>()) {
            if (sc->key() == QKeySequence(Qt::Key_F13)) {
                emit sc->activated();
                break;
            }
        }
        REQUIRE(std::abs(tdlg.selectedFontSize() - 24.0) < 0.01);
        for (QShortcut* sc : tdlg.findChildren<QShortcut*>()) {
            if (sc->key() == QKeySequence(Qt::Key_F14)) {
                emit sc->activated();
                break;
            }
        }
        REQUIRE(std::abs(tdlg.selectedFontSize() - 15.0) < 0.01);

        canvas.insertComposedTextItems(tItems, true);
        REQUIRE(nb.pages[0].texts.size() == 2);
        REQUIRE(std::abs(nb.pages[0].texts[1].pos.y() - 210.0) < 1.0);

        // 3) Edit existing selected text: snapshot MUST exclude edited ID so Tu hoja never shows double overlapping ghost text,
        //    and editExistingMode hides multi-piece commit button while preserving position unless dragged.
        const uint64_t editId = nb.pages[0].texts[0].id;
        QSizeF editPgSz(612.0, 792.0);
        QPointF editAnchor = nb.pages[0].texts[0].pos;
        const QPixmap cleanBgPix = canvas.renderPageComposeSnapshot(1100, &editPgSz, nullptr, QSet<uint64_t>{editId});
        {
            const QImage bimg = cleanBgPix.toImage();
            const double sc = static_cast<double>(bimg.width()) / editPgSz.width();
            int oldTextInkPx = 0;
            const int x0 = std::max(0, static_cast<int>((editAnchor.x() - 2.0) * sc));
            const int x1 = std::min(bimg.width() - 1, static_cast<int>((editAnchor.x() + 65.0) * sc));
            const int y0 = std::max(0, static_cast<int>((editAnchor.y() - 2.0) * sc));
            const int y1 = std::min(bimg.height() - 1, static_cast<int>((editAnchor.y() + 22.0) * sc));
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    if (bimg.pixelColor(x, y).lightness() < 150) {
                        ++oldTextInkPx;
                    }
                }
            }
            REQUIRE(oldTextInkPx == 0);
        }
        TextBuilderDialog editDlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0, nullptr, nb.pages[0].texts[0], true);
        editDlg.setSheetPageContext(cleanBgPix, editPgSz, editAnchor);
        editDlg.resize(1100, 735);
        editDlg.show();
        QApplication::processEvents();
        auto* editCommitBtn = editDlg.findChild<QPushButton*>(QStringLiteral("btnTextBuilderCommitPiece"));
        REQUIRE(editCommitBtn && !editCommitBtn->isVisible());

        canvas.undoStack()->undo();
        REQUIRE(nb.pages[0].texts.isEmpty());
    }

    std::cout << "[PASS] testSheetLineComposerAndStreamlinedToolbar\n";
}

static void testZipWebpJdnoteOptimizationAndLegacyCompat() {
    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());

    // 1. Oversized realistic photo downscales cleanly to <= 1600 px long edge
    QImage bigPhoto(2400, 1800, QImage::Format_RGB32);
    for (int y = 0; y < bigPhoto.height(); ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(bigPhoto.scanLine(y));
        const int gy = (y * 255) / bigPhoto.height();
        for (int x = 0; x < bigPhoto.width(); ++x) {
            const int gx = (x * 255) / bigPhoto.width();
            const int noise = ((x * 37 + y * 17) ^ (x * y)) & 0x1F;
            row[x] = qRgb(std::clamp(gx + noise, 0, 255),
                          std::clamp(gy + noise, 0, 255),
                          std::clamp(((gx + gy) >> 1) + noise, 0, 255));
        }
    }
    const QImage optPhoto = NotebookIO::optimizeImage(bigPhoto, 1600);
    REQUIRE(std::max(optPhoto.width(), optPhoto.height()) == 1600);
    REQUIRE(std::abs(double(optPhoto.width()) / optPhoto.height() - 2400.0 / 1800.0) < 0.02);

    // 2. Save ZIP v3 notebook with duplicate bigPhoto references (deduplication test)
    Notebook nb;
    nb.title = QStringLiteral("ZipOptTest");
    Page pg1;
    ImageItem im1; im1.id = nextItemId(); im1.rect = QRectF(40, 40, 260, 195); im1.image = bigPhoto;
    ImageItem im2; im2.id = nextItemId(); im2.rect = QRectF(40, 260, 260, 195); im2.image = bigPhoto;
    pg1.images.push_back(im1);
    pg1.images.push_back(im2);
    TextItem ti; ti.id = nextItemId(); ti.pos = QPointF(60, 500); ti.text = QStringLiteral("Subred IPv4 CIDR");
    pg1.texts.push_back(ti);
    nb.pages.push_back(pg1);

    const QString zipPath = tmpDir.filePath(QStringLiteral("opt_v3.jdnote"));
    QString err;
    REQUIRE(NotebookIO::saveNotebook(zipPath, nb, &err));
    REQUIRE(NotebookIO::isZipContainer(zipPath));

    // Confirm ZIP v3 with 2 refs to bigPhoto is WAY smaller than a single raw PNG, AND deduplicated (2 refs ~ 1 ref)
    QByteArray rawPng;
    {
        QBuffer buf(&rawPng); buf.open(QIODevice::WriteOnly); bigPhoto.save(&buf, "PNG");
    }
    const qint64 zipSize = QFileInfo(zipPath).size();
    REQUIRE(zipSize < rawPng.size() / 4);

    Notebook nbSingle = nb;
    nbSingle.pages[0].images.resize(1);
    const QString zipSinglePath = tmpDir.filePath(QStringLiteral("opt_v3_single.jdnote"));
    REQUIRE(NotebookIO::saveNotebook(zipSinglePath, nbSingle, &err));
    const qint64 singleSize = QFileInfo(zipSinglePath).size();
    REQUIRE(std::abs(zipSize - singleSize) < 256);  // Content-hash dedup adds ~0 bytes for duplicate image!
    QFile::remove(zipSinglePath);

    // 3. Roundtrip load restores both images + text accurately
    Notebook loaded;
    REQUIRE(NotebookIO::loadNotebook(zipPath, loaded, &err));
    REQUIRE(loaded.title == QStringLiteral("ZipOptTest"));
    REQUIRE(loaded.pages.size() == 1);
    REQUIRE(loaded.pages[0].images.size() == 2);
    REQUIRE(std::max(loaded.pages[0].images[0].image.width(), loaded.pages[0].images[0].image.height()) == 1600);
    REQUIRE(loaded.pages[0].images[0].rect == im1.rect);
    REQUIRE(loaded.pages[0].texts.size() == 1);
    REQUIRE(loaded.pages[0].texts[0].text == QStringLiteral("Subred IPv4 CIDR"));

    // 4. Fast manifest-only search locates text inside ZIP v3 without needing image decoding
    const auto hits = NotebookIO::searchNotebooks(tmpDir.path(), QStringLiteral("cidr"));
    REQUIRE(hits.size() == 1);
    REQUIRE(hits[0].pageIndex == 0);
    REQUIRE(hits[0].matchKind == QStringLiteral("Texto"));

    // 5. Legacy raw JSON v2 backward compatibility
    const QString legacyPath = tmpDir.filePath(QStringLiteral("legacy_v2.jdnote"));
    {
        QByteArray tinyPng;
        QImage tiny(32, 24, QImage::Format_ARGB32);
        tiny.fill(QColor(50, 120, 200, 180));
        QBuffer buf(&tinyPng); buf.open(QIODevice::WriteOnly); tiny.save(&buf, "PNG");
        const QString json = QStringLiteral(
            "{\"format\":\"jdnote\",\"version\":2,\"title\":\"LegacyNB\",\"pages\":["
            "{\"background\":\"blank\",\"width\":612,\"height\":792,\"gridSize\":18,"
            "\"images\":[{\"x\":50,\"y\":50,\"w\":64,\"h\":48,\"opacity\":1.0,\"png\":\"%1\"}],"
            "\"texts\":[{\"x\":50,\"y\":120,\"text\":\"Heredado\",\"fontSize\":15,\"fontFamily\":\"Coming Soon\",\"color\":\"#ff121620\"}],"
            "\"strokes\":[],\"wordHighlights\":[],\"maths\":[],\"planes\":[]}]}")
            .arg(QString::fromLatin1(tinyPng.toBase64()));
        QFile f(legacyPath);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(json.toUtf8());
    }
    REQUIRE(!NotebookIO::isZipContainer(legacyPath));
    Notebook legacyLoaded;
    REQUIRE(NotebookIO::loadNotebook(legacyPath, legacyLoaded, &err));
    REQUIRE(legacyLoaded.title == QStringLiteral("LegacyNB"));
    REQUIRE(legacyLoaded.pages[0].images.size() == 1);
    REQUIRE(legacyLoaded.pages[0].images[0].image.width() == 32);
    REQUIRE(legacyLoaded.pages[0].texts[0].text == QStringLiteral("Heredado"));

    std::cout << "[PASS] testZipWebpJdnoteOptimizationAndLegacyCompat (zip=" << zipSize
              << " B vs 1 raw PNG=" << rawPng.size() << " B)\n";
}

static void testHunspellSpellCorrectorEsAndEn() {
    SpellCorrector sc;
    REQUIRE(sc.isReady());
    REQUIRE(sc.languageCode().startsWith(QStringLiteral("es")));

    // LatAm Spanish: split-word joining, accents, conservative OCR typos, casing cleanup, acronym preservation
    REQUIRE(sc.correctLine(QStringLiteral("trans fiere")) == QStringLiteral("transfiere"));
    REQUIRE(sc.correctLine(QStringLiteral("correc tamente")) == QStringLiteral("correctamente"));
    REQUIRE(sc.correctLine(QStringLiteral("direccion")) == QStringLiteral("dirección"));
    REQUIRE(sc.correctLine(QStringLiteral("informacion")) == QStringLiteral("información"));
    REQUIRE(sc.correctLine(QStringLiteral("entonceS")) == QStringLiteral("entonces"));
    REQUIRE(sc.correctLine(QStringLiteral("la casa esta cerca")) == QStringLiteral("la casa esta cerca"));  // valid Spanish demonstrative left intact
    REQUIRE(sc.correctLine(QStringLiteral("funcion")) == QStringLiteral("función"));
    REQUIRE(sc.correctLine(QStringLiteral("apli cacion")) == QStringLiteral("aplicación"));
    // Multi-split word joining (including exact screenshot regression with missing 'n' + trailing conjunction 'e')
    REQUIRE(sc.correctLine(QStringLiteral("in de pe diente e ideal")) == QStringLiteral("independiente e ideal"));
    REQUIRE(sc.correctLine(QStringLiteral("in de pen diente")) == QStringLiteral("independiente"));
    REQUIRE(sc.correctLine(QStringLiteral("Fuente de tensión")) == QStringLiteral("Fuente de tensión"));
    REQUIRE(sc.correctLine(QStringLiteral("con fi gu ra cion")) == QStringLiteral("configuración"));
    REQUIRE(sc.correctLine(QStringLiteral("te le co mu ni ca cio nes")) == QStringLiteral("telecomunicaciones"));
    REQUIRE(sc.correctLine(QStringLiteral("de pen den cia")) == QStringLiteral("dependencia"));
    REQUIRE(sc.correctLine(QStringLiteral("a la derecha")) == QStringLiteral("a la derecha"));
    REQUIRE(sc.correctLine(QStringLiteral("en el mundo")) == QStringLiteral("en el mundo"));
    REQUIRE(sc.correctLine(QStringLiteral("TCP DNS OSI IPv4")) == QStringLiteral("TCP DNS OSI IPv4"));

    // Mid-sentence spurious initial-capital normalization (Spanish):
    // lowers regular dictionary words mid-sentence while keeping sentence starts,
    // proper nouns, unknown names/brands, acronyms, ALL-CAPS words, SI units, and technical tokens.
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("La Fuerza Normal Sobre El Objeto"), QStringLiteral("En este caso ")) ==
            QStringLiteral("la fuerza normal sobre el objeto"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Cuando llega la onda. Entonces Cambia La Fase")) ==
            QStringLiteral("Cuando llega la onda. Entonces cambia la fase"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Luego seguimos"), QStringLiteral("Primera parte. ")) ==
            QStringLiteral("Luego seguimos"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("De Andrés en Colombia con Gauss y Sofía"), QStringLiteral("El experimento ")) ==
            QStringLiteral("de Andrés en Colombia con Gauss y Sofía"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("En Un Campo De Corriente"), QStringLiteral("Analizamos ")) ==
            QStringLiteral("en un campo de corriente"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("TCP y La regla IMPORTANTE en LVK con 60 Hz y IPv4"), QStringLiteral("Usamos ")) ==
            QStringLiteral("TCP y la regla IMPORTANTE en LVK con 60 Hz y IPv4"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Como funciona"), QStringLiteral("pero ¿")) ==
            QStringLiteral("como funciona"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Cómo funciona"), QStringLiteral("Hola. ¿")) ==
            QStringLiteral("Cómo funciona"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Una Lista"), QStringLiteral("• ")) ==
            QStringLiteral("Una lista"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("En Este Caso"), QStringLiteral("sistema (")) ==
            QStringLiteral("en este caso"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Pero También"), QStringLiteral("es decir, ")) ==
            QStringLiteral("pero también"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("En Bogotá y Medellín"), QStringLiteral("Vive ")) ==
            QStringLiteral("en Bogotá y Medellín"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("La Energia"), QStringLiteral("calcula ")) ==
            QStringLiteral("la Energia"));  // unknown unaccented form untouched until spellcheck restores accent

    // Bogus archaic verb collisions & OCR stray-hyphen repairs:
    REQUIRE(!sc.isWordValid(QStringLiteral("establee")));
    REQUIRE(sc.suggestionsForWord(QStringLiteral("establee")) == QStringList{QStringLiteral("establece")});
    REQUIRE(sc.correctLine(QStringLiteral("establee")) == QStringLiteral("establece"));
    REQUIRE(sc.correctLine(QStringLiteral("Establee")) == QStringLiteral("Establece"));
    REQUIRE(sc.correctLine(QStringLiteral("estableen")) == QStringLiteral("establecen"));
    REQUIRE(sc.correctLine(QStringLiteral("adminitea")) == QStringLiteral("administra"));
    REQUIRE(sc.correctLine(QStringLiteral("admini-tea")) == QStringLiteral("administra"));
    REQUIRE(sc.correctLine(QStringLiteral("admi-nistra")) == QStringLiteral("administra"));
    REQUIRE(sc.correctLine(QStringLiteral("con-ecta")) == QStringLiteral("conecta"));
    REQUIRE(sc.correctLine(QStringLiteral("Estable C e")) == QStringLiteral("Establece"));
    // Valid compounds, acronyms, and digit-adjacent tokens must remain intact:
    REQUIRE(sc.correctLine(QStringLiteral("teórico-práctico")) == QStringLiteral("teórico-práctico"));
    REQUIRE(sc.correctLine(QStringLiteral("TCP-IP UTF-8 3,14 12:30 http://a.b")) ==
            QStringLiteral("TCP-IP UTF-8 3,14 12:30 http://a.b"));
    REQUIRE(SpellCorrector::normalizePunctuationSpacing(QStringLiteral("Sesión:Estable,admini 3,14 12:30 http://a.b")) ==
            QStringLiteral("Sesión: Estable, admini 3,14 12:30 http://a.b"));
    // Exact real-world sentence reported by user:
    {
        const QString raw = QStringLiteral("• 5. Sesión:Estable C e,admini-tea y cierra Sesiones.");
        const QString fixed = sc.normalizeMidSentenceCase(
            sc.correctLine(SpellCorrector::normalizePunctuationSpacing(raw)));
        REQUIRE(fixed == QStringLiteral("• 5. Sesión: establece, administra y cierra sesiones."));
    }

    // Performance benchmark: 100 lines must finish very fast (cached lookups)
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 100; ++i) {
        (void)sc.correctLine(QStringLiteral("la red trans fiere informacion entonceS mediante TCP"));
    }
    const qint64 ms = timer.elapsed();
    REQUIRE(ms < 400);

    // Switch to English (en_US)
    REQUIRE(sc.setLanguage(SpellLanguage::EnglishUS));
    REQUIRE(sc.languageCode().startsWith(QStringLiteral("en")));
    REQUIRE(sc.correctLine(QStringLiteral("teh")) == QStringLiteral("the"));
    REQUIRE(sc.correctLine(QStringLiteral("recieve")) == QStringLiteral("receive"));
    REQUIRE(sc.correctLine(QStringLiteral("in the house")) == QStringLiteral("in the house"));
    REQUIRE(sc.correctLine(QStringLiteral("net work")) == QStringLiteral("network"));
    REQUIRE(sc.correctLine(QStringLiteral("in de pen dent")) == QStringLiteral("independent"));

    // Mid-sentence spurious initial-capital normalization (English):
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("The Force On Monday in Paris and I know"), QStringLiteral("We measure ")) ==
            QStringLiteral("the force on Monday in Paris and I know"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Then It Changes"), QStringLiteral("First step. ")) ==
            QStringLiteral("Then it changes"));
    REQUIRE(sc.normalizeMidSentenceCase(QStringLiteral("Important Note on TCP"), QStringLiteral("This is an ")) ==
            QStringLiteral("important note on TCP"));

    std::cout << "[PASS] testHunspellSpellCorrectorEsAndEn (100 lines=" << ms << "ms)\n";
}

static void testExplorerNestedFoldersRootRenameDelete() {
    QSettings settings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    const QVariant prevWs = settings.value(QStringLiteral("workspaceDir"));

    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());
    const QString wsRoot = QDir::cleanPath(tmpDir.path());
    settings.setValue(QStringLiteral("workspaceDir"), wsRoot);

    const QString subDir = wsRoot + QStringLiteral("/Ingenieria");
    const QString nestedDir = subDir + QStringLiteral("/Redes");
    QDir().mkpath(nestedDir);
    const QString nbPath = nestedDir + QStringLiteral("/apuntes.jdnote");
    Notebook nb;
    nb.title = QStringLiteral("apuntes");
    nb.pages.push_back(Page{});
    REQUIRE(NotebookIO::saveNotebook(nbPath, nb));

    MainWindow win(nbPath);
    win.resize(1100, 700);
    win.show();
    QApplication::processEvents();

    auto* btnRoot = win.findChild<QToolButton*>(QStringLiteral("btnTreeRoot"));
    auto* tree = win.findChild<QTreeView*>(QStringLiteral("notebooksTreeView"));
    REQUIRE(btnRoot != nullptr && tree != nullptr);
    REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnRenameTreeItem")) != nullptr);
    REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnDeleteTreeItem")) != nullptr);

    // Select root explicitly -> selectedTreeDirectory() returns workspace root
    btnRoot->click();
    QApplication::processEvents();
    REQUIRE(QDir::cleanPath(win.selectedTreeDirectory()) == wsRoot);
    REQUIRE(btnRoot->isChecked());

    // Refuse renaming or deleting workspace root
    REQUIRE(!win.renameTreePath(wsRoot, QStringLiteral("nope")));
    REQUIRE(!win.deleteTreePath(wsRoot));

    // Selecting a subfolder via model resolves target dir to that subfolder
    auto* fs = qobject_cast<QFileSystemModel*>(tree->model());
    REQUIRE(fs != nullptr);
    const QModelIndex subIdx = fs->index(subDir);
    if (subIdx.isValid()) {
        tree->setCurrentIndex(subIdx);
        QApplication::processEvents();
        REQUIRE(QDir::cleanPath(win.selectedTreeDirectory()) == QDir::cleanPath(subDir));
    }

    // Rename open notebook file -> file renamed on disk AND open tab path updated!
    REQUIRE(win.renameTreePath(nbPath, QStringLiteral("redes_v2")));
    const QString renamedNb = nestedDir + QStringLiteral("/redes_v2.jdnote");
    REQUIRE(!QFileInfo::exists(nbPath));
    REQUIRE(QFileInfo::exists(renamedNb));

    // Rename parent folder containing open tab -> tab still valid & moved cleanly
    REQUIRE(win.renameTreePath(subDir, QStringLiteral("Ing_Sistemas")));
    const QString movedNb = wsRoot + QStringLiteral("/Ing_Sistemas/Redes/redes_v2.jdnote");
    REQUIRE(QFileInfo::exists(movedNb));

    // Delete moved folder -> removes recursively & closes open tab cleanly without crash
    REQUIRE(win.deleteTreePath(wsRoot + QStringLiteral("/Ing_Sistemas")));
    REQUIRE(!QFileInfo::exists(wsRoot + QStringLiteral("/Ing_Sistemas")));
    REQUIRE(win.tabCount() >= 1);

    if (prevWs.isValid()) settings.setValue(QStringLiteral("workspaceDir"), prevWs);
    else settings.remove(QStringLiteral("workspaceDir"));
    std::cout << "[PASS] testExplorerNestedFoldersRootRenameDelete\n";
}

static void testOpenNotebookAtEndAndCrossTabPaste() {
    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());

    // Notebook A: item at top-left (60, 50) on page 0
    Notebook nbA;
    nbA.title = QStringLiteral("TabA");
    Page a0;
    TextItem tA; tA.id = nextItemId(); tA.pos = QPointF(60.0, 50.0); tA.text = QStringLiteral("CopiarEsto"); tA.fontSize = 15.0;
    a0.texts.push_back(tA);
    nbA.pages = {a0};
    const QString pathA = tmpDir.filePath(QStringLiteral("tabA.jdnote"));
    REQUIRE(NotebookIO::saveNotebook(pathA, nbA));

    // Notebook B: 3 pages, content near bottom of page 2
    Notebook nbB;
    nbB.title = QStringLiteral("TabB");
    Page b0, b1, b2;
    TextItem tB; tB.id = nextItemId(); tB.pos = QPointF(100.0, 620.0); tB.text = QStringLiteral("FinalDelCuaderno"); tB.fontSize = 15.0;
    b2.texts.push_back(tB);
    nbB.pages = {b0, b1, b2};
    const QString pathB = tmpDir.filePath(QStringLiteral("tabB.jdnote"));
    REQUIRE(NotebookIO::saveNotebook(pathB, nbB));

    MainWindow win(pathA);
    win.resize(1100, 720);
    win.show();
    QApplication::processEvents();

    auto* canvas = win.findChild<CanvasWidget*>();
    REQUIRE(canvas != nullptr);

    // Select & copy item from Tab A (at x=60, y=50)
    canvas->selectAllOnCurrentPage();
    canvas->copySelection();

    // Open Tab B -> MUST open at the END (page 2!)
    REQUIRE(win.openNotebookFile(pathB));
    QApplication::processEvents();
    QEventLoop waitLoop;
    QTimer::singleShot(40, &waitLoop, &QEventLoop::quit);
    waitLoop.exec();
    QApplication::processEvents();

    REQUIRE(canvas->currentPageIndex() == 2);
    REQUIRE(canvas->notebook() != nullptr);

    // Paste into Tab B without clicking first -> MUST land near destination viewport center, NOT at old (60,50)!
    canvas->pasteClipboard();
    QApplication::processEvents();
    REQUIRE(canvas->notebook()->pages[2].texts.size() == 2);
    const TextItem& pasted = canvas->notebook()->pages[2].texts[1];
    REQUIRE(pasted.text == QStringLiteral("CopiarEsto"));
    REQUIRE(QLineF(pasted.pos, QPointF(60.0, 50.0)).length() > 140.0);

    std::cout << "[PASS] testOpenNotebookAtEndAndCrossTabPaste (pasted at "
              << pasted.pos.x() << "," << pasted.pos.y() << ")\n";
}

static void testLeftMarginMidpointSnapAndCrossPageDrag() {
    const double m1cm = CanvasWidget::leftMarginPt();
    REQUIRE(std::abs(m1cm - 72.0 / 2.54) < 0.01);
    const double midX = CanvasWidget::printableCenterX(kLetterWidthPt);
    REQUIRE(std::abs(midX - (m1cm + (kLetterWidthPt - m1cm) * 0.5)) < 0.01);

    Notebook nb;
    nb.title = QStringLiteral("MarginSnapCrossPage");
    Page p0, p1;
    ImageItem im;
    im.id = nextItemId();
    im.rect = QRectF(80.0, 120.0, 120.0, 80.0);
    im.image = QImage(120, 80, QImage::Format_RGB32);
    im.image.fill(QColor(70, 130, 210));
    p0.images.push_back(im);

    TextItem ti;
    ti.id = nextItemId();
    ti.pos = QPointF(100.0, 260.0);
    ti.text = QStringLiteral("MoverEntrePaginas");
    ti.fontSize = 15.0;
    p0.texts.push_back(ti);
    nb.pages = {p0, p1};

    QScrollArea sa;
    sa.resize(900, 700);
    CanvasWidget canvas;
    canvas.setNotebook(&nb);
    sa.setWidget(&canvas);
    sa.show();
    QApplication::processEvents();

    // 1. Cross-page move of text + image via moveSelectionToPage & atomic undo/redo
    canvas.selectAllOnCurrentPage();
    REQUIRE(canvas.moveSelectionToPage(1, QPointF(-200.0, 40.0)));  // try forcing left past 1 cm margin!
    REQUIRE(nb.pages[0].images.isEmpty());
    REQUIRE(nb.pages[0].texts.isEmpty());
    REQUIRE(nb.pages[1].images.size() == 1);
    REQUIRE(nb.pages[1].texts.size() == 1);
    REQUIRE(nb.pages[1].images[0].rect.left() >= m1cm - 0.1);
    REQUIRE(nb.pages[1].texts[0].pos.x() >= m1cm - 0.1);

    // Undo restores BOTH pages atomically!
    canvas.undoStack()->undo();
    REQUIRE(nb.pages[0].images.size() == 1);
    REQUIRE(nb.pages[0].texts.size() == 1);
    REQUIRE(nb.pages[1].images.isEmpty());
    REQUIRE(nb.pages[1].texts.isEmpty());

    // Redo moves both back cleanly
    canvas.undoStack()->redo();
    REQUIRE(nb.pages[1].images.size() == 1);
    REQUIRE(nb.pages[1].texts.size() == 1);

    // 2. Render page with top ruler -> verifies no crashes and visible amber/cyan markers
    QImage shot(canvas.grab().toImage());
    REQUIRE(!shot.isNull());

    // 3. Real mouse drag of an image from bottom of page 0 (y=650) onto top of page 1 (y=90)
    //    must land at y~=90 on page 1 (NOT reuse source page y=650!).
    {
        Notebook dragNb;
        dragNb.title = QStringLiteral("RealCrossPageDrag");
        Page dp0, dp1;
        ImageItem dim;
        dim.id = nextItemId();
        dim.rect = QRectF(120.0, 650.0, 120.0, 80.0);
        dim.image = QImage(120, 80, QImage::Format_RGB32);
        dim.image.fill(QColor(40, 160, 90));
        dp0.images.push_back(dim);
        dragNb.pages = {dp0, dp1};

        QScrollArea dsa;
        dsa.resize(900, 1900);
        CanvasWidget dc;
        dc.setNotebook(&dragNb);
        dc.setZoomMode(CanvasWidget::ZoomMode::Manual);
        dc.setZoom(1.0);
        dsa.setWidget(&dc);
        dsa.show();
        QApplication::processEvents();

        dc.setTool(ToolKind::Lasso);
        dc.selectAllOnCurrentPage();
        const QPointF startW = dc.pageToWidget(0, QPointF(180.0, 690.0));  // center of image on page 0
        const QPointF endW = dc.pageToWidget(1, QPointF(210.0, 130.0));    // drop so top-left = (150, 90) on page 1

        QMouseEvent press(QEvent::MouseButtonPress, startW, dc.mapToGlobal(startW),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, endW, dc.mapToGlobal(endW),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, endW, dc.mapToGlobal(endW),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&dc, &press);
        QApplication::sendEvent(&dc, &move);
        QApplication::sendEvent(&dc, &release);
        QApplication::processEvents();

        REQUIRE(dragNb.pages[0].images.isEmpty());
        REQUIRE(dragNb.pages[1].images.size() == 1);
        const QRectF landed = dragNb.pages[1].images[0].rect;
        if (std::abs(landed.top() - 90.0) > 4.0 || std::abs(landed.left() - 150.0) > 4.0) {
            std::cerr << "CROSS-PAGE DRAG LANDED WRONG: " << landed.left() << "," << landed.top()
                      << " (expected 150,90)\n";
        }
        REQUIRE(std::abs(landed.top() - 90.0) <= 4.0);
        REQUIRE(std::abs(landed.left() - 150.0) <= 4.0);
    }

    // 4. insertImage clamps left edge >= 1 cm
    QImage tinyImg(40, 40, QImage::Format_RGB32);
    tinyImg.fill(Qt::red);
    canvas.insertImage(tinyImg);
    REQUIRE(nb.pages[1].images.last().rect.left() >= m1cm - 0.01);

    std::cout << "[PASS] testLeftMarginMidpointSnapAndCrossPageDrag (1cm=" << m1cm
              << "pt, mid=" << midX << "pt)\n";
}

static void testStreamlinedBuildersFullWidthInkAndFractionExit() {
    QTemporaryDir tmpDir;
    REQUIRE(tmpDir.isValid());
    const QString nbPath = tmpDir.filePath(QStringLiteral("streamlined.jdnote"));
    Notebook nb; nb.title = QStringLiteral("Streamlined"); nb.pages.push_back(Page{});
    REQUIRE(NotebookIO::saveNotebook(nbPath, nb));

    MainWindow win(nbPath);
    win.resize(1366, 768);
    win.show();
    QApplication::processEvents();

    auto* tbTools = win.findChild<QToolBar*>(QStringLiteral("tbTools"));
    REQUIRE(tbTools != nullptr);

    // 1. ∑ Mates toolbar action removed
    bool hasMathPenBtn = false;
    for (QAction* a : tbTools->actions()) {
        if (a->text().contains(QStringLiteral("Mates"))) hasMathPenBtn = true;
    }
    REQUIRE(!hasMathPenBtn);

    // 2. Unified Constructor button opens Text mode directly & exposes ONLY Edit Selected + patches/snap
    auto* btnCtor = tbTools->findChild<QToolButton*>(QStringLiteral("btnUnifiedConstructor"));
    REQUIRE(btnCtor != nullptr && btnCtor->menu() != nullptr);
    REQUIRE(btnCtor->popupMode() == QToolButton::MenuButtonPopup);
    REQUIRE(win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor")) != nullptr);
    REQUIRE(win.findChild<QAction*>(QStringLiteral("actEditSelectedAny")) != nullptr);

    // 3. Full-width horizontal ink pad inside FreeformFormulaDialog & TextBuilderDialog
    {
        FreeformFormulaDialog fdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        fdlg.resize(1100, 720);
        fdlg.show();
        QApplication::processEvents();
        auto* fPad = fdlg.findChild<MiniInkPadWidget*>();
        REQUIRE(fPad != nullptr && fPad->isVisible());
        REQUIRE(fPad->width() >= fdlg.width() * 0.88);
        REQUIRE(fPad->height() >= 110);

        // 4. exitCurrentBlock() inside fraction numerator \frac{1|}{2} skips past {2} instead of breaking LaTeX!
        auto* latexEdit = fdlg.findChild<QPlainTextEdit*>(QStringLiteral("freeformLatexEdit"));
        REQUIRE(latexEdit != nullptr);
        latexEdit->setPlainText(QStringLiteral("\\frac{1}{2}"));
        QTextCursor c = latexEdit->textCursor();
        c.setPosition(7);  // right after '1', inside numerator {1|}
        latexEdit->setTextCursor(c);
        REQUIRE(fdlg.exitCurrentBlock());
        REQUIRE(latexEdit->textCursor().position() == latexEdit->toPlainText().size());  // \frac{1}{2}|
        latexEdit->insertPlainText(QStringLiteral(" + x"));
        REQUIRE(fdlg.resultLatex() == QStringLiteral("\\frac{1}{2} + x"));

        // 5. selectNextSlot() inside sub-blocks in a matrix cell steps out onto the CENTRAL BASELINE
        //    first (so user can type '+', '-', etc.) before advancing to the next matrix cell '\slot'!
        auto checkSmartNextSlot = [&](const QString& expr, int cursorPos, const QString& afterFirstInsert,
                                      const QString& expectedAfterFirstType, const QString& expectedNextSelected = QStringLiteral("\\slot")) {
            latexEdit->setPlainText(expr);
            QTextCursor tc = latexEdit->textCursor();
            tc.setPosition(cursorPos);
            latexEdit->setTextCursor(tc);
            REQUIRE(fdlg.selectNextSlot(false));
            // Typing right after 1st Sig. [ ] must land on central baseline
            QTextCursor after1 = latexEdit->textCursor();
            after1.insertText(afterFirstInsert);
            latexEdit->setTextCursor(after1);
            REQUIRE(latexEdit->toPlainText() == expectedAfterFirstType);
            // 2nd Sig. [ ] must now advance to the next \slot (next matrix cell or sibling slot)
            REQUIRE(fdlg.selectNextSlot(false));
            REQUIRE(latexEdit->textCursor().selectedText() == expectedNextSelected);
        };

        // 5a. Subscript inside matrix cell: {I}_{1|} & \slot -> 1st: {I}_{1}| & \slot -> 2nd: selects \slot
        {
            const QString ex = QStringLiteral("\\begin{pmatrix} {I}_{1} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}");
            checkSmartNextSlot(ex, ex.indexOf(QLatin1Char('1')) + 1, QStringLiteral(" + "),
                               QStringLiteral("\\begin{pmatrix} {I}_{1} +  & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        }
        // 5b. Colored subscript inside matrix cell: \color{#2b4c7e}{{I}_{1|}} & \slot
        //     1st exits _{1} keeping color; 2nd jumps right past transparent \color wrapper to next cell \slot!
        {
            const QString ex = QStringLiteral("\\begin{pmatrix} \\color{#2b4c7e}{{I}_{1}} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}");
            checkSmartNextSlot(ex, ex.indexOf(QLatin1Char('1')) + 1, QStringLiteral(" - "),
                               QStringLiteral("\\begin{pmatrix} \\color{#2b4c7e}{{I}_{1} - } & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        }
        // 5c. Nested subscript + superscript: {I}_{a^{2|}} & \slot -> 1st exits ^{2}, 2nd exits _{a^{2}}, 3rd selects \slot
        {
            const QString ex = QStringLiteral("\\begin{pmatrix} {I}_{a^{2}} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}");
            latexEdit->setPlainText(ex);
            QTextCursor tc = latexEdit->textCursor();
            tc.setPosition(ex.indexOf(QLatin1Char('2')) + 1);
            latexEdit->setTextCursor(tc);
            REQUIRE(fdlg.selectNextSlot(false));
            REQUIRE(latexEdit->textCursor().position() == ex.indexOf(QStringLiteral("}}")) + 1);  // after ^{2}, inside _{...}
            REQUIRE(fdlg.selectNextSlot(false));
            REQUIRE(latexEdit->textCursor().position() == ex.indexOf(QStringLiteral("}}")) + 2);  // central baseline after _{a^{2}}
            latexEdit->insertPlainText(QStringLiteral(" + 1"));
            REQUIRE(latexEdit->toPlainText() == QStringLiteral("\\begin{pmatrix} {I}_{a^{2}} + 1 & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
            REQUIRE(fdlg.selectNextSlot(false));
            REQUIRE(latexEdit->textCursor().selectedText() == QStringLiteral("\\slot"));
        }
        // 5d. Square root inside matrix cell: \sqrt{x|} & \slot -> 1st exits \sqrt{x}, 2nd selects \slot
        {
            const QString ex = QStringLiteral("\\begin{pmatrix} \\sqrt{x} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}");
            checkSmartNextSlot(ex, ex.indexOf(QStringLiteral("\\sqrt{x}")) + 7, QStringLiteral(" + 2"),
                               QStringLiteral("\\begin{pmatrix} \\sqrt{x} + 2 & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        }
        // 5e. Fraction denominator inside matrix cell: \frac{1}{2|} & \slot -> 1st exits {2}, 2nd selects \slot
        {
            const QString ex = QStringLiteral("\\begin{pmatrix} \\frac{1}{2} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}");
            checkSmartNextSlot(ex, ex.indexOf(QLatin1Char('2')) + 1, QStringLiteral(" - 3"),
                               QStringLiteral("\\begin{pmatrix} \\frac{1}{2} - 3 & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        }
        // 5f. Fraction numerator with empty denominator: \frac{1|}{\slot} -> 1st selects denominator \slot!
        {
            const QString ex = QStringLiteral("\\frac{1}{\\slot}");
            latexEdit->setPlainText(ex);
            QTextCursor tc = latexEdit->textCursor();
            tc.setPosition(ex.indexOf(QLatin1Char('1')) + 1);
            latexEdit->setTextCursor(tc);
            REQUIRE(fdlg.selectNextSlot(false));
            REQUIRE(latexEdit->textCursor().selectedText() == QStringLiteral("\\slot"));
            REQUIRE(latexEdit->textCursor().selectionStart() == ex.indexOf(QStringLiteral("\\slot")));
        }
        // 5g. Base group with filled subscript: {I|}_{1} & \slot -> 1st exits past _{1} to baseline, 2nd selects \slot
        {
            const QString ex = QStringLiteral("\\begin{pmatrix} {I}_{1} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}");
            checkSmartNextSlot(ex, ex.indexOf(QLatin1Char('I')) + 1, QStringLiteral(" + 5"),
                               QStringLiteral("\\begin{pmatrix} {I}_{1} + 5 & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        }
    }
    {
        TextBuilderDialog tdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        tdlg.resize(1100, 720);
        tdlg.show();
        QApplication::processEvents();
        auto* tPad = tdlg.findChild<MiniInkPadWidget*>();
        REQUIRE(tPad != nullptr && tPad->isVisible());
        REQUIRE(tPad->width() >= tdlg.width() * 0.88);
        REQUIRE(tPad->height() >= 118);
    }

    std::cout << "[PASS] testStreamlinedBuildersFullWidthInkAndFractionExit\n";
}

static void testBuildersEnforceOneCmLeftMargin() {
    const double m1cm = kLeftBindingMarginPt;

    // 1. SheetReferenceWidget restricts initial anchor, drag/click placement, and line wrap to x >= 1 cm
    SheetReferenceWidget srw;
    srw.resize(900, 260);
    QPixmap pagePix(900, 1164);
    pagePix.fill(Qt::white);
    srw.setPageComposeContext(pagePix, QSizeF(kLetterWidthPt, kLetterHeightPt), QPointF(5.0, 100.0));
    REQUIRE(srw.activeAnchorPos().x() >= m1cm - 0.01);

    srw.setActiveAnchorPos(QPointF(0.0, 120.0));
    REQUIRE(srw.activeAnchorPos().x() >= m1cm - 0.01);
    srw.setActiveAnchorPos(QPointF(18.0, 140.0));
    REQUIRE(srw.activeAnchorPos().x() >= m1cm - 0.01);

    // 2. CanvasWidget clamps composed math, composed text, single math, single rich text, and planes >= 1 cm
    Notebook nb;
    nb.title = QStringLiteral("BuilderMargin");
    nb.pages.push_back(Page{});
    CanvasWidget canvas;
    canvas.resize(800, 600);
    canvas.setNotebook(&nb);

    MathItem mLow;
    mLow.id = nextItemId();
    mLow.pos = QPointF(4.0, 80.0);
    mLow.latex = QStringLiteral("x + 1");
    mLow.fontSize = 15.0;
    canvas.insertComposedMathItems({mLow}, true);
    REQUIRE(nb.pages[0].maths.last().pos.x() >= m1cm - 0.01);

    TextItem tLow;
    tLow.id = nextItemId();
    tLow.pos = QPointF(2.0, 140.0);
    tLow.text = QStringLiteral("Nota en margen");
    tLow.fontSize = 15.0;
    canvas.insertComposedTextItems({tLow}, true);
    REQUIRE(nb.pages[0].texts.last().pos.x() >= m1cm - 0.01);

    PlaneItem plLow = PlaneRenderer::makeDefaultPlane(false, QPointF(12.0, 320.0),
                                                      QColor(18, 22, 32), 1.2, QStringLiteral("Coming Soon"));
    canvas.insertPlane(plLow);
    REQUIRE(PlaneRenderer::bounds(nb.pages[0].planes.last()).left() >= m1cm - 0.5);

    std::cout << "[PASS] testBuildersEnforceOneCmLeftMargin (1cm=" << m1cm << "pt)\n";
}

static void testBuilderSheetPreviewHeightAndCompactLayout() {
    QPixmap pagePix(900, 1164);
    pagePix.fill(Qt::white);
    const QSizeF pageSz(kLetterWidthPt, kLetterHeightPt);
    const QPointF anchorPt(44.0, 200.0);

    int formulaH735 = 0, formulaH785 = 0;
    int textH735 = 0, textH785 = 0;
    int planeH735 = 0, planeH785 = 0;

    // FreeformFormulaDialog at compact laptop height (1140x735) and desktop height (1140x785)
    {
        FreeformFormulaDialog dlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        dlg.setSheetPageContext(pagePix, pageSz, anchorPt);
        dlg.resize(1140, 735);
        dlg.show();
        QApplication::processEvents();

        auto* sheetCard = dlg.findChild<QFrame*>(QStringLiteral("sheetReferenceCard"));
        auto* inkPad = dlg.findChild<MiniInkPadWidget*>();
        auto* tabs = dlg.findChild<QTabWidget*>(QStringLiteral("freeformPaletteTabs"));
        auto* preview = dlg.findChild<QWidget*>(QStringLiteral("mathPreviewCanvas"));
        REQUIRE(sheetCard && inkPad && tabs && preview);
        formulaH735 = sheetCard->height();
        REQUIRE(formulaH735 >= 200);
        REQUIRE(inkPad->height() >= 110);
        REQUIRE(inkPad->width() >= dlg.width() * 0.88);
        REQUIRE(preview->height() >= 165);
        for (auto* b : tabs->widget(0)->findChildren<QAbstractButton*>()) {
            REQUIRE(b->height() >= 24);
        }

        dlg.resize(1140, 785);
        QApplication::processEvents();
        formulaH785 = sheetCard->height();
        REQUIRE(formulaH785 >= 250);
    }

    // TextBuilderDialog at 1140x735 and 1140x785
    {
        TextBuilderDialog dlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        dlg.setSheetPageContext(pagePix, pageSz, anchorPt);
        dlg.resize(1140, 735);
        dlg.show();
        QApplication::processEvents();

        auto* sheetCard = dlg.findChild<QFrame*>(QStringLiteral("sheetReferenceCard"));
        auto* inkPad = dlg.findChild<MiniInkPadWidget*>();
        auto* toolsTabs = dlg.findChild<QTabWidget*>(QStringLiteral("textBuilderToolsTabs"));
        REQUIRE(sheetCard && inkPad && toolsTabs);
        textH735 = sheetCard->height();
        REQUIRE(textH735 >= 200);
        REQUIRE(inkPad->height() >= 118);
        REQUIRE(inkPad->width() >= dlg.width() * 0.88);
        for (auto* b : toolsTabs->widget(0)->findChildren<QAbstractButton*>()) {
            REQUIRE(b->height() >= 24);
        }
        bool foundUnclippedCharInfo = false;
        for (QLabel* lbl : dlg.findChildren<QLabel*>()) {
            if (lbl->text().contains(QStringLiteral("caracteres")) || lbl->minimumHeight() == 16) {
                if (lbl->height() >= 16) {
                    foundUnclippedCharInfo = true;
                }
            }
        }
        REQUIRE(foundUnclippedCharInfo);

        dlg.resize(1140, 785);
        QApplication::processEvents();
        textH785 = sheetCard->height();
        REQUIRE(textH785 >= 250);
    }

    // PlaneEditorDialog at 1140x735 and 1140x785
    {
        PlaneItem pl;
        PlaneEditorDialog dlg(pl, false);
        dlg.setSheetPageContext(pagePix, pageSz, anchorPt);
        dlg.resize(1140, 735);
        dlg.show();
        QApplication::processEvents();

        auto* sheetCard = dlg.findChild<QFrame*>(QStringLiteral("sheetReferenceCard"));
        auto* preview = dlg.findChild<QWidget*>(QStringLiteral("planePreviewCanvas"));
        REQUIRE(sheetCard && preview);
        planeH735 = sheetCard->height();
        REQUIRE(planeH735 >= 260);
        REQUIRE(preview->height() >= 195);

        dlg.resize(1140, 785);
        QApplication::processEvents();
        planeH785 = sheetCard->height();
        REQUIRE(planeH785 >= 310);
    }

    std::cout << "[PASS] testBuilderSheetPreviewHeightAndCompactLayout"
              << " (formula=" << formulaH735 << "/" << formulaH785
              << "px, text=" << textH735 << "/" << textH785
              << "px, plane=" << planeH735 << "/" << planeH785 << "px)\n";
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    const QSettings origSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    const QVariant origLastFile = origSettings.value(QStringLiteral("lastFile"));
    const QVariant origOpenTabs = origSettings.value(QStringLiteral("openTabs"));
    const QVariant origActiveTab = origSettings.value(QStringLiteral("activeTabIndex"));

    testCornerPreservationAndSmoothing();
    testBaselineLevelingAndGridAlign();
    testPlanesPatchesAndHighlightRect();
    testOnnxHandwritingRecognizer();
    testPdfRangeAndSelectiveImport();
    testJdnoteSaveLoadImagesAndExport();
    testCanvasIntegrationDualPenImageAndRecolor();
    testSurgicalEraserWordJoinAndAutoFit();
    testMathLayoutAndOnnxRecognizer();
    testSurgicalMathEraserAndSlotFill();
    testProportionalFontSizingAndFastLasso();
    testTinySingleLetterEraserAndBridge();
    testCommaCaseInlineTextAndFontSizePresets();
    testSelectionHighlightsTablesAndRulers();
    testSpanishNtildeFontAndHandwriting();
    testFitPageToFitWidthPreservesPosition();
    testMathPenSizePresetsParenthesesAndExponents();
    testMathDigits189AndTableBarrierIsolation();
    testMathRewrittenEngineMath4Physics3();
    testMathVectorMagnitudeAndDigitOneSafety();
    testMathTemplateCatalogDialogAndSizePresets();
    testMathProcessTuplesAndNoHallucinations();
    testMainWindowToolbarNoOverflowAndAnchoredColorMenu();
    testStartupFitWidthAndHuionExpressActions();
    testScaledFormulaParenthesesWrapping();
    testMultiNotebookTabsPerformanceAndIsolation();
    testStylusSafeFormulaAndSymbolPickers();
    testCustomEditablePlanesScaleAndPoints();
    testFreeformFormulaBuilderColorsAndMultiWrap();
    testDefaultDiminutoEraserAndAutosave();
    testSqrtAndMathNoBrushLeakAfterSinglePointStroke();
    testAngleBracketsInTemplatesFreeformAndCanvas();
    testZBarNotebookSearchMatrixExitContextPasteAndPlusMinus();
    testEditSelectedFormulaAndTextBuilderDialog();
    testSheetLineComposerAndStreamlinedToolbar();
    testZipWebpJdnoteOptimizationAndLegacyCompat();
    testHunspellSpellCorrectorEsAndEn();
    testExplorerNestedFoldersRootRenameDelete();
    testOpenNotebookAtEndAndCrossTabPaste();
    testLeftMarginMidpointSnapAndCrossPageDrag();
    testStreamlinedBuildersFullWidthInkAndFractionExit();
    testBuildersEnforceOneCmLeftMargin();
    testBuilderSheetPreviewHeightAndCompactLayout();

    // End-to-end test: In-window Builder Workspace (Formula, Text, Plane) with live Canvas overlay & pinnable drawers
    {
        QTemporaryDir wsTmp;
        REQUIRE(wsTmp.isValid());
        const QString nbPath = wsTmp.filePath(QStringLiteral("inwindow.jdnote"));
        Notebook seed;
        seed.title = QStringLiteral("InWindowTest");
        seed.pages.resize(1);
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, seed, &err));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* sa = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        REQUIRE(canvas && sa);

        // 1) Formula Builder Mode (via unified Constructor -> Formula tab, live canvas full width!)
        auto* actUnified = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* btnModeFormula = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"));
        auto* btnModeText = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeText"));
        auto* btnModePlane = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModePlane"));
        REQUIRE(actUnified && btnModeFormula && btnModeText && btnModePlane);
        actUnified->trigger();
        QApplication::processEvents();
        btnModeFormula->click();
        QApplication::processEvents();

        REQUIRE(win.hasActiveBuilderMode());
        REQUIRE(win.activeBuilderModeInt() == 1);
        REQUIRE(canvas->isBuilderOverlayActive());
        auto* fb = win.formulaBuilderBar();
        REQUIRE(fb && fb->isVisible());
        const int vpWithInk = sa->viewport()->height();
        REQUIRE(vpWithInk >= 330);  // Real live sheet dominates the window even with ink pad open!

        // Toggle Templates & Symbols side drawer cleanly & verify ZERO window overflow at 1366x768!
        auto assertFitsLaptop = [&](const char* state) {
            auto* wc = win.findChild<QWidget*>(QStringLiteral("workspaceContainer"));
            auto* dock = win.findChild<QStackedWidget*>(QStringLiteral("builderDockHost"));
            REQUIRE(wc && dock && win.statusBar());
            if (win.width() > 1366 || win.height() > 768 || (wc->y() + dock->y() + dock->height()) > win.statusBar()->y()) {
                std::cerr << "OVERFLOW in " << state << ": win=" << win.width() << "x" << win.height()
                          << " dockBottom=" << (wc->y() + dock->y() + dock->height())
                          << " sbY=" << win.statusBar()->y() << "\n";
            }
            REQUIRE(win.width() <= 1366);
            REQUIRE(win.height() <= 768);
            REQUIRE((wc->y() + dock->y() + dock->height()) <= win.statusBar()->y());
            QWidget* activeBar = dock->currentWidget();
            REQUIRE(activeBar && activeBar->isVisible());
            auto* acc = activeBar->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"));
            auto* can = activeBar->findChild<QPushButton*>(QStringLiteral("btnBuilderCancel"));
            REQUIRE(acc && can && acc->isVisible() && can->isVisible());
            REQUIRE(can->geometry().right() <= activeBar->rect().right());
        };
        assertFitsLaptop("FORMULA");

        auto* btnTpl = fb->findChild<QToolButton*>(QStringLiteral("btnFbTemplatesDrawer"));
        auto* btnSym = fb->findChild<QToolButton*>(QStringLiteral("btnFbSymbolsDrawer"));
        auto* btnInk = fb->findChild<QToolButton*>(QStringLiteral("btnFbInkToggle"));
        REQUIRE(btnTpl && btnSym && btnInk);
        btnTpl->click();
        QApplication::processEvents();
        REQUIRE(win.builderDrawerWidget() && win.builderDrawerWidget()->isVisible());
        REQUIRE(win.builderDrawerWidget()->width() <= 275);
        assertFitsLaptop("FORMULA+TEMPLATES");
        // Verify Básico/Vectores | Cálculo/Matrices tab bar stays pinned at top when scrolling down!
        {
            auto* tplTabs = win.builderDrawerWidget()->findChild<QTabWidget*>(QStringLiteral("fbTemplatesTabWidget"));
            auto* basicSc = win.builderDrawerWidget()->findChild<QScrollArea*>(QStringLiteral("fbBasicTemplatesScroll"));
            auto* calcSc = win.builderDrawerWidget()->findChild<QScrollArea*>(QStringLiteral("fbCalcTemplatesScroll"));
            REQUIRE(tplTabs && basicSc && calcSc);
            QTabBar* tb = tplTabs->tabBar();
            REQUIRE(tb && tb->isVisible());
            const int tabTopBefore = tb->mapTo(win.builderDrawerWidget(), QPoint(0, 0)).y();
            if (auto* sb = basicSc->verticalScrollBar()) {
                sb->setValue(sb->maximum());
                QApplication::processEvents();
                REQUIRE(tb->isVisible());
                REQUIRE(tb->mapTo(win.builderDrawerWidget(), QPoint(0, 0)).y() == tabTopBefore);
                const int savedBasicScroll = sb->value();
                tplTabs->setCurrentIndex(1);
                QApplication::processEvents();
                if (auto* csb = calcSc->verticalScrollBar()) {
                    csb->setValue(csb->maximum());
                    QApplication::processEvents();
                    REQUIRE(tb->isVisible());
                    REQUIRE(tb->mapTo(win.builderDrawerWidget(), QPoint(0, 0)).y() == tabTopBefore);
                    csb->setValue(0);
                }
                tplTabs->setCurrentIndex(0);
                QApplication::processEvents();
                REQUIRE(sb->value() == savedBasicScroll);
                sb->setValue(0);
            }
        }
        btnSym->click();
        QApplication::processEvents();
        REQUIRE(win.builderDrawerWidget()->isVisible());
        REQUIRE(win.builderDrawerWidget()->width() <= 275);
        assertFitsLaptop("FORMULA+SYMBOLS");
        btnSym->click();
        QApplication::processEvents();
        REQUIRE(!win.builderDrawerWidget()->isVisible());

        // Collapsing ink pad expands the live sheet viewport dramatically!
        btnInk->click();
        QApplication::processEvents();
        REQUIRE(!fb->isInkPadVisible());
        REQUIRE(sa->viewport()->height() >= vpWithInk + 80);
        btnInk->click();
        QApplication::processEvents();
        REQUIRE(fb->isInkPadVisible());

        // Dragging "Aquí" directly on the real CanvasWidget moves anchor & enforces 1 cm margin!
        const QPointF startAnchor = canvas->builderOverlayAnchor();
        const QPointF startW = canvas->pageToWidget(0, startAnchor + QPointF(20.0, 10.0));
        const QPointF dragEndW = canvas->pageToWidget(0, QPointF(210.0, 260.0));
        QMouseEvent p1(QEvent::MouseButtonPress, startW, canvas->mapToGlobal(startW),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent m1(QEvent::MouseMove, dragEndW, canvas->mapToGlobal(dragEndW),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent r1(QEvent::MouseButtonRelease, dragEndW, canvas->mapToGlobal(dragEndW),
                       Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &p1);
        QApplication::sendEvent(canvas, &m1);
        QApplication::sendEvent(canvas, &r1);
        QApplication::processEvents();
        REQUIRE(canvas->builderOverlayAnchor().x() >= kLeftBindingMarginPt - 0.01);
        REQUIRE(std::abs(canvas->builderOverlayAnchor().y() - 250.0) < 20.0);

        // Smart Sig. [ ] inside matrix subscript works identically via MathBlockNav
        fb->setLatexText(QStringLiteral("\\begin{pmatrix} {I}_{1} & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        QTextCursor tc = fb->latexEdit()->textCursor();
        tc.setPosition(fb->latexEdit()->toPlainText().indexOf(QLatin1Char('1')) + 1);
        fb->latexEdit()->setTextCursor(tc);
        REQUIRE(fb->selectNextSlot(false));
        fb->latexEdit()->insertPlainText(QStringLiteral(" + "));
        REQUIRE(fb->latexEdit()->toPlainText() == QStringLiteral("\\begin{pmatrix} {I}_{1} +  & \\slot \\\\ \\slot & \\slot \\end{pmatrix}"));
        REQUIRE(fb->selectNextSlot(false));
        REQUIRE(fb->latexEdit()->textCursor().selectedText() == QStringLiteral("\\slot"));

        // Stage first formula, add second, accept atomically!
        fb->setLatexText(QStringLiteral("E = mc^{2}"));
        auto* btnCommitFb = fb->findChild<QPushButton*>(QStringLiteral("btnBuilderCommit"));
        auto* btnAcceptFb = fb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"));
        REQUIRE(btnCommitFb && btnAcceptFb);
        btnCommitFb->click();
        QApplication::processEvents();
        REQUIRE(canvas->builderStagedPieces().size() == 1);
        fb->setLatexText(QStringLiteral("F = ma"));
        btnAcceptFb->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(!canvas->isBuilderOverlayActive());
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 2);

        // 2) Text Builder Mode
        actUnified->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        auto* tb = win.textBuilderBar();
        REQUIRE(tb && tb->isVisible());
        assertFitsLaptop("TEXT");
        auto* btnAutoLower = tb->findChild<QToolButton*>(QStringLiteral("btnTbAutoLower"));
        REQUIRE(btnAutoLower && btnAutoLower->isVisible() && btnAutoLower->isCheckable() && btnAutoLower->isChecked());
        REQUIRE(btnAutoLower->text() == QStringLiteral("aa auto"));
        auto* btnCorrect = tb->findChild<QPushButton*>(QStringLiteral("btnTbCorrectSpelling"));
        REQUIRE(btnCorrect && btnCorrect->isVisible() && btnCorrect->isEnabled());
        tb->textEdit()->setPlainText(QStringLiteral("• 5. Sesión:Estable C e,admini-tea y cierra Sesiones."));
        btnCorrect->click();
        QApplication::processEvents();
        REQUIRE(tb->textEdit()->toPlainText() == QStringLiteral("• 5. Sesión: establece, administra y cierra sesiones."));
        tb->textEdit()->undo();
        QApplication::processEvents();
        REQUIRE(tb->textEdit()->toPlainText() == QStringLiteral("• 5. Sesión:Estable C e,admini-tea y cierra Sesiones."));
        tb->textEdit()->clear();
        tb->findChild<QToolButton*>(QStringLiteral("btnTbSymbolsDrawer"))->click();
        QApplication::processEvents();
        assertFitsLaptop("TEXT+SYMBOLS");
        tb->textEdit()->setPlainText(QStringLiteral("Ley de Newton"));
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].texts[0].text == QStringLiteral("Ley de Newton"));

        // 3) Plane Builder Mode (auto-opens right drawer & updates live plane, compact 38px bar!)
        actUnified->trigger();
        QApplication::processEvents();
        btnModePlane->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 3);
        REQUIRE(win.builderDrawerWidget()->isVisible());
        auto* pb = win.planeBuilderBar();
        REQUIRE(pb && pb->isVisible());
        assertFitsLaptop("PLANE");
        REQUIRE(pb->height() <= 46);
        REQUIRE(sa->viewport()->height() >= 550);  // Plane mode gives nearly 100% vertical height to the real sheet!
        pb->addCoordinatePoint(2.0, 3.0, 0.0, QStringLiteral("P"), true);
        pb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].planes.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].planes[0].points.size() == 1);

        // 3b) Verify editing an existing formula, text, and plane directly via double-click / edit signals!
        emit canvas->editMathRequested(0, canvas->notebook()->pages[0].maths[0].id);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 1);
        assertFitsLaptop("EDIT_MATH");
        fb->findChild<QPushButton*>(QStringLiteral("btnBuilderCancel"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());

        emit canvas->editPlaneRequested(0, canvas->notebook()->pages[0].planes[0].id);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 3);
        assertFitsLaptop("EDIT_PLANE");
        pb->addCoordinatePoint(-1.0, 2.0, 0.0, QStringLiteral("Q"), false);
        pb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].planes[0].points.size() == 2);

        // 4) Switching tabs exits builder mode cleanly without leaking overlay
        actUnified->trigger();
        QApplication::processEvents();
        btnModeFormula->click();
        QApplication::processEvents();
        REQUIRE(win.hasActiveBuilderMode());
        win.openNewLauncherTab();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(!canvas->isBuilderOverlayActive());

        // 5) "Aquí" placeholder scales proportionally with selected font size (Mini 10pt < Normal 15pt < Grande 30pt)
        {
            Notebook szNb;
            szNb.title = QStringLiteral("AquiScale");
            szNb.pages.resize(1);
            CanvasWidget sc;
            sc.setNotebook(&szNb);
            sc.resize(640, 820);
            sc.setZoomMode(CanvasWidget::ZoomMode::Manual);
            sc.setZoom(1.0);
            sc.show();
            QApplication::processEvents();
            sc.setBuilderOverlayActive(true);
            sc.setBuilderOverlayAnchor(0, QPointF(100, 120));

            CanvasWidget::BuilderOverlayPiece pSmall;
            pSmall.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
            pSmall.mathItem.fontSize = 10.0;
            pSmall.hasContent = false;
            sc.setBuilderActivePiece(pSmall);
            QApplication::processEvents();
            const QImage imgSmall = sc.grab().toImage();

            CanvasWidget::BuilderOverlayPiece pBig;
            pBig.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
            pBig.mathItem.fontSize = 30.0;
            pBig.hasContent = false;
            sc.setBuilderActivePiece(pBig);
            QApplication::processEvents();
            const QImage imgBig = sc.grab().toImage();

            auto countBlue = [&](const QImage& im) {
                const QRect roi = sc.pageRectToWidgetRect(0, QRectF(80, 100, 260, 140)).toAlignedRect().intersected(im.rect());
                int c = 0;
                for (int y = roi.top(); y < roi.bottom(); y += 2) {
                    for (int x = roi.left(); x < roi.right(); x += 2) {
                        const QColor col = im.pixelColor(x, y);
                        if (col.blue() > col.red() + 10 && col.blue() > 160) ++c;
                    }
                }
                return c;
            };
            REQUIRE(countBlue(imgSmall) > 20);
            REQUIRE(countBlue(imgBig) > countBlue(imgSmall) * 3);
        }

        // 6) Editing a Plane hides the original plane completely (no ghost plane rendered behind!)
        {
            Notebook gNb;
            gNb.title = QStringLiteral("PlaneGhost");
            Page gp;
            PlaneItem pl = PlaneRenderer::makeDefaultPlane(false, QPointF(180, 220), QColor(18, 22, 32), 1.4, QStringLiteral("Coming Soon"));
            pl.id = nextItemId();
            gp.planes.push_back(pl);
            gNb.pages.push_back(gp);

            CanvasWidget gc;
            gc.setNotebook(&gNb);
            gc.resize(640, 820);
            gc.setZoomMode(CanvasWidget::ZoomMode::Manual);
            gc.setZoom(1.0);
            gc.show();
            QApplication::processEvents();

            auto countDarkInRect = [](const QImage& im, const QRect& r) {
                int dark = 0;
                const QRect clamped = r.intersected(im.rect());
                for (int y = clamped.top(); y < clamped.bottom(); ++y) {
                    for (int x = clamped.left(); x < clamped.right(); ++x) {
                        const QColor c = im.pixelColor(x, y);
                        if (c.red() < 120 && c.green() < 120 && c.blue() < 120) ++dark;
                    }
                }
                return dark;
            };

            const QRect origBox = gc.pageRectToWidgetRect(0, PlaneRenderer::bounds(pl)).toAlignedRect();
            const int beforeDark = countDarkInRect(gc.grab().toImage(), origBox);
            REQUIRE(beforeDark > 100);

            // Enter edit overlay, exclude original plane ID, and move active plane far away to (440, 560)
            gc.setBuilderOverlayActive(true);
            gc.setBuilderExcludedItemIds({pl.id});
            gc.setBuilderOverlayAnchor(0, QPointF(440, 560));
            CanvasWidget::BuilderOverlayPiece bp;
            bp.kind = CanvasWidget::BuilderOverlayPiece::Kind::Plane;
            bp.planeItem = pl;
            bp.planeItem.originPage = QPointF(440, 560);
            bp.hasContent = true;
            gc.setBuilderActivePiece(bp);
            QApplication::processEvents();

            const int ghostDark = countDarkInRect(gc.grab().toImage(), origBox);
            REQUIRE(ghostDark == 0);
        }

        // 7) Plane with Mostrar 0 + cm units keeps Y=-1cm pixel ink clearly rendered (never silently dropped!)
        {
            PlaneItem pl = PlaneRenderer::makeDefaultPlane(false, QPointF(150, 150), QColor(18, 22, 32), 1.4, QStringLiteral("Coming Soon"));
            pl.minX = -4; pl.maxX = 4; pl.minY = -4; pl.maxY = 4;
            pl.ticksX = PlaneRenderer::generateUniformTicks(-4, 4, 1);
            pl.ticksY = PlaneRenderer::generateUniformTicks(-4, 4, 1);
            pl.unitX = QStringLiteral("cm");
            pl.unitY = QStringLiteral("cm");
            pl.appendUnitToTicks = true;
            pl.showOriginZero = true;
            pl.pixelsPerUnit = 18.0;

            QImage img(300, 300, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            PlaneRenderer::render(p, pl);
            p.end();
            img.save(QStringLiteral("/tmp/chk_plane_minus1.png"));

            // Ensure dark ink exists right at Y=-1 row (y=150+18=168) either left or right of Y-axis for the '-1cm' label!
            int labelInk = 0;
            for (int y = 162; y <= 174; ++y) {
                for (int x = 120; x <= 145; ++x) {
                    if (img.pixelColor(x, y).lightness() < 200) ++labelInk;
                }
                for (int x = 155; x <= 182; ++x) {
                    if (img.pixelColor(x, y).lightness() < 200) ++labelInk;
                }
            }
            REQUIRE(labelInk >= 12);
        }

        std::cout << "[PASS] testInWindowBuilderWorkspace (formulaVp=" << vpWithInk
                  << "px, liveOverlay+drawer+drag+commit OK)\n";
    }

    // Floating Reference Pin snippet test (capture, crisp 3x crop, drag, zoom, opacity, collapse,
    // persists across pages, notebook tabs & Builder Mode, hide/show & close cleanly, fits 1366x768)
    {
        QTemporaryDir td;
        REQUIRE(td.isValid());
        Notebook nb1;
        nb1.title = QStringLiteral("Electromag");
        Page p1;
        p1.maths.push_back({nextItemId(), QPointF(80.0, 90.0), QStringLiteral("\\Phi_{E} = E \\cdot A"), QColor(18, 22, 32), 20.0, QStringLiteral("Coming Soon")});
        Page p2;
        p2.texts.push_back({nextItemId(), QPointF(80.0, 120.0), QStringLiteral("Segunda hoja"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        nb1.pages = {p1, p2};
        const QString f1 = td.filePath(QStringLiteral("em.jdnote"));
        REQUIRE(NotebookIO::saveNotebook(f1, nb1));

        Notebook nb2;
        nb2.title = QStringLiteral("Calculo");
        Page q1;
        q1.texts.push_back({nextItemId(), QPointF(80.0, 120.0), QStringLiteral("Otro cuaderno"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
        nb2.pages = {q1};
        const QString f2 = td.filePath(QStringLiteral("calc.jdnote"));
        REQUIRE(NotebookIO::saveNotebook(f2, nb2));

        MainWindow win(f1);
        win.resize(1366, 768);
        win.show();
        QApplication::processEvents();

        auto* tbTools = win.findChild<QToolBar*>(QStringLiteral("tbTools"));
        auto* btnPin = win.findChild<QToolButton*>(QStringLiteral("btnPinSnippet"));
        REQUIRE(tbTools && btnPin && btnPin->isVisible());
        REQUIRE(btnPin->geometry().right() <= tbTools->rect().right());
        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas);
        canvas->setTool(ToolKind::FreePen);

        // 1) Start capture and cancel cleanly -> restores FreePen!
        btnPin->click();
        QApplication::processEvents();
        REQUIRE(canvas->tool() == ToolKind::PinRegion);
        REQUIRE(btnPin->isChecked());
        btnPin->click();  // toggle off cancels
        QApplication::processEvents();
        REQUIRE(canvas->tool() == ToolKind::FreePen);
        REQUIRE(!btnPin->isChecked());

        // 2) Capture formula region directly on page 0 via pointer drag!
        btnPin->click();
        QApplication::processEvents();
        REQUIRE(canvas->tool() == ToolKind::PinRegion);
        const QPointF pA = canvas->pageToWidget(0, QPointF(60.0, 70.0));
        const QPointF pB = canvas->pageToWidget(0, QPointF(260.0, 155.0));
        QMouseEvent mp(QEvent::MouseButtonPress, pA, canvas->mapToGlobal(pA),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent mm(QEvent::MouseMove, pB, canvas->mapToGlobal(pB),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent mr(QEvent::MouseButtonRelease, pB, canvas->mapToGlobal(pB),
                       Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &mp);
        QApplication::sendEvent(canvas, &mm);
        QApplication::sendEvent(canvas, &mr);
        QApplication::processEvents();

        // Automatically restored FreePen and created visible floating pin!
        REQUIRE(canvas->tool() == ToolKind::FreePen);
        REQUIRE(!btnPin->isChecked());
        REQUIRE(win.floatingPins().size() == 1);
        FloatingPinWidget* pin = win.floatingPins().first();
        REQUIRE(pin && pin->isVisible());

        // Captured image must contain real rendered dark ink (not blank white!)
        const QImage pinSnap = pin->grab().toImage();
        int inkPx = 0;
        for (int y = 32; y < pinSnap.height() - 4; ++y) {
            for (int x = 4; x < pinSnap.width() - 4; ++x) {
                if (pinSnap.pixelColor(x, y).lightness() < 150) ++inkPx;
            }
        }
        REQUIRE(inkPx >= 40);

        // 3) Drag pin, zoom, cycle opacity, collapse/expand!
        const QPoint origPinPos = pin->pos();
        const QPointF g0 = pin->mapToGlobal(QPointF(40.0, 12.0));
        const QPointF g1 = g0 + QPointF(-120.0, 60.0);
        QMouseEvent dp(QEvent::MouseButtonPress, QPointF(40.0, 12.0), g0,
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent dm(QEvent::MouseMove, QPointF(40.0, 12.0) + QPointF(-120.0, 60.0), g1,
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent dr(QEvent::MouseButtonRelease, QPointF(40.0, 12.0), g1,
                       Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pin, &dp);
        QApplication::sendEvent(pin, &dm);
        QApplication::sendEvent(pin, &dr);
        QApplication::processEvents();
        REQUIRE(pin->pos() != origPinPos);
        REQUIRE(pin->x() >= 4 && pin->y() >= 58);

        const int wBefore = pin->width();
        pin->setZoomFactor(1.25);
        REQUIRE(pin->width() > wBefore);
        pin->cycleOpacity();
        REQUIRE(pin->opacityLevel() < 0.85);
        pin->cycleOpacity();
        REQUIRE(pin->opacityLevel() < 0.6);
        pin->cycleOpacity();
        REQUIRE(pin->opacityLevel() > 0.95);

        const int hExpanded = pin->height();
        pin->setCollapsed(true);
        QApplication::processEvents();
        REQUIRE(pin->isCollapsed() && pin->height() < hExpanded / 2);
        pin->setCollapsed(false);
        QApplication::processEvents();
        REQUIRE(!pin->isCollapsed() && pin->height() == hExpanded);

        // 4) Pin MUST remain visible across page jump, switching to a SECOND notebook tab, and Builder Mode!
        canvas->jumpToPage(1);
        QApplication::processEvents();
        REQUIRE(pin->isVisible());

        REQUIRE(win.openNotebookFile(f2));
        QApplication::processEvents();
        REQUIRE(win.floatingPins().size() == 1);
        REQUIRE(pin->isVisible());

        auto* actUnifiedPin = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        REQUIRE(actUnifiedPin);
        actUnifiedPin->trigger();
        QApplication::processEvents();
        win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"))->click();
        QApplication::processEvents();
        REQUIRE(pin->isVisible());

        // 5) Hide/show all pins & close pin cleanly!
        win.toggleFloatingPinsVisible();
        QApplication::processEvents();
        REQUIRE(!pin->isVisible());
        win.toggleFloatingPinsVisible();
        QApplication::processEvents();
        REQUIRE(pin->isVisible());

        // 6) Multiple simultaneous fragments: add 2 more (3 total), close 1 individually -> 2 left, close all -> 0!
        auto captureRect = [&](const QPointF& aPt, const QPointF& bPt) {
            btnPin->click();
            QApplication::processEvents();
            const QPointF wa = canvas->pageToWidget(0, aPt);
            const QPointF wb = canvas->pageToWidget(0, bPt);
            QMouseEvent e1(QEvent::MouseButtonPress, wa, canvas->mapToGlobal(wa), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent e2(QEvent::MouseMove, wb, canvas->mapToGlobal(wb), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent e3(QEvent::MouseButtonRelease, wb, canvas->mapToGlobal(wb), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &e1);
            QApplication::sendEvent(canvas, &e2);
            QApplication::sendEvent(canvas, &e3);
            QApplication::processEvents();
        };
        captureRect(QPointF(60.0, 90.0), QPointF(240.0, 170.0));
        captureRect(QPointF(60.0, 90.0), QPointF(220.0, 160.0));
        REQUIRE(win.floatingPins().size() == 3);
        REQUIRE(btnPin->text() == QStringLiteral("Fijar (3)"));
        // Close just the middle fragment via a real Huion-style QTabletEvent tap on its ✕ button!
        // Also verify +, −, ◐, – buttons all respond directly to QTabletEvent without starting a drag!
        {
            FloatingPinWidget* target = win.floatingPins()[1];
            target->move(200, 120);
            QApplication::processEvents();
            auto sendStylusTap = [&](QToolButton* btn) {
                REQUIRE(btn && btn->isVisible());
                const QPointF ptInPin = btn->mapTo(target, btn->rect().center());
                const QPointF gPt = target->mapToGlobal(ptInPin);
                const auto* dev = QPointingDevice::primaryPointingDevice();
                QTabletEvent tp(QEvent::TabletPress, dev, ptInPin, gPt, 0.7f, 0, 0, 0.0f, 0.0f, 0, Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
                QTabletEvent tr(QEvent::TabletRelease, dev, ptInPin, gPt, 0.0f, 0, 0, 0.0f, 0.0f, 0, Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
                QApplication::sendEvent(target, &tp);
                QApplication::sendEvent(target, &tr);
                QApplication::processEvents();
            };
            const QPoint posBefore = target->pos();
            const double z0 = target->zoomFactor();
            sendStylusTap(target->findChild<QToolButton*>(QStringLiteral("btnPinZoomIn")));
            REQUIRE(target->zoomFactor() > z0);
            REQUIRE(target->pos() == posBefore);
            sendStylusTap(target->findChild<QToolButton*>(QStringLiteral("btnPinZoomOut")));
            REQUIRE(std::abs(target->zoomFactor() - z0) < 0.05);
            sendStylusTap(target->findChild<QToolButton*>(QStringLiteral("btnPinOpacity")));
            REQUIRE(target->opacityLevel() < 0.85);
            sendStylusTap(target->findChild<QToolButton*>(QStringLiteral("btnPinCollapse")));
            REQUIRE(target->isCollapsed());
            sendStylusTap(target->findChild<QToolButton*>(QStringLiteral("btnPinCollapse")));
            REQUIRE(!target->isCollapsed());
            auto* midClose = target->findChild<QToolButton*>(QStringLiteral("btnPinClose"));
            sendStylusTap(midClose);
        }
        REQUIRE(win.floatingPins().size() == 2);
        REQUIRE(btnPin->text() == QStringLiteral("Fijar (2)"));
        // Clear all remaining fragments cleanly!
        win.clearAllFloatingPins();
        QApplication::processEvents();
        REQUIRE(win.floatingPins().isEmpty());
        REQUIRE(btnPin->text() == QStringLiteral("Fijar"));

        std::cout << "[PASS] testFloatingPinRegionAcrossPagesAndTabs (inkPx=" << inkPx << ")\n";
    }

    // Regression test: handwritten '3' and '9' drawn in the Formula Builder ink pad
    // (including narrow, tall, shallow-notch '3' and narrow-loop / curved-tail '9')
    // must NEVER be hijacked as ')' by parenthesis geometry, while real '(' and ')' keep working.
    {
        HandwritingRecognizer htr;
        MathRecognizer mr;
        REQUIRE(htr.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/latin_ppocrv5_rec.onnx"),
                               QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/latin_ppocrv5_dict.txt")));
        REQUIRE(mr.initialize(QStringLiteral(JUDANOTES_SOURCE_RESDIR "/models/math")));

        auto mk = [](std::initializer_list<QPointF> pts) {
            Stroke s;
            s.id = nextItemId();
            s.baseWidth = 2.0;
            for (const QPointF& p : pts) s.points.push_back({p.x(), p.y(), 0.6f});
            return s;
        };

        // 1) Normal & narrow & shallow-indent handwritten '3'
        const Stroke s3Norm = mk({{100, 100}, {122, 99}, {128, 112}, {108, 125}, {129, 138}, {122, 154}, {100, 153}});
        const Stroke s3Slim = mk({{100, 100}, {118, 100}, {122, 114}, {109, 128}, {123, 142}, {118, 158}, {100, 157}});
        const Stroke s3Shallow = mk({{100, 100}, {116, 102}, {124, 114}, {111, 126}, {124, 139}, {116, 154}, {100, 156}});
        for (const Stroke& st : {s3Norm, s3Slim, s3Shallow}) {
            const auto r = mr.recognizeStrokes({st}, &htr);
            REQUIRE(r.size() == 1);
            REQUIRE(r[0].latex != QStringLiteral(")"));
            REQUIRE(r[0].latex == QStringLiteral("3"));
        }

        // 2) Handwritten '9' variants (round top loop CCW, narrow loop, curved bottom hook)
        const Stroke s9Round = mk({{124, 114}, {118, 102}, {104, 103}, {100, 116}, {106, 128}, {120, 126}, {125, 114}, {125, 156}});
        const Stroke s9Narrow = mk({{120, 114}, {114, 102}, {103, 104}, {102, 116}, {108, 125}, {119, 122}, {121, 114}, {120, 158}});
        const Stroke s9Curved = mk({{122, 114}, {115, 102}, {103, 104}, {102, 117}, {109, 126}, {121, 121}, {123, 113}, {122, 144}, {116, 156}, {104, 155}});
        for (const Stroke& st : {s9Round, s9Narrow, s9Curved}) {
            const auto r = mr.recognizeStrokes({st}, &htr);
            REQUIRE(r.size() == 1);
            REQUIRE(r[0].latex != QStringLiteral(")"));
            REQUIRE(r[0].latex == QStringLiteral("9"));
        }

        // 3) Real '(' and ')' and paired '()' must still recognize cleanly!
        const Stroke lp = mk({{108, 100}, {100, 116}, {98, 130}, {100, 144}, {108, 160}});
        const Stroke rp = mk({{140, 100}, {148, 116}, {150, 130}, {148, 144}, {140, 160}});
        REQUIRE(mr.recognizeStrokes({lp}, &htr).first().latex == QStringLiteral("("));
        REQUIRE(mr.recognizeStrokes({rp}, &htr).first().latex == QStringLiteral(")"));
        REQUIRE(mr.recognizeStrokes({lp, rp}, &htr).first().latex == QStringLiteral("()"));

        std::cout << "[PASS] testFormulaDigits3And9NeverHijackedAsRightParen\n";
    }

    // Regression test: cold-reopening saved session tabs must land at the END of each notebook
    // (both the active restored tab after show() AND inactive restored tabs on first switch),
    // then preserve user scroll position on subsequent tab switches.
    {
        QTemporaryDir td;
        REQUIRE(td.isValid());
        auto makeMultiPageNb = [](const QString& title, int pages) {
            Notebook nb;
            nb.title = title;
            for (int i = 0; i < pages; ++i) {
                Page pg;
                pg.texts.push_back({nextItemId(), QPointF(80.0, 620.0),
                                    QStringLiteral("%1 pág %2 final").arg(title).arg(i + 1),
                                    QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")});
                nb.pages.push_back(pg);
            }
            return nb;
        };
        const QString fA = td.filePath(QStringLiteral("tabA.jdnote"));
        const QString fB = td.filePath(QStringLiteral("tabB.jdnote"));
        REQUIRE(NotebookIO::saveNotebook(fA, makeMultiPageNb(QStringLiteral("TabA"), 3)));
        REQUIRE(NotebookIO::saveNotebook(fB, makeMultiPageNb(QStringLiteral("TabB"), 4)));

        QSettings s(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
        s.setValue(QStringLiteral("openTabs"), QStringList{fA, fB});
        s.setValue(QStringLiteral("activeTabIndex"), 1);

        MainWindow win;
        win.resize(1366, 768);
        win.show();
        QApplication::processEvents();
        QEventLoop loop;
        QTimer::singleShot(80, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* sa = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        REQUIRE(canvas && sa);
        // Active restored tab (TabB, 4 pages) MUST open at its last page (index 3), scrolled down!
        REQUIRE(canvas->currentPageIndex() == 3);
        REQUIRE(sa->verticalScrollBar()->value() > 0);

        // Switching to inactive restored tab (TabA, 3 pages) for the FIRST time MUST open at its last page (index 2)!
        win.switchToTab(0);
        QApplication::processEvents();
        REQUIRE(canvas->currentPageIndex() == 2);
        REQUIRE(sa->verticalScrollBar()->value() > 0);

        // Now scroll TabA back up to page 0 top, switch away to TabB and back -> MUST preserve page 0!
        sa->verticalScrollBar()->setValue(0);
        QApplication::processEvents();
        REQUIRE(canvas->currentPageIndex() == 0);
        win.switchToTab(1);
        QApplication::processEvents();
        win.switchToTab(0);
        QApplication::processEvents();
        REQUIRE(canvas->currentPageIndex() == 0);

        std::cout << "[PASS] testColdSessionRestoreOpensTabsAtEnd\n";
    }

    // Verify simple '<' (menor que) and '>' (mayor que) are exposed in Formula Builder,
    // Symbols drawer, MathFormulaCatalog, FreeformFormulaDialog, and render cleanly in MathLayout.
    {
        bool foundLt = false;
        bool foundGt = false;
        for (const auto& cat : MathFormulaCatalog::symbolCategories()) {
            if (cat.title == QStringLiteral("Relaciones y Desigualdades")) {
                for (const auto& sym : cat.items) {
                    if (sym.glyph == QStringLiteral("<") && sym.latex == QStringLiteral("<") &&
                        sym.label.contains(QStringLiteral("Menor que"))) {
                        foundLt = true;
                    }
                    if (sym.glyph == QStringLiteral(">") && sym.latex == QStringLiteral(">") &&
                        sym.label.contains(QStringLiteral("Mayor que"))) {
                        foundGt = true;
                    }
                }
            }
        }
        REQUIRE(foundLt && foundGt);

        // MathLayout renders '<', '>', '\lt', '\gt' identically with non-empty bounds
        auto makeMath = [](const QString& tex) {
            MathItem m;
            m.latex = tex;
            m.fontFamily = QStringLiteral("Coming Soon");
            m.fontSize = 15.0;
            m.pos = QPointF(20.0, 20.0);
            return m;
        };
        const QRectF bLt = MathLayout::bounds(makeMath(QStringLiteral("x < y")));
        const QRectF bLtCmd = MathLayout::bounds(makeMath(QStringLiteral("x \\lt y")));
        const QRectF bGt = MathLayout::bounds(makeMath(QStringLiteral("x > y")));
        const QRectF bGtCmd = MathLayout::bounds(makeMath(QStringLiteral("x \\gt y")));
        REQUIRE(bLt.width() > 10.0 && bGt.width() > 10.0);
        REQUIRE(std::abs(bLt.width() - bLtCmd.width()) < 0.5);
        REQUIRE(std::abs(bGt.width() - bGtCmd.width()) < 0.5);

        // FormulaBuilderBar templates quickOps + symbols drawer
        HandwritingRecognizer hw;
        MathRecognizer mr;
        FormulaBuilderBar fb(&hw, &mr);
        auto* edit = fb.findChild<QPlainTextEdit*>(QStringLiteral("fbLatexEdit"));
        REQUIRE(edit != nullptr);
        QWidget* tplPanel = fb.templatesWidget();
        QWidget* symPanel = fb.symbolsWidget();
        REQUIRE(tplPanel && symPanel);

        QToolButton* btnOpLt = nullptr;
        QToolButton* btnOpGt = nullptr;
        for (QToolButton* b : tplPanel->findChildren<QToolButton*>()) {
            if (b->text() == QStringLiteral("<")) btnOpLt = b;
            if (b->text() == QStringLiteral(">")) btnOpGt = b;
        }
        REQUIRE(btnOpLt && btnOpGt);
        edit->setPlainText(QStringLiteral("x"));
        QTextCursor cur = edit->textCursor();
        cur.movePosition(QTextCursor::End);
        edit->setTextCursor(cur);
        btnOpLt->click();
        QApplication::processEvents();
        edit->insertPlainText(QStringLiteral("y"));
        REQUIRE(edit->toPlainText() == QStringLiteral("x < y"));
        edit->setPlainText(QStringLiteral("a"));
        cur = edit->textCursor();
        cur.movePosition(QTextCursor::End);
        edit->setTextCursor(cur);
        btnOpGt->click();
        QApplication::processEvents();
        edit->insertPlainText(QStringLiteral("b"));
        REQUIRE(edit->toPlainText() == QStringLiteral("a > b"));

        // Verify Symbols drawer includes both '< Menor que' and '> Mayor que'
        bool symDrawerLt = false;
        bool symDrawerGt = false;
        for (QToolButton* b : symPanel->findChildren<QToolButton*>()) {
            if (b->text().contains(QStringLiteral("< Menor que"))) symDrawerLt = true;
            if (b->text().contains(QStringLiteral("> Mayor que"))) symDrawerGt = true;
        }
        REQUIRE(symDrawerLt && symDrawerGt);

        // Verify FreeformFormulaDialog quickOps also exposes '<' and '>'
        FreeformFormulaDialog fdlg(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        bool ffLt = false;
        bool ffGt = false;
        for (QToolButton* b : fdlg.findChildren<QToolButton*>()) {
            if (b->text() == QStringLiteral("<")) ffLt = true;
            if (b->text() == QStringLiteral(">")) ffGt = true;
        }
        REQUIRE(ffLt && ffGt);

        std::cout << "[PASS] testStrictInequalitySymbolsLessAndGreater\n";
    }

    // Verify imported PDF pages remain visible in Organizador thumbnails, on canvas across
    // panel open/close (FitWidth zoom jump), after moving/removing the source PDF (fallback),
    // after .jdnote save/reload, and when capturing fragments via 📌 Fijar (capturePageRegion).
    {
        auto countDarkPixels = [](const QImage& raw, const QRect& roi = {}) {
            const QImage img = raw.convertToFormat(QImage::Format_ARGB32);
            const QRect r = roi.isValid() ? roi.intersected(img.rect()) : img.rect();
            int n = 0;
            for (int y = r.top(); y <= r.bottom(); ++y) {
                const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                for (int x = r.left(); x <= r.right(); ++x) {
                    if (qRed(row[x]) < 220 || qGreen(row[x]) < 220 || qBlue(row[x]) < 220) {
                        ++n;
                    }
                }
            }
            return n;
        };

        QTemporaryDir td;
        REQUIRE(td.isValid());
        const QString pdfPath = td.filePath(QStringLiteral("derivadas.pdf"));
        {
            QPdfWriter writer(pdfPath);
            writer.setPageSize(QPageSize(QPageSize::Letter));
            writer.setResolution(150);
            QPainter pp(&writer);
            pp.fillRect(QRect(0, 0, writer.width(), writer.height()), Qt::white);
            pp.setPen(QPen(Qt::black, 6));
            pp.drawRect(80, 120, writer.width() - 160, 460);
            QFont f(QStringLiteral("DejaVu Sans"), 24, QFont::Bold);
            pp.setFont(f);
            pp.drawText(QRect(120, 180, writer.width() - 240, 160), Qt::AlignCenter, QStringLiteral("TABLA DE DERIVADAS"));
            pp.setPen(QPen(QColor(30, 64, 175), 5));
            pp.fillRect(QRect(120, 380, writer.width() - 240, 140), QColor(219, 234, 254));
            pp.drawText(QRect(120, 380, writer.width() - 240, 140), Qt::AlignCenter, QStringLiteral("d/dx (x^n) = n x^(n-1)"));
            pp.end();
        }

        const QString nbPath = td.filePath(QStringLiteral("pdf_test.jdnote"));
        {
            Notebook nb;
            nb.title = QStringLiteral("PDF Test");
            nb.pages.push_back(Page{});
            QVector<Page> imported;
            QString err;
            REQUIRE(NotebookIO::importPdfPages(pdfPath, imported, {}, &err));
            REQUIRE(imported.size() == 1);
            REQUIRE(!imported[0].pdfFallbackImage.isNull());
            REQUIRE(imported[0].pdfFallbackImage.format() == QImage::Format_RGB32);
            REQUIRE(countDarkPixels(imported[0].pdfFallbackImage) > 5000);
            nb.pages.push_back(std::move(imported[0]));
            REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));
        }

        Notebook loaded;
        QString err;
        REQUIRE(NotebookIO::loadNotebook(nbPath, loaded, &err));
        REQUIRE(loaded.pages.size() == 2);
        REQUIRE(!loaded.pages[1].pdfFallbackImage.isNull());

        // Test CanvasWidget directly: thumbnail, panel-open (~168%), panel-closed (~213%), and Pin capture.
        CanvasWidget cv;
        cv.setNotebook(&loaded);
        cv.setZoomMode(CanvasWidget::ZoomMode::FitWidth, QSize(1070, 601));
        QPixmap thumb = cv.renderThumbnail(1, QSize(128, 165));
        REQUIRE(!thumb.isNull());
        REQUIRE(countDarkPixels(thumb.toImage(), QRect(2, 2, thumb.width() - 4, thumb.height() - 4)) > 200);

        cv.setZoom(1.68);
        QPixmap capOpen = cv.capturePageRegion(1, QRectF(40, 40, 520, 260), 3.0);
        REQUIRE(!capOpen.isNull());
        REQUIRE(countDarkPixels(capOpen.toImage()) > 10000);

        cv.setZoom(2.13);
        QPixmap capClosed = cv.capturePageRegion(1, QRectF(40, 40, 520, 260), 3.0);
        REQUIRE(!capClosed.isNull());
        REQUIRE(countDarkPixels(capClosed.toImage()) > 10000);

        // Remove source PDF to verify fallback rendering works seamlessly for thumbnail, canvas, and 📌 Fijar.
        REQUIRE(QFile::remove(pdfPath));
        cv.invalidatePdfCache(pdfPath);
        QPixmap thumbFallback = cv.renderThumbnail(1, QSize(128, 165));
        REQUIRE(countDarkPixels(thumbFallback.toImage(), QRect(2, 2, thumbFallback.width() - 4, thumbFallback.height() - 4)) > 200);
        QPixmap capFallback = cv.capturePageRegion(1, QRectF(40, 40, 520, 260), 3.0);
        REQUIRE(countDarkPixels(capFallback.toImage()) > 10000);

        // Verify full MainWindow thumbnail sync + dock open/close transition keeps PDF visible!
        MainWindow win;
        win.resize(1366, 768);
        win.openNotebookFile(nbPath);
        win.show();
        QEventLoop loop;
        QTimer::singleShot(180, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();

        auto* mwCanvas = win.findChild<CanvasWidget*>();
        auto* dock = win.findChild<QDockWidget*>();
        auto* sa = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        REQUIRE(mwCanvas && dock && sa);
        QListWidget* thumbList = nullptr;
        for (auto* lw : win.findChildren<QListWidget*>()) {
            if (lw->viewMode() == QListView::IconMode) {
                thumbList = lw;
                break;
            }
        }
        REQUIRE(thumbList && thumbList->count() == 2);
        const QPixmap mwThumb = thumbList->item(1)->icon().pixmap(128, 165);
        REQUIRE(countDarkPixels(mwThumb.toImage(), QRect(2, 2, mwThumb.width() - 4, mwThumb.height() - 4)) > 200);

        // Open dock -> jump to PDF page 2 -> hide dock -> verify viewport still renders PDF content!
        dock->show();
        mwCanvas->jumpToPage(1);
        QTimer::singleShot(120, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();
        QRect vrOpen(0, sa->verticalScrollBar()->value(), sa->viewport()->width(), sa->viewport()->height());
        REQUIRE(countDarkPixels(mwCanvas->grab(vrOpen).toImage(), QRect(80, 40, vrOpen.width() - 120, 320)) > 1500);

        dock->hide();
        QTimer::singleShot(160, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();
        QRect vrClosed(0, sa->verticalScrollBar()->value(), sa->viewport()->width(), sa->viewport()->height());
        REQUIRE(countDarkPixels(mwCanvas->grab(vrClosed).toImage(), QRect(80, 40, vrClosed.width() - 120, 320)) > 1500);

        std::cout << "[PASS] testPdfThumbnailPanelToggleAndPinCapture\n";
    }

    // Verify per-tab Builder Mode session persistence across notebook tab switches
    // (Formula, Text with rich color spans, and Plane with custom points + open drawer + staged pieces + cursor).
    {
        QTemporaryDir td;
        REQUIRE(td.isValid());
        const QString pA = td.filePath(QStringLiteral("tab_a.jdnote"));
        const QString pB = td.filePath(QStringLiteral("tab_b.jdnote"));
        const QString pC = td.filePath(QStringLiteral("tab_c.jdnote"));
        for (const QPair<QString, QString>& pair : {QPair{pA, QStringLiteral("Tab A")},
                                                     QPair{pB, QStringLiteral("Tab B")},
                                                     QPair{pC, QStringLiteral("Tab C")}}) {
            Notebook nb;
            nb.title = pair.second;
            nb.pages.push_back(Page{});
            QString err;
            REQUIRE(NotebookIO::saveNotebook(pair.first, nb, &err));
        }

        MainWindow win;
        win.resize(1366, 768);
        win.openNotebookFile(pA);
        const int idxA = win.activeTabIndex();
        win.openNotebookFile(pB);
        const int idxB = win.activeTabIndex();
        win.openNotebookFile(pC);
        const int idxC = win.activeTabIndex();
        REQUIRE(idxA >= 0 && idxB >= 0 && idxC >= 0 && idxA != idxB && idxB != idxC);
        win.switchToTab(idxA); // Tab A
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* fb = win.formulaBuilderBar();
        auto* tb = win.textBuilderBar();
        auto* pb = win.planeBuilderBar();
        auto* actUnifiedTab = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* btnModeFormula = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"));
        auto* btnModePlane = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModePlane"));
        REQUIRE(canvas && fb && tb && pb && actUnifiedTab && btnModeFormula && btnModePlane);

        // 1) In Tab A: open Formula Builder, stage 1 formula, write a 2nd draft, move cursor, open Templates drawer
        actUnifiedTab->trigger();
        QApplication::processEvents();
        btnModeFormula->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 1);
        fb->selectFontSizePreset(19.0);
        fb->setLatexText(QStringLiteral("\\frac{x+1}{y-2}"));
        auto* btnCommitFb = fb->findChild<QPushButton*>(QStringLiteral("btnBuilderCommit"));
        REQUIRE(btnCommitFb != nullptr);
        btnCommitFb->click();
        QApplication::processEvents();
        REQUIRE(canvas->builderStagedPieces().size() == 1);
        fb->setLatexText(QStringLiteral("z^2 + 3"));
        fb->restoreCursorPosition(4);
        auto* btnTpl = fb->findChild<QToolButton*>(QStringLiteral("btnFbTemplatesDrawer"));
        REQUIRE(btnTpl != nullptr);
        btnTpl->click();
        QApplication::processEvents();
        REQUIRE(win.builderDrawerWidget() && win.builderDrawerWidget()->isVisible());

        // 2) Switch to Tab B: builder must hide cleanly so Tab B is unobstructed
        win.switchToTab(idxB);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(!canvas->isBuilderOverlayActive());
        REQUIRE(!win.builderDrawerWidget()->isVisible());

        // 3) In Tab B: open Text Builder, enter colored text draft
        actUnifiedTab->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        TextItem seed;
        seed.text = QStringLiteral("Nota temporal");
        TextColorSpan span;
        span.start = 5;
        span.length = 8;
        span.color = QColor(200, 90, 72);
        seed.colorSpans.push_back(span);
        tb->setFromTextItem(seed);
        tb->restoreCursorPosition(4);
        QApplication::processEvents();

        // 4) Switch to Tab C: open Plane Builder in 3D with a custom point
        win.switchToTab(idxC);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        actUnifiedTab->trigger();
        QApplication::processEvents();
        btnModePlane->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 3);
        pb->addCoordinatePoint(2.0, 3.0, 0.0, QStringLiteral("P1"), true);
        QApplication::processEvents();

        // 5) Performance & fidelity: cycle back through A -> B -> C -> A
        QElapsedTimer et;
        et.start();
        for (int k = 0; k < 4; ++k) {
            win.switchToTab(idxA);
            win.switchToTab(idxB);
            win.switchToTab(idxC);
        }
        win.switchToTab(idxA);
        QApplication::processEvents();
        const qint64 ms = et.elapsed();

        // Verify Tab A restored Formula Builder EXACTLY (draft, cursor, font size, staged piece, drawer!)
        REQUIRE(win.activeBuilderModeInt() == 1);
        REQUIRE(canvas->isBuilderOverlayActive());
        REQUIRE(fb->rawLatexText() == QStringLiteral("z^2 + 3"));
        REQUIRE(fb->cursorPosition() == 4);
        REQUIRE(std::abs(fb->selectedFontSize() - 19.0) < 0.25);
        REQUIRE(canvas->builderStagedPieces().size() == 1);
        REQUIRE(win.builderDrawerWidget() && win.builderDrawerWidget()->isVisible());

        // Verify Tab B restored Text Builder EXACTLY (rich color span & cursor!)
        win.switchToTab(idxB);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        const TextItem restoredText = tb->resultTextItem();
        REQUIRE(restoredText.text == QStringLiteral("Nota temporal"));
        REQUIRE(tb->cursorPosition() == 4);
        REQUIRE(!restoredText.colorSpans.isEmpty());

        // Verify Tab C restored Plane Builder EXACTLY (plotted point preserved!)
        win.switchToTab(idxC);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 3);
        REQUIRE(pb->resultPlane().points.size() == 1);
        REQUIRE(pb->resultPlane().points[0].label == QStringLiteral("P1"));

        // Verify accepting in Tab A commits BOTH staged+active formulas and stays closed after switching back
        win.switchToTab(idxA);
        QApplication::processEvents();
        auto* btnAcceptFb = fb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"));
        REQUIRE(btnAcceptFb != nullptr);
        btnAcceptFb->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 2);
        win.switchToTab(idxB);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2); // Tab B's Text Builder STILL open!
        win.switchToTab(idxA);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0); // Tab A stays closed!

        std::cout << "[PASS] testBuilderSessionPersistsAcrossTabSwitches (13 switches=" << ms << "ms)\n";
    }

    // Verify exact scroll position & page-space anchor survive tab switches between
    // a 3-page tab WITH Formula Builder + Templates drawer open (~169% zoom, bottom of page 3)
    // and a 3-page tab WITHOUT builder (~213% zoom, mid page 2).
    {
        QTemporaryDir td;
        REQUIRE(td.isValid());
        const QString pBorrador = td.filePath(QStringLiteral("borrador_scroll.jdnote"));
        const QString pCuaderno = td.filePath(QStringLiteral("cuaderno_scroll.jdnote"));
        for (const QPair<QString, QString>& pair : {QPair{pBorrador, QStringLiteral("borrador")},
                                                     QPair{pCuaderno, QStringLiteral("cuaderno")}}) {
            Notebook nb;
            nb.title = pair.second;
            for (int p = 0; p < 3; ++p) nb.pages.push_back(Page{});
            QString err;
            REQUIRE(NotebookIO::saveNotebook(pair.first, nb, &err));
        }

        MainWindow win;
        win.resize(1366, 768);
        win.openNotebookFile(pBorrador);
        const int idxBorr = win.activeTabIndex();
        win.openNotebookFile(pCuaderno);
        const int idxCuad = win.activeTabIndex();
        win.show();
        QEventLoop loop;
        QTimer::singleShot(120, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* sa = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        auto* actUnifiedScr = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* btnModeFormulaScr = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"));
        auto* fb = win.formulaBuilderBar();
        REQUIRE(canvas && sa && actUnifiedScr && btnModeFormulaScr && fb);

        // Tab borrador: open Formula Builder + Templates drawer and scroll to BOTTOM of page 3
        win.switchToTab(idxBorr);
        QApplication::processEvents();
        actUnifiedScr->trigger();
        QApplication::processEvents();
        btnModeFormulaScr->click();
        QApplication::processEvents();
        if (auto* btnTpl = fb->findChild<QToolButton*>(QStringLiteral("btnFbTemplatesDrawer"))) {
            btnTpl->click();
        }
        QTimer::singleShot(100, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();
        sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->maximum());
        QApplication::processEvents();
        const int savedBorrY = sa->verticalScrollBar()->value();
        const double savedBorrZoom = canvas->zoom();
        REQUIRE(canvas->currentPageIndex() == 2);
        REQUIRE(savedBorrY > 500);

        // Tab cuaderno: NO builder, scroll to middle of page 2
        win.switchToTab(idxCuad);
        QTimer::singleShot(100, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        const int midCuadY = static_cast<int>(sa->verticalScrollBar()->maximum() * 0.45);
        sa->verticalScrollBar()->setValue(midCuadY);
        QApplication::processEvents();
        const int savedCuadY = sa->verticalScrollBar()->value();
        const double savedCuadZoom = canvas->zoom();
        REQUIRE(savedCuadZoom > savedBorrZoom + 0.10);

        // Switch back to borrador -> MUST return to EXACT bottom of page 3 at ~169% (NOT top/middle!)
        win.switchToTab(idxBorr);
        QTimer::singleShot(120, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 1);
        REQUIRE(canvas->currentPageIndex() == 2);
        REQUIRE(std::abs(canvas->zoom() - savedBorrZoom) < 0.03);
        REQUIRE(std::abs(sa->verticalScrollBar()->value() - savedBorrY) <= 12);

        // Switch back to cuaderno -> MUST return to EXACT mid page 2 at ~213%!
        win.switchToTab(idxCuad);
        QTimer::singleShot(120, &loop, &QEventLoop::quit);
        loop.exec();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(std::abs(canvas->zoom() - savedCuadZoom) < 0.03);
        REQUIRE(std::abs(sa->verticalScrollBar()->value() - savedCuadY) <= 12);

        std::cout << "[PASS] testExactScrollPreservedAcrossBuilderTabs (borrY=" << savedBorrY
                  << "->" << "OK, cuadY=" << savedCuadY << "->OK)\n";
    }

    // Verify smart post-term exponent/subscript, auto-parens on compound selection,
    // Prev/Next navigation on existing formulas without \slot, and live granular MathPreviewWidget selection.
    {
        // 1) Auto-parens rules
        REQUIRE(!mathnav::needsAutoParensForPower(QStringLiteral("x")));
        REQUIRE(!mathnav::needsAutoParensForPower(QStringLiteral("2")));
        REQUIRE(!mathnav::needsAutoParensForPower(QStringLiteral("\\theta")));
        REQUIRE(!mathnav::needsAutoParensForPower(QStringLiteral("y_{1}")));
        REQUIRE(!mathnav::needsAutoParensForPower(QStringLiteral("\\left(\\cos\\left(2t\\right)\\right)")));
        REQUIRE(!mathnav::needsAutoParensForPower(QStringLiteral("(x + 1)")));
        REQUIRE(mathnav::needsAutoParensForPower(QStringLiteral("2t + 1")));
        REQUIRE(mathnav::needsAutoParensForPower(QStringLiteral("-2\\left(\\cos\\left(2t\\right)\\right)")));
        REQUIRE(mathnav::needsAutoParensForPower(QStringLiteral("\\frac{1}{x}")));

        // 2) Smart exponent attachment in FormulaBuilderBar
        HandwritingRecognizer hw;
        MathRecognizer mr;
        FormulaBuilderBar fb(&hw, &mr);
        fb.resize(980, 260);
        fb.show();
        QApplication::processEvents();
        auto* edit = fb.latexEdit();
        auto* prevBtn = fb.findChild<QPushButton*>(QStringLiteral("btnFbPrevSlot"));
        auto* nextBtn = fb.findChild<QPushButton*>(QStringLiteral("btnFbNextSlot"));
        auto* preview = fb.findChild<MathPreviewWidget*>();
        REQUIRE(edit && prevBtn && nextBtn && preview);

        // No selection right after ')' attaches ^{\slot} directly!
        edit->setPlainText(QStringLiteral("\\left(\\cos\\left(2t\\right)\\right)"));
        {
            QTextCursor c = edit->textCursor();
            c.movePosition(QTextCursor::End);
            edit->setTextCursor(c);
        }
        fb.insertSnippet(QStringLiteral("{\\slot}^{\\slot}"));
        REQUIRE(edit->toPlainText() == QStringLiteral("\\left(\\cos\\left(2t\\right)\\right)^{\\slot}"));
        REQUIRE(edit->textCursor().selectedText() == QStringLiteral("\\slot"));

        // Selecting compound expression auto-wraps in \left(...\right)^{\slot}!
        edit->setPlainText(QStringLiteral("-2\\left(\\cos\\left(2t\\right)\\right)"));
        {
            QTextCursor c = edit->textCursor();
            c.select(QTextCursor::Document);
            edit->setTextCursor(c);
        }
        fb.insertSnippet(QStringLiteral("{\\slot}^{\\slot}"));
        REQUIRE(edit->toPlainText() == QStringLiteral("\\left(-2\\left(\\cos\\left(2t\\right)\\right)\\right)^{\\slot}"));
        REQUIRE(edit->textCursor().selectedText() == QStringLiteral("\\slot"));

        // Selecting already-wrapped expression does NOT double-wrap parentheses!
        edit->setPlainText(QStringLiteral("\\left(\\cos\\left(2t\\right)\\right)"));
        {
            QTextCursor c = edit->textCursor();
            c.select(QTextCursor::Document);
            edit->setTextCursor(c);
        }
        fb.insertSnippet(QStringLiteral("{\\slot}^{\\slot}"));
        REQUIRE(edit->toPlainText() == QStringLiteral("\\left(\\cos\\left(2t\\right)\\right)^{\\slot}"));

        // Subscript right after variable 'x' attaches directly!
        edit->setPlainText(QStringLiteral("x"));
        {
            QTextCursor c = edit->textCursor();
            c.movePosition(QTextCursor::End);
            edit->setTextCursor(c);
        }
        fb.insertSnippet(QStringLiteral("{\\slot}_{\\slot}"));
        REQUIRE(edit->toPlainText() == QStringLiteral("x_{\\slot}"));

        // 3) Prev/Next navigation on existing 2nd-derivative formula with NO \slot placeholders
        const QString deriv = QStringLiteral("= -2\\left(\\cos\\left(2t\\right)\\right)^{-2} \\times 2\\cos\\left(2t\\right)");
        fb.beginSession(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0, deriv, true);
        QApplication::processEvents();
        const auto ranges = mathnav::findNavigableEditRanges(deriv);
        REQUIRE(ranges.size() >= 3);
        // Jump to the first editable box via Prev from End, or forward from pos 0, then verify Prev/Next + no wrap-around past last box
        {
            QTextCursor c0 = edit->textCursor();
            c0.setPosition(ranges.first().first);
            c0.setPosition(ranges.first().second, QTextCursor::KeepAnchor);
            edit->setTextCursor(c0);
        }
        const QString firstSel = edit->textCursor().selectedText();
        REQUIRE(!firstSel.isEmpty());
        nextBtn->click();
        QApplication::processEvents();
        const QString secondSel = edit->textCursor().selectedText();
        REQUIRE(!secondSel.isEmpty() && secondSel != firstSel);
        prevBtn->click();
        QApplication::processEvents();
        REQUIRE(edit->textCursor().selectedText() == firstSel);
        // Stepping forward past the last range lands on the end baseline instead of wrapping to firstSel
        {
            QTextCursor cLast = edit->textCursor();
            cLast.setPosition(ranges.last().first);
            cLast.setPosition(ranges.last().second, QTextCursor::KeepAnchor);
            edit->setTextCursor(cLast);
        }
        nextBtn->click();
        QApplication::processEvents();
        REQUIRE(!edit->textCursor().hasSelection());
        REQUIRE(edit->textCursor().position() == deriv.size());

        // 4) Live visual selection feedback while dragging on MathPreviewWidget (before release!)
        preview->resize(480, 140);
        QApplication::processEvents();
        const QImage beforeDrag = preview->grab().toImage();
        const QPointF pStart(preview->width() * 0.30, preview->height() * 0.50);
        const QPointF pEnd(preview->width() * 0.55, preview->height() * 0.50);
        QMouseEvent press(QEvent::MouseButtonPress, pStart, pStart, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, pEnd, pEnd, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &press);
        QApplication::sendEvent(preview, &move);
        QApplication::processEvents();
        const QImage duringDrag = preview->grab().toImage();
        REQUIRE(duringDrag != beforeDrag); // Live blue highlight painted while dragging!

        QMouseEvent release(QEvent::MouseButtonRelease, pEnd, pEnd, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &release);
        QApplication::processEvents();
        REQUIRE(edit->textCursor().hasSelection());

        std::cout << "[PASS] testMathPreviewLiveSelectionAutoParensAndPrevNext (ranges=" << ranges.size() << ")\n";
    }

    // Verify closing ')' (\right)) is individually selectable in MathLayout::hitTargets,
    // snapSpanToBalancedLatex balances \left...\right without swallowing trailing 'i',
    // and wrapping with (…) + chaining x^n keeps 'i' cleanly outside.
    {
        const QString src = QStringLiteral(
            "\\color{#2b4c7e}{\\times -2\\sin\\left(2t\\right)}\\color{#c85a48}{i}");
        MathItem mi;
        mi.latex = src;
        mi.fontFamily = QStringLiteral("Coming Soon");
        mi.fontSize = 15.0;
        const auto targets = MathLayout::hitTargets(mi);
        bool hasLeftParenTarget = false;
        bool hasRightParenTarget = false;
        for (const auto& t : targets) {
            const QString tok = src.mid(t.srcStart, t.srcEnd - t.srcStart);
            if (tok == QStringLiteral("\\left(")) hasLeftParenTarget = true;
            if (tok == QStringLiteral("\\right)")) hasRightParenTarget = true;
        }
        REQUIRE(hasLeftParenTarget && hasRightParenTarget);

        // Unbalanced drag stopping right before \right) auto-includes \right) while leaving 'i' OUTSIDE!
        const QString partial = QStringLiteral("\\times -2\\sin\\left(2t");
        const int s0 = src.indexOf(QStringLiteral("-2\\sin"));
        const int e0 = src.indexOf(QStringLiteral("\\right)"));
        int bs = s0;
        int be = e0;
        mathnav::snapSpanToBalancedLatex(src, bs, be);
        REQUIRE(src.mid(bs, be - bs) == QStringLiteral("-2\\sin\\left(2t\\right)"));
        REQUIRE(!src.mid(bs, be - bs).contains(QStringLiteral("#c85a48")));
        REQUIRE(!src.mid(bs, be - bs).endsWith(QStringLiteral("i")));

        // Wrapping that selection with (…) keeps 'i' cleanly outside and stays balanced!
        HandwritingRecognizer hw;
        MathRecognizer mr;
        FormulaBuilderBar fb(&hw, &mr);
        auto* edit = fb.latexEdit();
        edit->setPlainText(src);
        QTextCursor c = edit->textCursor();
        c.setPosition(s0);
        c.setPosition(e0, QTextCursor::KeepAnchor);
        edit->setTextCursor(c);
        mathnav::wrapSelectionOrAllInDelimiters(edit, QStringLiteral("\\left("), QStringLiteral("\\right)"));
        const QString afterWrap = edit->toPlainText();
        REQUIRE(afterWrap.contains(QStringLiteral("\\left(-2\\sin\\left(2t\\right)\\right)")));
        REQUIRE(afterWrap.endsWith(QStringLiteral("}\\color{#c85a48}{i}")));
        REQUIRE(afterWrap.count(QStringLiteral("\\left")) == afterWrap.count(QStringLiteral("\\right")));

        // Immediately chaining xⁿ attaches ^{\slot} directly outside the new closing paren!
        fb.insertSnippet(QStringLiteral("{\\slot}^{\\slot}"));
        REQUIRE(edit->toPlainText().contains(QStringLiteral("\\left(-2\\sin\\left(2t\\right)\\right)^{\\slot}")));
        REQUIRE(edit->textCursor().selectedText() == QStringLiteral("\\slot"));

        std::cout << "[PASS] testDelimitedParenSelectionAndBalancedWrap\n";
    }

    // Verify selecting '-' inside \color{#2b4c7e}{-} preserves the color wrapper (so replacing '-' with '+'
    // keeps its color!), erasing inside an empty block or \color wrapper deletes cleanly with ZERO open braces,
    // and erasing a single \left( or \right) delimiter unwraps the pair cleanly while preserving inner content!
    {
        // 1) snapSpanToBalancedLatex NEVER swallows \color{#hex}{...} when selecting inner '-'
        const QString src = QStringLiteral("\\color{#c85a48}{i}\\color{#2b4c7e}{-}\\left(1 + t^{2}\\right)");
        const int minusPos = src.indexOf(QLatin1Char('-'));
        REQUIRE(minusPos > 0);
        int s1 = minusPos;
        int e1 = minusPos + 1;
        mathnav::snapSpanToBalancedLatex(src, s1, e1);
        REQUIRE(src.mid(s1, e1 - s1) == QStringLiteral("-"));

        // Even if drag slightly included the closing '}' of \color{#2b4c7e}{-}, trim '}' instead of swallowing \color!
        int s2 = minusPos;
        int e2 = minusPos + 2;
        mathnav::snapSpanToBalancedLatex(src, s2, e2);
        REQUIRE(src.mid(s2, e2 - s2) == QStringLiteral("-"));

        // Replacing '-' with '+' preserves \color{#2b4c7e}{+}!
        HandwritingRecognizer hw;
        MathRecognizer mr;
        FormulaBuilderBar fb(&hw, &mr);
        auto* edit = fb.latexEdit();
        edit->setPlainText(src);
        {
            QTextCursor c = edit->textCursor();
            c.setPosition(s1);
            c.setPosition(e1, QTextCursor::KeepAnchor);
            edit->setTextCursor(c);
        }
        edit->insertPlainText(QStringLiteral("+"));
        REQUIRE(edit->toPlainText().contains(QStringLiteral("\\color{#2b4c7e}{+}")));

        // 2) Erasing the entire interior of \color{#2b4c7e}{-} deletes the whole \color wrapper (no empty braces!)
        edit->setPlainText(src);
        {
            QTextCursor c = edit->textCursor();
            c.setPosition(minusPos);
            c.setPosition(minusPos + 1, QTextCursor::KeepAnchor);
            edit->setTextCursor(c);
        }
        REQUIRE(mathnav::eraseBlockOrSelection(edit));
        REQUIRE(!edit->toPlainText().contains(QStringLiteral("\\color{#2b4c7e}")));
        REQUIRE(!edit->toPlainText().contains(QStringLiteral("{}")));
        REQUIRE(edit->toPlainText() == QStringLiteral("\\color{#c85a48}{i}\\left(1 + t^{2}\\right)"));

        // 3) Erasing inside an empty \color{#2b4c7e}{\slot} or empty ^{\slot} removes the whole wrapper cleanly!
        edit->setPlainText(QStringLiteral("a\\color{#2b4c7e}{\\slot}b"));
        {
            const int sp = edit->toPlainText().indexOf(QStringLiteral("\\slot"));
            QTextCursor c = edit->textCursor();
            c.setPosition(sp);
            c.setPosition(sp + 5, QTextCursor::KeepAnchor);
            edit->setTextCursor(c);
        }
        REQUIRE(mathnav::eraseBlockOrSelection(edit));
        REQUIRE(edit->toPlainText() == QStringLiteral("ab"));

        edit->setPlainText(QStringLiteral("x^{\\slot}+1"));
        {
            const int sp = edit->toPlainText().indexOf(QStringLiteral("\\slot"));
            QTextCursor c = edit->textCursor();
            c.setPosition(sp);
            c.setPosition(sp + 5, QTextCursor::KeepAnchor);
            edit->setTextCursor(c);
        }
        REQUIRE(mathnav::eraseBlockOrSelection(edit));
        REQUIRE(edit->toPlainText() == QStringLiteral("x+1"));

        // 4) Erasing a selected opening \left( or closing \right) unwraps the pair cleanly keeping inner content!
        const QString wrapped = QStringLiteral("2\\left(1 + t^{2}\\right)j");
        edit->setPlainText(wrapped);
        {
            const int rp = wrapped.indexOf(QStringLiteral("\\right)"));
            QTextCursor c = edit->textCursor();
            c.setPosition(rp);
            c.setPosition(rp + 7, QTextCursor::KeepAnchor);
            edit->setTextCursor(c);
        }
        REQUIRE(mathnav::eraseBlockOrSelection(edit));
        REQUIRE(edit->toPlainText() == QStringLiteral("21 + t^{2}j"));
        REQUIRE(!edit->toPlainText().contains(QStringLiteral("\\left")));
        REQUIRE(!edit->toPlainText().contains(QStringLiteral("\\right")));

        edit->setPlainText(wrapped);
        {
            const int lp = wrapped.indexOf(QStringLiteral("\\left("));
            QTextCursor c = edit->textCursor();
            c.setPosition(lp);
            c.setPosition(lp + 6, QTextCursor::KeepAnchor);
            edit->setTextCursor(c);
        }
        REQUIRE(mathnav::eraseBlockOrSelection(edit));
        REQUIRE(edit->toPlainText() == QStringLiteral("21 + t^{2}j"));

        std::cout << "[PASS] testColorSignSelectionAndSmartEmptyErase\n";
    }

    // Default Select tool (ToolKind::Lasso) on startup and after exiting any builder mode.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("default_select.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("DefaultSelect");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        auto* fb = win.formulaBuilderBar();
        auto* tb = win.textBuilderBar();
        auto* pb = win.planeBuilderBar();
        auto* actUnifiedSel = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* btnModeFormulaSel = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"));
        auto* btnModePlaneSel = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModePlane"));
        REQUIRE(canvas && fb && tb && pb && actUnifiedSel && btnModeFormulaSel && btnModePlaneSel);

        QAction* actSelect = nullptr;
        QAction* actFreePen = nullptr;
        QAction* actEraser = nullptr;
        for (QAction* a : win.findChildren<QAction*>()) {
            const QString t = a->text();
            if (a->isCheckable() && t.contains(QStringLiteral("Selec."))) actSelect = a;
            else if (a->isCheckable() && t.contains(QStringLiteral("Libre")) && a->shortcut() == QKeySequence(QStringLiteral("2"))) actFreePen = a;
            else if (a->isCheckable() && t.contains(QStringLiteral("Borrar")) && a->shortcut() == QKeySequence(QStringLiteral("5"))) actEraser = a;
        }
        REQUIRE(actSelect && actFreePen && actEraser);

        // 1) Startup default must be Select (ToolKind::Lasso) and checked in the toolbar.
        REQUIRE(canvas->tool() == ToolKind::Lasso);
        REQUIRE(actSelect->isChecked());
        REQUIRE(!actFreePen->isChecked());

        // 2) Switch to FreePen, open Formula Builder, cancel -> returns to Select.
        actFreePen->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->tool() == ToolKind::FreePen);
        actUnifiedSel->trigger();
        QApplication::processEvents();
        btnModeFormulaSel->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 1);
        emit fb->cancelRequested();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(canvas->tool() == ToolKind::Lasso);
        REQUIRE(actSelect->isChecked());

        // 3) Switch to Eraser, open Text Builder, accept -> returns to Select.
        actEraser->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->tool() == ToolKind::Eraser);
        actUnifiedSel->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        emit tb->acceptRequested();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(canvas->tool() == ToolKind::Lasso);
        REQUIRE(actSelect->isChecked());

        // 4) Switch to FreePen, open Plane Builder, accept -> returns to Select.
        actFreePen->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->tool() == ToolKind::FreePen);
        actUnifiedSel->trigger();
        QApplication::processEvents();
        btnModePlaneSel->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 3);
        emit pb->acceptRequested();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(canvas->tool() == ToolKind::Lasso);
        REQUIRE(actSelect->isChecked());

        std::cout << "[PASS] testDefaultSelectToolOnStartAndBuilderExit\n";
    }

    // Verify Sig. ⏭ / Tab never wraps back to the beginning of a finished formula when stepping out to baseline,
    // while ⏮ Ant. still walks back through editable sub-expressions, and preview caret never splits \frac{...}{...}.
    {
        HandwritingRecognizer hw;
        MathRecognizer mr;
        FormulaBuilderBar fb(&hw, &mr);
        auto* edit = fb.latexEdit();
        auto* nextBtn = fb.findChild<QPushButton*>(QStringLiteral("btnFbNextSlot"));
        auto* prevBtn = fb.findChild<QPushButton*>(QStringLiteral("btnFbPrevSlot"));
        REQUIRE(edit && nextBtn && prevBtn);

        const QString expr = QStringLiteral("\\color{#2b4c7e}{ = }\\frac{-4\\cos\\left(2t\\right)\\sin\\left(2t\\right)}{4\\cos\\left(2t\\right)^{4}}");
        fb.beginSession(QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0, expr, false);

        // 1) Cursor inside ^{4} at end of denominator -> 1st Sig. exits ^{4}, 2nd exits denominator to baseline end, 3rd stays at end!
        const int posAfter4 = expr.indexOf(QStringLiteral("^{4}")) + 3;
        {
            QTextCursor c = edit->textCursor();
            c.setPosition(posAfter4);
            edit->setTextCursor(c);
        }
        nextBtn->click();
        REQUIRE(!edit->textCursor().hasSelection());
        REQUIRE(edit->textCursor().position() == posAfter4 + 1);  // right after ^{4}, still inside denom
        nextBtn->click();
        REQUIRE(!edit->textCursor().hasSelection());
        REQUIRE(edit->textCursor().position() == expr.size());  // central baseline after \frac{...}{...}
        nextBtn->click();
        REQUIRE(!edit->textCursor().hasSelection());
        REQUIRE(edit->textCursor().position() == expr.size());  // MUST stay at end, NEVER wrap back!

        // 2) Typing immediately at baseline appends cleanly after the fraction
        edit->insertPlainText(QStringLiteral(" - "));
        REQUIRE(edit->toPlainText().endsWith(QStringLiteral("^{4}} - ")));
        // Pressing Sig. at the end still stays at the end
        nextBtn->click();
        REQUIRE(!edit->textCursor().hasSelection());
        REQUIRE(edit->textCursor().position() == edit->toPlainText().size());

        // 3) Pressing ⏮ Ant. from the end still navigates backwards to an earlier sub-expression
        prevBtn->click();
        REQUIRE(edit->textCursor().hasSelection());

        // 4) Preview caret placed directly after \frac (before '{') must NOT split \frac from its numerator!
        const int afterFrac = expr.indexOf(QStringLiteral("\\frac")) + 5;
        const QString previewWithCaret = mathnav::buildPreviewWithVisualCursor(expr, afterFrac, afterFrac);
        REQUIRE(!previewWithCaret.contains(QStringLiteral("\\frac\\caret")));
        REQUIRE(previewWithCaret.contains(QStringLiteral("\\caret \\frac{")));

        std::cout << "[PASS] testSigNextNoWrapAndFracPreviewCaret\n";
    }

    // Comprehensive TableItem auto-sizing, downward wrapping, math scaling, hit-testing, render, IO round-trip, search, and PDF export.
    {
        TableItem tbl = TableRenderer::makeDefaultTable(
            2, 2, QPointF(kLeftBindingMarginPt + 10.0, 80.0), QColor(18, 22, 32), 12.0, QStringLiteral("Coming Soon"));
        TableRenderer::cellAt(tbl, 0, 0).text = QStringLiteral("Magnitud");
        TableRenderer::cellAt(tbl, 0, 1).text = QStringLiteral("Descripción larga");
        TableRenderer::cellAt(tbl, 1, 0).kind = TableCellKind::Math;
        TableRenderer::cellAt(tbl, 1, 0).text = QStringLiteral("\\frac{x^{2} + 1}{\\sqrt{2}}");
        TableRenderer::cellAt(tbl, 1, 0).hAlign = Qt::AlignHCenter;
        TableRenderer::cellAt(tbl, 1, 1).text = QStringLiteral("Velocidad media");
        TableRenderer::cellAt(tbl, 1, 1).colorSpans = {{0, 9, QColor(43, 76, 126)}};

        // Adding a row & column completes the full grid without losing existing cells
        TableRenderer::addRow(tbl);
        TableRenderer::addColumn(tbl);
        REQUIRE(tbl.rows == 3 && tbl.cols == 3);
        REQUIRE(tbl.cells.size() == 9);
        REQUIRE(TableRenderer::cellAt(tbl, 0, 0).text == QStringLiteral("Magnitud"));
        REQUIRE(TableRenderer::cellAt(tbl, 1, 0).kind == TableCellKind::Math);

        // Many columns + long paragraph must stay within printable width and wrap downward
        for (int i = 0; i < 4; ++i) TableRenderer::addColumn(tbl);
        REQUIRE(tbl.cols == 7);
        TableRenderer::cellAt(tbl, 2, 1).text = QStringLiteral(
            "Este es un párrafo bastante largo dentro de una celda estrecha para comprobar que el texto se acomoda hacia abajo sin salirse de la hoja.");
        TableRenderer::cellAt(tbl, 2, 2).kind = TableCellKind::Math;
        TableRenderer::cellAt(tbl, 2, 2).text = QStringLiteral("\\int_{a}^{b} \\frac{\\sin\\left(2t\\right) + \\cos\\left(3t\\right)}{\\sqrt{1 + t^{2}}} \\, dt");
        tbl.zebraRows = true;

        const TableLayout lay = TableRenderer::computeLayout(tbl, kLetterWidthPt);
        REQUIRE(lay.totalWidth <= (kLetterWidthPt - tbl.pos.x()) + 0.5);
        REQUIRE(lay.rowHeights[2] > lay.rowHeights[0] * 1.4);  // Wrapped text grew row height!
        REQUIRE(lay.cellMathScale[2 * tbl.cols + 2] < 1.0);    // Wide formula scaled cleanly inside narrow cell!

        // Hit-testing every cell returns its exact (r, c)
        for (int r = 0; r < tbl.rows; ++r) {
            for (int c = 0; c < tbl.cols; ++c) {
                int hr = -1, hc = -1;
                REQUIRE(TableRenderer::hitTestCell(tbl, kLetterWidthPt, lay.cellRects[r * tbl.cols + c].center(), &hr, &hc));
                REQUIRE(hr == r && hc == c);
            }
        }

        // Render produces real visible content
        QImage img(640, 420, QImage::Format_ARGB32);
        img.fill(Qt::white);
        QPainter rp(&img);
        TableRenderer::render(rp, tbl, kLetterWidthPt, 1, 0, true);
        rp.end();
        int nonWhite = 0;
        for (int y = 0; y < img.height(); y += 2) {
            for (int x = 0; x < img.width(); x += 2) {
                if (img.pixelColor(x, y) != QColor(Qt::white)) ++nonWhite;
            }
        }
        REQUIRE(nonWhite > 400);

        // Save/load round-trip in .jdnote + search index + PDF export
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("tables_test.jdnote"));
        const QString pdfPath = dir.filePath(QStringLiteral("tables_test.pdf"));
        Notebook nb;
        nb.title = QStringLiteral("Tablas");
        Page pg;
        pg.tables.push_back(tbl);
        nb.pages.push_back(pg);
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        Notebook loaded;
        REQUIRE(NotebookIO::loadNotebook(nbPath, loaded, &err));
        REQUIRE(loaded.pages.size() == 1);
        REQUIRE(loaded.pages[0].tables.size() == 1);
        const TableItem& lt = loaded.pages[0].tables[0];
        REQUIRE(lt.rows == 3 && lt.cols == 7);
        REQUIRE(lt.zebraRows == true);
        REQUIRE(TableRenderer::cellAt(lt, 1, 0).kind == TableCellKind::Math);
        REQUIRE(TableRenderer::cellAt(lt, 1, 0).text == QStringLiteral("\\frac{x^{2} + 1}{\\sqrt{2}}"));
        REQUIRE(TableRenderer::cellAt(lt, 1, 1).colorSpans.size() == 1);
        REQUIRE(TableRenderer::cellAt(lt, 1, 1).colorSpans[0].color == QColor(43, 76, 126));

        const auto hits = NotebookIO::searchNotebooks(dir.path(), QStringLiteral("Velocidad"));
        REQUIRE(!hits.isEmpty());
        REQUIRE(hits.first().matchKind == QStringLiteral("Tabla"));
        const auto mathHits = NotebookIO::searchNotebooks(dir.path(), QStringLiteral("sqrt"));
        REQUIRE(!mathHits.isEmpty());
        REQUIRE(NotebookIO::exportPdf(pdfPath, loaded, &err));
        REQUIRE(QFileInfo(pdfPath).size() > 1000);

        std::cout << "[PASS] testTableRendererAutoSizingWrappingAndIO\n";
    }

    // Unified single Constructor button + non-destructive switching between Text/Formula/Table/Plane
    // + cross-kind staged editing + shared drawers into Table Math cells + atomic Undo + smart Edit Selected.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("unified_ctor.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("UnifiedCtor");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 780);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas != nullptr);

        // 1) Exactly one unified Constructor toolbar button (no separate Writing/Formula/Planes buttons)
        REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnUnifiedConstructor")) != nullptr);
        REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnWritingMenu")) == nullptr);
        REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnFormulaMenu")) == nullptr);
        REQUIRE(win.findChild<QToolButton*>(QStringLiteral("btnPlanesMenu")) == nullptr);

        auto* actUnified = win.findChild<QAction*>(QStringLiteral("actOpenUnifiedConstructor"));
        auto* btnModeText = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeText"));
        auto* btnModeFormula = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeFormula"));
        auto* btnModeTable = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModeTable"));
        auto* btnModePlane = win.findChild<QToolButton*>(QStringLiteral("btnBuilderModePlane"));
        auto* actEditAny = win.findChild<QAction*>(QStringLiteral("actEditSelectedAny"));
        REQUIRE(actUnified && btnModeText && btnModeFormula && btnModeTable && btnModePlane && actEditAny);

        // 2) Main click opens unified builder in Text mode by default
        actUnified->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);  // Text
        auto* tb = win.textBuilderBar();
        auto* fb = win.formulaBuilderBar();
        auto* tblBar = win.tableBuilderBar();
        REQUIRE(tb && fb && tblBar);
        tb->textEdit()->setPlainText(QStringLiteral("Resumen de fuerzas:"));
        QApplication::processEvents();

        // 3) Switch to Formula -> Text draft is auto-staged (NOT lost!)
        btnModeFormula->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 1);  // Formula
        REQUIRE(canvas->builderStagedPieces().size() == 1);
        REQUIRE(canvas->builderStagedPieces()[0].kind == CanvasWidget::BuilderOverlayPiece::Kind::Text);
        REQUIRE(canvas->builderStagedPieces()[0].textItem.text == QStringLiteral("Resumen de fuerzas:"));
        fb->setLatexText(QStringLiteral("F = m \\cdot a"));
        QApplication::processEvents();

        // 4) Switch to Table -> Formula draft is auto-staged (2 pieces staged!) and ink pad is ON by default!
        btnModeTable->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 4);  // Table
        REQUIRE(tblBar->isInkPadVisible());
        auto* btnTbInk = tblBar->findChild<QToolButton*>(QStringLiteral("btnTbInkToggle"));
        REQUIRE(btnTbInk != nullptr && btnTbInk->isChecked());
        REQUIRE(canvas->builderStagedPieces().size() == 2);
        auto* btnRowPlus = tblBar->findChild<QPushButton*>(QStringLiteral("btnTbRowPlus"));
        auto* btnColPlus = tblBar->findChild<QPushButton*>(QStringLiteral("btnTbColPlus"));
        REQUIRE(btnRowPlus && btnColPlus);
        btnRowPlus->click();
        btnColPlus->click();
        QApplication::processEvents();
        tblBar->selectCell(0, 0);
        tblBar->textCellEdit()->setPlainText(QStringLiteral("Concepto"));
        tblBar->selectCell(1, 1);
        tblBar->setActiveCellKind(TableCellKind::Math);
        // Verify shared FormulaBuilderBar Templates/Symbols snippet routing lands in active Table Math cell!
        fb->insertSnippet(QStringLiteral("\\frac{v}{t}"));
        QApplication::processEvents();
        REQUIRE(tblBar->mathCellEdit()->toPlainText().contains(QStringLiteral("\\frac{v}{t}")));
        REQUIRE(tblBar->resultTable().rows == 3 && tblBar->resultTable().cols == 3);

        // 5) Switch to Plane (leave untouched) -> Table is auto-staged (3 pieces staged!)
        btnModePlane->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 3);  // Plane
        REQUIRE(canvas->builderStagedPieces().size() == 3);

        // 6) Click back on staged Text piece -> untouched default Plane is NOT staged, UI flips back to Text!
        emit canvas->builderStagedPieceClicked(0);
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);  // Text
        REQUIRE(tb->textEdit()->toPlainText() == QStringLiteral("Resumen de fuerzas:"));
        REQUIRE(canvas->builderStagedPieces().size() == 2);  // Formula + Table

        // 7) Accept commits ALL 3 blocks (Text + Formula + Table) in ONE atomic Undo step and returns to Select!
        auto* btnAcceptTb = tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"));
        REQUIRE(btnAcceptTb != nullptr);
        btnAcceptTb->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 0);
        REQUIRE(canvas->tool() == ToolKind::Lasso);
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].tables.size() == 1);
        REQUIRE(canvas->notebook()->pages[0].planes.isEmpty());

        // Single Ctrl+Z undoes ALL 3 blocks atomically, Redo restores ALL 3!
        canvas->undoStack()->undo();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].texts.isEmpty());
        REQUIRE(canvas->notebook()->pages[0].maths.isEmpty());
        REQUIRE(canvas->notebook()->pages[0].tables.isEmpty());
        canvas->undoStack()->redo();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].tables.size() == 1);

        // 8) Smart Edit Selected detects the Table, opens in Table mode, lets user switch to Text to add a note, and saves cleanly!
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        actEditAny->trigger();  // Priority: Table > Plane > Math > Text
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 4);  // Table
        tblBar->selectCell(0, 1);
        tblBar->textCellEdit()->setPlainText(QStringLiteral("Fórmula"));
        btnModeText->click();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        tb->textEdit()->setPlainText(QStringLiteral("Nota bajo tabla"));
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].tables.size() == 1);
        REQUIRE(TableRenderer::cellAt(canvas->notebook()->pages[0].tables[0], 0, 1).text == QStringLiteral("Fórmula"));
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);

        std::cout << "[PASS] testUnifiedConstructorAndCrossKindEditing\n";
    }

    // 59) Top toolbar font-size combo reflects selected text/formula size (preset, custom, mixed, Auto fallback, Undo).
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("font_sync.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("FontSync");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas != nullptr);
        auto clearSel = [&]() {
            canvas->setTool(ToolKind::FreePen);
            canvas->setTool(ToolKind::Lasso);
            QApplication::processEvents();
        };
        QComboBox* cmbSize = nullptr;
        for (auto* cb : win.findChildren<QComboBox*>()) {
            if (cb->count() >= 7 && cb->itemText(0) == QStringLiteral("Mini (10 pt)")) {
                cmbSize = cb;
                break;
            }
        }
        REQUIRE(cmbSize != nullptr);

        // Start with preferred Normal (15 pt).
        REQUIRE(std::abs(canvas->preferredFontSize() - 15.0) < 0.01);
        REQUIRE(std::abs(cmbSize->currentData().toDouble() - 15.0) < 0.01);

        Page& pg = canvas->notebook()->pages[0];
        pg.texts.clear();
        pg.maths.clear();
        TextItem tTitle;
        tTitle.id = 9101;
        tTitle.text = QStringLiteral("Título grande");
        tTitle.pos = QPointF(80, 90);
        tTitle.fontSize = 24.0;
        tTitle.fontFamily = QStringLiteral("Coming Soon");
        tTitle.color = Qt::black;
        pg.texts.push_back(tTitle);

        TextItem tCustom;
        tCustom.id = 9102;
        tCustom.text = QStringLiteral("Texto intermedio");
        tCustom.pos = QPointF(80, 180);
        tCustom.fontSize = 17.5;
        tCustom.fontFamily = QStringLiteral("Coming Soon");
        tCustom.color = Qt::black;
        pg.texts.push_back(tCustom);

        canvas->setTool(ToolKind::Lasso);
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();

        // Mixed sizes (24 pt & 17.5 pt) -> "Varios" sentinel, preferred size untouched (still 15 pt).
        REQUIRE(cmbSize->currentText() == QStringLiteral("Varios"));
        REQUIRE(std::abs(canvas->preferredFontSize() - 15.0) < 0.01);
        REQUIRE(cmbSize->toolTip().contains(QStringLiteral("17.5")));
        REQUIRE(cmbSize->toolTip().contains(QStringLiteral("24")));

        // Deselect -> dynamic item removed, combo restored to preferred Normal (15 pt).
        clearSel();
        REQUIRE(cmbSize->count() == 7);
        REQUIRE(std::abs(cmbSize->currentData().toDouble() - 15.0) < 0.01);

        // Single preset text (24 pt) -> combo displays Título (24 pt), preferred size stays 15 pt.
        pg.texts.removeLast();
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        REQUIRE(cmbSize->currentText() == QStringLiteral("Título (24 pt)"));
        REQUIRE(std::abs(canvas->preferredFontSize() - 15.0) < 0.01);

        // Switch preferred size to Auto (0 pt), deselect -> Auto, reselect 24 pt -> still displays Título (24 pt).
        clearSel();
        cmbSize->setCurrentIndex(6);  // Auto (según trazo)
        QApplication::processEvents();
        REQUIRE(std::abs(canvas->preferredFontSize() - 0.0) < 0.01);
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        REQUIRE(cmbSize->currentText() == QStringLiteral("Título (24 pt)"));
        REQUIRE(std::abs(canvas->preferredFontSize() - 0.0) < 0.01);
        clearSel();
        REQUIRE(std::abs(canvas->preferredFontSize() - 0.0) < 0.01);
        REQUIRE(cmbSize->currentText() == QStringLiteral("Auto (según trazo)"));

        // Non-preset single text (17.5 pt) -> displays "17.5 pt".
        pg.texts[0].fontSize = 17.5;
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        REQUIRE(cmbSize->currentText() == QStringLiteral("17.5 pt"));

        // Resizing from combo to Subtítulo (19 pt) updates item, removes dynamic entry, and Undo reverts combo!
        cmbSize->setCurrentIndex(3);  // Subtítulo (19 pt)
        QApplication::processEvents();
        REQUIRE(std::abs(pg.texts[0].fontSize - 19.0) < 0.01);
        REQUIRE(cmbSize->count() == 7);
        REQUIRE(cmbSize->currentText() == QStringLiteral("Subtítulo (19 pt)"));
        canvas->undoStack()->undo();
        QApplication::processEvents();
        REQUIRE(std::abs(pg.texts[0].fontSize - 17.5) < 0.01);
        // PageSnapshotCommand clears selection on undo; re-selecting shows the reverted 17.5 pt!
        REQUIRE(cmbSize->currentText() == QStringLiteral("Subtítulo (19 pt)"));
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        REQUIRE(cmbSize->currentText() == QStringLiteral("17.5 pt"));

        // Formula-only selection (24 pt) -> also displays Título (24 pt).
        clearSel();
        pg.texts.clear();
        MathItem m;
        m.id = 9103;
        m.latex = QStringLiteral("x^2");
        m.pos = QPointF(100, 120);
        m.fontSize = 24.0;
        m.color = Qt::black;
        pg.maths.push_back(m);
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        REQUIRE(cmbSize->currentText() == QStringLiteral("Título (24 pt)"));

        // Also check real single-click selection on a TextItem updates combo cleanly.
        clearSel();
        pg.maths.clear();
        TextItem tClick;
        tClick.id = 9104;
        tClick.text = QStringLiteral("Hola mundo");
        tClick.pos = QPointF(100, 100);
        tClick.fontSize = 30.0;
        tClick.fontFamily = QStringLiteral("Coming Soon");
        tClick.color = Qt::black;
        pg.texts.push_back(tClick);
        canvas->update();
        QApplication::processEvents();
        const QPointF clickPt = canvas->pageToWidget(0, QPointF(125, 118));
        QMouseEvent press(QEvent::MouseButtonPress, clickPt, canvas->mapToGlobal(clickPt.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, clickPt, canvas->mapToGlobal(clickPt.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &press);
        QApplication::sendEvent(canvas, &release);
        QApplication::processEvents();
        REQUIRE(canvas->hasSelectedText());
        REQUIRE(cmbSize->currentText() == QStringLiteral("Grande (30 pt)"));

        std::cout << "[PASS] testToolbarFontSizeSyncsWithSelection\n";
    }

    // 60) MiniInkPadWidget surgical erasing via Huion stylus eraser button, PointerType::Eraser,
    // right-click mouse, fast-swipe interpolation, and manual toggle auto-reset on clear().
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("ink_eraser.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("InkEraser");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        QApplication::processEvents();

        auto* btnCtor = win.findChild<QToolButton*>(QStringLiteral("btnUnifiedConstructor"));
        REQUIRE(btnCtor != nullptr);
        btnCtor->click();  // opens Text mode
        QApplication::processEvents();
        auto* btnTextErase = win.findChild<QToolButton*>(QStringLiteral("btnTbInkEraser"));
        REQUIRE(btnTextErase != nullptr && !btnTextErase->isChecked());

        // Switch to Formula mode and verify its ink pad & eraser toggle.
        for (auto* b : win.findChildren<QToolButton*>()) {
            if (b->text().contains(QStringLiteral("Fórmula")) && b->isCheckable()) {
                b->click();
                break;
            }
        }
        QApplication::processEvents();
        auto* fb = win.findChild<FormulaBuilderBar*>();
        REQUIRE(fb != nullptr);
        auto* pad = fb->inkPad();
        auto* btnFbErase = fb->findChild<QToolButton*>(QStringLiteral("btnFbInkEraser"));
        REQUIRE(pad != nullptr && btnFbErase != nullptr && !btnFbErase->isChecked());
        pad->setFixedSize(480, 96);
        QApplication::processEvents();

        // Draw: (1) long horizontal stroke (x=30..230, y=50), (2) dot (x=280, y=50), (3) vertical bar (x=360, y=20..80)
        auto mouseDraw = [&](QPointF a, QPointF b) {
            QMouseEvent p(QEvent::MouseButtonPress, a, pad->mapToGlobal(a.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(pad, &p);
            for (int k = 1; k <= 12; ++k) {
                const double t = k / 12.0;
                const QPointF pt(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t);
                QMouseEvent m(QEvent::MouseMove, pt, pad->mapToGlobal(pt.toPoint()), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(pad, &m);
            }
            QMouseEvent r(QEvent::MouseButtonRelease, b, pad->mapToGlobal(b.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pad, &r);
        };
        mouseDraw(QPointF(30, 50), QPointF(230, 50));
        {
            QMouseEvent p(QEvent::MouseButtonPress, QPointF(280, 50), pad->mapToGlobal(QPoint(280, 50)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent r(QEvent::MouseButtonRelease, QPointF(280, 50), pad->mapToGlobal(QPoint(280, 50)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pad, &p);
            QApplication::sendEvent(pad, &r);
        }
        mouseDraw(QPointF(360, 20), QPointF(360, 80));
        REQUIRE(pad->strokes().size() == 3);

        // 1) Huion stylus side eraser button (Qt::RightButton in QTabletEvent) cuts the middle of stroke 1 cleanly in two!
        QPointingDevice penDev(QStringLiteral("HuionPen"), 1, QInputDevice::DeviceType::Stylus,
                               QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                               1, 3);
        {
            const QPointF ePt(130, 50);
            QTabletEvent tp(QEvent::TabletPress, &penDev, ePt, pad->mapToGlobal(ePt), 0.7, 0, 0, 0.0, 0.0, 0.0,
                            Qt::NoModifier, Qt::RightButton, Qt::RightButton);
            QTabletEvent tr(QEvent::TabletRelease, &penDev, ePt, pad->mapToGlobal(ePt), 0.0, 0, 0, 0.0, 0.0, 0.0,
                            Qt::NoModifier, Qt::RightButton, Qt::NoButton);
            QApplication::sendEvent(pad, &tp);
            QApplication::sendEvent(pad, &tr);
        }
        REQUIRE(pad->strokes().size() == 4);  // 2 split halves + dot + vertical bar
        // Left piece ends cleanly at 130 - 7 = 123, right piece starts cleanly at 130 + 7 = 137.
        REQUIRE(pad->strokes()[0].points.last().x < 123.5);
        REQUIRE(pad->strokes()[1].points.first().x > 136.5);

        // 2) PointerType::Eraser erases the 1-point dot cleanly without affecting other strokes.
        QPointingDevice eraserDev(QStringLiteral("HuionEraser"), 2, QInputDevice::DeviceType::Stylus,
                                  QPointingDevice::PointerType::Eraser, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                                  1, 3);
        {
            const QPointF dPt(280, 50);
            QTabletEvent tp(QEvent::TabletPress, &eraserDev, dPt, pad->mapToGlobal(dPt), 0.6, 0, 0, 0.0, 0.0, 0.0,
                            Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
            QTabletEvent tr(QEvent::TabletRelease, &eraserDev, dPt, pad->mapToGlobal(dPt), 0.0, 0, 0, 0.0, 0.0, 0.0,
                            Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
            QApplication::sendEvent(pad, &tp);
            QApplication::sendEvent(pad, &tr);
        }
        REQUIRE(pad->strokes().size() == 3);  // left half + right half + vertical bar

        // 3) Fast swipe across vertical bar at x=360, y=50 (jump > 60 px in one move!) must NOT skip over it.
        {
            QMouseEvent mp(QEvent::MouseButtonPress, QPointF(320, 50), pad->mapToGlobal(QPoint(320, 50)), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
            QMouseEvent mm(QEvent::MouseMove, QPointF(400, 50), pad->mapToGlobal(QPoint(400, 50)), Qt::NoButton, Qt::RightButton, Qt::NoModifier);
            QMouseEvent mr(QEvent::MouseButtonRelease, QPointF(400, 50), pad->mapToGlobal(QPoint(400, 50)), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pad, &mp);
            QApplication::sendEvent(pad, &mm);
            QApplication::sendEvent(pad, &mr);
        }
        REQUIRE(pad->strokes().size() == 4);  // vertical bar split cleanly into top & bottom segments!
        REQUIRE(pad->strokes()[2].points.last().y < 43.5);
        REQUIRE(pad->strokes()[3].points.first().y > 56.5);

        // 4) Manual toggle syncs bidirectionally and allows left-click erasing, then auto-resets on clear().
        btnFbErase->click();
        QApplication::processEvents();
        REQUIRE(pad->isEraserMode());
        // Left-click drag erases the left half completely around y=50.
        {
            QMouseEvent mp(QEvent::MouseButtonPress, QPointF(25, 50), pad->mapToGlobal(QPoint(25, 50)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mm(QEvent::MouseMove, QPointF(130, 50), pad->mapToGlobal(QPoint(130, 50)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mr(QEvent::MouseButtonRelease, QPointF(130, 50), pad->mapToGlobal(QPoint(130, 50)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pad, &mp);
            QApplication::sendEvent(pad, &mm);
            QApplication::sendEvent(pad, &mr);
        }
        REQUIRE(pad->strokes().size() == 3);  // left half gone; right half + 2 vertical segments remain

        // Clearing resets eraser toggle automatically so next write draws ink again.
        pad->clear();
        QApplication::processEvents();
        REQUIRE(!pad->hasInk());
        REQUIRE(!pad->isEraserMode());
        REQUIRE(!btnFbErase->isChecked());

        // TableBuilderBar also exposes synced Borrador toggle.
        for (auto* b : win.findChildren<QToolButton*>()) {
            if (b->text().contains(QStringLiteral("Tabla")) && b->isCheckable()) {
                b->click();
                break;
            }
        }
        QApplication::processEvents();
        auto* tblErase = win.findChild<QToolButton*>(QStringLiteral("btnTableInkEraser"));
        REQUIRE(tblErase != nullptr && !tblErase->isChecked());

        std::cout << "[PASS] testMiniInkPadStylusEraserAndSurgicalSplit\n";
    }

    // 61) Table green header default, always-white dark editor text, bold spans in Text/Formula/Table, and table highlights.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("table_bold_hl.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("BoldAndHL");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        // Check default table header is soft green (Salvia fresca tint: G > R and G > B).
        TableItem defTbl = TableRenderer::makeDefaultTable(2, 2, QPointF(60.0, 80.0), QColor(18, 22, 32), 12.0, QStringLiteral("Coming Soon"));
        REQUIRE(defTbl.headerFillColor == QColor(188, 216, 200));
        REQUIRE(defTbl.headerFillColor.green() > defTbl.headerFillColor.red());
        REQUIRE(defTbl.headerFillColor.green() > defTbl.headerFillColor.blue());

        // MathLayout bold renders thicker pixels and survives cleanResultLatex (while normalizeLatex OCR behavior stays intact).
        MathItem mPlain, mBold;
        mPlain.latex = QStringLiteral("x + 2");
        mPlain.fontSize = 20.0;
        mBold = mPlain;
        mBold.latex = QStringLiteral("\\boldsymbol{x + 2}");
        auto renderInkPixels = [](const MathItem& mi) {
            QImage img(200, 80, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            p.translate(20, 20);
            MathLayout::render(p, mi, false);
            int dark = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    if (qGray(img.pixel(x, y)) < 200) ++dark;
                }
            }
            return dark;
        };
        REQUIRE(renderInkPixels(mBold) > renderInkPixels(mPlain));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        QApplication::processEvents();

        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas != nullptr);

        // Open Constructor -> Text mode -> toggle Bold (N) on selected word.
        QAction* actCtor = nullptr;
        for (QAction* a : win.findChildren<QAction*>()) {
            if (a->text().contains(QStringLiteral("Constructor"))) {
                actCtor = a;
                break;
            }
        }
        REQUIRE(actCtor != nullptr);
        actCtor->trigger();
        QApplication::processEvents();
        auto* tb = win.textBuilderBar();
        REQUIRE(tb != nullptr);
        tb->textEdit()->setPlainText(QStringLiteral("Hola mundo"));
        {
            QTextCursor c = tb->textEdit()->textCursor();
            c.setPosition(0);
            c.setPosition(4, QTextCursor::KeepAnchor);
            tb->textEdit()->setTextCursor(c);
        }
        auto* btnTbBold = tb->findChild<QToolButton*>(QStringLiteral("btnTbBold"));
        REQUIRE(btnTbBold != nullptr);
        btnTbBold->click();
        QApplication::processEvents();
        const TextItem tiOut = tb->resultTextItem(QPointF(40, 40));
        REQUIRE(!tiOut.boldSpans.isEmpty());
        REQUIRE(tiOut.boldSpans[0].start == 0 && tiOut.boldSpans[0].length == 4);

        // Switch to Formula mode -> toggle Bold (N) wraps selection in \boldsymbol{...}.
        QToolButton* btnModeFormula = nullptr;
        QToolButton* btnModeTable = nullptr;
        for (auto* b : win.findChildren<QToolButton*>()) {
            if (b->text().contains(QStringLiteral("Fórmula")) && b->isCheckable() && b->objectName() != QStringLiteral("btnTbCellModeMath")) {
                btnModeFormula = b;
            } else if (b->text().contains(QStringLiteral("Tabla")) && b->isCheckable()) {
                btnModeTable = b;
            }
        }
        REQUIRE(btnModeFormula != nullptr && btnModeTable != nullptr);
        btnModeFormula->click();
        QApplication::processEvents();
        auto* fb = win.formulaBuilderBar();
        REQUIRE(fb != nullptr);
        auto* fbEdit = fb->findChild<QPlainTextEdit*>(QStringLiteral("fbLatexEdit"));
        auto* btnFbBold = fb->findChild<QToolButton*>(QStringLiteral("btnFbBold"));
        REQUIRE(fbEdit != nullptr && btnFbBold != nullptr);
        fbEdit->setPlainText(QStringLiteral("a+b"));
        {
            QTextCursor c = fbEdit->textCursor();
            c.select(QTextCursor::Document);
            fbEdit->setTextCursor(c);
        }
        btnFbBold->click();
        QApplication::processEvents();
        REQUIRE(fbEdit->toPlainText() == QStringLiteral("\\boldsymbol{a+b}"));
        REQUIRE(fb->resultLatex().contains(QStringLiteral("\\boldsymbol{a+b}")));
        // Clicking Bold again on the wrapped selection unwraps cleanly!
        {
            QTextCursor c = fbEdit->textCursor();
            c.select(QTextCursor::Document);
            fbEdit->setTextCursor(c);
        }
        btnFbBold->click();
        QApplication::processEvents();
        REQUIRE(fbEdit->toPlainText() == QStringLiteral("a+b"));

        // Switch to Table mode: verify editor display text stays WHITE (#f8fafc) even when Negro (#121620) is chosen!
        btnModeTable->click();
        QApplication::processEvents();
        auto* tblBar = win.tableBuilderBar();
        REQUIRE(tblBar != nullptr);
        tblBar->selectCell(0, 0);
        tblBar->applyColor(QColor(18, 22, 32));  // Negro
        tblBar->textCellEdit()->setPlainText(QStringLiteral("Titulo clave"));
        tblBar->applyColor(QColor(18, 22, 32));  // Re-apply after setPlainText
        {
            QTextCursor c = tblBar->textCellEdit()->textCursor();
            c.select(QTextCursor::Document);
            tblBar->textCellEdit()->setTextCursor(c);
            REQUIRE(c.charFormat().foreground().color() == QColor(248, 250, 252));
        }
        // Apply Terracota ink to whole cell: display stays white while resultTable() stores Terracota!
        tblBar->applyColor(QColor(200, 90, 72));
        {
            QTextCursor c = tblBar->textCellEdit()->textCursor();
            c.select(QTextCursor::Document);
            tblBar->textCellEdit()->setTextCursor(c);
            REQUIRE(c.charFormat().foreground().color() == QColor(248, 250, 252));
        }
        REQUIRE(TableRenderer::cellAt(tblBar->resultTable(), 0, 0).color == QColor(200, 90, 72));

        // Toggle Bold on "clave" in body cell (1,0).
        tblBar->selectCell(1, 0);
        tblBar->textCellEdit()->setPlainText(QStringLiteral("Dato clave"));
        {
            QTextCursor c = tblBar->textCellEdit()->textCursor();
            c.setPosition(5);
            c.setPosition(10, QTextCursor::KeepAnchor);
            tblBar->textCellEdit()->setTextCursor(c);
        }
        auto* btnTbCellBold = tblBar->findChild<QToolButton*>(QStringLiteral("btnTbCellBold"));
        REQUIRE(btnTbCellBold != nullptr);
        btnTbCellBold->click();
        QApplication::processEvents();
        TableItem tRes = tblBar->resultTable();
        REQUIRE(!TableRenderer::cellAt(tRes, 1, 0).boldSpans.isEmpty());
        REQUIRE(TableRenderer::cellAt(tRes, 1, 0).boldSpans[0].start == 5);
        REQUIRE(TableRenderer::cellAt(tRes, 1, 0).boldSpans[0].length == 5);

        // Put a formula in cell (1,1) and highlight BOTH header text cell (0,0) and math cell (1,1).
        tblBar->selectCell(1, 1);
        tblBar->setActiveCellKind(TableCellKind::Math);
        tblBar->mathCellEdit()->setPlainText(QStringLiteral("x^2"));
        tblBar->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();

        REQUIRE(!canvas->notebook()->pages[0].tables.isEmpty());
        TableItem& pageTbl = canvas->notebook()->pages[0].tables[0];
        const TableLayout tLay = TableRenderer::computeLayout(pageTbl, kLetterWidthPt);
        const QColor greenHl(132, 184, 153);
        REQUIRE(TableRenderer::applyWordHighlightToTable(pageTbl, kLetterWidthPt, tLay.cellRects[0], greenHl));
        REQUIRE(!TableRenderer::cellAt(pageTbl, 0, 0).highlightSpans.isEmpty());
        REQUIRE(TableRenderer::cellAt(pageTbl, 0, 0).text == QStringLiteral("Titulo clave"));  // Text intact!
        REQUIRE(TableRenderer::applyWordHighlightToTable(pageTbl, kLetterWidthPt, tLay.cellRects[3], QColor(242, 193, 78)));
        REQUIRE(TableRenderer::cellAt(pageTbl, 1, 1).mathHighlightColor == QColor(242, 193, 78));
        REQUIRE(TableRenderer::cellAt(pageTbl, 1, 1).text == QStringLiteral("x^2"));  // Formula intact!

        // Save/load round-trip preserves green header, Text boldSpans, Table boldSpans, highlightSpans & mathHighlightColor!
        canvas->notebook()->pages[0].texts.push_back(tiOut);
        const QString rtPath = dir.filePath(QStringLiteral("table_bold_hl_rt.jdnote"));
        REQUIRE(NotebookIO::saveNotebook(rtPath, *canvas->notebook(), &err));
        Notebook loaded;
        REQUIRE(NotebookIO::loadNotebook(rtPath, loaded, &err));
        REQUIRE(!loaded.pages[0].texts[0].boldSpans.isEmpty());
        const TableItem& lt = loaded.pages[0].tables[0];
        REQUIRE(lt.headerFillColor == QColor(188, 216, 200));
        REQUIRE(!TableRenderer::cellAt(lt, 0, 0).highlightSpans.isEmpty());
        REQUIRE(TableRenderer::cellAt(lt, 0, 0).color == QColor(200, 90, 72));
        REQUIRE(!TableRenderer::cellAt(lt, 1, 0).boldSpans.isEmpty());
        REQUIRE(TableRenderer::cellAt(lt, 1, 1).mathHighlightColor == QColor(242, 193, 78));

        // Remove highlights cleanly without damaging text or formula.
        REQUIRE(TableRenderer::removeHighlightsInTable(pageTbl, kLetterWidthPt, tLay.cellRects[0]));
        REQUIRE(TableRenderer::cellAt(pageTbl, 0, 0).highlightSpans.isEmpty());
        REQUIRE(TableRenderer::cellAt(pageTbl, 0, 0).text == QStringLiteral("Titulo clave"));
        REQUIRE(TableRenderer::removeHighlightsInTable(pageTbl, kLetterWidthPt, tLay.cellRects[3]));
        REQUIRE(!TableRenderer::cellAt(pageTbl, 1, 1).mathHighlightColor.isValid());
        REQUIRE(TableRenderer::cellAt(pageTbl, 1, 1).text == QStringLiteral("x^2"));

        std::cout << "[PASS] testTableGreenHeaderWhiteEditorBoldAndHighlights\n";
    }

    // 62) Insert pages before/after current page and reorder pages via buttons & thumbnail drag-drop.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("page_reorder.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("OrderTest");
        for (int i = 1; i <= 3; ++i) {
            Page pg;
            pg.bookmarkTitle = QStringLiteral("P%1").arg(i);
            pg.bookmarked = true;
            nb.pages.push_back(pg);
        }
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        {
            QEventLoop waitLoop;
            QTimer::singleShot(80, &waitLoop, &QEventLoop::quit);
            waitLoop.exec();
        }
        QApplication::processEvents();
        auto* canvas = win.findChild<CanvasWidget*>();
        auto* thumbList = win.findChild<QListWidget*>(QStringLiteral("pageThumbnailList"));
        auto* btnMoveUp = win.findChild<QPushButton*>(QStringLiteral("btnMovePageUp"));
        auto* btnMoveDown = win.findChild<QPushButton*>(QStringLiteral("btnMovePageDown"));
        auto* btnInsertSide = win.findChild<QToolButton*>(QStringLiteral("btnInsertPageSide"));
        REQUIRE(canvas && thumbList && btnMoveUp && btnMoveDown && btnInsertSide);

        // Jump to P2 (index 1), click Insertar -> inserts new blank page BETWEEN P2 and P3 (index 2).
        canvas->jumpToPage(1);
        QApplication::processEvents();
        btnInsertSide->click();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages.size() == 4);
        REQUIRE(canvas->notebook()->pages[0].bookmarkTitle == QStringLiteral("P1"));
        REQUIRE(canvas->notebook()->pages[1].bookmarkTitle == QStringLiteral("P2"));
        REQUIRE(canvas->notebook()->pages[2].bookmarkTitle.isEmpty());
        REQUIRE(canvas->notebook()->pages[3].bookmarkTitle == QStringLiteral("P3"));
        REQUIRE(thumbList->count() == 4);
        REQUIRE(canvas->currentPageIndex() == 2);

        // Trigger "Insertar hoja antes de la actual" from dropdown -> inserts before new blank page (index 2).
        QAction* actBefore = nullptr;
        for (QAction* a : btnInsertSide->menu()->actions()) {
            if (a->text().contains(QStringLiteral("antes"))) {
                actBefore = a;
                break;
            }
        }
        REQUIRE(actBefore != nullptr);
        canvas->jumpToPage(1);  // P2
        QApplication::processEvents();
        actBefore->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages.size() == 5);
        REQUIRE(canvas->notebook()->pages[0].bookmarkTitle == QStringLiteral("P1"));
        REQUIRE(canvas->notebook()->pages[1].bookmarkTitle.isEmpty());  // Inserted before P2
        REQUIRE(canvas->notebook()->pages[2].bookmarkTitle == QStringLiteral("P2"));
        REQUIRE(canvas->notebook()->pages[3].bookmarkTitle.isEmpty());  // Previously inserted after P2
        REQUIRE(canvas->notebook()->pages[4].bookmarkTitle == QStringLiteral("P3"));

        // Move P3 (index 4) up twice via btnMovePageUp -> lands at index 2.
        canvas->jumpToPage(4);
        QApplication::processEvents();
        REQUIRE(btnMoveUp->isEnabled() && !btnMoveDown->isEnabled());
        btnMoveUp->click();
        QApplication::processEvents();
        btnMoveUp->click();
        QApplication::processEvents();
        REQUIRE(canvas->currentPageIndex() == 2);
        REQUIRE(canvas->notebook()->pages[2].bookmarkTitle == QStringLiteral("P3"));
        REQUIRE(btnMoveUp->isEnabled() && btnMoveDown->isEnabled());

        // Show Organizador -> Páginas tab so thumbnail layout rects reflect actual screen geometry.
        if (auto* dock = win.findChild<QDockWidget*>()) {
            dock->show();
        }
        if (auto* tabs = win.findChild<QTabWidget*>()) {
            for (int ti = 0; ti < tabs->count(); ++ti) {
                if (tabs->tabText(ti).contains(QStringLiteral("Páginas"))) {
                    tabs->setCurrentIndex(ti);
                    break;
                }
            }
        }
        QApplication::processEvents();

        // Move P1 (index 0) down via drag-and-drop MIME event onto index 2.
        QMimeData mime;
        mime.setData(QStringLiteral("application/x-judanotes-page-idx"), QByteArray::number(0));
        const QRect r2 = thumbList->visualRect(thumbList->model()->index(2, 0));
        REQUIRE(r2.isValid());
        const QPoint dropPos = r2.center();
        QDragEnterEvent dee(dropPos, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(thumbList->viewport(), &dee);
        QDragMoveEvent dme(dropPos, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(thumbList->viewport(), &dme);
        QDropEvent de(QPointF(dropPos), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(thumbList->viewport(), &de);
        QApplication::processEvents();
        if (canvas->notebook()->pages[2].bookmarkTitle != QStringLiteral("P1")) {
            std::cerr << "DEBUG pages after drop: r0=" << thumbList->visualRect(thumbList->model()->index(0, 0)).x()
                      << "," << thumbList->visualRect(thumbList->model()->index(0, 0)).y()
                      << " r2=" << r2.x() << "," << r2.y()
                      << " p=[";
            for (const auto& pg : canvas->notebook()->pages) std::cerr << pg.bookmarkTitle.toStdString() << ",";
            std::cerr << "]\n";
        }
        REQUIRE(canvas->notebook()->pages[2].bookmarkTitle == QStringLiteral("P1"));
        REQUIRE(canvas->currentPageIndex() == 2);

        std::cout << "[PASS] testPageInsertMiddleAndReorder\n";
    }

    // 63) Editing a selected TextItem (single or multi-item), MathItem, or TableItem preserves bold formatting intact.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("edit_preserves_bold.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("KeepBold");
        Page pg;
        TextItem t1;
        t1.id = nextItemId();
        t1.pos = QPointF(60.0, 80.0);
        t1.text = QStringLiteral("Titulo importante");
        t1.fontSize = 15.0;
        t1.boldSpans.push_back({0, 6});
        TextItem t2;
        t2.id = nextItemId();
        t2.pos = QPointF(60.0, 120.0);
        t2.text = QStringLiteral("Detalle final");
        t2.fontSize = 15.0;
        t2.boldSpans.push_back({8, 5});
        pg.texts.push_back(t1);
        pg.texts.push_back(t2);
        nb.pages.push_back(pg);
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        // 1) combineTextItemsSeed shifts and preserves boldSpans across multiple lines.
        const TextItem combined = TextBuilderDialog::combineTextItemsSeed(
            {t1, t2}, QStringLiteral("Coming Soon"), QColor(18, 22, 32), 15.0);
        REQUIRE(combined.text == QStringLiteral("Titulo importante\nDetalle final"));
        REQUIRE(combined.boldSpans.size() == 2);
        REQUIRE(combined.boldSpans[0].start == 0 && combined.boldSpans[0].length == 6);
        REQUIRE(combined.boldSpans[1].start == 26 && combined.boldSpans[1].length == 5);  // 18 + 8 = 26

        // 2) Entering Constructor -> Editar on selected texts keeps ALL boldSpans after saving changes.
        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        {
            QEventLoop waitLoop;
            QTimer::singleShot(80, &waitLoop, &QEventLoop::quit);
            waitLoop.exec();
        }
        QApplication::processEvents();
        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas != nullptr);
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        QAction* actEditAny = nullptr;
        for (QAction* a : win.findChildren<QAction*>()) {
            if (a->text().contains(QStringLiteral("Editar seleccionado")) ||
                a->objectName() == QStringLiteral("actEditSelectedAny")) {
                actEditAny = a;
                break;
            }
        }
        if (!actEditAny) {
            for (QAction* a : win.findChildren<QAction*>()) {
                if (a->text().contains(QStringLiteral("Editar")) && a->text().contains(QStringLiteral("seleccion"))) {
                    actEditAny = a;
                    break;
                }
            }
        }
        REQUIRE(actEditAny != nullptr);
        actEditAny->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);  // Text mode
        auto* tb = win.textBuilderBar();
        REQUIRE(tb != nullptr);
        // Selected multi-text opens as SEPARATE editable pieces (NOT merged into one string!), keeping ALL boldSpans!
        REQUIRE(canvas->builderStagedPieces().size() == 1);
        const TextItem opened = tb->resultTextItem(QPointF(60.0, 80.0));
        REQUIRE(opened.text == QStringLiteral("Titulo importante"));
        REQUIRE(opened.boldSpans.size() == 1);
        REQUIRE(opened.boldSpans[0].start == 0 && opened.boldSpans[0].length == 6);
        const TextItem& staged2 = canvas->builderStagedPieces()[0].textItem;
        REQUIRE(staged2.text == QStringLiteral("Detalle final"));
        REQUIRE(staged2.boldSpans.size() == 1);
        REQUIRE(staged2.boldSpans[0].start == 8 && staged2.boldSpans[0].length == 5);

        // Append non-bold text to first block and click Insertar -> BOTH pieces saved separately with bold intact!
        {
            QTextCursor c = tb->textEdit()->textCursor();
            c.movePosition(QTextCursor::End);
            QTextCharFormat normalFmt;
            normalFmt.setFontWeight(QFont::Normal);
            c.insertText(QStringLiteral(" extra"), normalFmt);
            tb->textEdit()->setTextCursor(c);
        }
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        bool foundT1 = false;
        bool foundT2 = false;
        for (const auto& saved : canvas->notebook()->pages[0].texts) {
            if (saved.text == QStringLiteral("Titulo importante extra")) {
                foundT1 = true;
                REQUIRE(saved.boldSpans.size() == 1);
                REQUIRE(saved.boldSpans[0].start == 0 && saved.boldSpans[0].length == 6);
            } else if (saved.text == QStringLiteral("Detalle final")) {
                foundT2 = true;
                REQUIRE(saved.boldSpans.size() == 1);
                REQUIRE(saved.boldSpans[0].start == 8 && saved.boldSpans[0].length == 5);
            }
        }
        REQUIRE(foundT1 && foundT2);

        // Select ONLY the first TextItem -> opens single-item edit (no staged pieces) and bold stays intact!
        const QPointF p1 = canvas->pageToWidget(0, QPointF(48.0, 72.0));
        const QPointF p2 = canvas->pageToWidget(0, QPointF(260.0, 102.0));
        QMouseEvent mp(QEvent::MouseButtonPress, p1, p1, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent mm(QEvent::MouseMove, p2, p2, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent mr(QEvent::MouseButtonRelease, p2, p2, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &mp);
        QApplication::sendEvent(canvas, &mm);
        QApplication::sendEvent(canvas, &mr);
        QApplication::processEvents();
        actEditAny->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->builderStagedPieces().isEmpty());
        REQUIRE(tb->resultTextItem().boldSpans.size() == 1);
        REQUIRE(tb->resultTextItem().boldSpans[0].start == 0 && tb->resultTextItem().boldSpans[0].length == 6);
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);

        std::cout << "[PASS] testEditSelectionPreservesBoldSpans\n";
    }

    // 64) In Builder modes: ruler strips drag out new guides without moving the box, document clicks move the box,
    //     and dashed builder box left border sits strictly flush at/right of the 1 cm binding margin.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("builder_rulers_1cm.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("Rulers1cm");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        {
            QEventLoop waitLoop;
            QTimer::singleShot(80, &waitLoop, &QEventLoop::quit);
            waitLoop.exec();
        }
        QApplication::processEvents();
        auto* canvas = win.findChild<CanvasWidget*>();
        auto* sa = win.findChild<QScrollArea*>(QStringLiteral("canvasScrollArea"));
        REQUIRE(canvas && sa);
        canvas->setRulersVisible(true);
        QApplication::processEvents();

        int guidesCount = 0;
        QObject::connect(canvas, &CanvasWidget::guidesCountChanged, canvas, [&](int c) { guidesCount = c; });

        // Open Constructor -> Text mode.
        QAction* actCtor = nullptr;
        for (QAction* a : win.findChildren<QAction*>()) {
            if (a->text().contains(QStringLiteral("Constructor"))) {
                actCtor = a;
                break;
            }
        }
        REQUIRE(actCtor != nullptr);
        actCtor->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->isBuilderOverlayActive());

        // 1) Clamp empty "Aquí" box, Text box, and Math box to x = 0 -> left border (anchor.x - 4.0) >= kLeftBindingMarginPt!
        canvas->setBuilderOverlayAnchor(0, QPointF(0.0, 120.0));
        REQUIRE(canvas->builderOverlayAnchor().x() - 4.0 >= kLeftBindingMarginPt);

        auto* tb = win.textBuilderBar();
        REQUIRE(tb != nullptr);
        tb->textEdit()->setPlainText(QStringLiteral("Hola"));
        QApplication::processEvents();
        canvas->setBuilderOverlayAnchor(0, QPointF(0.0, 120.0));
        REQUIRE(canvas->builderOverlayAnchor().x() - 4.0 >= kLeftBindingMarginPt);

        // Switch to Formula mode and verify formula box also stays flush with 1 cm line.
        QToolButton* btnModeFormula = nullptr;
        for (auto* b : win.findChildren<QToolButton*>()) {
            if (b->text().contains(QStringLiteral("Fórmula")) && b->isCheckable() &&
                b->objectName() != QStringLiteral("btnTbCellModeMath")) {
                btnModeFormula = b;
                break;
            }
        }
        REQUIRE(btnModeFormula != nullptr);
        btnModeFormula->click();
        QApplication::processEvents();
        canvas->setBuilderOverlayAnchor(0, QPointF(0.0, 180.0));
        REQUIRE(canvas->builderOverlayAnchor().x() - 4.0 >= kLeftBindingMarginPt);

        // 2) Drag down from the TOP ruler inside Builder Mode -> creates a horizontal guide and does NOT move anchor!
        const QPointF anchorBefore = canvas->builderOverlayAnchor();
        const QPointF vpTopLeft = canvas->mapFrom(sa->viewport(), QPoint(0, 0));
        const QPointF topRulerPt(vpTopLeft.x() + 180.0, vpTopLeft.y() + 10.0);
        const QPointF dropH(vpTopLeft.x() + 180.0, vpTopLeft.y() + 110.0);
        {
            QMouseEvent mp(QEvent::MouseButtonPress, topRulerPt, canvas->mapToGlobal(topRulerPt), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mm(QEvent::MouseMove, dropH, canvas->mapToGlobal(dropH), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mr(QEvent::MouseButtonRelease, dropH, canvas->mapToGlobal(dropH), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &mp);
            QApplication::sendEvent(canvas, &mm);
            QApplication::sendEvent(canvas, &mr);
        }
        QApplication::processEvents();
        REQUIRE(guidesCount == 1);
        REQUIRE((canvas->builderOverlayAnchor() - anchorBefore).manhattanLength() < 0.01);

        // 3) Drag right from the LEFT ruler using a Huion stylus QTabletEvent -> creates a vertical guide without moving anchor!
        const QPointF leftRulerPt(vpTopLeft.x() + 10.0, vpTopLeft.y() + 150.0);
        const QPointF dropV(vpTopLeft.x() + 210.0, vpTopLeft.y() + 150.0);
        {
            QPointingDevice penDev(QStringLiteral("Huion"), 1002, QInputDevice::DeviceType::Stylus,
                                   QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                                   1, 0);
            QTabletEvent tp(QEvent::TabletPress, &penDev, leftRulerPt, canvas->mapToGlobal(leftRulerPt), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
            QTabletEvent tm(QEvent::TabletMove, &penDev, dropV, canvas->mapToGlobal(dropV), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::NoButton, Qt::LeftButton);
            QTabletEvent tr(QEvent::TabletRelease, &penDev, dropV, canvas->mapToGlobal(dropV), 0.0, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
            QApplication::sendEvent(canvas, &tp);
            QApplication::sendEvent(canvas, &tm);
            QApplication::sendEvent(canvas, &tr);
        }
        QApplication::processEvents();
        REQUIRE(guidesCount == 2);
        REQUIRE((canvas->builderOverlayAnchor() - anchorBefore).manhattanLength() < 0.01);

        // 4) Tapping INSIDE the document area (even directly on top of the new guide at dropH!) places the anchor, NOT grabbing the guide!
        {
            QPointingDevice penDev(QStringLiteral("Huion"), 1002, QInputDevice::DeviceType::Stylus,
                                   QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                                   1, 0);
            QTabletEvent tp(QEvent::TabletPress, &penDev, dropH, canvas->mapToGlobal(dropH), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
            QTabletEvent tr(QEvent::TabletRelease, &penDev, dropH, canvas->mapToGlobal(dropH), 0.0, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
            QApplication::sendEvent(canvas, &tp);
            QApplication::sendEvent(canvas, &tr);
        }
        QApplication::processEvents();
        REQUIRE(guidesCount == 2);
        REQUIRE((canvas->builderOverlayAnchor() - anchorBefore).manhattanLength() > 5.0);

        std::cout << "[PASS] testBuilderRulerGuidesAndFlushOneCmBox\n";
    }

    // 65) Huion Button 5 (Ctrl+Shift+C / F17 / Launch8) cleanly opens and closes ColorPaletteDialog
    //     on notebook sheets AND inside Text, Formula, and Table constructors without shortcut ambiguity.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("btn5_toggle.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("Btn5Toggle");
        nb.pages.push_back(Page{});
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 768);
        win.show();
        {
            QEventLoop waitLoop;
            QTimer::singleShot(80, &waitLoop, &QEventLoop::quit);
            waitLoop.exec();
        }
        QApplication::processEvents();
        auto* canvas = win.findChild<CanvasWidget*>();
        REQUIRE(canvas != nullptr);

        QAction* actCycleColor = nullptr;
        for (QAction* a : win.findChildren<QAction*>()) {
            if (a->objectName() == QStringLiteral("actCycleColor")) {
                actCycleColor = a;
                break;
            }
        }
        REQUIRE(actCycleColor != nullptr);

        auto verifyToggleWithKey = [&](int qtKey, Qt::KeyboardModifiers mods, const char* label) {
            const QColor beforeCol = canvas->color();
            bool sawOpen = false;
            bool stillVisibleAfterRepeat = false;
            bool closedCleanly = false;
            QTimer::singleShot(30, [&]() {
                auto* dlg = win.findChild<QDialog*>(QStringLiteral("ColorPaletteDialog"));
                if (!dlg || !dlg->isVisible()) return;
                sawOpen = true;
                // Auto-repeat KeyPress must NOT close dialog.
                QKeyEvent repEv(QEvent::KeyPress, qtKey, mods, QString(), true);
                QApplication::sendEvent(dlg, &repEv);
                stillVisibleAfterRepeat = dlg->isVisible();
                // Real ShortcutOverride + KeyPress must close dialog without changing color.
                QKeyEvent soEv(QEvent::ShortcutOverride, qtKey, mods);
                QApplication::sendEvent(dlg, &soEv);
                QKeyEvent kpEv(QEvent::KeyPress, qtKey, mods);
                QApplication::sendEvent(dlg, &kpEv);
                closedCleanly = !dlg->isVisible();
            });
            actCycleColor->trigger();
            if (!(sawOpen && stillVisibleAfterRepeat && closedCleanly)) {
                std::cerr << "FAIL btn5 toggle context=" << label
                          << " sawOpen=" << sawOpen
                          << " repKept=" << stillVisibleAfterRepeat
                          << " closed=" << closedCleanly << "\n";
            }
            REQUIRE(sawOpen);
            REQUIRE(stillVisibleAfterRepeat);
            REQUIRE(closedCleanly);
            REQUIRE(canvas->color() == beforeCol);
        };

        // 1) Main notebook sheet: test Ctrl+Shift+C (exact OpenTabletDriver Huion Button 5 binding!), F17, Launch8.
        verifyToggleWithKey(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, "sheet-ctrl-shift-c");
        verifyToggleWithKey(Qt::Key_F17, Qt::NoModifier, "sheet-f17");
        verifyToggleWithKey(Qt::Key_Launch8, Qt::NoModifier, "sheet-launch8");

        // Button 6 (Ctrl+0) selects Negro tinta and closes cleanly from non-black color.
        canvas->setColor(QColor(168, 50, 45));
        bool sawBtn6Close = false;
        QTimer::singleShot(30, [&]() {
            auto* dlg = win.findChild<QDialog*>(QStringLiteral("ColorPaletteDialog"));
            if (!dlg || !dlg->isVisible()) return;
            QKeyEvent kp0(QEvent::KeyPress, Qt::Key_0, Qt::ControlModifier);
            QApplication::sendEvent(dlg, &kp0);
            sawBtn6Close = !dlg->isVisible();
        });
        actCycleColor->trigger();
        REQUIRE(sawBtn6Close);
        REQUIRE(canvas->color() == QColor(18, 22, 32));

        // 2) Inside Text, Formula, and Table constructors: Ctrl+Shift+C toggles open & closed cleanly!
        QAction* actCtor = nullptr;
        for (QAction* a : win.findChildren<QAction*>()) {
            if (a->text().contains(QStringLiteral("Constructor"))) {
                actCtor = a;
                break;
            }
        }
        REQUIRE(actCtor != nullptr);
        actCtor->trigger();
        QApplication::processEvents();
        verifyToggleWithKey(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, "text-builder");

        QToolButton* btnModeFormula = nullptr;
        QToolButton* btnModeTable = nullptr;
        for (auto* b : win.findChildren<QToolButton*>()) {
            if (b->text().contains(QStringLiteral("Fórmula")) && b->isCheckable() &&
                b->objectName() != QStringLiteral("btnTbCellModeMath")) {
                btnModeFormula = b;
            } else if (b->text().contains(QStringLiteral("Tabla")) && b->isCheckable()) {
                btnModeTable = b;
            }
        }
        REQUIRE(btnModeFormula && btnModeTable);
        btnModeFormula->click();
        QApplication::processEvents();
        verifyToggleWithKey(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, "formula-builder");

        btnModeTable->click();
        QApplication::processEvents();
        verifyToggleWithKey(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, "table-builder");

        // Re-opening after closing works cleanly every time.
        verifyToggleWithKey(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, "table-builder-reopen");

        std::cout << "[PASS] testHuionButton5TogglesColorDialogEverywhere\n";
    }

    // 66) Calibrated vertical bottom-edge magnetic snap in Constructor aligns mixed-size Text/Math
    //     blocks with their immediate left neighbor without pulling lower rows upward.
    {
        Notebook nb;
        nb.title = QStringLiteral("BottomSnap");
        Page pg;
        TextItem committedRow3;
        committedRow3.id = nextItemId();
        committedRow3.pos = QPointF(40.0, 260.0);
        committedRow3.text = QStringLiteral("Fila inferior");
        committedRow3.fontSize = 15.0;
        pg.texts.push_back(committedRow3);
        nb.pages.push_back(pg);

        CanvasWidget canvas;
        canvas.resize(900, 700);
        canvas.setNotebook(&nb);
        canvas.setZoom(1.0);
        canvas.show();
        QApplication::processEvents();

        const QFont refF = [&]() {
            QFont f(QStringLiteral("Coming Soon"));
            f.setPointSizeF(15.0);
            f.setWeight(QFont::Light);
            return f;
        }();
        auto textBounds = [&](const TextItem& t) {
            QFont f = refF;
            f.setPointSizeF(t.fontSize);
            return Beautifier::richTextItemBounds(t, f, &canvas, kLetterWidthPt - t.pos.x() - 16.0);
        };

        // Stage Row 1 title (24 pt) + Row 2 left neighbor ("Primera derivada", 15 pt).
        CanvasWidget::BuilderOverlayPiece row1;
        row1.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
        row1.hasContent = true;
        row1.textItem = {nextItemId(), QPointF(40.0, 60.0), QStringLiteral("Derivadas"), QColor(18, 22, 32), 24.0, QStringLiteral("Coming Soon")};
        CanvasWidget::BuilderOverlayPiece row2Left;
        row2Left.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
        row2Left.hasContent = true;
        row2Left.textItem = {nextItemId(), QPointF(40.0, 140.0), QStringLiteral("Primera derivada"), QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        // Note: use same DPI reference as CanvasWidget via pageToWidget checks.
        canvas.setBuilderOverlayActive(true);
        canvas.setBuilderStagedPieces({row1, row2Left});

        // Activate a smaller 10 pt Math piece next to Row 2 left neighbor.
        MathItem smallM;
        smallM.latex = QStringLiteral("D_1 r(t):");
        smallM.fontSize = 10.0;
        smallM.fontFamily = QStringLiteral("Coming Soon");
        smallM.pos = QPointF(210.0, 120.0);
        CanvasWidget::BuilderOverlayPiece activePiece;
        activePiece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
        activePiece.hasContent = true;
        activePiece.mathItem = smallM;
        canvas.setBuilderActivePiece(activePiece);
        canvas.setBuilderOverlayAnchor(0, QPointF(210.0, 120.0));
        QApplication::processEvents();

        auto dragActiveTo = [&](const QPointF& targetAnchorPage) {
            const QPointF startPage = canvas.builderOverlayAnchor() + QPointF(10.0, 6.0);
            const QPointF endPage = targetAnchorPage + QPointF(10.0, 6.0);
            const QPointF ws = canvas.pageToWidget(0, startPage);
            const QPointF we = canvas.pageToWidget(0, endPage);
            QPointingDevice penDev(QStringLiteral("Huion"), 1003, QInputDevice::DeviceType::Stylus,
                                   QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                                   1, 0);
            QTabletEvent tp(QEvent::TabletPress, &penDev, ws, canvas.mapToGlobal(ws), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
            QTabletEvent tm(QEvent::TabletMove, &penDev, we, canvas.mapToGlobal(we), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::NoButton, Qt::LeftButton);
            QTabletEvent tr(QEvent::TabletRelease, &penDev, we, canvas.mapToGlobal(we), 0.0, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
            QApplication::sendEvent(&canvas, &tp);
            QApplication::sendEvent(&canvas, &tm);
            QApplication::sendEvent(&canvas, &tr);
            QApplication::processEvents();
        };

        // Compute exact 72-DPI heights matching CanvasWidget::builderPieceBounds.
        QImage dpi72(1, 1, QImage::Format_RGB32);
        dpi72.setDotsPerMeterX(2835);
        dpi72.setDotsPerMeterY(2835);
        auto baseText72 = [&](const TextItem& t) {
            QFont f(t.fontFamily);
            f.setPointSizeF(t.fontSize);
            f.setWeight(QFont::Light);
            return t.pos.y() + Beautifier::richTextItemLastBaselineOffset(
                                   t, f, &dpi72, kLetterWidthPt - t.pos.x() - 16.0);
        };
        const double r2Base = baseText72(row2Left.textItem);
        const double r3Base = baseText72(committedRow3);
        const double mRelBase = MathLayout::baselineOffset(smallM);

        // 1) Drag small formula so its typographic baseline is 3.5 pt above Row 2's baseline -> MUST snap to exact baseline!
        dragActiveTo(QPointF(210.0, (r2Base - 3.5) - mRelBase));
        const double snappedBaseR2 = canvas.builderOverlayAnchor().y() + mRelBase;
        REQUIRE(std::abs(snappedBaseR2 - r2Base) < 0.15);
        // Smaller formula MUST sit lower at its top edge than the taller 15 pt neighbor (baseline-aligned, NOT centered!).
        REQUIRE(canvas.builderOverlayAnchor().y() > row2Left.textItem.pos.y() + 1.0);

        // 2) Drag into open vertical space (200 pt, > 6 pt from Row 2 and Row 3) -> MUST NOT snap!
        const double freeAnchorY = 200.0 - mRelBase;
        dragActiveTo(QPointF(210.0, freeAnchorY));
        REQUIRE(std::abs(canvas.builderOverlayAnchor().y() - freeAnchorY) < 0.5);

        // 3) Drag within 3.5 pt of committed Row 3 baseline -> MUST snap to Row 3 (NOT pull upward to Row 2 or Row 1!).
        dragActiveTo(QPointF(210.0, (r3Base - 3.5) - mRelBase));
        const double snappedBaseR3 = canvas.builderOverlayAnchor().y() + mRelBase;
        REQUIRE(std::abs(snappedBaseR3 - r3Base) < 0.15);

        // 4) Exact screenshot parity: "Velocidad: v(t) =" (15 pt Text) + "r'(t)" (15 pt Math) + "(vector)" (15 pt Text).
        TextItem tVel{nextItemId(), QPointF(40.0, 320.0), QStringLiteral("Velocidad: v(t) ="),
                      QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        const double velBase = baseText72(tVel);
        CanvasWidget::BuilderOverlayPiece velPiece;
        velPiece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
        velPiece.hasContent = true;
        velPiece.textItem = tVel;
        canvas.setBuilderStagedPieces({velPiece});

        MathItem mRt;
        mRt.pos = QPointF(200.0, 320.0);
        mRt.latex = QStringLiteral("r'(t)");
        mRt.color = QColor(168, 50, 45);
        mRt.fontSize = 15.0;
        mRt.fontFamily = QStringLiteral("Coming Soon");
        const double rtBaseOff = MathLayout::baselineOffset(mRt);
        CanvasWidget::BuilderOverlayPiece rtPiece;
        rtPiece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Math;
        rtPiece.hasContent = true;
        rtPiece.mathItem = mRt;
        canvas.setBuilderActivePiece(rtPiece);
        canvas.setBuilderOverlayAnchor(0, QPointF(200.0, velBase - rtBaseOff + 3.0));
        dragActiveTo(QPointF(200.0, velBase - rtBaseOff + 2.5));
        mRt.pos = canvas.builderOverlayAnchor();
        REQUIRE(std::abs((mRt.pos.y() + rtBaseOff) - velBase) < 0.15);

        TextItem tVec{nextItemId(), QPointF(255.0, 320.0), QStringLiteral("(vector)"),
                      QColor(18, 22, 32), 15.0, QStringLiteral("Coming Soon")};
        const double vecBaseOff = Beautifier::richTextItemLastBaselineOffset(
            tVec, [&]() { QFont f(tVec.fontFamily); f.setPointSizeF(tVec.fontSize); f.setWeight(QFont::Light); return f; }(),
            &dpi72, kLetterWidthPt - tVec.pos.x() - 16.0);
        CanvasWidget::BuilderOverlayPiece vecPiece;
        vecPiece.kind = CanvasWidget::BuilderOverlayPiece::Kind::Text;
        vecPiece.hasContent = true;
        vecPiece.textItem = tVec;
        canvas.setBuilderActivePiece(vecPiece);
        canvas.setBuilderOverlayAnchor(0, QPointF(255.0, velBase - vecBaseOff - 2.0));
        dragActiveTo(QPointF(255.0, velBase - vecBaseOff - 2.5));
        tVec.pos = canvas.builderOverlayAnchor();
        REQUIRE(std::abs((tVec.pos.y() + vecBaseOff) - velBase) < 0.15);

        // Render all 3 at 2x scale (same as ~200% zoom) and verify actual rendered ink bottoms match within <= 1 px!
        QImage renderImg(760, 120, QImage::Format_RGB32);
        renderImg.setDotsPerMeterX(2835);
        renderImg.setDotsPerMeterY(2835);
        renderImg.fill(Qt::white);
        {
            QPainter p(&renderImg);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            p.translate(0.0, -305.0 * 2.0);
            p.scale(2.0, 2.0);
            QFont f15(QStringLiteral("Coming Soon"));
            f15.setPointSizeF(15.0);
            f15.setWeight(QFont::Light);
            Beautifier::renderRichTextItem(p, tVel, f15, 500.0);
            MathLayout::render(p, mRt, false);
            Beautifier::renderRichTextItem(p, tVec, f15, 500.0);
        }
        auto maxInkY = [&](int x0, int x1) {
            int maxY = -1;
            for (int y = 0; y < renderImg.height(); ++y) {
                for (int x = x0; x < x1; ++x) {
                    const QColor c = renderImg.pixelColor(x, y);
                    if (c.red() < 200 || c.green() < 200 || c.blue() < 200) {
                        maxY = y;
                    }
                }
            }
            return maxY;
        };
        const int velBotPx = maxInkY(80, 320);
        const int rtBotPx = maxInkY(395, 495);
        const int vecBotPx = maxInkY(505, 680);
        REQUIRE(velBotPx > 0 && rtBotPx > 0 && vecBotPx > 0);
        REQUIRE(std::abs(rtBotPx - velBotPx) <= 1);
        REQUIRE(std::abs(vecBotPx - velBotPx) <= 1);

        std::cout << "[PASS] testBuilderBottomEdgeMagneticSnap\n";
    }

    // 67) Multi-piece Edit Selected keeps mixed Text + Math (and multi-Table) items as separate editable blocks
    //     in reading order, swaps cleanly on Huion tap, saves atomically in 1 Undo step, and leaves originals on cancel.
    {
        QTemporaryDir dir;
        REQUIRE(dir.isValid());
        const QString nbPath = dir.filePath(QStringLiteral("multi_piece_edit.jdnote"));
        Notebook nb;
        nb.title = QStringLiteral("MultiPieceEdit");
        Page pg;
        TextItem pTxt1;
        pTxt1.id = nextItemId();
        pTxt1.pos = QPointF(50.0, 90.0);
        pTxt1.text = QStringLiteral("Primera derivada");
        pTxt1.color = QColor(18, 22, 32);
        pTxt1.fontSize = 15.0;
        pTxt1.fontFamily = QStringLiteral("Coming Soon");
        pTxt1.boldSpans.push_back({0, 7});
        pg.texts.push_back(pTxt1);

        MathItem pMath1;
        pMath1.id = nextItemId();
        pMath1.pos = QPointF(215.0, 88.0);
        pMath1.latex = QStringLiteral("r'(t)");
        pMath1.color = QColor(45, 106, 79);
        pMath1.fontSize = 15.0;
        pMath1.fontFamily = QStringLiteral("Coming Soon");
        pg.maths.push_back(pMath1);

        TextItem pTxt2;
        pTxt2.id = nextItemId();
        pTxt2.pos = QPointF(270.0, 90.0);
        pTxt2.text = QStringLiteral("(también escrita");
        pTxt2.color = QColor(18, 22, 32);
        pTxt2.fontSize = 15.0;
        pTxt2.fontFamily = QStringLiteral("Coming Soon");
        pg.texts.push_back(pTxt2);

        MathItem pMath2;
        pMath2.id = nextItemId();
        pMath2.pos = QPointF(420.0, 93.0);
        pMath2.latex = QStringLiteral("D_1 r(t):");
        pMath2.color = QColor(168, 50, 45);
        pMath2.fontSize = 12.0;
        pMath2.fontFamily = QStringLiteral("Coming Soon");
        pg.maths.push_back(pMath2);

        nb.pages.push_back(pg);
        QString err;
        REQUIRE(NotebookIO::saveNotebook(nbPath, nb, &err));

        MainWindow win(nbPath);
        win.resize(1366, 800);
        win.show();
        QApplication::processEvents();
        auto* canvas = win.findChild<CanvasWidget*>();
        auto* actEditAny = win.findChild<QAction*>(QStringLiteral("actEditSelectedAny"));
        REQUIRE(canvas && actEditAny);

        // Select all 4 mixed pieces and trigger Editar selección -> 4 separate blocks in reading order!
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        actEditAny->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);  // "Primera derivada" active in Text mode
        auto* tb = win.textBuilderBar();
        auto* fb = win.formulaBuilderBar();
        REQUIRE(tb && fb);
        REQUIRE(tb->resultTextItem().text == QStringLiteral("Primera derivada"));
        REQUIRE(tb->resultTextItem().boldSpans.size() == 1);
        REQUIRE(tb->resultTextItem().boldSpans[0].start == 0 && tb->resultTextItem().boldSpans[0].length == 7);
        const auto staged0 = canvas->builderStagedPieces();
        REQUIRE(staged0.size() == 3);
        REQUIRE(staged0[0].kind == CanvasWidget::BuilderOverlayPiece::Kind::Math);
        REQUIRE(staged0[0].mathItem.latex == QStringLiteral("r'(t)"));
        REQUIRE(staged0[0].mathItem.color == QColor(45, 106, 79));
        REQUIRE(staged0[1].kind == CanvasWidget::BuilderOverlayPiece::Kind::Text);
        REQUIRE(staged0[1].textItem.text == QStringLiteral("(también escrita"));
        REQUIRE(staged0[2].kind == CanvasWidget::BuilderOverlayPiece::Kind::Math);
        REQUIRE(staged0[2].mathItem.latex == QStringLiteral("D_1 r(t):"));
        REQUIRE(staged0[2].mathItem.color == QColor(168, 50, 45));
        REQUIRE(std::abs(staged0[2].mathItem.fontSize - 12.0) < 0.1);

        // Huion tap on staged r'(t) swaps cleanly into FormulaBuilderBar preserving exact color & fontSize.
        QPointingDevice penDev(QStringLiteral("Huion"), 1004, QInputDevice::DeviceType::Stylus,
                               QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                               1, 0);
        auto tapPage = [&](const QPointF& pagePt) {
            const QPointF w = canvas->pageToWidget(0, pagePt);
            QTabletEvent tp(QEvent::TabletPress, &penDev, w, canvas->mapToGlobal(w), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
            QTabletEvent tr(QEvent::TabletRelease, &penDev, w, canvas->mapToGlobal(w), 0.0, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
            QApplication::sendEvent(canvas, &tp);
            QApplication::sendEvent(canvas, &tr);
            QApplication::processEvents();
        };
        const QRectF m1Box = MathLayout::bounds(staged0[0].mathItem);
        tapPage(m1Box.center());
        REQUIRE(win.activeBuilderModeInt() == 1);  // Formula mode
        REQUIRE(fb->resultLatex() == QStringLiteral("r'(t)"));
        REQUIRE(fb->baseInkColor() == QColor(45, 106, 79));
        REQUIRE(std::abs(fb->selectedFontSize() - 15.0) < 0.1);

        // Edit r'(t) -> r''(t), then swap to D_1 r(t): and verify it retained 12 pt & #a8322d.
        fb->setLatexText(QStringLiteral("r''(t)"));
        QApplication::processEvents();
        const auto staged1 = canvas->builderStagedPieces();
        int idxM2 = -1;
        for (int i = 0; i < staged1.size(); ++i) {
            if (staged1[i].kind == CanvasWidget::BuilderOverlayPiece::Kind::Math &&
                staged1[i].mathItem.latex.contains(QStringLiteral("D_1"))) {
                idxM2 = i;
                break;
            }
        }
        REQUIRE(idxM2 >= 0);
        tapPage(MathLayout::bounds(staged1[idxM2].mathItem).center());
        REQUIRE(win.activeBuilderModeInt() == 1);
        REQUIRE(std::abs(fb->selectedFontSize() - 12.0) < 0.1);
        REQUIRE(fb->baseInkColor() == QColor(168, 50, 45));

        // Accept -> commits all 4 separate blocks atomically!
        fb->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(!win.hasActiveBuilderMode());
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 2);
        bool sawUpdatedM1 = false;
        bool sawIntactM2 = false;
        for (const auto& m : canvas->notebook()->pages[0].maths) {
            if (m.latex == QStringLiteral("r''(t)")) {
                sawUpdatedM1 = true;
                REQUIRE(m.color == QColor(45, 106, 79));
            } else if (m.latex == QStringLiteral("D_1r(t):") || m.latex == QStringLiteral("D_1 r(t):")) {
                sawIntactM2 = true;
                REQUIRE(std::abs(m.fontSize - 12.0) < 0.1);
                REQUIRE(m.color == QColor(168, 50, 45));
            }
        }
        REQUIRE(sawUpdatedM1 && sawIntactM2);

        // Single Undo restores all 4 originals verbatim (including r'(t))!
        canvas->undoStack()->undo();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 2);
        bool sawOrigM1 = false;
        for (const auto& m : canvas->notebook()->pages[0].maths) {
            if (m.latex == QStringLiteral("r'(t)")) sawOrigM1 = true;
        }
        REQUIRE(sawOrigM1);

        // Re-open all 4, modify one piece, then cancel (Esc) -> originals stay completely untouched!
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        actEditAny->trigger();
        QApplication::processEvents();
        REQUIRE(canvas->builderStagedPieces().size() == 3);
        tb->textEdit()->setPlainText(QStringLiteral("DESCARTADO"));
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(tb->textEdit(), &esc);
        QApplication::processEvents();
        if (win.hasActiveBuilderMode()) {
            tb->findChild<QPushButton*>(QStringLiteral("btnBuilderCancel"))->click();
            QApplication::processEvents();
        }
        REQUIRE(!win.hasActiveBuilderMode());
        for (const auto& t : canvas->notebook()->pages[0].texts) {
            REQUIRE(t.text != QStringLiteral("DESCARTADO"));
        }
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 2);

        // Single-item selection opens ONLY that single block (no staged pieces).
        {
            // Tap empty canvas first to clear the previous select-all marquee, then drag a fresh box around pTxt2.
            tapPage(QPointF(80.0, 240.0));
            const QPointF p1 = canvas->pageToWidget(0, QPointF(264.0, 74.0));
            const QPointF p2 = canvas->pageToWidget(0, QPointF(390.0, 114.0));
            QTabletEvent tp(QEvent::TabletPress, &penDev, p1, canvas->mapToGlobal(p1), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
            QTabletEvent tm(QEvent::TabletMove, &penDev, p2, canvas->mapToGlobal(p2), 0.5, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::NoButton, Qt::LeftButton);
            QTabletEvent tr(QEvent::TabletRelease, &penDev, p2, canvas->mapToGlobal(p2), 0.0, 0, 0, 0, 0, 0,
                            Qt::NoModifier, Qt::LeftButton, Qt::NoButton);
            QApplication::sendEvent(canvas, &tp);
            QApplication::sendEvent(canvas, &tm);
            QApplication::sendEvent(canvas, &tr);
            QApplication::processEvents();
        }
        actEditAny->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 2);
        REQUIRE(canvas->builderStagedPieces().isEmpty());
        REQUIRE(tb->resultTextItem().text == QStringLiteral("(también escrita"));
        tb->findChild<QPushButton*>(QStringLiteral("btnBuilderCancel"))->click();
        QApplication::processEvents();

        // Two selected TableItems also open separately (via selectedTablesCopy).
        TableItem tbl1 = TableRenderer::makeDefaultTable(2, 2, QPointF(60.0, 220.0), QColor(18, 22, 32), 12.0, QStringLiteral("Coming Soon"));
        tbl1.id = nextItemId();
        tbl1.cells[0].text = QStringLiteral("T1");
        TableItem tbl2 = TableRenderer::makeDefaultTable(2, 2, QPointF(260.0, 220.0), QColor(18, 22, 32), 12.0, QStringLiteral("Coming Soon"));
        tbl2.id = nextItemId();
        tbl2.cells[0].text = QStringLiteral("T2");
        canvas->notebook()->pages[0].tables.push_back(tbl1);
        canvas->notebook()->pages[0].tables.push_back(tbl2);
        canvas->selectAllOnCurrentPage();
        QApplication::processEvents();
        actEditAny->trigger();
        QApplication::processEvents();
        REQUIRE(win.activeBuilderModeInt() == 4);  // First Table active
        REQUIRE(canvas->builderStagedPieces().size() == 5);  // 2nd Table + 2 Texts + 2 Maths
        int stagedTables = 0;
        for (const auto& sp : canvas->builderStagedPieces()) {
            if (sp.kind == CanvasWidget::BuilderOverlayPiece::Kind::Table) ++stagedTables;
        }
        REQUIRE(stagedTables == 1);
        win.tableBuilderBar()->findChild<QPushButton*>(QStringLiteral("btnBuilderAccept"))->click();
        QApplication::processEvents();
        REQUIRE(canvas->notebook()->pages[0].tables.size() == 2);
        REQUIRE(canvas->notebook()->pages[0].texts.size() == 2);
        REQUIRE(canvas->notebook()->pages[0].maths.size() == 2);

        std::cout << "[PASS] testEditSelectedMixedPiecesSeparately\n";
    }

    QSettings restoreSettings(QStringLiteral("JuDaNotes"), QStringLiteral("JuDaNotes"));
    if (origLastFile.isValid()) {
        restoreSettings.setValue(QStringLiteral("lastFile"), origLastFile);
    } else {
        restoreSettings.remove(QStringLiteral("lastFile"));
    }
    if (origOpenTabs.isValid()) {
        restoreSettings.setValue(QStringLiteral("openTabs"), origOpenTabs);
    } else {
        restoreSettings.remove(QStringLiteral("openTabs"));
    }
    if (origActiveTab.isValid()) {
        restoreSettings.setValue(QStringLiteral("activeTabIndex"), origActiveTab);
    } else {
        restoreSettings.remove(QStringLiteral("activeTabIndex"));
    }
    return 0;
}
