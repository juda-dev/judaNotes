#pragma once

#include <QCoreApplication>
#include <QFileInfo>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QSvgRenderer>

namespace judanotes {

inline QString findBundledIconPath(const QString& fileName) {
    const QStringList candidates = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/judanotes/icons/") + fileName,
        QStringLiteral(JUDANOTES_INSTALL_DATADIR "/icons/") + fileName,
        QStringLiteral(JUDANOTES_SOURCE_RESDIR "/icons/") + fileName,
    };
    for (const QString& p : candidates) {
        if (QFileInfo::exists(p)) {
            return p;
        }
    }
    return {};
}

inline QIcon loadToolbarIcon(const QString& stem, int basePx = 18) {
    const QString p = findBundledIconPath(QStringLiteral("toolbar/") + stem + QStringLiteral(".svg"));
    if (p.isEmpty()) {
        return {};
    }
    QSvgRenderer svg(p);
    if (!svg.isValid()) {
        return QIcon(p);
    }
    QIcon icon;
    for (int px : {basePx, basePx * 2}) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter ip(&pm);
        ip.setRenderHint(QPainter::Antialiasing, true);
        ip.setRenderHint(QPainter::SmoothPixmapTransform, true);
        svg.render(&ip, QRectF(0, 0, px, px));
        ip.end();
        if (px == basePx * 2) {
            pm.setDevicePixelRatio(2.0);
        }
        icon.addPixmap(pm);
    }
    return icon;
}

inline QIcon loadBundledRasterIcon(const QString& fileName) {
    const QString p = findBundledIconPath(fileName);
    return p.isEmpty() ? QIcon() : QIcon(p);
}

}  // namespace judanotes
