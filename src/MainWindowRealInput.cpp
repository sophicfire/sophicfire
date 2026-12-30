// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39O1 (docs/commands/control_channel.md, "真实输入"): the control channel's input given the way the Mac gives a
// person's, through the window system (QWindowSystemInterface), instead of the channel deciding for the system. A key
// goes through the shortcut map first (ShortcutOverride to the focus widget, then the shortcuts), then to the focus
// widget; a click is a mouse press and release at the window point of the widget, toolbar button (by its registry id),
// menu item or viewport point; double clicks are two quick clicks Qt itself pairs; drags, wheel and hover the same.
// After each, the answer says what happened: where the keyboard focus is, which menus, popups and windows are open,
// the command line's prompt and text, how many objects are selected, the history's new lines, and for a key whether a
// shortcut took it (or two took it at once and Qt ran neither).
//
// Asked with "real": true on key, type, click and view; or for the whole session with {"cmd": "input", "real": true}
// (or DNURBS_REAL_INPUT=1 in the environment of a test instance). Without it the old paths answer as before.
// "focus" (where the focus is, nothing pressed) and "hover" (the pointer moved over something) are always real.

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QCompleter>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QShortcut>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <QtGui/private/qguiapplication_p.h>

#include <cmath>
#include <optional>

#include "CommandButton.h"
#include "ControlServer.h"
#include "Language.h"
#include "LayersPanel.h"
#include "MainWindow.h"
#include "ViewportWidget.h"

namespace {

using WSI = QWindowSystemInterface;

bool g_realDefault = qEnvironmentVariableIntValue("DNURBS_REAL_INPUT") != 0;  // {"cmd":"input","real":...} changes it
int g_inputSerial = 0;  // which real input is under way (a popup's early answer belongs to that one only)

QJsonObject failed(const QString& why) { return {{"ok", false}, {"error", why}}; }

QString plainText(QString t)
{
    if (t.contains(QLatin1Char('<'))) t.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    t.remove(QLatin1Char('&'));
    // A menu item's shortcut shown after a tab ("Delete\tDel").
    if (const int tab = t.indexOf(QLatin1Char('\t')); tab >= 0) t.truncate(tab);
    return t.remove(QStringLiteral("…")).remove(QStringLiteral("...")).trimmed();
}

bool sameWords(const QString& shown, const QString& asked)
{
    return plainText(shown).compare(plainText(asked), Qt::CaseInsensitive) == 0 ||
           plainText(shown).compare(plainText(qtr(asked)), Qt::CaseInsensitive) == 0;
}

// A key by name: the control channel's names (Enter, Escape, Delete, F1-F12 ...), a letter or digit, or one character.
std::optional<Qt::Key> realKeyNamed(const QString& name)
{
    const QString n = name.toLower();
    static const QList<std::pair<QString, Qt::Key>> named = {
        {QStringLiteral("enter"), Qt::Key_Return}, {QStringLiteral("return"), Qt::Key_Return}, {QStringLiteral("escape"), Qt::Key_Escape},
        {QStringLiteral("esc"), Qt::Key_Escape},   {QStringLiteral("tab"), Qt::Key_Tab},          {QStringLiteral("backspace"), Qt::Key_Backspace},
        {QStringLiteral("delete"), Qt::Key_Delete}, {QStringLiteral("up"), Qt::Key_Up},          {QStringLiteral("down"), Qt::Key_Down},
        {QStringLiteral("left"), Qt::Key_Left},    {QStringLiteral("right"), Qt::Key_Right},      {QStringLiteral("space"), Qt::Key_Space},
        {QStringLiteral("pageup"), Qt::Key_PageUp}, {QStringLiteral("pagedown"), Qt::Key_PageDown}, {QStringLiteral("home"), Qt::Key_Home},
        {QStringLiteral("end"), Qt::Key_End}};
    for (const auto& [k, v] : named)
        if (n == k) return v;
    if (n.size() >= 2 && n.size() <= 3 && n[0] == u'f') {
        bool ok = false;
        const int k = n.mid(1).toInt(&ok);
        if (ok && k >= 1 && k <= 12) return Qt::Key(Qt::Key_F1 + k - 1);
    }
    if (name.size() == 1 && name[0].unicode() >= 0x21 && name[0].unicode() < 0x7f) return Qt::Key(name[0].toUpper().unicode());
    return std::nullopt;
}

// The text a key types (as the Mac gives it with the key): a character for printable keys without Cmd / Ctrl / Option.
QString keyText(Qt::Key key, Qt::KeyboardModifiers mods, QChar typed = QChar())
{
    if (mods & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier)) return QString();
    if (!typed.isNull()) return QString(typed);
    if (key == Qt::Key_Space) return QStringLiteral(" ");
    if (key == Qt::Key_Return || key == Qt::Key_Enter) return QStringLiteral("\r");
    if (key == Qt::Key_Tab) return QStringLiteral("\t");
    if (key >= 0x21 && key < 0x7f) {
        const QChar c = QChar(int(key));
        return QString(mods & Qt::ShiftModifier ? c.toUpper() : c.toLower());
    }
    return QString();
}

// "cmd+shift+z" -> the held keys and what is left ("z"). Cmd is Qt's Control on a Mac, Ctrl its Meta.
Qt::KeyboardModifiers heldKeys(QString& name)
{
    Qt::KeyboardModifiers held = Qt::NoModifier;
    for (bool more = true; more;) {
        more = false;
        for (const auto& [prefix, mod] : {std::pair{QStringLiteral("alt+"), Qt::AltModifier}, {QStringLiteral("option+"), Qt::AltModifier},
                                          {QStringLiteral("shift+"), Qt::ShiftModifier}, {QStringLiteral("cmd+"), Qt::ControlModifier},
                                          {QStringLiteral("ctrl+"), Qt::MetaModifier}})
            if (name.toLower().startsWith(prefix) && name.size() > prefix.size()) {
                held |= mod;
                name = name.mid(prefix.size());
                more = true;
            }
    }
    return held;
}

Qt::KeyboardModifiers modsOf(const QString& text)
{
    const QString t = text.toLower();
    Qt::KeyboardModifiers m = Qt::NoModifier;
    if (t.contains(QStringLiteral("shift"))) m |= Qt::ShiftModifier;
    if (t.contains(QStringLiteral("cmd"))) m |= Qt::ControlModifier;
    if (t.contains(QStringLiteral("ctrl"))) m |= Qt::MetaModifier;
    if (t.contains(QStringLiteral("alt")) || t.contains(QStringLiteral("option"))) m |= Qt::AltModifier;
    return m;
}

bool ourWindowKind(const QWidget* w)
{
    if (!w || !w->isWindow() || !w->isVisible() || qobject_cast<const QMenu*>(w)) return false;
    const Qt::WindowType t = w->windowType();
    return t == Qt::Dialog || t == Qt::Tool || t == Qt::Window || t == Qt::Sheet;
}

// The window-system side of a widget: its top-level QWindow and the point in it.
struct WindowPoint {
    QWindow* window = nullptr;
    QPointF local, global;
};

WindowPoint windowPointOf(QWidget* w, const QPointF& inWidget)
{
    QWidget* top = w->window();
    if (!top->windowHandle()) top->winId();  // made native if it is not yet (a window always is once shown)
    return {top->windowHandle(), w->mapTo(top, inWidget), w->mapToGlobal(inWidget)};
}

// One mouse event as the Mac's window system gives it (the pointer entering the window first when it was elsewhere).
void mouseAt(const WindowPoint& at, QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons state, Qt::KeyboardModifiers mods)
{
    if (!at.window) return;
    if (QGuiApplicationPrivate::currentMouseWindow != at.window)
        WSI::handleEnterEvent<WSI::SynchronousDelivery>(at.window, at.local, at.global);
    WSI::handleMouseEvent<WSI::SynchronousDelivery>(at.window, at.local, at.global, state, button, type, mods);
}

void realClickAt(const WindowPoint& at, Qt::MouseButton button, Qt::KeyboardModifiers mods, bool twice)
{
    mouseAt(at, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, mods);
    for (int k = 0; k < (twice ? 2 : 1); ++k) {
        // Each step may close the window (a menu item chosen, a dialog's button): its handle checked again.
        const QPointer<QWindow> alive(at.window);
        if (!alive) return;
        mouseAt(at, QEvent::MouseButtonPress, button, button, mods);
        if (!alive) return;
        mouseAt(at, QEvent::MouseButtonRelease, button, Qt::NoButton, mods);
    }
}

void dragAlong(const QList<WindowPoint>& points, Qt::MouseButton button, Qt::KeyboardModifiers mods)
{
    if (points.size() < 2) return;
    mouseAt(points.front(), QEvent::MouseMove, Qt::NoButton, Qt::NoButton, mods);
    mouseAt(points.front(), QEvent::MouseButtonPress, button, button, mods);
    for (int i = 1; i < points.size(); ++i) {
        const WindowPoint& a = points[i - 1];
        const WindowPoint& b = points[i];
        for (int k = 1; k <= 10; ++k) {
            const double t = k / 10.0;
            mouseAt({b.window, a.local + (b.local - a.local) * t, a.global + (b.global - a.global) * t}, QEvent::MouseMove, Qt::NoButton, button,
                    mods);
        }
    }
    mouseAt(points.back(), QEvent::MouseButtonRelease, button, Qt::NoButton, mods);
}

QJsonObject widgetJson(const QWidget* w)
{
    if (!w) return {};
    QJsonObject o{{"class", QString::fromLatin1(w->metaObject()->className())}};
    if (!w->objectName().isEmpty()) o["name"] = w->objectName();
    // The nearest named widgets round it (which panel a list is in).
    QJsonArray in;
    for (const QWidget* p = w->parentWidget(); p && in.size() < 3; p = p->parentWidget())
        if (!p->objectName().isEmpty() && !p->objectName().startsWith(u"qt_")) in.append(p->objectName());
    if (!in.isEmpty()) o["in"] = in;
    const QWidget* win = w->window();
    o["window"] = win->windowTitle().isEmpty() ? QString::fromLatin1(win->metaObject()->className()) : win->windowTitle();
    if (auto* le = qobject_cast<const QLineEdit*>(w)) o["text"] = le->text();
    if (auto* iv = qobject_cast<const QAbstractItemView*>(w); iv && iv->currentIndex().isValid())
        o["current"] = iv->currentIndex().data(Qt::DisplayRole).toString();
    if (auto* b = qobject_cast<const QAbstractButton*>(w)) o["text"] = plainText(b->text().isEmpty() ? b->toolTip() : b->text());
    if (auto* cb = qobject_cast<const CommandButton*>(w)) o["id"] = cb->def().left;
    return o;
}

QStringList historyLines(const QPlainTextEdit* h) { return h ? h->toPlainText().split(QLatin1Char('\n')) : QStringList(); }

// The lines `after` has past what `before` ended with (the history keeps 500 lines, so counting alone is not enough).
QJsonArray newLines(const QStringList& before, const QStringList& after)
{
    int from = 0;
    if (!before.isEmpty() && !(before.size() == 1 && before.front().isEmpty())) {
        // The last few lines of `before`, found again in `after`, from the end.
        const int n = std::min<int>(3, int(before.size()));
        from = -1;
        for (int i = int(after.size()) - n; i >= 0 && from < 0; --i) {
            bool same = true;
            for (int k = 0; k < n && same; ++k) same = after[i + k] == before[before.size() - n + k];
            if (same) from = i + n;
        }
        if (from < 0) from = std::max(0, int(after.size()) - 20);
    }
    QJsonArray out;
    for (int i = from; i < after.size(); ++i)
        if (!after[i].trimmed().isEmpty()) out.append(after[i]);
    return out;
}

// Wait a little while the window system's events (and Qt's timers: a tooltip, a double-click's wait) run.
void settle(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

}  // namespace

bool MainWindow::realInputWanted(const QJsonObject& req, const QString& cmd) const
{
    if (cmd == u"focus" || cmd == u"hover" || cmd == u"input" || cmd == u"drag") return true;
    if (cmd != u"key" && cmd != u"type" && cmd != u"click" && cmd != u"view") return false;
    if (cmd == u"view") {
        const QString action = req.value(QStringLiteral("action")).toString();
        if (action == u"camera") return false;
    }
    const QJsonValue r = req.value(QStringLiteral("real"));
    return r.isBool() ? r.toBool() : g_realDefault;
}

QJsonObject MainWindow::realInputRequest(const QJsonObject& req, const QString& cmd)
{
    if (cmd == u"input") {
        if (req.value(QStringLiteral("real")).isBool()) g_realDefault = req.value(QStringLiteral("real")).toBool();
        return {{"ok", true}, {"real", g_realDefault}};
    }
    const bool acting = cmd != u"focus";
    if (acting && m_runner.active() && !m_aiOwns)
        return failed(QStringLiteral("The user is running %1: not touched (ask them, or wait).").arg(QString::fromStdString(m_runner.runningName())));

    // What is true now, for the answer (and for an answer given early while a menu waits).
    const QStringList historyBefore = historyLines(m_history);
    auto report = [this, historyBefore](QJsonObject o) {
        o["ok"] = true;
        o["real"] = true;
        QWidget* f = QApplication::focusWidget();
        o["focus"] = f ? widgetJson(f) : QJsonObject{{"class", QStringLiteral("none")}};
        if (QWindow* fw = QGuiApplication::focusWindow()) o["focus_window"] = fw->title().isEmpty() ? fw->objectName() : fw->title();
        QJsonArray popups;
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (!w->isVisible()) continue;
            if (auto* m = qobject_cast<QMenu*>(w)) {
                QJsonArray items;
                for (QAction* a : m->actions())
                    if (!a->isSeparator() && a->isVisible())
                        items.append(a->isEnabled() ? plainText(a->text()) : plainText(a->text()) + QStringLiteral(" (greyed)"));
                popups.append(QJsonObject{{"kind", "menu"}, {"title", plainText(m->title())}, {"items", items}, {"active", w == QApplication::activePopupWidget()}});
            } else if (m_matcher && w == m_matcher->popup()) {
                popups.append(QJsonObject{{"kind", "matches"}, {"current", m_matcher->popup()->currentIndex().data().toString()}});
            } else if (w->windowType() == Qt::Popup && w != this) {
                popups.append(QJsonObject{{"kind", "popup"}, {"class", QString::fromLatin1(w->metaObject()->className())}, {"name", w->objectName()}});
            }
        }
        o["popups"] = popups;
        QJsonArray windows;
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w != this && ourWindowKind(w))
                windows.append(QJsonObject{{"title", w->windowTitle().isEmpty() ? w->objectName() : w->windowTitle()},
                                           {"modal", w->isModal() || w->windowModality() != Qt::NonModal}});
        o["windows"] = windows;
        if (QToolTip::isVisible()) o["tooltip"] = plainText(QToolTip::text());
        o["running"] = m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QString();
        o["prompt"] = QString::fromStdString(m_runner.promptLine());
        o["command_line"] = m_prompt ? m_prompt->text() : QString();
        o["selected"] = int(m_doc.selected().size());
        o["objects"] = int(m_doc.objects().size());
        o["history"] = newLines(historyBefore, historyLines(m_history));
        return o;
    };
    if (cmd == u"focus") return report({});

    // The window the input is for is made the active one first when it is not (the test instance runs behind the
    // user's apps; a person clicks it first): Qt's own record of the focus window, not the Mac's (nothing is brought to
    // the front of the screen). Not while a menu is open: it has the keys and the pointer.
    bool activated = false;
    auto activate = [&](QWindow* w) {
        if (!w || QApplication::activePopupWidget() || QGuiApplication::focusWindow() == w) return;
        WSI::handleFocusWindowChanged<WSI::SynchronousDelivery>(w, Qt::ActiveWindowFocusReason);
        activated = true;
    };

    // A menu the input opens runs its own loop until it closes: the request is answered once it shows, with what is
    // open, so the client can choose from it (or press Escape) with its next requests.
    const int serial = ++g_inputSerial;
    struct Done {
        int& serial;
        ~Done() { ++serial; }
    } doneMark{g_inputSerial};
    auto answerOnPopup = [this, serial, report] {
        QTimer::singleShot(200, this, [this, serial, report] {
            if (serial != g_inputSerial || !m_control || !m_control->answering() || !QApplication::activePopupWidget()) return;
            m_aiOwns = m_runner.active();
            m_control->answerNow(report({{"waiting", QStringLiteral("a menu is open: choose from it (click menu_item=...) or key Escape")}}));
        });
    };
    auto finish = [&](QJsonObject o) {
        settle(30);
        m_aiOwns = m_runner.active();
        if (activated) o["activated"] = true;
        return report(o);
    };

    // Where a click, hover or drag goes: a toolbar button by its registry id, a menu item of the open menu, a widget by
    // name (a row of a list by its text), a control in another window by its text, or a main-window point.
    QString notFound;
    auto placeOf = [&](const QJsonObject& r, QJsonObject& said) -> std::optional<std::pair<QWidget*, QPointF>> {
        if (const QString item = r.value(QStringLiteral("menu_item")).toString(); !item.isEmpty()) {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu) return notFound = QStringLiteral("No menu is open."), std::nullopt;
            for (QAction* a : menu->actions())
                if (!a->isSeparator() && a->isVisible() && sameWords(a->text(), item)) {
                    if (!a->isEnabled()) return notFound = QStringLiteral("\"%1\" is greyed in the menu.").arg(item), std::nullopt;
                    said["target"] = plainText(a->text());
                    return std::pair{static_cast<QWidget*>(menu), QPointF(menu->actionGeometry(a).center())};
                }
            QStringList have;
            for (QAction* a : menu->actions())
                if (!a->isSeparator()) have << plainText(a->text());
            return notFound = QStringLiteral("No item \"%1\" in the open menu (%2).").arg(item, have.join(QStringLiteral(", "))), std::nullopt;
        }
        if (const QString id = r.value(QStringLiteral("id")).toString(); !id.isEmpty()) {
            CommandButton* hit = nullptr;
            for (CommandButton* b : findChildren<CommandButton*>())
                if ((b->def().left == id || b->def().right == id) && (!hit || (b->isVisible() && !hit->isVisible()))) hit = b;
            if (!hit) return notFound = QStringLiteral("No button for %1.").arg(id), std::nullopt;
            if (!hit->isVisible()) {
                // On a toolbar tab not shown: its tab clicked first, as a person would.
                for (QWidget* w = hit; w && w != this; w = w->parentWidget()) {
                    auto* stack = qobject_cast<QStackedWidget*>(w->parentWidget());
                    if (!stack || stack->currentWidget() == w) continue;
                    const int i = stack->indexOf(w);
                    if (m_toolTabs && stack->parentWidget() == m_toolTabs->parentWidget() && i >= 0 && i < m_toolTabs->count()) {
                        // Scrolled out of sight (a narrow window): brought in first, or the click would land beside the bar.
                        if (!m_toolTabs->rect().contains(m_toolTabs->tabRect(i))) m_toolTabs->setCurrentIndex(i);
                        realClickAt(windowPointOf(m_toolTabs, QPointF(m_toolTabs->tabRect(i).center())), Qt::LeftButton, Qt::NoModifier, false);
                        said["tab_clicked"] = m_toolTabs->tabText(i);
                    } else if (i >= 0 && i < m_sideTabs.size() && m_sideTabs[i]->isVisible()) {
                        realClickAt(windowPointOf(m_sideTabs[i], QPointF(m_sideTabs[i]->rect().center())), Qt::LeftButton, Qt::NoModifier, false);
                        said["tab_clicked"] = m_sideTabs[i]->toolTip();
                    }
                }
                settle(30);
            }
            if (!hit->isVisible())
                return notFound = QStringLiteral("The button for %1 is not shown (in a flyout or a hidden panel: open it first, as a person would).").arg(id),
                       std::nullopt;
            said["target"] = id;
            return std::pair{static_cast<QWidget*>(hit), QPointF(hit->rect().center())};
        }
        if (const QString name = r.value(QStringLiteral("widget")).toString(); !name.isEmpty()) {
            QWidget* w = nullptr;
            const QString n = name.toLower();
            if (n == u"command_line" || n == u"prompt") w = m_prompt;
            else if (n == u"history") w = m_history;
            else if (n == u"layers" && m_layersPanel) w = m_layersPanel->tree();
            else if (n == u"viewport" || n == u"view") w = activeViewport();
            else {
                for (ViewportWidget* vp : m_viewports)
                    if (vp->isVisible() && vp->title().compare(name, Qt::CaseInsensitive) == 0) w = vp;
                for (QWidget* top : QApplication::topLevelWidgets()) {
                    if (w || !top->isVisible()) continue;
                    for (QWidget* c : top->findChildren<QWidget*>())
                        if (c->isVisible() && (c->objectName().compare(name, Qt::CaseInsensitive) == 0)) {
                            w = c;
                            break;
                        }
                }
            }
            if (!w || !w->isVisible()) return notFound = QStringLiteral("No widget \"%1\" is shown.").arg(name), std::nullopt;
            QPointF at = QPointF(w->rect().center());
            if (const QString item = r.value(QStringLiteral("item")).toString(); !item.isEmpty()) {
                auto* view = qobject_cast<QAbstractItemView*>(w);
                if (!view || !view->model()) return notFound = QStringLiteral("\"%1\" has no rows.").arg(name), std::nullopt;
                QModelIndex found;
                for (int c = 0; c < view->model()->columnCount() && !found.isValid(); ++c) {
                    const QModelIndexList m = view->model()->match(view->model()->index(0, c), Qt::DisplayRole, item, 1,
                                                                   Qt::MatchFixedString | Qt::MatchRecursive);
                    if (!m.isEmpty()) found = m.front();
                }
                if (!found.isValid()) return notFound = QStringLiteral("No row \"%1\" in %2.").arg(item, name), std::nullopt;
                view->scrollTo(found);
                const QRect cell = view->visualRect(found);
                if (cell.isEmpty()) return notFound = QStringLiteral("The row \"%1\" is folded away.").arg(item), std::nullopt;
                // Over the words, not the cell's middle (a wide name column): where a person points at the name.
                const int textW = view->fontMetrics().horizontalAdvance(found.data().toString());
                w = view->viewport();
                at = QPointF(cell.left() + std::min<double>(6 + textW / 2.0, cell.width() / 2.0), cell.center().y());
                said["target"] = item;
            }
            if (r.value(QStringLiteral("pos")).isArray()) {
                const QJsonArray p = r.value(QStringLiteral("pos")).toArray();
                at = QPointF(p.at(0).toDouble(), p.at(1).toDouble());
            }
            said["widget"] = widgetJson(w);
            return std::pair{w, at};
        }
        if (const QString target = r.value(QStringLiteral("target")).toString(); !target.isEmpty()) {
            // A control in another window (its title in "window", else the one in front), by its text or name.
            const QString wanted = r.value(QStringLiteral("window")).toString();
            QWidget* win = nullptr;
            for (QWidget* top : QApplication::topLevelWidgets())
                if (top != this && ourWindowKind(top) &&
                    (wanted.isEmpty() ? (top == QApplication::activeModalWidget() || top == QApplication::activeWindow())
                                      : top->windowTitle().contains(wanted, Qt::CaseInsensitive) || top->objectName() == wanted))
                    win = top;
            if (!win && wanted.compare(QStringLiteral("main"), Qt::CaseInsensitive) == 0) win = this;
            if (!win) return notFound = QStringLiteral("No Sophicfire window like that is open (windows lists them)."), std::nullopt;
            for (QWidget* c : win->findChildren<QWidget*>()) {
                if (!c->isVisibleTo(win)) continue;
                auto* b = qobject_cast<QAbstractButton*>(c);
                if (c->objectName().compare(target, Qt::CaseInsensitive) == 0 || (b && (sameWords(b->text(), target) || sameWords(b->toolTip(), target)))) {
                    said["target"] = target;
                    return std::pair{c, QPointF(c->rect().center())};
                }
            }
            return notFound = QStringLiteral("No control \"%1\" in %2.").arg(target, win->windowTitle()), std::nullopt;
        }
        if (r.value(QStringLiteral("at")).isArray()) {
            const QJsonArray a = r.value(QStringLiteral("at")).toArray();
            const QPoint p(a.at(0).toInt(), a.at(1).toInt());
            if (!rect().contains(p)) return notFound = QStringLiteral("%1,%2 is outside the window.").arg(p.x()).arg(p.y()), std::nullopt;
            QWidget* w = childAt(p);
            said["widget"] = widgetJson(w ? w : this);
            return std::pair{static_cast<QWidget*>(this), QPointF(p)};
        }
        notFound = QStringLiteral("Say where: id (a toolbar button), menu_item (in the open menu), widget (+ item: a row), target (+ window), or at [x, y].");
        return std::nullopt;
    };

    if (cmd == u"key" || cmd == u"type") {
        // Keys go to the window that has them: an open menu, a modal window, else the active one (the main window
        // made active when none of ours is).
        QWindow* w = nullptr;
        if (QWidget* p = QApplication::activePopupWidget()) w = p->windowHandle();
        else if (QWidget* m = QApplication::activeModalWidget()) w = m->windowHandle();
        else if (QWindow* f = QGuiApplication::focusWindow()) w = f;
        else w = windowHandle();
        activate(w);
        if (QWidget* m = QApplication::activeModalWidget(); m && !QApplication::activePopupWidget()) w = m->windowHandle();
        // Which of the window's shortcuts fired, or found the key ambiguous (two matched: Qt runs neither).
        QStringList fired, ambiguous;
        QList<QMetaObject::Connection> watch;
        for (QWidget* top : QApplication::topLevelWidgets())
            for (QShortcut* sc : top->findChildren<QShortcut*>()) {
                const QString what = sc->key().toString(QKeySequence::NativeText) + QStringLiteral(" (") +
                                     (sc->parent() ? QString::fromLatin1(sc->parent()->metaObject()->className()) : QString()) + QStringLiteral(")");
                watch << connect(sc, &QShortcut::activated, this, [&fired, what] { fired << what; });
                watch << connect(sc, &QShortcut::activatedAmbiguously, this, [&ambiguous, what] { ambiguous << what; });
            }
        int byShortcut = 0, toWidget = 0;
        auto press = [&](Qt::Key key, Qt::KeyboardModifiers mods, const QString& text) {
            answerOnPopup();
            const QPointer<QWindow> alive(w);
            bool taken = false;
#ifdef Q_OS_MACOS
            // As the Mac's window system does: the shortcut map first (the focus widget's ShortcutOverride, then the
            // shortcuts), the key to the focus widget only when no shortcut took it.
            taken = WSI::handleShortcutEvent(w, 0, key, mods, 0, 0, 0, text);
#endif
            if (taken) {
                ++byShortcut;
                return;
            }
            ++toWidget;
            if (!alive) return;
            WSI::handleKeyEvent<WSI::SynchronousDelivery>(w, QEvent::KeyPress, key, mods, text);
            // A window the key closed (Escape in a menu, Enter in a dialog) gets no release.
            if (alive && alive->isVisible()) WSI::handleKeyEvent<WSI::SynchronousDelivery>(w, QEvent::KeyRelease, key, mods, text);
            if (QWidget* p = QApplication::activePopupWidget()) w = p->windowHandle();
            else if (QWidget* m = QApplication::activeModalWidget()) w = m->windowHandle();
            else if (!alive || !alive->isVisible()) w = QGuiApplication::focusWindow() ? QGuiApplication::focusWindow() : windowHandle();
        };
        QJsonObject said;
        if (cmd == u"key") {
            QString name = req.value(QStringLiteral("key")).toString();
            const Qt::KeyboardModifiers held = heldKeys(name);
            const auto key = realKeyNamed(name);
            if (!key) {
                for (const auto& c : watch) disconnect(c);
                return failed(QStringLiteral("Unknown key %1 (Enter, Escape, Tab, Backspace, Delete, Up, Down, Left, Right, PageUp, PageDown, Home, End, Space, F1-F12, a letter, digit or sign; alt+, cmd+, ctrl+, shift+ before it).").arg(name));
            }
            say(QStringLiteral("[AI] key %1 (real)").arg(req.value(QStringLiteral("key")).toString()));  // i18n: as is (the channel's own lines are English)
            const QString text = name.size() == 1 && !(held & ~Qt::ShiftModifier)
                                     ? (held & Qt::ShiftModifier ? name.toUpper() : name)
                                     : keyText(*key, held);
            press(*key, held, text);
        } else {
            const QString text = req.value(QStringLiteral("text")).toString();
            say(QStringLiteral("[AI] type \"%1\" (real)").arg(text));  // i18n: as is
            for (const QChar ch : text) {
                const bool ascii = ch.unicode() >= 0x20 && ch.unicode() < 0x7f;
                const Qt::Key key = ascii ? Qt::Key(ch.toUpper().unicode()) : Qt::Key_unknown;
                const Qt::KeyboardModifiers mods = ch.isUpper() ? Qt::ShiftModifier : Qt::NoModifier;
                press(key, mods, QString(ch));
            }
        }
        for (const auto& c : watch) disconnect(c);
        said["went_to"] = byShortcut && !toWidget ? QStringLiteral("shortcut") : toWidget && !byShortcut ? QStringLiteral("focus widget") : QStringLiteral("both");
        if (!fired.isEmpty()) said["shortcuts"] = QJsonArray::fromStringList(fired);
        if (!ambiguous.isEmpty()) {
            said["ambiguous"] = QJsonArray::fromStringList(ambiguous);
            said["note"] = QStringLiteral("Two shortcuts matched the key at once, so Qt ran neither.");
        }
        return finish(said);
    }

    if (cmd == u"click" || cmd == u"hover" || cmd == u"drag") {
        QJsonObject said;
        const auto at = placeOf(req, said);
        if (!at) return failed(notFound);
        const WindowPoint wp = windowPointOf(at->first, at->second);
        const Qt::KeyboardModifiers mods = modsOf(req.value(QStringLiteral("mods")).toString());
        if (cmd == u"hover") {
            say(QStringLiteral("[AI] hover %1 (real)").arg(said.value(QStringLiteral("target")).toString(QString::fromLatin1(at->first->metaObject()->className()))));  // i18n: as is
            activate(wp.window);  // as a person working in this window (an inactive window shows no tooltips)
            mouseAt(wp, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, mods);
            // A tooltip shows after the pointer rests (about 0.7 s).
            settle(std::clamp(req.value(QStringLiteral("wait_ms")).toInt(900), 0, 3000));
            if (QWidget* under = QApplication::widgetAt(wp.global.toPoint())) said["under"] = widgetJson(under);
            return finish(said);
        }
        if (cmd == u"drag") {
            QJsonObject toReq = req.value(QStringLiteral("to")).toObject();
            if (req.value(QStringLiteral("to")).isArray()) toReq = {{"at", req.value(QStringLiteral("to"))}};
            QJsonObject saidTo;
            const auto to = placeOf(toReq, saidTo);
            if (!to) return failed(QStringLiteral("Where the drag ends: %1").arg(notFound));
            say(QStringLiteral("[AI] drag (real)"));  // i18n: as is
            activate(wp.window);
            answerOnPopup();
            dragAlong({wp, windowPointOf(to->first, to->second)}, req.value(QStringLiteral("right")).toBool() ? Qt::RightButton : Qt::LeftButton, mods);
            said["to"] = saidTo;
            return finish(said);
        }
        const bool right = req.value(QStringLiteral("right")).toBool();
        const bool twice = req.value(QStringLiteral("double")).toBool();
        say(QStringLiteral("[AI] %1click %2 (real)").arg(twice ? QStringLiteral("double-") : right ? QStringLiteral("right-") : QString(),
                                                        said.value(QStringLiteral("target")).toString(QString::fromLatin1(at->first->metaObject()->className()))));  // i18n: as is
        // A click into a window not active makes it active (as on the Mac: the first click activates and clicks).
        if (!qobject_cast<QMenu*>(at->first)) activate(wp.window);
        answerOnPopup();
        realClickAt(wp, right ? Qt::RightButton : Qt::LeftButton, mods, twice);
        return finish(said);
    }

    if (cmd == u"view") {
        const QString name = req.value(QStringLiteral("name")).toString();
        ViewportWidget* vp = name.trimmed().isEmpty() ? activeViewport() : nullptr;
        for (ViewportWidget* v : m_viewports)
            if (v->isVisible() && v->title().compare(name, Qt::CaseInsensitive) == 0) vp = v;
        if (!vp || !vp->isVisible()) return failed(QStringLiteral("No viewport named %1 is shown.").arg(name));
        auto placeIn = [&](const QJsonValue& v) -> std::optional<QPointF> {
            if (v.isObject()) {
                const QJsonArray s = v.toObject().value(QStringLiteral("screen")).toArray();
                if (s.size() < 2) return std::nullopt;
                return QPointF(s.at(0).toDouble(), s.at(1).toDouble());
            }
            const QJsonArray a = v.toArray();
            if (a.size() < 2) return std::nullopt;
            const ON_3dPoint p(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0);
            const QPointF q = vp->worldToScreen(p);
            if (!std::isfinite(q.x()) || !std::isfinite(q.y())) return std::nullopt;
            return q;
        };
        const auto at = placeIn(req.value(QStringLiteral("at")));
        if (!at) return failed(QStringLiteral("Give \"at\": a world point [x, y, z] in front of the view, or {\"screen\": [x, y]}."));
        // A person can only click what the view shows: a point off it is refused (turn the view first).
        if (!QRectF(vp->rect()).contains(*at))
            return failed(QStringLiteral("%1 does not show that point (it lands at %2,%3, outside the view): turn or zoom the view first.")
                              .arg(vp->title()).arg(at->x(), 0, 'f', 0).arg(at->y(), 0, 'f', 0));
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("click"));
        const Qt::KeyboardModifiers mods = modsOf(req.value(QStringLiteral("mods")).toString());
        const WindowPoint wp = windowPointOf(vp, *at);
        say(QStringLiteral("[AI] %1 in %2 (real)").arg(action, vp->title()));  // i18n: as is
        activate(wp.window);
        answerOnPopup();
        QJsonObject said{{"view", vp->title()}, {"screen", QJsonArray{at->x(), at->y()}}, {"global", QJsonArray{wp.global.x(), wp.global.y()}}};
        if (action == u"move") {
            mouseAt(wp, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, mods);
        } else if (action == u"wheel") {
            const double steps = req.value(QStringLiteral("steps")).toDouble(1);
            mouseAt(wp, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, mods);
            WSI::handleWheelEvent(wp.window, wp.local, wp.global, QPoint(), QPoint(0, int(std::lround(steps * 120))), mods);
            WSI::flushWindowSystemEvents();
        } else if (action == u"dclick") {
            realClickAt(wp, Qt::LeftButton, mods, true);
        } else if (action == u"click" || action == u"rclick") {
            realClickAt(wp, action == u"rclick" ? Qt::RightButton : Qt::LeftButton, mods, false);
        } else if (action == u"drag" || action == u"rdrag" || action == u"mdrag") {
            QList<WindowPoint> points{wp};
            for (const QJsonValue& v : req.value(QStringLiteral("path")).toArray())
                if (const auto via = placeIn(v)) points << windowPointOf(vp, *via);
            const auto to = placeIn(req.value(QStringLiteral("to")));
            if (!to) return failed(QStringLiteral("A drag needs \"to\"."));
            points << windowPointOf(vp, *to);
            dragAlong(points, action == u"rdrag" ? Qt::RightButton : action == u"mdrag" ? Qt::MiddleButton : Qt::LeftButton, mods);
        } else {
            return failed(QStringLiteral("action is click, rclick, dclick, move, drag, rdrag, mdrag or wheel (not %1).").arg(action));
        }
        return finish(said);
    }
    return failed(QStringLiteral("Not a real-input request: %1.").arg(cmd));
}
