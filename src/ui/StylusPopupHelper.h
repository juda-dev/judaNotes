#pragma once

#include <QAbstractItemView>
#include <QComboBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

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

}  // namespace judanotes
