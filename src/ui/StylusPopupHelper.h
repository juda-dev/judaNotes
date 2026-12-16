#pragma once

#include <QAbstractItemView>
#include <QComboBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeySequence>
#include <QMenu>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QVector>
#include <QWidget>
#include <cmath>
#include <functional>

namespace judanotes {

namespace detail {

class PopupOpenGuard final : public QObject {
public:
    explicit PopupOpenGuard(QWidget* popup) : QObject(popup), m_popup(popup) {
        if (popup) {
            popup->installEventFilter(this);
        }
    }

    void notifyOpened() {
        m_openedTimer.restart();
        m_sawPressInside = false;
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!m_popup || watched != m_popup) {
            return QObject::eventFilter(watched, event);
        }
        switch (event->type()) {
            case QEvent::Show:
                m_openedTimer.restart();
                m_sawPressInside = false;
                break;
            case QEvent::MouseButtonPress:
                m_sawPressInside = true;
                break;
            case QEvent::TabletRelease:
                if (m_openedTimer.isValid() && m_openedTimer.elapsed() < 180 && !m_sawPressInside) {
                    event->accept();
                    return true;
                }
                break;
            case QEvent::MouseButtonRelease: {
                auto* me = static_cast<QMouseEvent*>(event);
                if (m_openedTimer.isValid() && m_openedTimer.elapsed() < 180 && !m_sawPressInside &&
                    me->source() != Qt::MouseEventNotSynthesized) {
                    event->accept();
                    return true;
                }
                break;
            }
            default:
                break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QWidget> m_popup;
    QElapsedTimer m_openedTimer;
    bool m_sawPressInside = false;
};

class StylusToolButtonFilter final : public QObject {
public:
    explicit StylusToolButtonFilter(QToolButton* btn) : QObject(btn), m_btn(btn) {
        btn->installEventFilter(this);
        if (btn->menu()) {
            m_menuGuard = new PopupOpenGuard(btn->menu());
            for (QMenu* sub : btn->menu()->findChildren<QMenu*>()) {
                new PopupOpenGuard(sub);
            }
        }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!m_btn || watched != m_btn) {
            return QObject::eventFilter(watched, event);
        }
        if (event->type() == QEvent::TabletPress) {
            m_recentTabletTimer.restart();
            return false;
        }
        if (event->type() == QEvent::TabletRelease) {
            m_recentTabletTimer.restart();
            return false;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            const bool isStylus = (me->source() != Qt::MouseEventNotSynthesized) ||
                                  (m_recentTabletTimer.isValid() && m_recentTabletTimer.elapsed() < 80);
            const bool isInstant = (m_btn->popupMode() == QToolButton::InstantPopup);
            const bool isMenuArrow = (m_btn->popupMode() == QToolButton::MenuButtonPopup) &&
                                     (me->position().x() >= m_btn->width() - 16);
            if (isStylus && me->button() == Qt::LeftButton && m_btn->menu() && (isInstant || isMenuArrow)) {
                // Defer opening until AFTER the stylus lifts (MouseButtonRelease) so TabletRelease
                // cannot dismiss the newly mapped QMenu/xdg_popup.
                m_pendingStylusPopup = true;
                m_btn->setDown(true);
                me->accept();
                return true;
            }
        }
        if (event->type() == QEvent::MouseButtonRelease && m_pendingStylusPopup) {
            auto* me = static_cast<QMouseEvent*>(event);
            m_pendingStylusPopup = false;
            m_btn->setDown(false);
            if (me->button() == Qt::LeftButton && m_btn->rect().contains(me->pos()) && m_btn->menu()) {
                QPointer<QToolButton> btnPtr(m_btn);
                QPointer<PopupOpenGuard> guardPtr(m_menuGuard);
                QTimer::singleShot(25, m_btn, [btnPtr, guardPtr]() {
                    if (!btnPtr || !btnPtr->menu()) {
                        return;
                    }
                    if (!guardPtr) {
                        new PopupOpenGuard(btnPtr->menu());
                    } else {
                        guardPtr->notifyOpened();
                    }
                    const QPoint below = btnPtr->mapToGlobal(QPoint(0, btnPtr->height()));
                    btnPtr->menu()->popup(below);
                });
            }
            me->accept();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QToolButton> m_btn;
    QPointer<PopupOpenGuard> m_menuGuard;
    QElapsedTimer m_recentTabletTimer;
    bool m_pendingStylusPopup = false;
};

class StylusComboBoxFilter final : public QObject {
public:
    explicit StylusComboBoxFilter(QComboBox* combo) : QObject(combo), m_combo(combo) {
        combo->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!m_combo || watched != m_combo) {
            return QObject::eventFilter(watched, event);
        }
        if (event->type() == QEvent::TabletPress || event->type() == QEvent::TabletRelease) {
            m_recentTabletTimer.restart();
            return false;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            const bool isStylus = (me->source() != Qt::MouseEventNotSynthesized) ||
                                  (m_recentTabletTimer.isValid() && m_recentTabletTimer.elapsed() < 80);
            if (isStylus && me->button() == Qt::LeftButton && !m_combo->isEditable()) {
                m_pendingStylusPopup = true;
                me->accept();
                return true;
            }
        }
        if (event->type() == QEvent::MouseButtonRelease && m_pendingStylusPopup) {
            auto* me = static_cast<QMouseEvent*>(event);
            m_pendingStylusPopup = false;
            if (me->button() == Qt::LeftButton && m_combo->rect().contains(me->pos())) {
                QPointer<QComboBox> cmbPtr(m_combo);
                QTimer::singleShot(25, m_combo, [cmbPtr]() {
                    if (!cmbPtr) {
                        return;
                    }
                    if (!cmbPtr->property("_judaPopupGuarded").toBool() && cmbPtr->view() && cmbPtr->view()->window()) {
                        cmbPtr->setProperty("_judaPopupGuarded", true);
                        new PopupOpenGuard(cmbPtr->view()->window());
                    }
                    cmbPtr->showPopup();
                });
            }
            me->accept();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QComboBox> m_combo;
    QElapsedTimer m_recentTabletTimer;
    bool m_pendingStylusPopup = false;
};

}  // namespace detail

/// Makes `InstantPopup` QToolButtons defer menu opening until after stylus release, avoiding
/// immediate dismissal on Wayland/Qt6 when tapped with a graphics tablet pen.
inline void installStylusSafeMenuButton(QToolButton* btn) {
    if (!btn || btn->property("_judaStylusSafe").toBool()) {
        return;
    }
    btn->setProperty("_judaStylusSafe", true);
    new detail::StylusToolButtonFilter(btn);
}

/// Makes non-editable QComboBoxes defer `showPopup()` until after stylus release so the
/// popup list stays open cleanly under graphics tablet taps.
inline void installStylusSafeComboBox(QComboBox* combo) {
    if (!combo || combo->property("_judaStylusSafe").toBool()) {
        return;
    }
    combo->setProperty("_judaStylusSafe", true);
    new detail::StylusComboBoxFilter(combo);
}

/// Wires Huion H640P Express Keys (Buttons 1–6 & Ctrl+1/2/3/Shift+C/0) inside builder dialogs
/// so font size presets (24/19/30, 15, 10/12), paste, palette dialog, and black ink work seamlessly.
inline void installBuilderHuionShortcuts(QWidget* ownerDialog,
                                         QComboBox* cmbFontSize,
                                         std::function<void()> onColorGuide,
                                         std::function<void()> onBlackColor,
                                         std::function<void()> onPaste = {}) {
    if (!ownerDialog) {
        return;
    }
    auto bindSeqs = [ownerDialog](const std::initializer_list<QKeySequence>& seqs, const std::function<void()>& fn) {
        if (!fn) {
            return;
        }
        for (const QKeySequence& seq : seqs) {
            auto* sc = new QShortcut(seq, ownerDialog);
            sc->setContext(Qt::WidgetWithChildrenShortcut);
            QObject::connect(sc, &QShortcut::activated, ownerDialog, [fn]() { fn(); });
        }
    };
    auto cyclePresets = [cmbPtr = QPointer<QComboBox>(cmbFontSize)](const QVector<double>& presets) {
        if (!cmbPtr || presets.isEmpty()) {
            return;
        }
        const double curPt = cmbPtr->currentData().toDouble();
        double nextPt = presets.first();
        for (int i = 0; i < presets.size(); ++i) {
            if (std::abs(curPt - presets[i]) < 0.25) {
                nextPt = presets[(i + 1) % presets.size()];
                break;
            }
        }
        for (int i = 0; i < cmbPtr->count(); ++i) {
            if (std::abs(cmbPtr->itemData(i).toDouble() - nextPt) < 0.25) {
                cmbPtr->setCurrentIndex(i);
                break;
            }
        }
    };

    // Button 1: cycle Título (24) -> Subtítulo (19) -> Grande (30)
    bindSeqs({QKeySequence(Qt::Key_F13), QKeySequence(Qt::Key_Tools), QKeySequence(Qt::Key_Launch4), QKeySequence(QStringLiteral("Ctrl+1"))},
             [cyclePresets]() { cyclePresets({24.0, 19.0, 30.0}); });
    // Button 2: Normal (15)
    bindSeqs({QKeySequence(Qt::Key_F14), QKeySequence(Qt::Key_Launch5), QKeySequence(QStringLiteral("Ctrl+2"))},
             [cyclePresets]() { cyclePresets({15.0}); });
    // Button 3: cycle Mini (10) -> Pequeño (12)
    bindSeqs({QKeySequence(Qt::Key_F15), QKeySequence(Qt::Key_Launch6), QKeySequence(QStringLiteral("Ctrl+3"))},
             [cyclePresets]() { cyclePresets({10.0, 12.0}); });
    // Button 4: Paste
    if (onPaste) {
        bindSeqs({QKeySequence(Qt::Key_F16), QKeySequence(Qt::Key_Launch7), QKeySequence(Qt::Key_Paste)}, onPaste);
    }
    // Button 5: Harmonic color palette dialog
    bindSeqs({QKeySequence(Qt::Key_F17), QKeySequence(Qt::Key_Launch8), QKeySequence(QStringLiteral("Ctrl+Shift+C"))}, onColorGuide);
    // Button 6: Black ink
    bindSeqs({QKeySequence(Qt::Key_F18), QKeySequence(Qt::Key_Launch9), QKeySequence(QStringLiteral("Ctrl+0"))}, onBlackColor);
}

}  // namespace judanotes
