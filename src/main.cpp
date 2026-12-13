#include "ui/MainWindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>

namespace {

void loadBundledFonts() {
    const QStringList searchDirs = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/judanotes/fonts"),
        QStringLiteral(JUDANOTES_INSTALL_DATADIR "/fonts"),
        QStringLiteral(JUDANOTES_SOURCE_RESDIR "/fonts"),
    };
    for (const QString& dirPath : searchDirs) {
        QDir dir(dirPath);
        if (!dir.exists()) {
            continue;
        }
        const QStringList fonts = dir.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf")}, QDir::Files);
        if (!fonts.isEmpty()) {
            for (const QString& f : fonts) {
                QFontDatabase::addApplicationFont(dir.absoluteFilePath(f));
            }
            return;
        }
    }
}

QIcon loadAppIcon() {
    const QStringList iconCandidates = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/icons/hicolor/scalable/apps/judanotes.svg"),
        QStringLiteral("/usr/local/share/icons/hicolor/scalable/apps/judanotes.svg"),
        QStringLiteral(JUDANOTES_SOURCE_RESDIR "/icons/judanotes.svg"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/icons/hicolor/512x512/apps/judanotes.png"),
        QStringLiteral("/usr/local/share/icons/hicolor/512x512/apps/judanotes.png"),
        QStringLiteral(JUDANOTES_SOURCE_RESDIR "/icons/judanotes.png"),
    };
    for (const QString& p : iconCandidates) {
        if (QFileInfo::exists(p)) {
            return QIcon(p);
        }
    }
    return QIcon::fromTheme(QStringLiteral("judanotes"));
}

}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("JuDa Notes"));
    app.setOrganizationName(QStringLiteral("JuDaNotes"));
    app.setDesktopFileName(QStringLiteral("judanotes"));
    app.setWindowIcon(loadAppIcon());

    loadBundledFonts();

    QString initialFile;
    if (argc > 1) {
        initialFile = QString::fromLocal8Bit(argv[1]);
    }

    judanotes::MainWindow win(initialFile);
    win.showMaximized();
    return app.exec();
}
