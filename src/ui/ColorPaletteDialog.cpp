#include "ui/ColorPaletteDialog.h"

#include <QColorDialog>
#include <QDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace judanotes {

const QVector<StudyColorSpec>& studyColorPalette() {
    static const QVector<StudyColorSpec> kPalette = {
        // Columna 1: Tintas editoriales (cuerpo, fórmulas, ejes y anotaciones)
        {QStringLiteral("Negro tinta"), QColor(18, 22, 32),
         QStringLiteral("Texto principal, cuerpo de apuntes, tablas y ecuaciones base."), false},
        {QStringLiteral("Índigo profundo"), QColor(43, 76, 126),
         QStringLiteral("Subtítulos en tinta, nombres de teoremas, vectores y ejes."), false},
        {QStringLiteral("Terracota coral"), QColor(200, 90, 72),
         QStringLiteral("Resultados finales, signos clave, errores que evitar y alertas."), false},
        {QStringLiteral("Salvia oscuro"), QColor(47, 111, 94),
         QStringLiteral("Pasos de demostración, comprobaciones y segundas curvas."), false},
        {QStringLiteral("Berenjena cálida"), QColor(122, 73, 104),
         QStringLiteral("Dudas de clase, preguntas de parcial y notas al margen."), false},
        // Columna 2: Resaltadores editoriales armónicos (combinan limpios entre sí)
        {QStringLiteral("Ámbar dorado"), QColor(242, 193, 78),
         QStringLiteral("Títulos principales, fórmulas centrales e ideas que memorizar."), true},
        {QStringLiteral("Coral melocotón"), QColor(240, 138, 108),
         QStringLiteral("Conceptos clave, advertencias importantes y puntos de examen."), true},
        {QStringLiteral("Azul pizarra"), QColor(123, 167, 204),
         QStringLiteral("Subtítulos, definiciones técnicas y vocabulario (ej. Escalar, Vector)."), true},
        {QStringLiteral("Salvia fresca"), QColor(132, 184, 153),
         QStringLiteral("Encabezados de tablas, procesos paso a paso y ejemplos resueltos."), true},
        {QStringLiteral("Malva rosado"), QColor(201, 150, 184),
         QStringLiteral("Notas secundarias, excepciones y contrastes entre métodos."), true},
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
    dlg.setMinimumWidth(740);
    dlg.setStyleSheet(QStringLiteral("QDialog { background: #161b24; color: #f1f5f9; }"));

    bool acceptedChoice = false;

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(18, 16, 18, 14);
    root->setSpacing(12);

    auto* lblTitle = new QLabel(QStringLiteral("Selector de colores para apuntes armónicos"), &dlg);
    lblTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: #f8fafc;"));
    root->addWidget(lblTitle);

    auto* lblSub = new QLabel(
        QStringLiteral("Colores calibrados para combinar bien entre sí sobre papel blanco. Haz clic en cualquiera para aplicarlo y cerrar."),
        &dlg);
    lblSub->setWordWrap(true);
    lblSub->setStyleSheet(QStringLiteral("font-size: 12px; color: #94a3b8;"));
    root->addWidget(lblSub);

    auto* cols = new QHBoxLayout();
    cols->setSpacing(14);
    const QColor resolvedActive = activeColor.isValid() ? activeColor : QColor(18, 22, 32);
    const auto& palette = studyColorPalette();

    auto buildGroupColumn = [&](const QString& heading, const QString& accentCss, bool wantHighlighter) {
        auto* colWidget = new QWidget(&dlg);
        auto* colLay = new QVBoxLayout(colWidget);
        colLay->setContentsMargins(0, 4, 0, 0);
        colLay->setSpacing(8);

        auto* lblHead = new QLabel(heading, colWidget);
        lblHead->setStyleSheet(accentCss + QStringLiteral(" font-size: 12.5px; font-weight: bold; padding-bottom: 2px;"));
        colLay->addWidget(lblHead);

        for (const auto& sp : palette) {
            if (sp.isHighlighter != wantHighlighter) {
                continue;
            }
            const bool isActive = (sp.color == resolvedActive);
            auto* card = new QPushButton(colWidget);
            card->setObjectName(QStringLiteral("swatchCard_") + sp.color.name().mid(1));
            card->setCursor(Qt::PointingHandCursor);
            card->setFocusPolicy(Qt::NoFocus);
            card->setMinimumSize(330, 58);
            card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
            card->setStyleSheet(
                QStringLiteral("QPushButton { background: %1; border: %2; border-radius: 8px; text-align: left; padding: 0px; }"
                               "QPushButton:hover { background: #263042; border: 1.5px solid #93c5fd; }"
                               "QPushButton:pressed { background: #2f3b52; }")
                    .arg(isActive ? QStringLiteral("#222c3d") : QStringLiteral("#1d2330"),
                         isActive ? QStringLiteral("2px solid #60a5fa") : QStringLiteral("1px solid #334155")));

            auto* cardLay = new QHBoxLayout(card);
            cardLay->setContentsMargins(10, 8, 10, 8);
            cardLay->setSpacing(10);

            auto* pill = new QLabel(card);
            pill->setFixedSize(28, 28);
            pill->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            pill->setStyleSheet(
                QStringLiteral("background: %1; border: 1.5px solid %2; border-radius: 14px;")
                    .arg(sp.color.name(),
                         sp.color.lightness() < 60 ? QStringLiteral("#94a3b8") : QStringLiteral("rgba(255,255,255,0.35)")));
            cardLay->addWidget(pill, 0, Qt::AlignVCenter);

            auto* txtCol = new QVBoxLayout();
            txtCol->setContentsMargins(0, 0, 0, 0);
            txtCol->setSpacing(2);

            auto* topRow = new QHBoxLayout();
            topRow->setContentsMargins(0, 0, 0, 0);
            topRow->setSpacing(6);
            auto* lblName = new QLabel(sp.name, card);
            lblName->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblName->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: bold; color: #f8fafc; background: transparent;"));
            topRow->addWidget(lblName);
            if (isActive) {
                auto* badge = new QLabel(QStringLiteral("Activo"), card);
                badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
                badge->setStyleSheet(
                    QStringLiteral("font-size: 10.5px; font-weight: bold; color: #93c5fd; "
                                   "background: rgba(59, 130, 246, 0.24); border-radius: 4px; padding: 1px 6px;"));
                topRow->addWidget(badge);
            }
            topRow->addStretch(1);
            txtCol->addLayout(topRow);

            auto* lblDesc = new QLabel(sp.roleHint, card);
            lblDesc->setWordWrap(true);
            lblDesc->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            lblDesc->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #cbd5e1; background: transparent;"));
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
        return colWidget;
    };

    cols->addWidget(buildGroupColumn(
        QStringLiteral("✒ Tintas · Escritura, fórmulas y diagramas"), QStringLiteral("color: #93c5fd;"), false), 1);
    cols->addWidget(buildGroupColumn(
        QStringLiteral("🖍 Resaltadores · Títulos, tablas y claves"), QStringLiteral("color: #fcd34d;"), true), 1);
    root->addLayout(cols);

    auto* footer = new QHBoxLayout();
    auto* btnCustom = new QPushButton(QStringLiteral("+ Elegir otro color personalizado..."), &dlg);
    btnCustom->setFocusPolicy(Qt::NoFocus);
    btnCustom->setStyleSheet(
        QStringLiteral("QPushButton { background: #242c3b; color: #e2e8f0; border: 1px solid #475569; border-radius: 5px; padding: 6px 12px; }"
                       "QPushButton:hover { background: #303b4f; }"));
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
    auto* btnClose = new QPushButton(QStringLiteral("Cerrar (Esc)"), &dlg);
    btnClose->setFocusPolicy(Qt::NoFocus);
    btnClose->setStyleSheet(
        QStringLiteral("QPushButton { background: #242c3b; color: #cbd5e1; border: 1px solid #475569; border-radius: 5px; padding: 6px 14px; }"
                       "QPushButton:hover { background: #303b4f; }"));
    QObject::connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::reject);
    footer->addWidget(btnCustom);
    footer->addStretch(1);
    footer->addWidget(btnClose);
    root->addLayout(footer);

    // Huion Button 5 closes the color guide dialog cleanly if pressed again while open
    for (const QKeySequence& seq : {QKeySequence(Qt::Key_F17), QKeySequence(Qt::Key_Launch8), QKeySequence(QStringLiteral("Ctrl+Shift+C"))}) {
        auto* sc = new QShortcut(seq, &dlg);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(sc, &QShortcut::activated, &dlg, &QDialog::reject);
    }
    // Huion Button 6 picks black ink immediately and closes cleanly
    for (const QKeySequence& seq : {QKeySequence(Qt::Key_F18), QKeySequence(Qt::Key_Launch9), QKeySequence(QStringLiteral("Ctrl+0"))}) {
        auto* sc = new QShortcut(seq, &dlg);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(sc, &QShortcut::activated, &dlg, [&]() {
            chosenColorOut = QColor(18, 22, 32);
            if (chosenNameOut) *chosenNameOut = QStringLiteral("Negro tinta");
            if (chosenHintOut) *chosenHintOut = QStringLiteral("Tinta base");
            acceptedChoice = true;
            dlg.accept();
        });
    }

    dlg.adjustSize();
    if (parent && !QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive)) {
        dlg.move(parent->window()->geometry().center() - QPoint(dlg.width() / 2, dlg.height() / 2));
    }
    dlg.exec();
    if (openTracker) {
        *openTracker = nullptr;
    }
    return acceptedChoice;
}

}  // namespace judanotes
