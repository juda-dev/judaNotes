#pragma once

#include "model/NoteTypes.h"

#include <QString>
#include <QVector>

namespace judanotes {

struct SearchMatch {
    QString filePath;
    QString notebookTitle;
    int pageIndex = 0;
    bool bookmarked = false;
    QString bookmarkTitle;
    QStringList tags;
    QString snippet;
};

class NotebookIO {
public:
    static bool saveNotebook(const QString& filePath, const Notebook& nb, QString* errorOut = nullptr);
    static bool loadNotebook(const QString& filePath, Notebook& nbOut, QString* errorOut = nullptr);

    static bool exportPdf(const QString& pdfPath, const Notebook& nb, QString* errorOut = nullptr);

    /// Returns number of pages in a PDF file (or -1 on error).
    static int pdfPageCount(const QString& pdfPath);

    /// Parses 1-based page specification like "1, 3-5, 8" into sorted unique 0-based indices.
    static QVector<int> parsePageRange(const QString& spec, int totalPages, bool* okOut = nullptr);

    /// Imports selected (or all, if pageIndices is empty) pages from a PDF with embedded fallback images.
    static bool importPdfPages(const QString& pdfPath, QVector<Page>& pagesOut,
                               const QVector<int>& pageIndices = {}, QString* errorOut = nullptr);

    /// Searches across all .jdnote (and .tnota) notebooks under rootDir for tags, bookmarks, or text.
    static QVector<SearchMatch> searchNotebooks(const QString& rootDir, const QString& query);
};

}  // namespace judanotes
