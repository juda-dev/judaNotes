#pragma once

#include "model/NoteTypes.h"

#include <QHash>
#include <QPointF>
#include <QString>
#include <QVector>
#include <memory>

namespace judanotes {

struct SearchMatch {
    QString filePath;
    QString notebookTitle;
    int pageIndex = 0;
    bool bookmarked = false;
    QString bookmarkTitle;
    QStringList tags;
    QString snippet;
    QPointF matchPos;
    bool hasMatchPos = false;
    QString matchKind;
};

class NotebookIO {
public:
    static bool saveNotebook(const QString& filePath, const Notebook& nb, QString* errorOut = nullptr);
    static bool loadNotebook(const QString& filePath, Notebook& nbOut, QString* errorOut = nullptr);

    /// Returns true if filePath starts with a ZIP archive header (jdnote v3 container).
    static bool isZipContainer(const QString& filePath);

    /// Downscales oversized images to at most maxLongEdgePx (default 1600 px) with smooth resampling
    /// so notebooks stay compact and fast with no visible loss at print/screen sizes.
    static QImage optimizeImage(const QImage& img, int maxLongEdgePx = 1600);

    /// Encodes an image to the smallest efficient asset bytes (WebP q82/q88, or PNG fallback if smaller).
    static bool encodeOptimizedMedia(const QImage& img, QString& extOut, QByteArray& bytesOut,
                                     int maxLongEdgePx = 1600);

    static bool exportPdf(const QString& pdfPath, const Notebook& nb, QString* errorOut = nullptr);

    /// Returns number of pages in a PDF file (or -1 on error).
    static int pdfPageCount(const QString& pdfPath);

    /// Parses 1-based page specification like "1, 3-5, 8" into sorted unique 0-based indices.
    static QVector<int> parsePageRange(const QString& spec, int totalPages, bool* okOut = nullptr);

    /// Imports selected (or all, if pageIndices is empty) pages from a PDF with embedded fallback images.
    static bool importPdfPages(const QString& pdfPath, QVector<Page>& pagesOut,
                               const QVector<int>& pageIndices = {}, QString* errorOut = nullptr);

    /// Searches across all .jdnote (and .tnota) notebooks under rootDir (plus optional in-memory overrides)
    /// for words, phrases, math formulas, planes, tags, or bookmarks.
    static QVector<SearchMatch> searchNotebooks(
        const QString& rootDir,
        const QString& query,
        const QHash<QString, std::shared_ptr<Notebook>>& openOverrides = {});
};

}  // namespace judanotes
