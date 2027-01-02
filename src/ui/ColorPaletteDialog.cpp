#include "ui/ColorPaletteDialog.h"

#include <QApplication>
#include <QColorDialog>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QVBoxLayout>
#include <functional>

namespace judanotes {

namespace {

/// Tiny white-paper preview card showing the 3 Shape levels harmoniously together.
class ShapeHarmonyPreview final : public QFrame {
public:
    explicit ShapeHarmonyPreview(QWidget* parent = nullptr) : QFrame(parent) {
        setFixedHeight(86);
        setStyleSheet(QStringLiteral(
            "QFrame { background: #fbfcfd; border: 1px solid #334155; border-radius: 7px; }"));
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        QFrame::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const double h = height();
        const double w = width();

        // F3: Base / Auxiliar dashed box & divider
        p.setPen(QPen(QColor(116, 131, 151), 1.35, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(12, 12, w - 24, h - 24), 5, 5);

        // F1: Principal structural box
        p.setPen(QPen(QColor(31, 90, 115), 2.1, Qt::SolidLine));
        p.setBrush(QColor(31, 90, 115, 22));
        p.drawRoundedRect(QRectF(22, h * 0.5 - 12, 56, 24), 4, 4);
        p.setPen(QColor(31, 90, 115));
        QFont f = p.font();
        f.setPointSizeF(7.5);
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRectF(22, h * 0.5 - 12, 56, 24), Qt::AlignCenter, QStringLiteral("F1"));

        // F2: Highlight / Connection arrow
        const double ax0 = 86;
        const double ax1 = w * 0.5 + 14;
        const double ay = h * 0.5;
        p.setPen(QPen(QColor(194, 109, 45), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(ax0, ay), QPointF(ax1, ay));
        p.drawLine(QPointF(ax1 - 6, ay - 4.5), QPointF(ax1, ay));
        p.drawLine(QPointF(ax1 - 6, ay + 4.5), QPointF(ax1, ay));

        // F3: Auxiliary circle/node
        p.setPen(QPen(QColor(116, 131, 151), 1.6, Qt::SolidLine));
        p.setBrush(QColor(116, 131, 151, 24));
        p.drawEllipse(QRectF(ax1 + 10, ay - 12, 46, 24));
        p.setPen(QColor(77, 90, 107));
        p.drawText(QRectF(ax1 + 10, ay - 12, 46, 24), Qt::AlignCenter, QStringLiteral("F3"));

        // Tiny F2 legend dot near arrow
        p.setPen(QColor(194, 109, 45));
        p.drawText(QRectF(ax0, ay - 16, ax1 - ax0, 12), Qt::AlignCenter, QStringLiteral("F2"));
    }
};

/// Scoped application-level key filter active only while ColorPaletteDialog is the active modal dialog.
/// Intercepts Huion Button 5 (Ctrl+Shift+C / F17 / Launch8) and Button 6 (Ctrl+0 / F18 / Launch9) on both
/// ShortcutOverride and KeyPress so competing parent-window QActions never cause Qt shortcut ambiguity
/// or leave the dialog stuck open when all buttons use NoFocus.
class ColorPaletteToggleFilter final : public QObject {
public:
    ColorPaletteToggleFilter(QDialog* dlg,
                             std::function<void()> onClose,
                             std::function<void()> onBlack)
        : QObject(dlg), m_dlg(dlg), m_onClose(std::move(onClose)), m_onBlack(std::move(onBlack)) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!m_dlg || !m_dlg->isVisible() || !event || m_handledClose) {
            return QObject::eventFilter(watched, event);
        }
        if (QApplication::activeModalWidget() != m_dlg) {
            return QObject::eventFilter(watched, event);
        }
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(event);
            const Qt::KeyboardModifiers mods =
                ke->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
            const bool isBtn5 = (ke->key() == Qt::Key_F17 || ke->key() == Qt::Key_Launch8 ||
                                 (ke->key() == Qt::Key_C && mods == (Qt::ControlModifier | Qt::ShiftModifier)));
            const bool isBtn6 = (ke->key() == Qt::Key_F18 || ke->key() == Qt::Key_Launch9 ||
                                 (ke->key() == Qt::Key_0 && mods == Qt::ControlModifier));
            if (isBtn5) {
                event->accept();
                if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat()) {
                    m_handledClose = true;
                    m_onClose();
                }
                return true;
            }
            if (isBtn6) {
                event->accept();
                if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat()) {
                    m_handledClose = true;
                    m_onBlack();
                }
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QDialog> m_dlg;
    std::function<void()> m_onClose;
    std::function<void()> m_onBlack;
    bool m_handledClose = false;
};

}  // namespace

const QVector<StudyColorSpec>& studyColorPalette() {
    static const QVector<StudyColorSpec> kPalette = {
        // Columna 1: Tintas · Base + 4 niveles de nota (alta legibilidad, distintas a los resaltadores de título)
        {QStringLiteral("Negro tinta"), QColor(18, 22, 32),
         QStringLiteral("Cuerpo principal, definiciones base, tablas y ecuaciones."),
         false, StudyColorCategory::Ink, QStringLiteral("BASE")},
        {QStringLiteral("Carmesí óxido"), QColor(168, 50, 45),
         QStringLiteral("Nota crítica: resultados clave, alertas, errores y examen."),
         false, StudyColorCategory::Ink, QStringLiteral("N1")},
        {QStringLiteral("Cobalto oscuro"), QColor(29, 79, 145),
         QStringLiteral("Nota importante: teoremas, conceptos centrales y énfasis."),
         false, StudyColorCategory::Ink, QStringLiteral("N2")},
        {QStringLiteral("Salvia oscuro"), QColor(47, 111, 94),
         QStringLiteral("Pasos de demostración, comprobaciones y desarrollo."),
         false, StudyColorCategory::Ink, QStringLiteral("N3")},
        {QStringLiteral("Pizarra grafito"), QColor(82, 94, 110),
         QStringLiteral("Nota de apoyo: aclaraciones breves y apuntes al margen."),
         false, StudyColorCategory::Ink, QStringLiteral("N4")},

        // Columna 2: Resaltadores · Exclusivamente 4 niveles de títulos (H1 más intenso → H4 más sutil)
        {QStringLiteral("Ámbar dorado"), QColor(242, 193, 78),
         QStringLiteral("Título principal de unidad, capítulo o tema general."),
         true, StudyColorCategory::TitleHighlighter, QStringLiteral("H1")},
        {QStringLiteral("Azul pizarra"), QColor(123, 167, 204),
         QStringLiteral("Subtítulo de sección principal dentro del tema."),
         true, StudyColorCategory::TitleHighlighter, QStringLiteral("H2")},
        {QStringLiteral("Salvia fresca"), QColor(132, 184, 153),
         QStringLiteral("Título nivel 3: apartados, métodos o encabezados de tabla."),
         true, StudyColorCategory::TitleHighlighter, QStringLiteral("H3")},
        {QStringLiteral("Malva rosado"), QColor(201, 150, 184),
         QStringLiteral("Título nivel 4: subapartados, casos y clasificaciones."),
         true, StudyColorCategory::TitleHighlighter, QStringLiteral("H4")},

        // Columna 3: Formas · 3 niveles estructurales para líneas, flechas, cajas y diagramas
        {QStringLiteral("Azul petróleo"), QColor(31, 90, 115),
         QStringLiteral("Contornos principales, marcos de diagrama y ejes."),
         false, StudyColorCategory::Shape, QStringLiteral("F1")},
        {QStringLiteral("Ocre cobre"), QColor(194, 109, 45),
         QStringLiteral("Flechas clave, vectores destacados y conexiones."),
         false, StudyColorCategory::Shape, QStringLiteral("F2")},
        {QStringLiteral("Gris acero"), QColor(116, 131, 151),
         QStringLiteral("Líneas auxiliares, divisores y cajas secundarias."),
         false, StudyColorCategory::Shape, QStringLiteral("F3")},
    };
    return kPalette;
}

bool execHarmonicColorPaletteDialog(QWidget* parent,
                                    const QColor& activeColor,
                                    QColor& chosenColorOut,
                                    QString* chosenNameOut,
                                    QString* chosenHintOut,
                                    QPointer<QDialog>* openTracker) {
    if (openTracker && *openTracker) {
        (*openTracker)->reject();
        return false;
    }

    QDialog dlg(parent);
    if (openTracker) {
        *openTracker = &dlg;
    }
    dlg.setObjectName(QStringLiteral("ColorPaletteDialog"));
    dlg.setWindowTitle(QStringLiteral("Paleta armónica y guía de uso — JuDa Notes"));
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setFocusPolicy(Qt::StrongFocus);
    dlg.setMinimumWidth(980);
    dlg.setStyleSheet(QStringLiteral("QDialog { background: #141923; color: #f1f5f9; }"));

    bool acceptedChoice = false;

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(16, 13, 16, 12);
    root->setSpacing(9);

    // Compact header
    auto* hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(10);
    auto* hdrTextCol = new QVBoxLayout();
    hdrTextCol->setSpacing(1);
    auto* lblTitle = new QLabel(QStringLiteral("Paleta armónica y guía de uso"), &dlg);
    lblTitle->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: bold; color: #f8fafc;"));
    auto* lblSub = new QLabel(
        QStringLiteral("Organizada por jerarquía para papel blanco: notas, 4 niveles de título y 3 niveles de forma. Un clic aplica y cierra."),
        &dlg);
    lblSub->setStyleSheet(QStringLiteral("font-size: 11px; color: #94a3b8;"));
    hdrTextCol->addWidget(lblTitle);
    hdrTextCol->addWidget(lblSub);
    hdrRow->addLayout(hdrTextCol, 1);

    const QColor resolvedActive = activeColor.isValid() ? activeColor : QColor(18, 22, 32);
    auto* activeChip = new QFrame(&dlg);
    activeChip->setStyleSheet(QStringLiteral(
        "QFrame { background: #1e2738; border: 1px solid #334155; border-radius: 5px; }"));
    auto* acLay = new QHBoxLayout(activeChip);
    acLay->setContentsMargins(7, 3, 8, 3);
    acLay->setSpacing(6);
    auto* acDot = new QLabel(activeChip);
    acDot->setFixedSize(12, 12);
    acDot->setStyleSheet(
        QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
            .arg(resolvedActive.name(),
                 resolvedActive.lightness() < 60 ? QStringLiteral("#94a3b8") : QStringLiteral("rgba(255,255,255,0.45)")));
    auto* acLbl = new QLabel(QStringLiteral("Actual: %1").arg(resolvedActive.name()), activeChip);
    acLbl->setStyleSheet(QStringLiteral("font-size: 10.5px; color: #e2e8f0; border: none; background: transparent;"));
    acLay->addWidget(acDot);
    acLay->addWidget(acLbl);
    hdrRow->addWidget(activeChip, 0, Qt::AlignVCenter);
    root->addLayout(hdrRow);

    auto* cols = new QHBoxLayout();
    cols->setSpacing(10);
    const auto& palette = studyColorPalette();

    auto buildGroupColumn = [&](const QString& heading,
                                const QString& subNote,
                                const QString& accentHex,
                                const QString& badgeBgCss,
                                StudyColorCategory cat,
                                QWidget* extraFooter) {
        auto* colFrame = new QFrame(&dlg);
        colFrame->setStyleSheet(QStringLiteral(
            "QFrame#paletteCol { background: #181f2c; border: 1px solid #263145; border-radius: 9px; }"));
        colFrame->setObjectName(QStringLiteral("paletteCol"));
        auto* colLay = new QVBoxLayout(colFrame);
        colLay->setContentsMargins(9, 8, 9, 9);
        colLay->setSpacing(5);

        auto* lblHead = new QLabel(heading, colFrame);
        lblHead->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent; border: none;")
                .arg(accentHex));
        auto* lblMeta = new QLabel(subNote, colFrame);
        lblMeta->setStyleSheet(
            QStringLiteral("color: #7e8ea5; font-size: 10px; background: transparent; border: none; padding-bottom: 2px;"));
        colLay->addWidget(lblHead);
        colLay->addWidget(lblMeta);

        for (const auto& sp : palette) {
            if (sp.category != cat) {
                continue;
            }
            const bool isActive = (sp.color == resolvedActive);
            auto* card = new QPushButton(colFrame);
            card->setObjectName(QStringLiteral("swatchCard_") + sp.color.name().mid(1));
            card->setCursor(Qt::PointingHandCursor);
            card->setFocusPolicy(Qt::NoFocus);
            card->setMinimumSize(292, 60);
            card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            card->setStyleSheet(
                QStringLiteral("QPushButton { background: %1; border: %2; border-radius: 7px; text-align: left; padding: 0px; }"
                               "QPushButton:hover { background: #263246; border: 1.5px solid #93c5fd; }"
                               "QPushButton:pressed { background: #2f3e56; }")
                    .arg(isActive ? QStringLiteral("#222e42") : QStringLiteral("#1d2534"),
                         isActive ? QStringLiteral("2px solid #60a5fa") : QStringLiteral("1px solid #2e3b52")));

            auto* cardLay = new QHBoxLayout(card);
            cardLay->setContentsMargins(9, 7, 9, 7);
            cardLay->setSpacing(9);

            auto* pill = new QLabel(card);
            pill->setFixedSize(24, 24);
            pill->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            pill->setStyleSheet(
                QStringLiteral("background: %1; border: 1.5px solid %2; border-radius: 12px;")
                    .arg(sp.color.name(),
                         sp.color.lightness() < 60 ? QStringLiteral("#94a3b8") : QStringLiteral("rgba(255,255,255,0.42)")));
            cardLay->addWidget(pill, 0, Qt::AlignVCenter);

            auto* txtCol = new QVBoxLayout();
            txtCol->setContentsMargins(0, 0, 0, 0);
            txtCol->setSpacing(2);

            auto* topRow = new QHBoxLayout();
            topRow->setContentsMargins(0, 0, 0, 0);
            topRow->setSpacing(5);

            auto* lblRank = new QLabel(sp.badge, card);
            lblRank->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblRank->setStyleSheet(badgeBgCss + QStringLiteral(
                " font-size: 9px; font-weight: bold; border-radius: 3px; padding: 1px 4px;"));
            topRow->addWidget(lblRank);

            auto* lblName = new QLabel(sp.name, card);
            lblName->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblName->setStyleSheet(QStringLiteral("font-size: 11.5px; font-weight: bold; color: #f8fafc; background: transparent;"));
            topRow->addWidget(lblName);

            if (isActive) {
                auto* actTag = new QLabel(QStringLiteral("Activo"), card);
                actTag->setAttribute(Qt::WA_TransparentForMouseEvents, true);
                actTag->setStyleSheet(
                    QStringLiteral("font-size: 9px; font-weight: bold; color: #93c5fd; "
                                   "background: rgba(59, 130, 246, 0.25); border-radius: 3px; padding: 1px 4px;"));
                topRow->addWidget(actTag);
            }
            topRow->addStretch(1);
            txtCol->addLayout(topRow);

            auto* lblDesc = new QLabel(sp.roleHint, card);
            lblDesc->setWordWrap(true);
            lblDesc->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblDesc->setStyleSheet(QStringLiteral("font-size: 10px; color: #cbd5e1; background: transparent;"));
            txtCol->addWidget(lblDesc);

            cardLay->addLayout(txtCol, 1);

            QObject::connect(card, &QPushButton::clicked, &dlg, [&]() {
                chosenColorOut = sp.color;
                if (chosenNameOut) *chosenNameOut = sp.name;
                if (chosenHintOut) *chosenHintOut = sp.roleHint;
                acceptedChoice = true;
                dlg.accept();
            });
            colLay->addWidget(card);
        }
        colLay->addStretch(1);
        if (extraFooter) {
            colLay->addWidget(extraFooter);
        }
        return colFrame;
    };

    // Visual miniature note hierarchy card for Inks (BASE + N1..N4)
    auto* inkPreview = new QFrame(&dlg);
    inkPreview->setFixedHeight(86);
    inkPreview->setStyleSheet(QStringLiteral(
        "QFrame { background: #fbfcfd; border: 1px solid #334155; border-radius: 7px; }"));
    auto* ipLay = new QVBoxLayout(inkPreview);
    ipLay->setContentsMargins(9, 7, 9, 7);
    ipLay->setSpacing(2);
    auto* ipSample = new QLabel(
        QStringLiteral("<span style='color:#121620;'>Texto base de clase · </span>"
                       "<span style='color:#a8322d; font-weight:bold;'>N1 crítico</span>"
                       "<span style='color:#121620;'>, </span>"
                       "<span style='color:#1d4f91; font-weight:bold;'>N2 importante</span>"
                       "<span style='color:#121620;'>, </span>"
                       "<span style='color:#2f6f5e; font-weight:bold;'>N3 demostración</span>"
                       "<span style='color:#121620;'> y </span>"
                       "<span style='color:#525e6e;'>N4 apoyo al margen.</span>"),
        inkPreview);
    ipSample->setWordWrap(true);
    ipSample->setStyleSheet(QStringLiteral("font-size: 10.5px; border: none; background: transparent;"));
    ipLay->addWidget(ipSample, 1, Qt::AlignVCenter);

    // Visual miniature cascade card for Title Highlighters (H1 -> H4)
    auto* titleScale = new QFrame(&dlg);
    titleScale->setFixedHeight(86);
    titleScale->setStyleSheet(QStringLiteral(
        "QFrame { background: #fbfcfd; border: 1px solid #334155; border-radius: 7px; }"));
    auto* tsLay = new QVBoxLayout(titleScale);
    tsLay->setContentsMargins(8, 5, 8, 5);
    tsLay->setSpacing(3);
    const QList<QPair<QString, QColor>> hlDemo = {
        {QStringLiteral("H1 · Unidad"), QColor(242, 193, 78, 165)},
        {QStringLiteral("  H2 · Sección"), QColor(123, 167, 204, 165)},
        {QStringLiteral("    H3 · Apartado"), QColor(132, 184, 153, 165)},
        {QStringLiteral("      H4 · Subapartado"), QColor(201, 150, 184, 165)},
    };
    for (const auto& hd : hlDemo) {
        auto* rowLbl = new QLabel(hd.first, titleScale);
        rowLbl->setStyleSheet(QStringLiteral(
            "background: rgba(%1,%2,%3,0.62); color: #121620; font-size: 9.5px; font-weight: bold; "
            "border-radius: 3px; padding: 1px 5px; border: none;")
                                  .arg(hd.second.red())
                                  .arg(hd.second.green())
                                  .arg(hd.second.blue()));
        tsLay->addWidget(rowLbl);
    }

    auto* shapePrev = new ShapeHarmonyPreview(&dlg);

    cols->addWidget(buildGroupColumn(
        QStringLiteral("Tintas · Notas por nivel"),
        QStringLiteral("Contraste alto y distintas a los títulos"),
        QStringLiteral("#93c5fd"),
        QStringLiteral("color: #dbeafe; background: rgba(59,130,246,0.28);"),
        StudyColorCategory::Ink,
        inkPreview), 1);

    cols->addWidget(buildGroupColumn(
        QStringLiteral("Resaltadores · Títulos (H1–H4)"),
        QStringLiteral("Uso exclusivo para jerarquía de títulos"),
        QStringLiteral("#fcd34d"),
        QStringLiteral("color: #fef3c7; background: rgba(245,158,11,0.28);"),
        StudyColorCategory::TitleHighlighter,
        titleScale), 1);

    cols->addWidget(buildGroupColumn(
        QStringLiteral("Formas · Diagramas (F1–F3)"),
        QStringLiteral("Para líneas, flechas, cajas y esquemas"),
        QStringLiteral("#fdba74"),
        QStringLiteral("color: #ffedd5; background: rgba(234,88,12,0.28);"),
        StudyColorCategory::Shape,
        shapePrev), 1);

    root->addLayout(cols);

    auto* footer = new QHBoxLayout();
    auto* btnCustom = new QPushButton(QStringLiteral("+ Otro color personalizado..."), &dlg);
    btnCustom->setFocusPolicy(Qt::NoFocus);
    btnCustom->setStyleSheet(
        QStringLiteral("QPushButton { background: #222b3c; color: #e2e8f0; border: 1px solid #3f4f6b; "
                       "border-radius: 5px; padding: 5px 11px; font-size: 11px; }"
                       "QPushButton:hover { background: #2e3b52; border-color: #60a5fa; }"));
    QObject::connect(btnCustom, &QPushButton::clicked, &dlg, [&]() {
        const QColor c = QColorDialog::getColor(
            resolvedActive, &dlg, QStringLiteral("Elegir color personalizado"),
            QColorDialog::DontUseNativeDialog);
        if (c.isValid()) {
            chosenColorOut = c;
            if (chosenNameOut) *chosenNameOut = QStringLiteral("Color personalizado");
            if (chosenHintOut) *chosenHintOut = c.name();
            acceptedChoice = true;
            dlg.accept();
        }
    });

    auto* lblTip = new QLabel(QStringLiteral("Huion: Botón 5 cierra esta ventana · Botón 6 vuelve a Negro tinta"), &dlg);
    lblTip->setStyleSheet(QStringLiteral("font-size: 10.5px; color: #7e8ea5;"));

    auto* btnClose = new QPushButton(QStringLiteral("Cerrar (Esc)"), &dlg);
    btnClose->setFocusPolicy(Qt::NoFocus);
    btnClose->setStyleSheet(
        QStringLiteral("QPushButton { background: #222b3c; color: #cbd5e1; border: 1px solid #3f4f6b; "
                       "border-radius: 5px; padding: 5px 13px; font-size: 11px; }"
                       "QPushButton:hover { background: #2e3b52; }"));
    QObject::connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::reject);

    footer->addWidget(btnCustom);
    footer->addStretch(1);
    footer->addWidget(lblTip);
    footer->addStretch(1);
    footer->addWidget(btnClose);
    root->addLayout(footer);

    // Scoped event filter avoids QShortcut ambiguity with MainWindow's actCycleColor/actBlackColor
    // and works reliably on X11, Wayland, and offscreen even when child cards use Qt::NoFocus.
    ColorPaletteToggleFilter toggleFilter(
        &dlg,
        [&]() { dlg.reject(); },
        [&]() {
            chosenColorOut = QColor(18, 22, 32);
            if (chosenNameOut) *chosenNameOut = QStringLiteral("Negro tinta");
            if (chosenHintOut) *chosenHintOut = QStringLiteral("Tinta base");
            acceptedChoice = true;
            dlg.accept();
        });
    if (qApp) {
        qApp->installEventFilter(&toggleFilter);
    }

    dlg.adjustSize();
    if (parent && !QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive)) {
        dlg.move(parent->window()->geometry().center() - QPoint(dlg.width() / 2, dlg.height() / 2));
    }
    dlg.setFocus();
    dlg.exec();
    if (qApp) {
        qApp->removeEventFilter(&toggleFilter);
    }
    if (openTracker) {
        *openTracker = nullptr;
    }
    return acceptedChoice;
}

}  // namespace judanotes
